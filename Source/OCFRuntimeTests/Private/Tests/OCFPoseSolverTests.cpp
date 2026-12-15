// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "PreviewScene.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Components/SceneComponent.h"

#include "Core/OCFPipelineState.h"
#include "Solvers/OCFWatchPoseSolver.h"
#include "Solvers/OCFGroupFramingPoseSolver.h"
#include "Tests/OCFTestShotFixtures.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	// Bare AActor has no RootComponent, so SetActorLocation is a no-op. Give it
	// a scene root so target positions are real.
	AActor* SpawnPositioned(UWorld* World, const FVector& Location)
	{
		AActor* A = World->SpawnActor<AActor>();
		USceneComponent* Root = NewObject<USceneComponent>(A, TEXT("Root"));
		A->SetRootComponent(Root);
		Root->RegisterComponent();
		A->SetActorLocation(Location);
		return A;
	}

	const float kDT = 1.0f / 60.0f;
	const float kTol = 0.05f;
}

// ── First-frame anti-pop guard for the damped target-tracking Pose solvers (Watch, GroupFraming) ──
// All assert against NON-ZERO ideals so a regression to a zero-start damped
// cache cannot pass silently.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFPoseFirstFrameSnapTest,
	"OCF.Runtime.PoseSolverFirstFrameSnap",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FOCFPoseFirstFrameSnapTest::RunTest(const FString& /*Parameters*/)
{
	FPreviewScene Scene;
	UWorld* World = Scene.GetWorld();

	// WatchPose: anchor at origin, target offset to +Y → yaw 90 (non-zero).
	{
		AActor* Anchor = SpawnPositioned(World, FVector::ZeroVector);
		AActor* Target = SpawnPositioned(World, FVector(0.f, 1000.f, 0.f));
		UOCFTestShot* Shot = NewObject<UOCFTestShot>();
		Shot->TestFollowTarget = Anchor;
		Shot->TestLookAtTarget = Target;

		UOCFWatchPoseSolver* Solver = NewObject<UOCFWatchPoseSolver>();
		Solver->PositionSmoothingTime = 0.1f;
		Solver->OrientationSmoothingTime = 0.15f;

		FOCFPipelineState S;
		const FRotator Ideal = (Target->GetActorLocation() - Anchor->GetActorLocation()).Rotation();

		Solver->Evaluate_Implementation(Shot, S, kDT);
		TestFalse(TEXT("Watch ideal is non-zero (meaningful)"), Ideal.IsNearlyZero());
		TestTrue(TEXT("Watch first frame snaps position to anchor (no zero pop)"),
			S.RawPosition.Equals(Anchor->GetActorLocation(), kTol));
		TestTrue(TEXT("Watch first frame snaps orientation to ideal (no zero pop)"), S.RawOrientation.Equals(Ideal, kTol));
		TestTrue(TEXT("Watch marks initialised"), Solver->bHasInitialised);
	}

	// GroupFramingPose: anchor at origin, single off-axis target → non-zero ideal.
	{
		AActor* Anchor = SpawnPositioned(World, FVector::ZeroVector);
		AActor* Target = SpawnPositioned(World, FVector(0.f, 1000.f, 500.f));
		UOCFTestShot* Shot = NewObject<UOCFTestShot>();
		Shot->TestFollowTarget = Anchor;
		Shot->TestGroup = { Target };

		UOCFGroupFramingPoseSolver* Solver = NewObject<UOCFGroupFramingPoseSolver>();
		Solver->PositionSmoothingTime = 0.f;
		Solver->OrientationSmoothingTime = 0.15f;

		FOCFPipelineState S;
		const FRotator Ideal = (Target->GetActorLocation() - Anchor->GetActorLocation()).Rotation();

		Solver->Evaluate_Implementation(Shot, S, kDT);
		TestFalse(TEXT("GroupFraming ideal is non-zero (meaningful)"), Ideal.IsNearlyZero());
		TestTrue(TEXT("GroupFraming first frame snaps to ideal"), S.RawOrientation.Equals(Ideal, kTol));
	}

	return true;
}

// ── OrientationSmoothingTime >0 → 0 → >0 smoothing-state sync (GroupFramingPose) ──
// Locks the snap branch syncing DampedOrientation to the current ideal, so re-enabling
// damping continues from there rather than a stale value.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFPoseWarmCacheTest,
	"OCF.Runtime.PoseSolverWarmCacheOnOffOn",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FOCFPoseWarmCacheTest::RunTest(const FString& /*Parameters*/)
{
	FPreviewScene Scene;
	UWorld* World = Scene.GetWorld();

	// GroupFramingPose (ideal changes by moving the target during the off phase)
	{
		AActor* Anchor = SpawnPositioned(World, FVector::ZeroVector);
		AActor* Target = SpawnPositioned(World, FVector(0.f, 1000.f, 500.f));
		UOCFTestShot* Shot = NewObject<UOCFTestShot>();
		Shot->TestFollowTarget = Anchor;
		Shot->TestGroup = { Target };

		UOCFGroupFramingPoseSolver* Solver = NewObject<UOCFGroupFramingPoseSolver>();
		Solver->PositionSmoothingTime = 0.f;
		FOCFPipelineState S;

		Solver->OrientationSmoothingTime = 0.15f;
		Solver->Evaluate_Implementation(Shot, S, kDT);
		const FRotator Ideal1 = (FVector(0.f, 1000.f, 500.f) - S.RawPosition).Rotation();
		TestTrue(TEXT("Group A: cache snapped to ideal1"), Solver->DampedOrientation.Equals(Ideal1, kTol));

		// Off phase: move target, expect cache synced to the new ideal.
		Target->SetActorLocation(FVector(0.f, -1000.f, 200.f));
		const FRotator Ideal2 = (Target->GetActorLocation() - S.RawPosition).Rotation();
		Solver->OrientationSmoothingTime = 0.f;
		Solver->Evaluate_Implementation(Shot, S, kDT);
		TestTrue(TEXT("Group B: no-damping syncs cache to ideal2"), Solver->DampedOrientation.Equals(Ideal2, kTol));
		TestTrue(TEXT("Group B: output is ideal2"), S.RawOrientation.Equals(Ideal2, kTol));
	}

	return true;
}

