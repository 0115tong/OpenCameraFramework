// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "PreviewScene.h"
#include "Engine/World.h"

#include "Core/OCFPipelineState.h"
#include "Solvers/OCFOrbitPoseSolver.h"
#include "GameFramework/Actor.h"
#include "Tests/OCFPoseTestFixtures.h"
#include "Tests/OCFTestShotFixtures.h"

#if WITH_DEV_AUTOMATION_TESTS

// ─────────────────────────────────────────────────────────────
// Optional staged-state compatibility: a custom solver can keep Evaluate pure and write back only from
// CommitState. The built-in solvers do not use this model; it is kept as a supported hook, while the
// built-in speculative-safety path is capture/restore (below).
// ─────────────────────────────────────────────────────────────

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFSolverCommitSpeculativeSafetyTest,
	"OCF.Runtime.SolverCommit.SpeculativeEvalDoesNotPollute",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFSolverCommitSpeculativeSafetyTest::RunTest(const FString& /*Parameters*/)
{
	constexpr float kDT = 1.f / 60.f;

	FPreviewScene Scene;
	UWorld* World = Scene.GetWorld();

	UOCFTestCommitShot* Shot = NewObject<UOCFTestCommitShot>(World);
	UOCFTestCommitPoseSolver* Pose = NewObject<UOCFTestCommitPoseSolver>(Shot);
	Shot->PoseSolver = Pose;

	// No commit: output reflects the staged next value, persistent Accum stays 0.
	FOCFPipelineState S1;
	if (!TestTrue(TEXT("first evaluate produces"), Shot->Evaluate(kDT, S1))) return false;
	TestEqual(TEXT("output uses staged next value"), S1.FinalPosition.X, 10.0, 0.001);
	TestEqual(TEXT("persistent Accum untouched after an uncommitted eval"), Pose->Accum, 0.f);

	// A second no-commit evaluate still must not advance persistent state.
	FOCFPipelineState S2;
	Shot->Evaluate(kDT, S2);
	TestEqual(TEXT("still no pollution after a second no-commit eval"), Pose->Accum, 0.f);

	// Commit applies the staged state for this fixture.
	Shot->Commit();
	TestEqual(TEXT("commit writes persistent state once"), Pose->Accum, 10.f);

	// The next committed cycle advances from the committed base.
	FOCFPipelineState S3;
	Shot->Evaluate(kDT, S3);
	Shot->Commit();
	TestEqual(TEXT("second committed cycle advances persistent state"), Pose->Accum, 20.f);
	TestEqual(TEXT("output tracks the committed progression"), S3.FinalPosition.X, 20.0, 0.001);
	return true;
}

// ─────────────────────────────────────────────────────────────
// Speculative safety: a real production solver's cross-frame damping state is snapshotted via
// UOCFShot::CaptureSolverState and rolled back via RestoreSolverState. This lets a Claim speculatively
// evaluate a candidate member (eager Evaluate advances the damping) and undo it if the member is not chosen,
// leaving the loser's persistent state exactly as before.
// ─────────────────────────────────────────────────────────────
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFShotCaptureRestoreTest,
	"OCF.Runtime.SolverCommit.CaptureRestoreRollsBackSolverState",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFShotCaptureRestoreTest::RunTest(const FString& /*Parameters*/)
{
	constexpr float kDT = 1.f / 60.f;

	FPreviewScene Scene;
	UWorld* World = Scene.GetWorld();
	AActor* Target = World->SpawnActor<AActor>();
	if (!TestNotNull(TEXT("target spawned"), Target)) return false;

	UOCFTestShot* Shot = NewObject<UOCFTestShot>(World);
	UOCFOrbitPoseSolver* Pose = NewObject<UOCFOrbitPoseSolver>(Shot);
	Pose->RotationSmoothingTime = 1.0f;   // clearly damped (state evolves across frames)
	Pose->PivotSmoothingTime = 0.f;       // pivot snaps — keep the rotation cache the focus
	Shot->PoseSolver = Pose;
	Shot->TestFollowTarget = Target;
	Shot->TestControlRotation = FRotator::ZeroRotator;

	FOCFPipelineState S;
	Pose->Evaluate_Implementation(Shot, S, kDT);          // frame 1: first-frame snap -> Damped = identity
	Shot->TestControlRotation = FRotator(0.f, 90.f, 0.f); // retarget
	Pose->Evaluate_Implementation(Shot, S, kDT);          // frame 2: damp partway toward 90

	const FQuat Captured = Pose->DampedRotation;
	TArray<uint8> Snapshot;
	Shot->CaptureSolverState(Snapshot);
	TestTrue(TEXT("snapshot is non-empty"), Snapshot.Num() > 0);

	// Speculative frames advance the persistent damping state (eager Evaluate).
	Pose->Evaluate_Implementation(Shot, S, kDT);
	Pose->Evaluate_Implementation(Shot, S, kDT);
	Pose->Evaluate_Implementation(Shot, S, kDT);
	TestFalse(TEXT("speculative eval advanced the persistent damping state"),
		Pose->DampedRotation.Equals(Captured, 1e-4f));

	// Restore rolls the loser's state back to the capture point — no pollution.
	Shot->RestoreSolverState(Snapshot);
	TestTrue(TEXT("DampedRotation restored to the capture point"),
		Pose->DampedRotation.Equals(Captured, 1e-5f));
	TestTrue(TEXT("init flag preserved through capture/restore"), Pose->bHasInitialised);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
