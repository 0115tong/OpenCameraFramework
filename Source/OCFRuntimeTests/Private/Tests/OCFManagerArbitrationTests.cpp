// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "PreviewScene.h"
#include "Engine/World.h"

#include "Core/OCFBlendTypes.h"
#include "Core/OCFPipelineState.h"
#include "Tests/OCFGameWorldFixture.h"
#include "Tests/OCFManagerTestProxy.h"
#include "Tests/OCFPoseTestFixtures.h"
#include "Tests/OCFTestShotFixtures.h"

#if WITH_DEV_AUTOMATION_TESTS

// ─────────────────────────────────────────────────────────────
// AOCFManager arbitration coverage (the Candidate is a UOCFCameraClaim wrapping one member Shot).
// Covers election ordering, InitialClaim hard cut, empty-set freezing and blend clearing, the BlendPolicy
// fallback path (policy asset absent -> target Claim's own BlendPolicy), blend progression, and
// interrupted-blend fallback capture.
//
// Harness: every test runs on FOCFGameWorldFixture — arbitration is
// driven by the REAL frame path (World->Tick → UpdateCameraManager → DoUpdateCamera →
// UpdateViewTargetInternal → EnsureArbitrationRanThisFrame), so bArbitrationRanThisFrame, the
// LastFrameFinalPipelineState cache and the camera-cut reset are engine-produced, never hand-preset.
// Sole exception: ⑤ keeps the white-box proxy harness — it proves WHICH field the interruption
// fallback reads by forging FinalPipelineState ≠ LastFrameFinalPipelineState, a state the engine
// frame path can never produce (DoUpdateCamera re-syncs them every produced frame).
// ─────────────────────────────────────────────────────────────

namespace OCFManagerArbitrationTestUtil
{
	constexpr float kDT = 1.f / 60.f;
	constexpr float kTol = 0.1f;

	// Build a single-member Claim (member = a fixed-pose test Shot) and register it as a Candidate.
	static UOCFTestSingleMemberClaim* MakeClaim(
		UWorld* World, AOCFManagerTestProxy* Manager,
		const FVector& Position, int32 Priority, int64 Order)
	{
		UOCFTestShot* Member = NewObject<UOCFTestShot>(World);
		UOCFTestPoseSolver* Pose = NewObject<UOCFTestPoseSolver>(Member);
		Pose->FixedPosition = Position;
		Member->PoseSolver = Pose;

		UOCFTestSingleMemberClaim* Claim = NewObject<UOCFTestSingleMemberClaim>(World);
		Claim->SetMemberInstance(Member);
		Manager->RegisterClaim(Claim);
		Claim->Priority = Priority;
		Claim->ActivationOrder = Order;
		return Claim;
	}

	// Single-member Claim whose member records OnBecame/OnCeasedActiveExpression — for callback-timing tests.
	static UOCFTestSingleMemberClaim* MakeRecordingClaim(
		UWorld* World, AOCFManagerTestProxy* Manager,
		const FVector& Position, int32 Priority, int64 Order, UOCFTestRecordingShot*& OutMember)
	{
		OutMember = NewObject<UOCFTestRecordingShot>(World);
		UOCFTestPoseSolver* Pose = NewObject<UOCFTestPoseSolver>(OutMember);
		Pose->FixedPosition = Position;
		OutMember->PoseSolver = Pose;

		UOCFTestSingleMemberClaim* Claim = NewObject<UOCFTestSingleMemberClaim>(World);
		Claim->SetMemberInstance(OutMember);
		Manager->RegisterClaim(Claim);
		Claim->Priority = Priority;
		Claim->ActivationOrder = Order;
		return Claim;
	}

	static FOCFPipelineState MakeState(const FVector& Position)
	{
		FOCFPipelineState State;
		State.RawPosition = Position;
		State.FinalPosition = Position;
		return State;
	}
}