// ── GroupFramingPose ZoomOnly FOV: monotonic fit, clamp, first-frame snap, no-valid-fit guard ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFGroupFramingFOVTest,
	"OCF.Runtime.GroupFramingFOV",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FOCFGroupFramingFOVTest::RunTest(const FString& /*Parameters*/)
{
	FPreviewScene Scene;
	UWorld* World = Scene.GetWorld();

	auto MakeShot = [&](const TArray<FVector>& Pts) -> UOCFTestShot*
	{
		UOCFTestShot* Shot = NewObject<UOCFTestShot>();
		Shot->TestFollowTarget = SpawnPositioned(World, FVector::ZeroVector);   // camera anchor at origin
		for (const FVector& P : Pts) { Shot->TestGroup.Add(SpawnPositioned(World, P)); }
		return Shot;
	};

	auto MakeSolver = [&]() -> UOCFGroupFramingPoseSolver*
	{
		UOCFGroupFramingPoseSolver* G = NewObject<UOCFGroupFramingPoseSolver>();
		G->PositionSmoothingTime = 0.f;
		G->OrientationSmoothingTime = 0.f;
		G->FOVSmoothingTime = 0.f;
		return G;
	};

	// (a) Monotonic: a spread group needs a wider FOV than a clustered one (both unclamped).
	{
		UOCFGroupFramingPoseSolver* Cluster = MakeSolver();
		Cluster->MinFOV = 5.f; Cluster->MaxFOV = 150.f;
		UOCFGroupFramingPoseSolver* Spread = MakeSolver();
		Spread->MinFOV = 5.f; Spread->MaxFOV = 150.f;

		UOCFTestShot* ShotC = MakeShot({ FVector(1000, 50, 0), FVector(1000, -50, 0) });
		UOCFTestShot* ShotS = MakeShot({ FVector(1000, 500, 0), FVector(1000, -500, 0) });

		FOCFPipelineState SC;
		FOCFPipelineState SS;
		Cluster->Evaluate_Implementation(ShotC, SC, kDT);
		Spread->Evaluate_Implementation(ShotS, SS, kDT);

		TestTrue(TEXT("Spread group → wider FOV than clustered"), SS.FOV > SC.FOV + 1.f);
		TestTrue(TEXT("Both FOV finite & in range"),
			FMath::IsFinite(SC.FOV) && FMath::IsFinite(SS.FOV) && SC.FOV >= 5.f && SS.FOV <= 150.f);
	}

	// (b) Clamp: an extreme spread saturates at MaxFOV.
	{
		UOCFGroupFramingPoseSolver* G = MakeSolver();
		G->MaxFOV = 100.f;
		UOCFTestShot* Shot = MakeShot({ FVector(500, 5000, 0), FVector(500, -5000, 0) });
		FOCFPipelineState S;
		G->Evaluate_Implementation(Shot, S, kDT);
		TestTrue(TEXT("Extreme spread clamps to MaxFOV"), FMath::IsNearlyEqual(S.FOV, 100.f, 0.5f));
	}

	// (c) First-frame snap: first valid fit snaps to ideal even with slow smoothing (no default-90 pop).
	{
		UOCFGroupFramingPoseSolver* G = MakeSolver();
		G->FOVSmoothingTime = 100.f;   // very slow → would lag if not snapped
		G->MinFOV = 5.f; G->MaxFOV = 150.f;
		UOCFTestShot* Shot = MakeShot({ FVector(1000, 300, 0), FVector(1000, -300, 0) });
		FOCFPipelineState S; S.FOV = 90.f;
		G->Evaluate_Implementation(Shot, S, kDT);
		TestFalse(TEXT("First frame did NOT stay at default 90 (snapped to ideal)"),
			FMath::IsNearlyEqual(static_cast<float>(S.FOV), 90.f, 1.f));
		TestTrue(TEXT("First-frame FOV == solver's snapped cache"),
			FMath::IsNearlyEqual(static_cast<float>(S.FOV), G->DampedFOV, 0.01f));
	}

	// (d) No fittable target (within MinFitDepth of the lens) → FOV untouched & finite, no self-evict.
	{
		UOCFGroupFramingPoseSolver* G = MakeSolver();
		UOCFTestShot* Shot = MakeShot({ FVector(0.5, 0.0, 0.0) });   // 0.5cm in front → inside MinFitDepth
		FOCFPipelineState S; S.FOV = 85.f;
		const bool bOK = G->Evaluate_Implementation(Shot, S, kDT);
		TestTrue(TEXT("No-fit group still produces (centroid/orientation; no self-evict)"), bOK);
		TestTrue(TEXT("No valid fit → FOV untouched & finite (not blown up)"),
			FMath::IsFinite(S.FOV) && FMath::IsNearlyEqual(static_cast<float>(S.FOV), 85.f, 0.01f));
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
