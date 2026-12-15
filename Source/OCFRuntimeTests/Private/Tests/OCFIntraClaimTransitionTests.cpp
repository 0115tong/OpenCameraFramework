// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "PreviewScene.h"
#include "Engine/World.h"

#include "Core/OCFCameraClaim.h"
#include "Core/OCFTypes.h"
#include "Tests/OCFPoseTestFixtures.h"
#include "Tests/OCFTestShotFixtures.h"

#if WITH_DEV_AUTOMATION_TESTS

// ─────────────────────────────────────────────────────────────
// Claim-internal local transition. A smooth member switch blends
// the two members INSIDE the Claim and declares Continuity = Continuous (no Manager member-diff, no
// special-case "this is a local blend" flag). Interrupting a smooth transition freezes the current output as a
// FrozenMidBlend and continues — still Continuous. Expression became/ceased follow the visible contribution.
// ─────────────────────────────────────────────────────────────

namespace OCFIntraClaimTransitionTestUtil
{
	constexpr float kDT = 1.f / 60.f;

	static UOCFTestShot* MakeFixed(UObject* Outer, const FVector& Pos)
	{
		UOCFTestShot* Shot = NewObject<UOCFTestShot>(Outer);
		UOCFTestPoseSolver* Pose = NewObject<UOCFTestPoseSolver>(Shot);
		Pose->FixedPosition = Pos;
		Shot->PoseSolver = Pose;
		return Shot;
	}

	static UOCFTestRecordingShot* MakeRecording(UObject* Outer)
	{
		UOCFTestRecordingShot* Shot = NewObject<UOCFTestRecordingShot>(Outer);
		UOCFTestPoseSolver* Pose = NewObject<UOCFTestPoseSolver>(Shot);
		Pose->FixedPosition = FVector(1, 0, 0);
		Shot->PoseSolver = Pose;
		return Shot;
	}

	static int32 C(EOCFOutputContinuity V) { return (int32)V; }
}

// ── ① Smooth member transition eases A->B and stays Continuous the whole time ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFIntraClaimSmoothTransitionTest,
	"OCF.Runtime.IntraClaim.SmoothTransitionStaysContinuous",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFIntraClaimSmoothTransitionTest::RunTest(const FString& /*Parameters*/)
{
	using namespace OCFIntraClaimTransitionTestUtil;

	FPreviewScene Scene;
	UWorld* World = Scene.GetWorld();

	UOCFTestTwoMemberClaim* Claim = NewObject<UOCFTestTwoMemberClaim>(World);
	Claim->Members = { MakeFixed(Claim, FVector(100, 0, 0)), MakeFixed(Claim, FVector(300, 0, 0)) };
	Claim->IntraPolicy.bHardCut = false;
	Claim->IntraPolicy.BlendType = EOCFBlendType::Linear;
	Claim->IntraPolicy.BlendDuration = 0.2f;   // 12 frames @ 1/60
	Claim->SelectedIndex = 0;

	// Frame 1: member 0, first production -> Cut, pose = A.
	const FOCFClaimEvalResult R1 = Claim->TestEvaluate(kDT);
	TestEqual(TEXT("frame 1 pose is A"), R1.PipelineState.FinalPosition.X, 100.0, 0.001);
	TestEqual(TEXT("frame 1 declares Cut"), C(R1.Continuity), C(EOCFOutputContinuity::Cut));

	// Frame 2: switch to member 1 under the smooth policy. The switch is NOT a Cut — it is a Continuous local
	// transition with TWO contributors, starting at the source end (alpha 0).
	Claim->SelectedIndex = 1;
	const FOCFClaimEvalResult R2 = Claim->TestEvaluate(kDT);
	TestEqual(TEXT("intra-Claim smooth switch is Continuous (NOT Cut)"),
		C(R2.Continuity), C(EOCFOutputContinuity::Continuous));
	TestEqual(TEXT("two contributors during the local blend"), R2.ContributingExpressions.Num(), 2);
	TestEqual(TEXT("blend starts at the source end (alpha 0)"), R2.PipelineState.FinalPosition.X, 100.0, 0.001);

	// Several mid-blend frames: each strictly between A and B, each Continuous.
	bool bSawBetween = false;
	for (int32 i = 0; i < 6; ++i)
	{
		const FOCFClaimEvalResult R = Claim->TestEvaluate(kDT);
		TestEqual(TEXT("mid-blend frame is Continuous"), C(R.Continuity), C(EOCFOutputContinuity::Continuous));
		const double X = R.PipelineState.FinalPosition.X;
		if (X > 100.5 && X < 299.5) bSawBetween = true;
	}
	TestTrue(TEXT("output eased strictly between A and B during the blend"), bSawBetween);

	// Past the full duration: the blend completes and the pose settles exactly on member B, Continuous.
	for (int32 i = 0; i < 10; ++i) { Claim->TestEvaluate(kDT); }
	const FOCFClaimEvalResult REnd = Claim->TestEvaluate(kDT);
	TestEqual(TEXT("blend completes on member B"), REnd.PipelineState.FinalPosition.X, 300.0, 0.001);
	TestEqual(TEXT("steady state after blend is Continuous"), C(REnd.Continuity), C(EOCFOutputContinuity::Continuous));
	TestEqual(TEXT("settled to a single contributor"), REnd.ContributingExpressions.Num(), 1);
	return true;
}