// ── ① Election: Priority DESC, ActivationOrder DESC tiebreak; first claim is a hard cut ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFManagerArbitrationElectionTest,
	"OCF.Runtime.ManagerArbitration.ElectionAndInitialClaim",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFManagerArbitrationElectionTest::RunTest(const FString& /*Parameters*/)
{
	using namespace OCFManagerArbitrationTestUtil;

	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	MakeClaim(Fix.World, Fix.Manager, FVector(100, 0, 0), 100, 1);
	MakeClaim(Fix.World, Fix.Manager, FVector(200, 0, 0), 200, 2);
	UOCFTestSingleMemberClaim* C = MakeClaim(Fix.World, Fix.Manager, FVector(300, 0, 0), 200, 5);

	Fix.Tick(kDT);

	TestTrue(TEXT("EngineSeed -> first winner is an InitialClaim hard cut"),
		Fix.Manager->bGameCameraCutThisFrame);
	TestTrue(TEXT("highest priority wins; equal priority resolved by later activation (C)"),
		Fix.Manager->GetCameraLocation().Equals(FVector(300, 0, 0), kTol));
	TestTrue(TEXT("LastActiveEndpoint tracks the live winner Claim"),
		Fix.Manager->ReadLastActiveEndpoint().ClaimRef.Get() == C);
	TestFalse(TEXT("hard cut creates no blend session"),
		Fix.Manager->ReadActiveBlendSession().bActive);
	return true;
}

// ── ② Empty set: Manager freezes the previous engine-cached output and clears any active blend ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFManagerArbitrationEmptySetTest,
	"OCF.Runtime.ManagerArbitration.EmptySetFreezesAndClearsBlend",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFManagerArbitrationEmptySetTest::RunTest(const FString& /*Parameters*/)
{
	using namespace OCFManagerArbitrationTestUtil;

	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	UOCFTestSingleMemberClaim* A = MakeClaim(Fix.World, Fix.Manager, FVector(100, 0, 0), 100, 1);
	UOCFTestSingleMemberClaim* B = MakeClaim(Fix.World, Fix.Manager, FVector(200, 0, 0), 50, 2);
	B->BlendPolicy.BlendDuration = 1.f;

	Fix.Tick(kDT);

	B->Priority = 200;
	Fix.Tick(kDT);
	TestFalse(TEXT("fallback blend switch is not a hard cut"),
		Fix.Manager->bGameCameraCutThisFrame);
	TestTrue(TEXT("blend session active after winner switch"),
		Fix.Manager->ReadActiveBlendSession().bActive);

	// Advance one mid-blend frame, then empty the set. The freeze source is the REAL
	// LastFrameFinalPipelineState cache DoUpdateCamera wrote — the mid-blend output we observed.
	Fix.Tick(kDT);
	const FVector MidBlendOutput = Fix.Manager->GetCameraLocation();
	// CandidateStatus is derived by the Manager each arbitration, so the set is emptied through the real
	// action — both Claims stand down.
	A->StandDown();
	B->StandDown();
	Fix.Tick(kDT);

	TestTrue(TEXT("empty set freezes the previous complete output (the engine-cached frame)"),
		Fix.Manager->GetCameraLocation().Equals(MidBlendOutput, kTol));
	TestFalse(TEXT("empty set clears the active blend session"),
		Fix.Manager->ReadActiveBlendSession().bActive);
	return true;
}

// ── ③ BlendPolicy fallback blend: alpha 0 at switch, then advances on same-winner frames ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFManagerArbitrationFallbackBlendTest,
	"OCF.Runtime.ManagerArbitration.FallbackBlendProgress",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFManagerArbitrationFallbackBlendTest::RunTest(const FString& /*Parameters*/)
{
	using namespace OCFManagerArbitrationTestUtil;

	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	MakeClaim(Fix.World, Fix.Manager, FVector(100, 0, 0), 100, 1);
	UOCFTestSingleMemberClaim* B = MakeClaim(Fix.World, Fix.Manager, FVector(200, 0, 0), 50, 2);
	B->BlendPolicy.BlendDuration = 1.f;

	Fix.Tick(kDT);

	B->Priority = 200;
	Fix.Tick(kDT);
	TestTrue(TEXT("switch frame outputs the source end (alpha 0)"),
		Fix.Manager->GetCameraLocation().Equals(FVector(100, 0, 0), kTol));

	// 0.5s of real ticks into a 1s EaseInOut blend: the eased alpha is exactly 0.5 at the midpoint.
	Fix.Tick(0.25f);
	Fix.Tick(0.25f);
	TestEqual(TEXT("after 0.5s of a 1s blend, output is the midpoint"),
		Fix.Manager->GetCameraLocation().X, 150.0, 1);
	TestTrue(TEXT("blend still active mid-way"),
		Fix.Manager->ReadActiveBlendSession().bActive);
	return true;
}

