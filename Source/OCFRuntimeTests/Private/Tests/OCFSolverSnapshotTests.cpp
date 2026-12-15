// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "PreviewScene.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Templates/Function.h"
#include "UObject/UObjectIterator.h"

#include "Components/BoxComponent.h"
#include "Components/SplineComponent.h"
#include "Core/OCFPipelineState.h"
#include "Solvers/OCFOrbitPoseSolver.h"
#include "Solvers/OCFWatchPoseSolver.h"
#include "Solvers/OCFGroupFramingPoseSolver.h"
#include "Solvers/OCFVehicleChasePoseSolver.h"
#include "Solvers/OCFVehicleOrbitPoseSolver.h"
#include "Solvers/OCFCockpitPoseSolver.h"
#include "Solvers/OCFFixedPoseSolver.h"
#include "Solvers/OCFFixedWatchPoseSolver.h"
#include "Solvers/OCFDollyWatchPoseSolver.h"
#include "Solvers/OCFHandheldNoiseSolver.h"
#include "Solvers/OCFPitchLimitFinalizeSolver.h"
#include "Extensions/OCFDeoccluderExtension.h"
#include "Extensions/OCFImpulseListenerExtension.h"
#include "Tests/OCFPoseTestFixtures.h"
#include "Tests/OCFTestShotFixtures.h"

#if WITH_DEV_AUTOMATION_TESTS

// ─────────────────────────────────────────────────────────────
// Snapshot determinism gate (the "inventory every solver's cross-frame state" rule, made mechanical):
// for every production solver we can host, drive the REAL UOCFShot::Evaluate pipeline (Pose -> Noise -> Finalize), then
// capture -> replay N -> restore -> replay N again and require BITWISE-equal outputs. Any cross-frame
// field that affects output and is missing from SerializeState makes the second replay diverge — the
// hand-written snapshot list can no longer silently rot for these paths.
//
// Stimulation: the vehicle-orbit / cockpit hosts push an identical aim sample before EVERY evaluation
// (warmup and both replays), so the PanTilt / IdleTime integration paths are exercised, not idle.
//
// Hosted here (11/11 production solvers — 9 Pose + HandheldNoise +
// PitchLimitFinalize — and 2/2 production extensions; the GateCompleteness audit test below MECHANICALLY
// enforces that no production solver/extension class exists outside this list): Orbit / Watch /
// GroupFraming / VehicleChase (UOCFTestShot hosts), VehicleOrbit / Cockpit (their real shots,
// aim-stimulated), FixedPose / FixedWatchPose (damped-orientation state pre-set mid-convergence so
// the capture lands on a moving trajectory — a converged snap would give the gate nothing to
// detect), DollyWatchPose (a live USplineComponent fixture), HandheldNoise (dt-accumulated phase),
// PitchLimitFinalize (stateless, hosted to keep the all-implementers invariant), Deoccluder (pull-in
// converged against real blocking geometry, then the wall removed so the smoothed RECOVERY is what
// the gate rides), and ImpulseListener (an identical impulse pushed before every evaluation).
// ─────────────────────────────────────────────────────────────

namespace OCFSolverSnapshotTestUtil
{
	constexpr float kDT = 1.f / 60.f;
	constexpr int32 kWarmupFrames = 3;
	constexpr int32 kReplayFrames = 2;