// ── ② Interrupting a local blend freezes the current output (FrozenMidBlend) and stays Continuous ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFIntraClaimMidBlendInterruptTest,
	"OCF.Runtime.IntraClaim.MidBlendInterruptStaysContinuous",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFIntraClaimMidBlendInterruptTest::RunTest(const FString& /*Parameters*/)
{
	using namespace OCFIntraClaimTransitionTestUtil;

	FPreviewScene Scene;
	UWorld* World = Scene.GetWorld();

	UOCFTestTwoMemberClaim* Claim = NewObject<UOCFTestTwoMemberClaim>(World);
	Claim->Members = { MakeFixed(Claim, FVector(100, 0, 0)),
	                   MakeFixed(Claim, FVector(300, 0, 0)),
	                   MakeFixed(Claim, FVector(500, 0, 0)) };
	Claim->IntraPolicy.bHardCut = false;
	Claim->IntraPolicy.BlendType = EOCFBlendType::Linear;
	Claim->IntraPolicy.BlendDuration = 0.4f;
	Claim->SelectedIndex = 0;

	Claim->TestEvaluate(kDT);                       // frame 1: member 0
	Claim->SelectedIndex = 1;
	Claim->TestEvaluate(kDT);                       // frame 2: start A->B blend
	for (int32 i = 0; i < 4; ++i) { Claim->TestEvaluate(kDT); }   // partway through A->B

	// Interrupt: switch to member 2 mid-blend. The current blend output freezes as a FrozenMidBlend From and a
	// new transition starts from it — still Continuous (no Cut).
	Claim->SelectedIndex = 2;
	const FOCFClaimEvalResult RInt = Claim->TestEvaluate(kDT);
	TestEqual(TEXT("mid-blend interrupt is Continuous (frozen mid-blend start)"),
		C(RInt.Continuity), C(EOCFOutputContinuity::Continuous));

	// Continue: every frame Continuous; eventually settles on member 2.
	for (int32 i = 0; i < 30; ++i)
	{
		const FOCFClaimEvalResult R = Claim->TestEvaluate(kDT);
		TestEqual(TEXT("post-interrupt frame is Continuous"), C(R.Continuity), C(EOCFOutputContinuity::Continuous));
	}
	const FOCFClaimEvalResult RFin = Claim->TestEvaluate(kDT);
	TestEqual(TEXT("settles on member 2 after the interrupt"), RFin.PipelineState.FinalPosition.X, 500.0, 0.001);
	return true;
}