// ── ④ BlendPolicy fallback hard cut reaches the engine-facing Manager flag ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFManagerArbitrationFallbackHardCutTest,
	"OCF.Runtime.ManagerArbitration.FallbackHardCut",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFManagerArbitrationFallbackHardCutTest::RunTest(const FString& /*Parameters*/)
{
	using namespace OCFManagerArbitrationTestUtil;

	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	MakeClaim(Fix.World, Fix.Manager, FVector(100, 0, 0), 100, 1);
	UOCFTestSingleMemberClaim* B = MakeClaim(Fix.World, Fix.Manager, FVector(200, 0, 0), 50, 2);
	B->BlendPolicy.bHardCut = true;
	B->BlendPolicy.BlendDuration = 1.f;

	Fix.Tick(kDT);

	B->Priority = 200;
	Fix.Tick(kDT);
	TestTrue(TEXT("fallback bHardCut reaches bGameCameraCutThisFrame"),
		Fix.Manager->bGameCameraCutThisFrame);
	TestFalse(TEXT("hard cut creates no blend session"),
		Fix.Manager->ReadActiveBlendSession().bActive);
	TestTrue(TEXT("hard cut outputs the new winner immediately"),
		Fix.Manager->GetCameraLocation().Equals(FVector(200, 0, 0), kTol));
	return true;
}

