// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "Misc/AutomationTest.h"

#include "Core/OCFPipelineState.h"
#include "Tests/OCFPoseTestFixtures.h"
#include "Tests/OCFTestShotFixtures.h"

#if WITH_DEV_AUTOMATION_TESTS

// ─────────────────────────────────────────────────────────────
// BP-solver snapshot contract: a solver/extension whose cross-frame state lives in
// REFLECTED properties (a Blueprint author's variables) participates in the capture/restore
// contract with NO SerializeState override — the base default's reflected round-trip carries it.
// (With an empty base default, BP state would be invisible to capture/restore and speculative
// probes would pollute it without diagnostics.)
// ─────────────────────────────────────────────────────────────

namespace
{
	constexpr float kDT = 1.f / 60.f;
}

// ── ① Reflected solver state round-trips through Shot capture/restore ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFSolverContractReflectedSolverTest,
	"OCF.Runtime.SolverContract.ReflectedSolverStateRoundTrips",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFSolverContractReflectedSolverTest::RunTest(const FString& /*Parameters*/)
{
	UOCFTestShot* Shot = NewObject<UOCFTestShot>();
	UOCFTestReflectedStateSolver* Pose = NewObject<UOCFTestReflectedStateSolver>(Shot);
	Shot->PoseSolver = Pose;

	// Warm into non-trivial state.
	FOCFPipelineState Out;
	Shot->Evaluate(kDT, Out);
	Shot->Evaluate(kDT, Out);
	TestEqual(TEXT("warmed state"), Pose->EvalCount, 2);

	// Capture, advance (the speculative-probe shape), restore.
	TArray<uint8> Snapshot;
	Shot->CaptureSolverState(Snapshot);
	Shot->Evaluate(kDT, Out);
	Shot->Evaluate(kDT, Out);
	TestEqual(TEXT("probe advanced the reflected state"), Pose->EvalCount, 4);

	Shot->RestoreSolverState(Snapshot);
	TestEqual(TEXT("reflected int restored without any override"), Pose->EvalCount, 2);
	TestTrue(TEXT("reflected vector restored without any override"),
		Pose->Accumulated.Equals(FVector(20, 0, 0), KINDA_SMALL_NUMBER));

	// Post-restore lineage continues exactly from the captured state.
	Shot->Evaluate(kDT, Out);
	TestTrue(TEXT("post-restore solve continues the captured lineage"),
		Out.RawPosition.Equals(FVector(30, 0, 0), KINDA_SMALL_NUMBER));
	return true;
}

// ── ② Reflected extension state round-trips the same way, and the bitwise determinism shape holds:
//       capture → replay → restore → replay produces identical outputs ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFSolverContractReflectedExtensionTest,
	"OCF.Runtime.SolverContract.ReflectedExtensionStateRoundTrips",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFSolverContractReflectedExtensionTest::RunTest(const FString& /*Parameters*/)
{
	UOCFTestShot* Shot = NewObject<UOCFTestShot>();
	UOCFTestPoseSolver* Pose = NewObject<UOCFTestPoseSolver>(Shot);
	Pose->FixedPosition = FVector(100, 0, 0);
	Shot->PoseSolver = Pose;
	UOCFTestReflectedStateExtension* Ext = NewObject<UOCFTestReflectedStateExtension>(Shot);
	Shot->Extensions.Add(Ext);

	FOCFPipelineState Out;
	for (int32 i = 0; i < 3; ++i) { Shot->Evaluate(kDT, Out); }   // warm the converging state

	TArray<uint8> Snapshot;
	Shot->CaptureSolverState(Snapshot);
	const float CapturedOffset = Ext->DecayingOffset;

	FOCFPipelineState FirstReplay;
	Shot->Evaluate(kDT, FirstReplay);
	Shot->Evaluate(kDT, FirstReplay);

	Shot->RestoreSolverState(Snapshot);
	TestEqual(TEXT("reflected extension state restored without any override"),
		Ext->DecayingOffset, CapturedOffset, KINDA_SMALL_NUMBER);

	FOCFPipelineState SecondReplay;
	Shot->Evaluate(kDT, SecondReplay);
	Shot->Evaluate(kDT, SecondReplay);

	TestTrue(TEXT("bitwise-identical replay after restore (the snapshot-gate shape)"),
		FirstReplay.FinalPosition == SecondReplay.FinalPosition);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