// ── ③ Expression became/ceased follow the visible contribution set ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFIntraClaimExpressionCallbacksTest,
	"OCF.Runtime.IntraClaim.ExpressionCallbacksFollowVisibleContribution",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFIntraClaimExpressionCallbacksTest::RunTest(const FString& /*Parameters*/)
{
	using namespace OCFIntraClaimTransitionTestUtil;

	FPreviewScene Scene;
	UWorld* World = Scene.GetWorld();

	UOCFTestTwoMemberClaim* Claim = NewObject<UOCFTestTwoMemberClaim>(World);
	UOCFTestRecordingShot* M0 = MakeRecording(Claim);
	UOCFTestRecordingShot* M1 = MakeRecording(Claim);
	Claim->Members = { M0, M1 };
	Claim->SelectedIndex = 0;                       // IntraPolicy defaults to hard switch

	// Frame 1: evaluate (records contributor M0), then drive callbacks at full weight -> became(M0).
	Claim->TestEvaluate(kDT);
	Claim->TestDriveCallbacks(1.f);
	TestEqual(TEXT("member 0 became active"), M0->BecameCount, 1);
	TestEqual(TEXT("member 0 not yet ceased"), M0->CeasedCount, 0);

	// Frame 2: steady -> no new callbacks.
	Claim->TestEvaluate(kDT);
	Claim->TestDriveCallbacks(1.f);
	TestEqual(TEXT("no duplicate became on a steady frame"), M0->BecameCount, 1);

	// Frame 3: hard switch to member 1 -> ceased(M0), became(M1).
	Claim->SelectedIndex = 1;
	Claim->TestEvaluate(kDT);
	Claim->TestDriveCallbacks(1.f);
	TestEqual(TEXT("member 0 ceased on switch"), M0->CeasedCount, 1);
	TestEqual(TEXT("member 1 became on switch"), M1->BecameCount, 1);

	// Claim goes not-visible -> the visible contributor ceases.
	Claim->TestEvaluate(kDT);
	Claim->TestDriveCallbacks(0.f);
	TestEqual(TEXT("member 1 ceased when the Claim is no longer visible"), M1->CeasedCount, 1);
	return true;
}

// ── ④ A gap (NoProposal) immediately before a smooth member switch must NOT be hidden: the first smooth
// frame after the gap declares Cut (the gap is a real discontinuity), then stays Continuous. Regression test
// for a bug where the smooth branch declared Continuous unconditionally and swallowed the gap's Cut. ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFIntraClaimGapThenSmoothCutTest,
	"OCF.Runtime.IntraClaim.GapThenSmoothSwitchDeclaresCut",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFIntraClaimGapThenSmoothCutTest::RunTest(const FString& /*Parameters*/)
{
	using namespace OCFIntraClaimTransitionTestUtil;

	FPreviewScene Scene;
	UWorld* World = Scene.GetWorld();

	UOCFTestTwoMemberClaim* Claim = NewObject<UOCFTestTwoMemberClaim>(World);
	Claim->Members = { MakeFixed(Claim, FVector(100, 0, 0)), MakeFixed(Claim, FVector(300, 0, 0)) };
	Claim->IntraPolicy.bHardCut = false;
	Claim->IntraPolicy.BlendType = EOCFBlendType::Linear;
	Claim->IntraPolicy.BlendDuration = 0.2f;

	// Settle on member 0 (Continuous steady state).
	Claim->SelectedIndex = 0;
	Claim->TestEvaluate(kDT);                       // first frame: Cut
	const FOCFClaimEvalResult RSteady = Claim->TestEvaluate(kDT);
	TestEqual(TEXT("steady member 0 is Continuous"), C(RSteady.Continuity), C(EOCFOutputContinuity::Continuous));

	// A NoProposal gap (the selector returns null this frame).
	Claim->SelectedIndex = 99;                      // invalid index -> SelectActiveShot null -> NoProposal
	const FOCFClaimEvalResult RGap = Claim->TestEvaluate(kDT);
	TestFalse(TEXT("gap frame produces nothing"), RGap.bProduced);

	// Next frame: switch to member 1 under the SMOOTH policy. Because of the gap, this is NOT silently
	// Continuous — the first smooth frame declares Cut.
	Claim->SelectedIndex = 1;
	const FOCFClaimEvalResult RAfterGap = Claim->TestEvaluate(kDT);
	TestTrue(TEXT("smooth switch after a gap still produces"), RAfterGap.bProduced);
	TestEqual(TEXT("first smooth frame after a gap declares Cut (not swallowed)"),
		C(RAfterGap.Continuity), C(EOCFOutputContinuity::Cut));

	// Subsequent smooth frames are Continuous again (the gap has been consumed).
	const FOCFClaimEvalResult RNext = Claim->TestEvaluate(kDT);
	TestEqual(TEXT("smooth continues Continuous after the gap is consumed"),
		C(RNext.Continuity), C(EOCFOutputContinuity::Continuous));
	return true;
}