// ── ⑤ Interrupted blend fallback captures the current output, not the previous-frame cache ──
// WHITE-BOX BY DESIGN: this test proves which FIELD the missing-destination fallback reads by
// forging FinalPipelineState (111) ≠ LastFrameFinalPipelineState (222). The engine frame path can
// never produce that divergence — DoUpdateCamera re-syncs the cache after every produced frame — so
// the distinction is only observable with the proxy's forged-state harness.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFManagerArbitrationInterruptedFallbackTest,
	"OCF.Runtime.ManagerArbitration.InterruptedBlendFallbackUsesCurrentOutput",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFManagerArbitrationInterruptedFallbackTest::RunTest(const FString& /*Parameters*/)
{
	using namespace OCFManagerArbitrationTestUtil;

	FPreviewScene Scene;
	UWorld* World = Scene.GetWorld();
	AOCFManagerTestProxy* Manager = World->SpawnActor<AOCFManagerTestProxy>();
	if (!TestNotNull(TEXT("manager spawned"), Manager)) return false;

	MakeClaim(World, Manager, FVector(100, 0, 0), 100, 1);
	UOCFTestSingleMemberClaim* B = MakeClaim(World, Manager, FVector(200, 0, 0), 50, 2);
	UOCFTestSingleMemberClaim* C = MakeClaim(World, Manager, FVector(300, 0, 0), 25, 3);
	B->BlendPolicy.BlendDuration = 1.f;
	C->BlendPolicy.BlendDuration = 1.f;

	Manager->RunArbitrationForTest(kDT);
	B->Priority = 200;
	Manager->RunArbitrationForTest(kDT);
	TestTrue(TEXT("A -> B blend is active"), Manager->ReadActiveBlendSession().bActive);

	const FOCFPipelineState CurrentOutput = MakeState(FVector(111, 0, 0));
	const FOCFPipelineState PreviousFrame = MakeState(FVector(222, 0, 0));
	Manager->SetFinalPipelineStateForTest(CurrentOutput);
	Manager->SetLastFrameFinalPipelineStateForTest(PreviousFrame);

	// A destination that cannot provide a proposal during the interruption: its member fails this frame
	// (NoProposal). CandidateStatus is derived by the Manager each arbitration and cannot be written from
	// outside to fake this.
	AddExpectedMessage(TEXT("Self-Eviction"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	CastChecked<UOCFTestPoseSolver>(B->GetMemberShotInstance()->PoseSolver)->bSelfEvict = true;
	C->Priority = 300;
	Manager->RunArbitrationForTest(kDT);

	TestTrue(TEXT("interruption starts a replacement blend"),
		Manager->ReadActiveBlendSession().bActive);
	TestEqual(TEXT("missing destination fallback captures this frame's current output"),
		Manager->ReadActiveBlendSession().SourceSnapshot.FinalPosition,
		CurrentOutput.FinalPosition);
	return true;
}

// ── ⑥ Producer-declared continuity: a same-Winner Claim that declares Cut (here via a member
// reset) reaches bGameCameraCutThisFrame WITHOUT any winner switch / transition / blend session — the
// Manager never infers a cut from member-identity diffs. ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFManagerArbitrationContinuityCutTest,
	"OCF.Runtime.ManagerArbitration.ContinuityCutOnSameWinner",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFManagerArbitrationContinuityCutTest::RunTest(const FString& /*Parameters*/)
{
	using namespace OCFManagerArbitrationTestUtil;

	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	UOCFTestSingleMemberClaim* A = MakeClaim(Fix.World, Fix.Manager, FVector(100, 0, 0), 100, 1);

	// Frame 1: InitialClaim hard cut (and the first production also declares Cut).
	Fix.Tick(kDT);
	TestTrue(TEXT("frame 1 is a cut"), Fix.Manager->bGameCameraCutThisFrame);

	// Frame 2: same Winner, steady -> the Claim declares Continuous -> no cut.
	Fix.Tick(kDT);
	TestFalse(TEXT("steady same-winner frame is continuous (no cut)"),
		Fix.Manager->bGameCameraCutThisFrame);
	TestTrue(TEXT("still the same live winner"),
		Fix.Manager->ReadLastActiveEndpoint().ClaimRef.Get() == A);

	// Frame 3: reset the still-winning Claim. It declares Cut; the Manager must transmit it with no winner
	// switch and no blend session.
	A->ForceReset();
	Fix.Tick(kDT);
	TestTrue(TEXT("declared Cut reaches bGameCameraCutThisFrame on the same winner"),
		Fix.Manager->bGameCameraCutThisFrame);
	TestTrue(TEXT("winner unchanged across the continuity cut"),
		Fix.Manager->ReadLastActiveEndpoint().ClaimRef.Get() == A);
	TestFalse(TEXT("continuity cut creates no blend session"),
		Fix.Manager->ReadActiveBlendSession().bActive);

	// Frame 4: continuity restored the frame after the reset.
	Fix.Tick(kDT);
	TestFalse(TEXT("continuity restored after the reset frame"),
		Fix.Manager->bGameCameraCutThisFrame);
	return true;
}

// ── ⑦ Manager-blend-driven expression callback TIMING: a blend Destination's became and the
// Source's ceased must land on the exact frame their FINAL-output contribution crosses the visibility
// epsilon — not one frame late. Regression test for a bug where the Claim's weight was sampled at collect
// time (before the blend advanced) instead of after the final image was composed. ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFManagerBlendExpressionTimingTest,
	"OCF.Runtime.ManagerArbitration.BlendExpressionCallbackTiming",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFManagerBlendExpressionTimingTest::RunTest(const FString& /*Parameters*/)
{
	using namespace OCFManagerArbitrationTestUtil;

	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	UOCFTestRecordingShot* MA = nullptr;
	UOCFTestRecordingShot* MB = nullptr;
	MakeRecordingClaim(Fix.World, Fix.Manager, FVector(100, 0, 0), 100, 1, MA);
	UOCFTestSingleMemberClaim* B = MakeRecordingClaim(Fix.World, Fix.Manager, FVector(300, 0, 0), 50, 2, MB);
	B->BlendPolicy.BlendDuration = 0.5f;            // smooth Claim<->Claim blend

	// Frame 1: A wins (InitialClaim hard cut). A's member became active; B contributes nothing yet.
	Fix.Tick(kDT);
	TestEqual(TEXT("A member became on winning"), MA->BecameCount, 1);
	TestEqual(TEXT("B member not visible yet"), MB->BecameCount, 0);

	// Promote B -> new winner -> Manager blend A->B begins this frame at alpha 0.
	B->Priority = 200;
	Fix.Tick(kDT);
	TestEqual(TEXT("B not visible at blend alpha 0"), MB->BecameCount, 0);
	TestEqual(TEXT("A still active at blend start"), MA->CeasedCount, 0);

	// Next frame: the blend advances; B's final-output weight crosses epsilon -> B became fires THIS frame
	// (the weight is read AFTER the advance). The buggy version fired it one frame later.
	Fix.Tick(kDT);
	TestEqual(TEXT("B member became on the first frame it contributes to the final image"), MB->BecameCount, 1);
	TestEqual(TEXT("A not yet ceased mid-blend"), MA->CeasedCount, 0);

	// Run past completion: A's final-output weight reaches 0 -> A member ceased.
	for (int32 i = 0; i < 40; ++i) { Fix.Tick(kDT); }
	TestEqual(TEXT("A member ceased when its final-output weight reached 0"), MA->CeasedCount, 1);
	TestEqual(TEXT("B member still active at the end"), MB->CeasedCount, 0);
	return true;
}

namespace OCFManagerArbitrationTestUtil
{
	// Single-member Claim whose member solver is the stateful drift fixture (output X = 100 * frames
	// since reset) — one assert tells a pre-reset from a post-reset solve.
	static UOCFTestSingleMemberClaim* MakeDriftClaim(
		UWorld* World, AOCFManagerTestProxy* Manager,
		int32 Priority, int64 Order, UOCFTestDriftPoseSolver*& OutDrift)
	{
		UOCFTestShot* Member = NewObject<UOCFTestShot>(World);
		OutDrift = NewObject<UOCFTestDriftPoseSolver>(Member);
		Member->PoseSolver = OutDrift;

		UOCFTestSingleMemberClaim* Claim = NewObject<UOCFTestSingleMemberClaim>(World);
		Claim->SetMemberInstance(Member);
		Manager->RegisterClaim(Claim);
		Claim->Priority = Priority;
		Claim->ActivationOrder = Order;
		return Claim;
	}
}

// ── ⑧ Hard cut + bResetDestNodeStates resets AND re-evaluates the target the SAME frame: the
// first visible hard-cut frame is the post-reset solve, never the stale pre-reset proposal — and the
// deferred-reset double cut (cut frame + reset-Cut frame) collapses into one. ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFManagerHardCutSameFrameResetTest,
	"OCF.Runtime.ManagerArbitration.HardCutResetReEvaluatesSameFrame",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFManagerHardCutSameFrameResetTest::RunTest(const FString& /*Parameters*/)
{
	using namespace OCFManagerArbitrationTestUtil;

	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	MakeClaim(Fix.World, Fix.Manager, FVector(1, 0, 0), 100, 1);
	UOCFTestDriftPoseSolver* Drift = nullptr;
	UOCFTestSingleMemberClaim* B = MakeDriftClaim(Fix.World, Fix.Manager, 50, 2, Drift);
	B->BlendPolicy.bHardCut = true;
	B->BlendPolicy.bResetDestNodeStates = true;

	Fix.Tick(kDT);   // frame 1: A wins; B still evaluates as a candidate
	TestEqual(TEXT("B's member drifted as a non-winner"), Drift->FramesSinceReset, 1);

	B->Priority = 200;
	Fix.Tick(kDT);   // frame 2: B wins — hard cut + reset + SAME-frame re-eval
	TestTrue(TEXT("hard cut reaches the engine flag"), Fix.Manager->bGameCameraCutThisFrame);
	TestEqual(TEXT("first hard-cut frame shows the POST-reset solve (not the stale collect-time one)"),
		Fix.Manager->GetCameraLocation().X, 100.0, 0.1);
	TestEqual(TEXT("member state was reset, then advanced exactly once by the re-eval"),
		Drift->FramesSinceReset, 1);

	Fix.Tick(kDT);   // frame 3: steady — the reset was consumed same-frame
	TestFalse(TEXT("no second cut the frame after the reset"), Fix.Manager->bGameCameraCutThisFrame);
	TestEqual(TEXT("steady frame advances from the reset lineage"),
		Fix.Manager->GetCameraLocation().X, 200.0, 0.1);
	return true;
}

// ── ⑨ Blend + bResetDestNodeStates: the destination resets at alpha 0, so its declared Cut is
// weight-gated out — a smooth blend into a resetting Claim never flags a renderer cut, and the
// destination enters the blend from fresh solver state. ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFManagerBlendResetGatedTest,
	"OCF.Runtime.ManagerArbitration.BlendResetAtAlphaZeroIsGated",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFManagerBlendResetGatedTest::RunTest(const FString& /*Parameters*/)
{
	using namespace OCFManagerArbitrationTestUtil;

	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	MakeClaim(Fix.World, Fix.Manager, FVector(500, 0, 0), 100, 1);
	UOCFTestDriftPoseSolver* Drift = nullptr;
	UOCFTestSingleMemberClaim* B = MakeDriftClaim(Fix.World, Fix.Manager, 50, 2, Drift);
	B->BlendPolicy.bHardCut = false;
	B->BlendPolicy.BlendDuration = 1.f;
	B->BlendPolicy.bResetDestNodeStates = true;

	Fix.Tick(kDT);   // frame 1: A wins (InitialClaim hard cut)
	TestEqual(TEXT("B's member drifted as a non-winner"), Drift->FramesSinceReset, 1);

	B->Priority = 200;
	Fix.Tick(kDT);   // frame 2: blend A->B starts; B resets + re-evals at alpha 0
	TestTrue(TEXT("blend session active"), Fix.Manager->ReadActiveBlendSession().bActive);
	TestFalse(TEXT("the destination's reset Cut is weight-gated at alpha 0 (no renderer cut)"),
		Fix.Manager->bGameCameraCutThisFrame);
	TestEqual(TEXT("destination reset + re-evaluated same frame"), Drift->FramesSinceReset, 1);
	TestEqual(TEXT("blend start frame outputs the source end exactly"),
		Fix.Manager->GetCameraLocation().X, 500.0, 0.1);

	Fix.Tick(kDT);   // frame 3: alpha > 0, destination continuous post-reset
	TestFalse(TEXT("no cut while blending into the fresh destination"), Fix.Manager->bGameCameraCutThisFrame);
	return true;
}

// ── ⑩ Unknown Continuity is a dev-slip, not a silent pass: the Manager ensures (absorbed here) and
// treats the produced output as Cut at runtime — a missed declaration can never hide a discontinuity. ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFManagerUnknownContinuityTest,
	"OCF.Runtime.ManagerArbitration.UnknownContinuityTreatedAsCut",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFManagerUnknownContinuityTest::RunTest(const FString& /*Parameters*/)
{
	using namespace OCFManagerArbitrationTestUtil;

	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	// The dev-time ensure is automation-suppressed (GIsAutomationTesting); the conservative Unknown->Cut
	// conversion below is the tested runtime contract, and the slip still lands as a LogOpenCamera Warning.
	UOCFTestUnknownContinuityClaim* Claim = NewObject<UOCFTestUnknownContinuityClaim>(Fix.World);
	Fix.Manager->RegisterClaim(Claim);
	Claim->Priority = 100;

	Fix.Tick(kDT);   // frame 1: InitialClaim hard cut (cut regardless)
	TestTrue(TEXT("frame 1 cut (InitialClaim)"), Fix.Manager->bGameCameraCutThisFrame);

	Fix.Tick(kDT);   // frame 2: same winner steady — Unknown must surface as Cut
	TestTrue(TEXT("an undeclared (Unknown) Continuity is treated as Cut on a steady winner"),
		Fix.Manager->bGameCameraCutThisFrame);
	TestEqual(TEXT("the undeclared output itself is still applied"),
		Fix.Manager->GetCameraLocation().X, 42.0, 0.1);
	return true;
}

// ── ⑪ Blend from a frozen interrupted-blend source never trips a spurious cut: the frozen end is
// Continuous by definition, and the live destination keeps declaring Continuous. ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFManagerFrozenSourceBlendNoCutTest,
	"OCF.Runtime.ManagerArbitration.BlendFromFrozenSourceNoSpuriousCut",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFManagerFrozenSourceBlendNoCutTest::RunTest(const FString& /*Parameters*/)
{
	using namespace OCFManagerArbitrationTestUtil;

	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	MakeClaim(Fix.World, Fix.Manager, FVector(100, 0, 0), 100, 1);
	UOCFTestSingleMemberClaim* B = MakeClaim(Fix.World, Fix.Manager, FVector(200, 0, 0), 50, 2);
	UOCFTestSingleMemberClaim* C = MakeClaim(Fix.World, Fix.Manager, FVector(300, 0, 0), 25, 3);
	B->BlendPolicy.BlendDuration = 1.f;
	C->BlendPolicy.BlendDuration = 1.f;

	Fix.Tick(kDT);   // frame 1: A (InitialClaim hard cut)
	B->Priority = 200;
	Fix.Tick(kDT);   // frame 2: smooth A->B
	TestFalse(TEXT("smooth winner switch is not a cut"), Fix.Manager->bGameCameraCutThisFrame);

	C->Priority = 300;
	Fix.Tick(kDT);   // frame 3: interrupt — new blend FROM the frozen mid-state
	TestTrue(TEXT("replacement blend is active"), Fix.Manager->ReadActiveBlendSession().bActive);
	TestTrue(TEXT("its source is the frozen interrupted-blend snapshot"),
		Fix.Manager->ReadActiveBlendSession().bWasInterrupted);
	TestFalse(TEXT("blending from a frozen source is not a cut (frozen = Continuous by definition)"),
		Fix.Manager->bGameCameraCutThisFrame);

	for (int32 i = 0; i < 5; ++i)
	{
		Fix.Tick(kDT);
		TestFalse(TEXT("no spurious cut while the frozen-source blend advances"),
			Fix.Manager->bGameCameraCutThisFrame);
	}
	return true;
}

// ── ⑫ Source Claim self-evicting mid-blend: its visible member receives ceased through the removal
// path, the blend rides the locked snapshot, and nothing flags a cut. ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFManagerMidBlendSourceEvictCeasedTest,
	"OCF.Runtime.ManagerArbitration.MidBlendSourceEvictFiresCeased",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFManagerMidBlendSourceEvictCeasedTest::RunTest(const FString& /*Parameters*/)
{
	using namespace OCFManagerArbitrationTestUtil;

	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	UOCFTestRecordingShot* MA = nullptr;
	UOCFTestRecordingShot* MB = nullptr;
	UOCFTestSingleMemberClaim* A = MakeRecordingClaim(Fix.World, Fix.Manager, FVector(100, 0, 0), 100, 1, MA);
	UOCFTestSingleMemberClaim* B = MakeRecordingClaim(Fix.World, Fix.Manager, FVector(300, 0, 0), 50, 2, MB);
	B->BlendPolicy.BlendDuration = 1.f;

	Fix.Tick(kDT);   // frame 1: A wins
	B->Priority = 200;
	Fix.Tick(kDT);   // frame 2: blend A->B starts
	Fix.Tick(kDT);   // frame 3: mid-blend, both visible
	TestEqual(TEXT("A's member still active mid-blend"), MA->CeasedCount, 0);

	A->SelfEvict();
	Fix.Tick(kDT);   // frame 4: removal path runs
	TestEqual(TEXT("the evicted source's member received ceased via the removal path"), MA->CeasedCount, 1);
	TestTrue(TEXT("the blend keeps riding the locked source snapshot"),
		Fix.Manager->ReadActiveBlendSession().bActive);
	TestFalse(TEXT("a source eviction mid-blend is not a cut"), Fix.Manager->bGameCameraCutThisFrame);
	TestEqual(TEXT("B's member unaffected"), MB->CeasedCount, 0);
	return true;
}

// ── ⑬ Winner NoProposal: output freezes without a cut, the last visible member receives ceased the same
// frame; resuming production is a gap — declared Cut — and the member becomes active again. The frozen
// hold reads LastFrameFinalPipelineState, which the REAL DoUpdateCamera cached the frame before — the
// white-box version had to hand-mirror that cache; here it is engine-produced. ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFManagerWinnerNoProposalTest,
	"OCF.Runtime.ManagerArbitration.WinnerNoProposalCeasesAndResumesWithCut",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFManagerWinnerNoProposalTest::RunTest(const FString& /*Parameters*/)
{
	using namespace OCFManagerArbitrationTestUtil;

	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	UOCFTestRecordingShot* MA = nullptr;
	MakeRecordingClaim(Fix.World, Fix.Manager, FVector(100, 0, 0), 100, 1, MA);
	UOCFTestPoseSolver* Pose = Cast<UOCFTestPoseSolver>(MA->PoseSolver);
	if (!TestNotNull(TEXT("pose fixture"), Pose)) return false;

	Fix.Tick(kDT);   // frame 1: A wins, member became; DoUpdateCamera caches the frame
	TestEqual(TEXT("member became on winning"), MA->BecameCount, 1);

	Pose->bSelfEvict = true;   // member fails -> Claim NoProposal (the Claim itself stays registered)
	Fix.Tick(kDT);             // frame 2
	TestTrue(TEXT("NoProposal frame freezes the previous output (the engine-cached frame)"),
		Fix.Manager->GetCameraLocation().Equals(FVector(100, 0, 0), kTol));
	TestFalse(TEXT("holding the frozen output is not a cut"), Fix.Manager->bGameCameraCutThisFrame);
	TestEqual(TEXT("the last visible member ceased on the NoProposal frame"), MA->CeasedCount, 1);

	Pose->bSelfEvict = false;
	Fix.Tick(kDT);   // frame 3: production resumes across the gap
	TestTrue(TEXT("resuming after a NoProposal gap declares Cut"), Fix.Manager->bGameCameraCutThisFrame);
	TestEqual(TEXT("member became active again on resume"), MA->BecameCount, 2);
	return true;
}

// ── ⑭ Post-reset re-evaluation FAILURE: the Manager keeps the pre-reset proposal on
// screen AND re-aligns the claim's visible-contribution record with it — the still-showing member gets
// its became and never a bogus ceased. The next frame recovers from the reset lineage with a Cut. ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFManagerReEvalFailureVisibilitySyncTest,
	"OCF.Runtime.ManagerArbitration.ReEvalFailureKeepsVisibilityAligned",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFManagerReEvalFailureVisibilitySyncTest::RunTest(const FString& /*Parameters*/)
{
	using namespace OCFManagerArbitrationTestUtil;

	FOCFGameWorldFixture Fix;
	if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;

	MakeClaim(Fix.World, Fix.Manager, FVector(1, 0, 0), 100, 1);

	// Recording member + drift solver, hand-built (drift distinguishes pre/post-reset solves; the
	// recording shot observes became/ceased).
	UOCFTestRecordingShot* MemberB = NewObject<UOCFTestRecordingShot>(Fix.World);
	UOCFTestDriftPoseSolver* Drift = NewObject<UOCFTestDriftPoseSolver>(MemberB);
	MemberB->PoseSolver = Drift;
	UOCFTestSingleMemberClaim* B = NewObject<UOCFTestSingleMemberClaim>(Fix.World);
	B->SetMemberInstance(MemberB);
	Fix.Manager->RegisterClaim(B);
	B->Priority = 50;
	B->ActivationOrder = 2;
	B->BlendPolicy.bHardCut = true;
	B->BlendPolicy.bResetDestNodeStates = true;

	Fix.Tick(kDT);   // frame 1: A wins; B evaluates (call 1, drift 1)

	// Frame 2: B wins hard+reset. Collect eval (call 2, drift 2) succeeds -> proposal at X=200; the
	// same-frame post-reset re-eval (call 3) FAILS -> Manager keeps the stale pre-reset proposal.
	B->Priority = 200;
	Drift->FailOnEvaluationIndex = 3;
	Fix.Tick(kDT);
	TestTrue(TEXT("hard cut still flags"), Fix.Manager->bGameCameraCutThisFrame);
	TestEqual(TEXT("stale pre-reset solve stays on screen (documented one-frame degradation)"),
		Fix.Manager->GetCameraLocation().X, 200.0, 0.1);
	TestEqual(TEXT("the still-showing member received became (visibility record re-aligned)"),
		MemberB->BecameCount, 1);
	TestEqual(TEXT("no bogus ceased on the failure frame"), MemberB->CeasedCount, 0);

	// Frame 3: the failed re-eval left the member dirty -> reset -> fresh solve; the reset surfaces as
	// a declared Cut one frame late (acceptable residue of the failure path).
	Fix.Tick(kDT);
	TestEqual(TEXT("recovery solves from the reset lineage"),
		Fix.Manager->GetCameraLocation().X, 100.0, 0.1);
	TestTrue(TEXT("the deferred reset surfaces as a Cut"), Fix.Manager->bGameCameraCutThisFrame);
	TestEqual(TEXT("member stayed visible throughout"), MemberB->CeasedCount, 0);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