	// Warm the solver into a non-trivial state via the FULL Shot pipeline, capture, record a replay,
	// restore, replay again — bitwise-compare the final outputs of both replays. EvaluateFrame owns the
	// typed pipeline call (and any per-frame input push) so identical stimulation reaches both replays.
	static void CheckSnapshotDeterminism(
		FAutomationTestBase& Test, const TCHAR* Label, UOCFShot* Host,
		TFunctionRef<bool(FOCFPipelineState&)> EvaluateFrame)
	{
		FOCFPipelineState Warm;
		for (int32 i = 0; i < kWarmupFrames; ++i)
		{
			Warm = FOCFPipelineState();
			if (!Test.TestTrue(*FString::Printf(TEXT("%s: warmup evaluate #%d succeeds"), Label, i),
				EvaluateFrame(Warm)))
			{
				return;
			}
		}

		TArray<uint8> Snapshot;
		Host->CaptureSolverState(Snapshot);

		FOCFPipelineState FirstReplay;
		for (int32 i = 0; i < kReplayFrames; ++i)
		{
			FirstReplay = FOCFPipelineState();
			EvaluateFrame(FirstReplay);
		}

		Host->RestoreSolverState(Snapshot);

		FOCFPipelineState SecondReplay;
		for (int32 i = 0; i < kReplayFrames; ++i)
		{
			SecondReplay = FOCFPipelineState();
			EvaluateFrame(SecondReplay);
		}

		// Bitwise equality — any tolerance would let a leaked field hide behind "close enough".
		Test.TestTrue(*FString::Printf(TEXT("%s: RawPosition identical after restore+replay"), Label),
			FirstReplay.RawPosition == SecondReplay.RawPosition);
		Test.TestTrue(*FString::Printf(TEXT("%s: RawOrientation identical after restore+replay"), Label),
			FirstReplay.RawOrientation == SecondReplay.RawOrientation);
		Test.TestTrue(*FString::Printf(TEXT("%s: FinalPosition identical after restore+replay"), Label),
			FirstReplay.FinalPosition == SecondReplay.FinalPosition);
		Test.TestTrue(*FString::Printf(TEXT("%s: FinalOrientation identical after restore+replay"), Label),
			FirstReplay.FinalOrientation == SecondReplay.FinalOrientation);
		Test.TestTrue(*FString::Printf(TEXT("%s: ReferenceUp identical after restore+replay"), Label),
			FirstReplay.ReferenceUp == SecondReplay.ReferenceUp);
		Test.TestTrue(*FString::Printf(TEXT("%s: FOV identical after restore+replay"), Label),
			FirstReplay.FOV == SecondReplay.FOV);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFSolverSnapshotDeterminismTest,
	"OCF.Runtime.SolverSnapshot.CaptureReplayRestoreReplayIsBitwiseIdentical",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFSolverSnapshotDeterminismTest::RunTest(const FString& /*Parameters*/)
{
	using namespace OCFSolverSnapshotTestUtil;

	FPreviewScene Scene;
	UWorld* World = Scene.GetWorld();

	AActor* Target = World->SpawnActor<AActor>();
	AActor* Anchor = World->SpawnActor<AActor>();
	AActor* GroupA = World->SpawnActor<AActor>();
	AActor* GroupB = World->SpawnActor<AActor>();
	if (!TestNotNull(TEXT("target spawned"), Target)) return false;
	Target->SetActorLocation(FVector(0, 0, 0));
	Anchor->SetActorLocation(FVector(400, 0, 200));
	GroupA->SetActorLocation(FVector(0, 200, 0));
	GroupB->SetActorLocation(FVector(0, -200, 0));

	// Orbit (damped rotation cache + pivot smoothing).
	{
		UOCFTestShot* Host = NewObject<UOCFTestShot>(World);
		UOCFOrbitPoseSolver* Pose = NewObject<UOCFOrbitPoseSolver>(Host);
		Host->PoseSolver = Pose;
		Host->TestFollowTarget = Target;
		Host->TestControlRotation = FRotator(-10.f, 45.f, 0.f);
		CheckSnapshotDeterminism(*this, TEXT("OrbitPose"), Host,
			[&](FOCFPipelineState& Out) { return Host->Evaluate(kDT, Out); });
	}

	// Watch (anchored position + look damping).
	{
		UOCFTestShot* Host = NewObject<UOCFTestShot>(World);
		UOCFWatchPoseSolver* Pose = NewObject<UOCFWatchPoseSolver>(Host);
		Host->PoseSolver = Pose;
		Host->TestFollowTarget = Anchor;
		Host->TestLookAtTarget = Target;
		CheckSnapshotDeterminism(*this, TEXT("WatchPose"), Host,
			[&](FOCFPipelineState& Out) { return Host->Evaluate(kDT, Out); });
	}

	// GroupFraming (framing fit state / dynamic FOV).
	{
		UOCFTestShot* Host = NewObject<UOCFTestShot>(World);
		UOCFGroupFramingPoseSolver* Pose = NewObject<UOCFGroupFramingPoseSolver>(Host);
		Host->PoseSolver = Pose;
		Host->TestFollowTarget = Target;
		Host->TestGroup = { GroupA, GroupB };
		Host->TestWeights = { 1.f, 1.f };
		CheckSnapshotDeterminism(*this, TEXT("GroupFramingPose"), Host,
			[&](FOCFPipelineState& Out) { return Host->Evaluate(kDT, Out); });
	}

	// VehicleChase (heading filter + damped pivot/rotation).
	{
		UOCFTestShot* Host = NewObject<UOCFTestShot>(World);
		UOCFVehicleChasePoseSolver* Pose = NewObject<UOCFVehicleChasePoseSolver>(Host);
		Host->PoseSolver = Pose;
		Host->TestFollowTarget = Target;
		CheckSnapshotDeterminism(*this, TEXT("VehicleChasePose"), Host,
			[&](FOCFPipelineState& Out) { return Host->Evaluate(kDT, Out); });
	}

	// VehicleOrbit on its real shot — an identical aim sample pushed before EVERY evaluation exercises
	// the PanTilt integration / IdleTime paths in warmup and in both replays alike.
	{
		UOCFTestVehicleFreeLookShot* Host = NewObject<UOCFTestVehicleFreeLookShot>(World);
		UOCFVehicleOrbitPoseSolver* Pose = NewObject<UOCFVehicleOrbitPoseSolver>(Host);
		Host->PoseSolver = Pose;
		Host->FollowTarget = Target;
		CheckSnapshotDeterminism(*this, TEXT("VehicleOrbitPose"), Host,
			[&](FOCFPipelineState& Out)
			{
				Host->AddAimInput(FVector2D(3.f, 1.f));
				return Host->Evaluate(kDT, Out);
			});
	}

	// Cockpit on its real shot (attitude damping + PanTilt; socket None -> actor transform), aim-stimulated.
	{
		UOCFTestCockpitShot* Host = NewObject<UOCFTestCockpitShot>(World);
		UOCFCockpitPoseSolver* Pose = NewObject<UOCFCockpitPoseSolver>(Host);
		Host->PoseSolver = Pose;
		Host->FollowTarget = Target;
		CheckSnapshotDeterminism(*this, TEXT("CockpitPose"), Host,
			[&](FOCFPipelineState& Out)
			{
				Host->AddAimInput(FVector2D(-2.f, 1.5f));
				return Host->Evaluate(kDT, Out);
			});
	}

	// FixedPose: damped orientation pre-set mid-convergence — a first-frame init snaps straight
	// to the ideal and a converged constant would give the gate nothing to detect.
	{
		UOCFTestShot* Host = NewObject<UOCFTestShot>(World);
		UOCFFixedPoseSolver* Pose = NewObject<UOCFFixedPoseSolver>(Host);
		Pose->OrientationSmoothingTime = 0.3f;
		Pose->DampedOrientation = FRotator::ZeroRotator;
		Pose->bHasInitialised = true;
		Host->PoseSolver = Pose;
		Host->TestFixedTransform = FTransform(FRotator(-15.f, 60.f, 0.f), FVector(500, 100, 300));
		CheckSnapshotDeterminism(*this, TEXT("FixedPose"), Host,
			[&](FOCFPipelineState& Out) { return Host->Evaluate(kDT, Out); });
	}

	// FixedWatchPose: same mid-convergence setup, look-at variant.
	{
		UOCFTestShot* Host = NewObject<UOCFTestShot>(World);
		UOCFFixedWatchPoseSolver* Pose = NewObject<UOCFFixedWatchPoseSolver>(Host);
		Pose->OrientationSmoothingTime = 0.3f;
		Pose->DampedOrientation = FRotator(0, 180, 0);
		Pose->bHasInitialised = true;
		Host->PoseSolver = Pose;
		Host->TestFixedTransform = FTransform(FRotator::ZeroRotator, FVector(400, -200, 150));
		Host->TestLookAtTarget = Target;
		CheckSnapshotDeterminism(*this, TEXT("FixedWatchPose"), Host,
			[&](FOCFPipelineState& Out) { return Host->Evaluate(kDT, Out); });
	}

	// DollyWatchPose (covers the spline-rail case): a live USplineComponent rail; damped look
	// pre-set mid-convergence.
	{
		AActor* SplineHolder = World->SpawnActor<AActor>();
		USplineComponent* Spline = NewObject<USplineComponent>(SplineHolder, TEXT("DollyRail"));
		SplineHolder->SetRootComponent(Spline);
		Spline->RegisterComponent();
		Spline->ClearSplinePoints(false);
		Spline->AddSplinePoint(FVector(0, 0, 100), ESplineCoordinateSpace::World, false);
		Spline->AddSplinePoint(FVector(300, 200, 150), ESplineCoordinateSpace::World, false);
		Spline->AddSplinePoint(FVector(600, 0, 200), ESplineCoordinateSpace::World, true);

		UOCFTestShot* Host = NewObject<UOCFTestShot>(World);
		UOCFDollyWatchPoseSolver* Pose = NewObject<UOCFDollyWatchPoseSolver>(Host);
		Pose->DampedOrientation = FRotator(0, 180, 0);
		Pose->bHasInitialised = true;
		Host->PoseSolver = Pose;
		Host->TestSpline = Spline;
		Host->TestSplinePosition = 250.f;
		Host->TestLookAtTarget = Target;
		CheckSnapshotDeterminism(*this, TEXT("DollyWatchPose"), Host,
			[&](FOCFPipelineState& Out) { return Host->Evaluate(kDT, Out); });
	}

	// DeoccluderExtension (covers the collision case): converge the instant pull-in against
	// a REAL blocking wall, remove the wall, then gate the smoothed recovery — CurrentPullback decays
	// through warmup, capture and both replays.
	{
		UOCFTestShot* Host = NewObject<UOCFTestShot>(World);
		UOCFTestPoseSolver* Pose = NewObject<UOCFTestPoseSolver>(Host);
		Pose->FixedPosition = FVector(400, 0, 0);
		Host->PoseSolver = Pose;
		Host->TestFollowTarget = Target;   // sweep origin at the world origin
		UOCFDeoccluderExtension* Deoccluder = NewObject<UOCFDeoccluderExtension>(Host);
		Host->Extensions.Add(Deoccluder);

		AActor* WallActor = World->SpawnActor<AActor>();
		UBoxComponent* Wall = NewObject<UBoxComponent>(WallActor, TEXT("Wall"));
		WallActor->SetRootComponent(Wall);
		Wall->SetBoxExtent(FVector(20, 300, 300));
		Wall->SetCollisionProfileName(TEXT("BlockAll"));
		Wall->RegisterComponent();
		WallActor->SetActorLocation(FVector(200, 0, 0));

		FOCFPipelineState Prime;
		for (int32 i = 0; i < 3; ++i)
		{
			Prime = FOCFPipelineState();
			Host->Evaluate(kDT, Prime);
		}
		TestTrue(TEXT("DeoccluderExtension: pull-in engaged against the wall (gate premise)"),
			Deoccluder->CurrentPullback > 1.f);

		WallActor->Destroy();   // recovery starts — the state the gate rides is now in motion

		CheckSnapshotDeterminism(*this, TEXT("DeoccluderExtension"), Host,
			[&](FOCFPipelineState& Out) { return Host->Evaluate(kDT, Out); });
	}

	// HandheldNoise: the dt-accumulated phase is in motion every frame by nature.
	{
		UOCFTestShot* Host = NewObject<UOCFTestShot>(World);
		UOCFTestPoseSolver* Pose = NewObject<UOCFTestPoseSolver>(Host);
		Pose->FixedPosition = FVector(100, 0, 0);
		Host->PoseSolver = Pose;
		UOCFHandheldNoiseSolver* Noise = NewObject<UOCFHandheldNoiseSolver>(Host);
		Noise->PositionAmplitude = FVector(3.f, 3.f, 3.f);
		Host->NoiseSolver = Noise;
		CheckSnapshotDeterminism(*this, TEXT("HandheldNoise"), Host,
			[&](FOCFPipelineState& Out) { return Host->Evaluate(kDT, Out); });
	}

	// PitchLimitFinalize: stateless — hosted so EVERY library solver stays inside
	// the gate's all-implementers invariant.
	{
		UOCFTestShot* Host = NewObject<UOCFTestShot>(World);
		UOCFTestPoseSolver* Pose = NewObject<UOCFTestPoseSolver>(Host);
		Pose->FixedOrientation = FRotator(-80, 0, 0);
		Host->PoseSolver = Pose;
		UOCFPitchLimitFinalizeSolver* Limit = NewObject<UOCFPitchLimitFinalizeSolver>(Host);
		Host->FinalizeSolver = Limit;
		CheckSnapshotDeterminism(*this, TEXT("PitchLimitFinalize"), Host,
			[&](FOCFPipelineState& Out) { return Host->Evaluate(kDT, Out); });
	}

	// ImpulseListenerExtension (covers the impulse case): an identical impulse pushed before
	// EVERY evaluation keeps the accumulate-decay state moving through both replays.
	{
		UOCFTestShot* Host = NewObject<UOCFTestShot>(World);
		UOCFTestPoseSolver* Pose = NewObject<UOCFTestPoseSolver>(Host);
		Pose->FixedPosition = FVector(100, 0, 0);
		Host->PoseSolver = Pose;
		UOCFImpulseListenerExtension* Impulse = NewObject<UOCFImpulseListenerExtension>(Host);
		Host->Extensions.Add(Impulse);
		CheckSnapshotDeterminism(*this, TEXT("ImpulseListenerExtension"), Host,
			[&](FOCFPipelineState& Out)
			{
				Impulse->AddImpulse(FVector(0, 0, 3));
				return Host->Evaluate(kDT, Out);
			});
	}

	return true;
}

// ─────────────────────────────────────────────────────────────
// Gate completeness audit: the bitwise gate above is a hand-maintained list of hosted blocks — this
// test makes its completeness MECHANICAL. It reflects over every non-abstract UOCFSolver / UOCFExtension
// class in the production module (/Script/OCFRuntime) and requires it to appear in the gated list;
// symmetric misses (a gated name whose class no longer exists) fail too, so renames cannot rot the list.
// Shipping a new production solver/extension without a gate block now fails HERE instead of silently
// shrinking coverage.
// ─────────────────────────────────────────────────────────────

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFSolverSnapshotGateCompletenessTest,
	"OCF.Runtime.SolverSnapshot.GateCoversEveryProductionSolverAndExtension",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FOCFSolverSnapshotGateCompletenessTest::RunTest(const FString& /*Parameters*/)
{
	// The classes the determinism gate above hosts — keep in sync with its blocks (this test is what
	// makes forgetting to do so a failure, not a silent gap). Reflected class names carry no U prefix.
	TSet<FName> Gated;
	Gated.Add(UOCFOrbitPoseSolver::StaticClass()->GetFName());
	Gated.Add(UOCFWatchPoseSolver::StaticClass()->GetFName());
	Gated.Add(UOCFGroupFramingPoseSolver::StaticClass()->GetFName());
	Gated.Add(UOCFVehicleChasePoseSolver::StaticClass()->GetFName());
	Gated.Add(UOCFVehicleOrbitPoseSolver::StaticClass()->GetFName());
	Gated.Add(UOCFCockpitPoseSolver::StaticClass()->GetFName());
	Gated.Add(UOCFFixedPoseSolver::StaticClass()->GetFName());
	Gated.Add(UOCFFixedWatchPoseSolver::StaticClass()->GetFName());
	Gated.Add(UOCFDollyWatchPoseSolver::StaticClass()->GetFName());
	Gated.Add(UOCFHandheldNoiseSolver::StaticClass()->GetFName());
	Gated.Add(UOCFPitchLimitFinalizeSolver::StaticClass()->GetFName());
	Gated.Add(UOCFDeoccluderExtension::StaticClass()->GetFName());
	Gated.Add(UOCFImpulseListenerExtension::StaticClass()->GetFName());

	const FName ProductionPackage(TEXT("/Script/OCFRuntime"));
	TSet<FName> Found;
	for (TObjectIterator<UClass> It; It; ++It)
	{
		UClass* Class = *It;
		if (!Class->IsChildOf(UOCFSolver::StaticClass()) && !Class->IsChildOf(UOCFExtension::StaticClass()))
		{
			continue;
		}
		if (Class->HasAnyClassFlags(CLASS_Abstract) || Class->GetOutermost()->GetFName() != ProductionPackage)
		{
			continue;
		}
		Found.Add(Class->GetFName());
		TestTrue(*FString::Printf(
			TEXT("production class [%s] is inside the snapshot determinism gate (add a hosted block AND this list)"),
			*Class->GetName()),
			Gated.Contains(Class->GetFName()));
	}

	for (const FName& Name : Gated)
	{
		TestTrue(*FString::Printf(
			TEXT("gated name [%s] still names a production class (stale after a rename/removal?)"),
			*Name.ToString()),
			Found.Contains(Name));
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