namespace OCFIntraClaimTransitionTestUtil
{
	static UOCFTestShot* MakeDrift(UObject* Outer, UOCFTestDriftPoseSolver*& OutDrift)
	{
		UOCFTestShot* Shot = NewObject<UOCFTestShot>(Outer);
		OutDrift = NewObject<UOCFTestDriftPoseSolver>(Shot);
		Shot->PoseSolver = OutDrift;
		return Shot;
	}
}

// ── ⑤ A Manager reset request arriving while the Claim is locally blending is NOT silently deferred
// (guards against a reset being silently ignored mid-transition): the local transition TARGET resets the same frame,
// the live From keeps its state, and the frame declares Cut. ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFIntraClaimMidBlendResetRequestTest,
	"OCF.Runtime.IntraClaim.ResetRequestDuringLocalBlendResetsTarget",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFIntraClaimMidBlendResetRequestTest::RunTest(const FString& /*Parameters*/)
{
	using namespace OCFIntraClaimTransitionTestUtil;

	FPreviewScene Scene;
	UWorld* World = Scene.GetWorld();

	UOCFTestTwoMemberClaim* Claim = NewObject<UOCFTestTwoMemberClaim>(World);
	UOCFTestDriftPoseSolver* Drift0 = nullptr;
	UOCFTestDriftPoseSolver* Drift1 = nullptr;
	Claim->Members = { MakeDrift(Claim, Drift0), MakeDrift(Claim, Drift1) };
	Claim->IntraPolicy.bHardCut = false;
	Claim->IntraPolicy.BlendType = EOCFBlendType::Linear;
	Claim->IntraPolicy.BlendDuration = 0.4f;

	Claim->SelectedIndex = 0;
	Claim->TestEvaluate(kDT);              // frame 1: member 0 (first production Cut), Drift0 = 1
	Claim->TestEvaluate(kDT);              // frame 2: steady, Drift0 = 2
	Claim->SelectedIndex = 1;
	Claim->TestEvaluate(kDT);              // frame 3: local blend starts (To up-promote reset), Drift1 = 1
	TestEqual(TEXT("To entered the blend from a fresh up-promote reset"), Drift1->FramesSinceReset, 1);

	Claim->TestForceReset();               // Manager-driven reset request lands mid-blend
	const FOCFClaimEvalResult R = Claim->TestEvaluate(kDT);
	TestEqual(TEXT("local transition target reset the SAME frame (not deferred past the blend)"),
		Drift1->FramesSinceReset, 1);      // 1 -> reset 0 -> advanced once = 1 (a deferred reset would read 2)
	TestEqual(TEXT("live From keeps its state (reset targets the transition target only)"),
		Drift0->FramesSinceReset, 4);
	TestEqual(TEXT("the reset frame declares Cut"), (int32)R.Continuity, (int32)EOCFOutputContinuity::Cut);

	const FOCFClaimEvalResult RNext = Claim->TestEvaluate(kDT);
	TestEqual(TEXT("continuity restored the frame after"), (int32)RNext.Continuity, (int32)EOCFOutputContinuity::Continuous);
	return true;
}

// ── ⑥ To failing mid-blend marks it dirty BEFORE the same-frame fall-through retry — proven against a
// genuinely POLLUTING failure (the fixture advances state, THEN fails): the retry and the next
// successful production start from a reset state, never on top of accumulated half-advanced evals. ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFIntraClaimToFailureFallThroughResetTest,
	"OCF.Runtime.IntraClaim.ToFailureFallThroughResetsBeforeRetry",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFIntraClaimToFailureFallThroughResetTest::RunTest(const FString& /*Parameters*/)
{
	using namespace OCFIntraClaimTransitionTestUtil;

	FPreviewScene Scene;
	UWorld* World = Scene.GetWorld();

	UOCFTestTwoMemberClaim* Claim = NewObject<UOCFTestTwoMemberClaim>(World);
	UOCFTestDriftPoseSolver* Drift0 = nullptr;
	UOCFTestDriftPoseSolver* Drift1 = nullptr;
	Claim->Members = { MakeDrift(Claim, Drift0), MakeDrift(Claim, Drift1) };
	Claim->IntraPolicy.bHardCut = false;
	Claim->IntraPolicy.BlendType = EOCFBlendType::Linear;
	Claim->IntraPolicy.BlendDuration = 0.4f;

	Claim->SelectedIndex = 0;
	Claim->TestEvaluate(kDT);              // frame 1: member 0
	Claim->SelectedIndex = 1;
	Claim->TestEvaluate(kDT);              // frame 2: local blend starts, Drift1 = 1

	Drift1->bSelfEvict = true;             // To fails from now on...
	Drift1->bAdvanceBeforeFailure = true;  // ...and each failed eval genuinely pollutes state first
	const FOCFClaimEvalResult RFail = Claim->TestEvaluate(kDT);
	TestFalse(TEXT("both the blend eval and the fall-through retry failed -> NoProposal"), RFail.bProduced);
	// Blend attempt polluted 1 -> 2 and failed; the fall-through reset it to 0 BEFORE the retry, which
	// polluted 0 -> 1 and failed again. An undisciplined fall-through (no reset between attempts) reads 3.
	TestEqual(TEXT("reset landed between the two polluting failed attempts"), Drift1->FramesSinceReset, 1);

	Drift1->bSelfEvict = false;
	const FOCFClaimEvalResult RBack = Claim->TestEvaluate(kDT);
	TestTrue(TEXT("production resumes"), RBack.bProduced);
	TestEqual(TEXT("resume declares Cut (gap + reset)"), (int32)RBack.Continuity, (int32)EOCFOutputContinuity::Cut);
	TestEqual(TEXT("resume solves from the reset lineage, not accumulated failed advances"),
		Drift1->FramesSinceReset, 1);
	TestEqual(TEXT("resume output confirms the reset lineage (undisciplined this reads 400)"),
		RBack.PipelineState.FinalPosition.X, 100.0, 0.001);
	return true;
}

// ── ⑦ A custom intra-pair curve that misses (0,0) cannot break the smooth switch's continuity premise:
// the eased alpha is endpoint-forced, so the first blend frame equals the From end exactly
// and the Continuous declaration stays truthful. ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFIntraClaimBadCustomCurveEndpointTest,
	"OCF.Runtime.IntraClaim.BadCustomCurveStillEndpointExact",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFIntraClaimBadCustomCurveEndpointTest::RunTest(const FString& /*Parameters*/)
{
	using namespace OCFIntraClaimTransitionTestUtil;

	FPreviewScene Scene;
	UWorld* World = Scene.GetWorld();

	UOCFTestTwoMemberClaim* Claim = NewObject<UOCFTestTwoMemberClaim>(World);
	Claim->Members = { MakeFixed(Claim, FVector(100, 0, 0)), MakeFixed(Claim, FVector(300, 0, 0)) };
	Claim->IntraPolicy.bHardCut = false;
	Claim->IntraPolicy.BlendType = EOCFBlendType::Custom;
	Claim->IntraPolicy.BlendDuration = 0.2f;
	FRichCurve* Rich = Claim->IntraPolicy.CustomBlendCurve.GetRichCurve();
	Rich->AddKey(0.f, 0.2f);   // authored curve misses (0,0) — without the easing-layer forcing the
	Rich->AddKey(1.f, 0.8f);   // first smooth frame would jump 20% toward To while declaring Continuous

	Claim->SelectedIndex = 0;
	Claim->TestEvaluate(kDT);                       // first production (Cut)
	Claim->TestEvaluate(kDT);                       // steady (Continuous)

	Claim->SelectedIndex = 1;
	const FOCFClaimEvalResult R = Claim->TestEvaluate(kDT);
	TestEqual(TEXT("first smooth frame equals the From end EXACTLY despite the bad curve"),
		R.PipelineState.FinalPosition.X, 100.0, 1.e-6);
	TestEqual(TEXT("the Continuous declaration stays truthful"),
		(int32)R.Continuity, (int32)EOCFOutputContinuity::Continuous);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
