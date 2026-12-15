// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include <limits>

#include "Misc/AutomationTest.h"
#include "PreviewScene.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Components/SceneComponent.h"

#include "Core/OCFPipelineState.h"
#include "Core/OCFTypes.h"
#include "Manager/OCFManager.h"
#include "Tests/OCFManagerTestProxy.h"
#include "Solvers/OCFOrbitPoseSolver.h"
#include "Solvers/OCFWatchPoseSolver.h"
#include "Solvers/OCFVehicleChasePoseSolver.h"
#include "Solvers/OCFVehicleOrbitPoseSolver.h"
#include "Tests/OCFTestShotFixtures.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	AActor* SpawnRefPositioned(UWorld* World, const FVector& Location)
	{
		AActor* A = World->SpawnActor<AActor>();
		USceneComponent* Root = NewObject<USceneComponent>(A, TEXT("Root"));
		A->SetRootComponent(Root);
		Root->RegisterComponent();
		A->SetActorLocation(Location);
		return A;
	}

	const float kRefDT = 1.0f / 60.0f;
}

// ── ① ReferenceUp invariant: post-Pose SafeUp clamp + OCFSafeUp zero/NaN fallback ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFReferenceUpInvariantTest,
	"OCF.Runtime.ReferenceUpInvariant",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FOCFReferenceUpInvariantTest::RunTest(const FString& /*Parameters*/)
{
	// OCFSafeUp: zero → WorldUp.
	TestTrue(TEXT("SafeUp(zero) → WorldUp"), OCFSafeUp(FVector::ZeroVector).Equals(FVector::UpVector));
	// OCFSafeUp: NaN → WorldUp.
	const double NaNd = std::numeric_limits<double>::quiet_NaN();
	const FVector NaNVec(NaNd, 0.0, 0.0);
	TestTrue(TEXT("SafeUp(NaN) → WorldUp"), OCFSafeUp(NaNVec).Equals(FVector::UpVector));
	// OCFSafeUp: arbitrary → unit length.
	TestTrue(TEXT("SafeUp(non-unit) is normalized"),
		FMath::IsNearlyEqual(OCFSafeUp(FVector(0.0, 0.0, 7.0)).Size(), 1.0, 1.e-4));

	// Pose publishes a non-unit up → post-Pose clamp normalizes, direction preserved.
	{
		FOCFPipelineState S;
		S.ReferenceUp = FVector(0.0, 3.0, 3.0);   // legal Pose write, non-unit, tilted
		S.NormalizeReferenceAfterPoseStage();
		TestTrue(TEXT("Published up clamped to unit"),
			FMath::IsNearlyEqual(S.ReferenceUp.Size(), 1.0, 1.e-4));
		TestTrue(TEXT("Published up direction preserved"),
			S.ReferenceUp.Equals(FVector(0.0, 3.0, 3.0).GetSafeNormal(), 1.e-3));
	}

	// Pose publishes a degenerate (zero) up → WorldUp.
	{
		FOCFPipelineState S;
		S.ReferenceUp = FVector::ZeroVector;
		S.NormalizeReferenceAfterPoseStage();
		TestTrue(TEXT("Zero up → WorldUp"), S.ReferenceUp.Equals(FVector::UpVector));
	}

	// No publish at all → WorldUp initial value survives the clamp.
	{
		FOCFPipelineState S;
		S.NormalizeReferenceAfterPoseStage();
		TestTrue(TEXT("No publish → WorldUp retained"), S.ReferenceUp.Equals(FVector::UpVector));
	}

	return true;
}

// ── ② L0 symmetric over-reach protection: Reference channel ownership ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFReferenceChannelProtectionTest,
	"OCF.Runtime.ReferenceChannelProtection",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FOCFReferenceChannelProtectionTest::RunTest(const FString& /*Parameters*/)
{
	// Pose legal mask = full Raw + ReferenceUp + ReferenceLookAt; Noise/Finalize = Correction only.
	const uint8 PoseMask  = OCFChannel::GetLegalMaskForStage(EOCFStage::Pose);
	const uint8 NoiseMask = OCFChannel::GetLegalMaskForStage(EOCFStage::Noise);

	TestTrue(TEXT("Pose may write RawPosition"), (PoseMask & OCFChannel::RawPosition) != 0);
	TestTrue(TEXT("Pose may write RawOrientation"), (PoseMask & OCFChannel::RawOrientation) != 0);
	TestTrue(TEXT("Pose may write ReferenceUp"), (PoseMask & OCFChannel::ReferenceUp) != 0);
	TestTrue(TEXT("Pose may write ReferenceLookAt"), (PoseMask & OCFChannel::ReferenceLookAt) != 0);
	TestTrue(TEXT("Pose may NOT write Correction"), (PoseMask & OCFChannel::Correction) == 0);
	TestTrue(TEXT("Noise/Finalize Reference all forbidden"), (NoiseMask & OCFChannel::Reference) == 0);
	TestTrue(TEXT("Noise/Finalize Raw forbidden"), (NoiseMask & OCFChannel::Raw) == 0);

	// DiffAgainst: Pose writing ReferenceUp is legal (no violation under the Pose mask).
	{
		FOCFPipelineState Pre;
		FOCFChannelSnapshot Snap;
		Snap.CaptureFrom(Pre, PoseMask);
		FOCFPipelineState Post = Pre;
		Post.ReferenceUp = OCFSafeUp(FVector(1.0, 0.0, 1.0));
		Post.RawOrientation = FRotator(0.0, 45.0, 0.0);
		const TArray<FName> V = Snap.DiffAgainst(Post, PoseMask);
		TestEqual(TEXT("Pose writing Raw + ReferenceUp → no violation"), V.Num(), 0);
	}

	// DiffAgainst: a Noise/Finalize/Extension (Correction-only mask) writing ReferenceLookAt → violation.
	{
		FOCFPipelineState Pre;
		FOCFChannelSnapshot Snap;
		Snap.CaptureFrom(Pre, OCFChannel::Correction);
		FOCFPipelineState Post = Pre;
		Post.ReferenceLookAt = { true, FVector(100.0, 0.0, 0.0) };
		const TArray<FName> V = Snap.DiffAgainst(Post, OCFChannel::Correction);
		TestTrue(TEXT("Correction-only unit writing ReferenceLookAt → violation flagged"), V.Num() >= 1);
	}

	// DiffAgainst: a Pose solver writing Correction → violation.
	{
		FOCFPipelineState Pre;
		FOCFChannelSnapshot Snap;
		Snap.CaptureFrom(Pre, PoseMask);
		FOCFPipelineState Post = Pre;
		Post.PositionCorrection = FVector(0.0, 0.0, 10.0);
		const TArray<FName> V = Snap.DiffAgainst(Post, PoseMask);
		TestTrue(TEXT("Pose writing Correction → violation flagged"), V.Num() >= 1);
	}

	return true;
}

// ── ③ Orbit coupled-solve coherence: ONE damped rotation drives position AND orientation ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFOrbitCoherenceTest,
	"OCF.Runtime.OrbitCoherence",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FOCFOrbitCoherenceTest::RunTest(const FString& /*Parameters*/)
{
	FPreviewScene Scene;
	UWorld* World = Scene.GetWorld();

	const FVector Pivot(500.0, 0.0, 0.0);
	AActor* Char = SpawnRefPositioned(World, Pivot);
	UOCFTestShot* Shot = NewObject<UOCFTestShot>();
	Shot->TestFollowTarget = Char;
	Shot->TestControlRotation = FRotator(0.0, 90.0, 0.0);   // yaw 90

	UOCFOrbitPoseSolver* Pose = NewObject<UOCFOrbitPoseSolver>();
	Pose->ArmLength = 400.f;
	Pose->PivotSmoothingTime = 0.f;       // remove damping lag → deterministic single-frame result
	Pose->RotationSmoothingTime = 0.f;

	FOCFPipelineState S;
	TestTrue(TEXT("OrbitPose evaluates"), Pose->Evaluate_Implementation(Shot, S, kRefDT));
	S.NormalizeReferenceAfterPoseStage();

	// Orientation IS the (snapped) control rotation — same source as the arm.
	TestTrue(TEXT("Orientation == control rotation (one coupled solve)"),
		S.RawOrientation.Equals(FRotator(0.0, 90.0, 0.0), 0.01f));

	// Position derived from the SAME rotation: camera sits behind the pivot along the yaw-90 arm.
	const FVector Expected1 = Pivot
		+ FRotator(0.0, 90.0, 0.0).Quaternion().RotateVector(FVector(-400.0, 0.0, 0.0));
	TestTrue(TEXT("RawPosition derived from the same rotation"), S.RawPosition.Equals(Expected1, 0.5f));

	// Rotate in place: only the control rotation changes → the camera ORBITS the pivot
	// (position moves with orientation; never an in-place lens spin).
	Shot->TestControlRotation = FRotator(0.0, 180.0, 0.0);
	FOCFPipelineState S2;
	Pose->Evaluate_Implementation(Shot, S2, kRefDT);
	const FVector Expected2 = Pivot
		+ FRotator(0.0, 180.0, 0.0).Quaternion().RotateVector(FVector(-400.0, 0.0, 0.0));
	TestTrue(TEXT("Rotating in place orbits the pivot (position follows the rotation)"),
		S2.RawPosition.Equals(Expected2, 0.5f));
	TestTrue(TEXT("Orientation tracks the same rotation"),
		S2.RawOrientation.Equals(FRotator(0.0, 180.0, 0.0), 0.01f));
	TestTrue(TEXT("Arm length preserved while orbiting"),
		FMath::IsNearlyEqual((S2.RawPosition - Pivot).Size(), 400.0, 0.5));

	return true;
}

// ── ④ WatchPose: publishes ReferenceLookAt + solves the look in the given up frame ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFWatchReferenceUpTest,
	"OCF.Runtime.WatchReferenceUp",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FOCFWatchReferenceUpTest::RunTest(const FString& /*Parameters*/)
{
	FPreviewScene Scene;
	UWorld* World = Scene.GetWorld();

	AActor* Anchor = SpawnRefPositioned(World, FVector::ZeroVector);
	AActor* Target = SpawnRefPositioned(World, FVector(1000.0, 0.0, 0.0));   // straight ahead +X
	UOCFTestShot* Shot = NewObject<UOCFTestShot>();
	Shot->TestFollowTarget = Anchor;
	Shot->TestLookAtTarget = Target;

	UOCFWatchPoseSolver* Solver = NewObject<UOCFWatchPoseSolver>();
	Solver->PositionSmoothingTime = 0.f;
	Solver->OrientationSmoothingTime = 0.f;   // instant snap

	// Default ReferenceUp = WorldUp → no roll.
	{
		FOCFPipelineState S;
		Solver->bHasInitialised = false;
		Solver->Evaluate_Implementation(Shot, S, kRefDT);
		TestTrue(TEXT("Watch publishes ReferenceLookAt"), S.ReferenceLookAt.bValid);
		TestTrue(TEXT("Watch focus == target"), S.ReferenceLookAt.Value.Equals(FVector(1000.0, 0.0, 0.0), 0.5f));
		TestTrue(TEXT("Default up: no roll"), FMath::IsNearlyZero(S.RawOrientation.Roll, 0.5));
	}

	// Tilted up frame → orientation rolls with it (the look is solved IN the up frame,
	// never on the implicit world Z).
	{
		FOCFPipelineState S;
		S.ReferenceUp = OCFSafeUp(FVector(0.0, 1.0, 1.0));   // tilted 45° toward +Y
		Solver->bHasInitialised = false;
		Solver->Evaluate_Implementation(Shot, S, kRefDT);
		TestFalse(TEXT("Tilted up: orientation picks up non-zero roll"),
			FMath::IsNearlyZero(S.RawOrientation.Roll, 1.0));
	}

	return true;
}

// ── ⑤ Blend BlendHint consumption: NoOrientationBlend → Destination; PreserveLookAtFocus → focus ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFBlendHintConsumeTest,
	"OCF.Runtime.BlendHintConsume",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FOCFBlendHintConsumeTest::RunTest(const FString& /*Parameters*/)
{
	// NoOrientationBlend: orientation takes Destination(B) at any alpha → no end-pop.
	{
		FOCFPipelineState A;
		A.FinalPosition = FVector::ZeroVector;
		A.FinalOrientation = FRotator(0.0, 0.0, 0.0);
		A.BlendHint = static_cast<uint8>(EOCFBlendHint::NoOrientationBlend);

		FOCFPipelineState B;
		B.FinalPosition = FVector(100.0, 0.0, 0.0);
		B.FinalOrientation = FRotator(0.0, 90.0, 0.0);

		const FOCFPipelineState R = AOCFManagerTestProxy::ProxyLerp(A, B, 0.5f);
		TestTrue(TEXT("NoOrientationBlend mid-blend orientation == Destination(B)"),
			R.FinalOrientation.Equals(FRotator(0.0, 90.0, 0.0), 0.5f));
	}

	// PreserveLookAtFocus: both ends look at the same focus → blended orientation points at it.
	{
		const FVector Focus(0.0, 1000.0, 0.0);   // +Y

		FOCFPipelineState A;
		A.FinalPosition = FVector(-100.0, 0.0, 0.0);
		A.FinalOrientation = (Focus - A.FinalPosition).Rotation();
		A.ReferenceLookAt = { true, Focus };
		A.ReferenceUp = FVector::UpVector;
		A.BlendHint = static_cast<uint8>(EOCFBlendHint::PreserveLookAtFocus);

		FOCFPipelineState B;
		B.FinalPosition = FVector(100.0, 0.0, 0.0);
		B.FinalOrientation = (Focus - B.FinalPosition).Rotation();
		B.ReferenceLookAt = { true, Focus };
		B.ReferenceUp = FVector::UpVector;
		B.BlendHint = static_cast<uint8>(EOCFBlendHint::PreserveLookAtFocus);

		const FOCFPipelineState R = AOCFManagerTestProxy::ProxyLerp(A, B, 0.5f);
		// Blended position is origin; expected orientation looks from there toward focus.
		const FRotator Expected = FRotationMatrix::MakeFromXZ(Focus - R.FinalPosition, FVector::UpVector).Rotator();
		TestTrue(TEXT("PreserveLookAtFocus: blended orientation points at shared focus"),
			R.FinalOrientation.Equals(Expected, 0.5f));
		TestTrue(TEXT("Blended ReferenceLookAt stays valid"), R.ReferenceLookAt.bValid);
	}

	return true;
}

// ── ⑥ VehicleChasePose: coupled-solve coherence + chassis banking up ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFVehicleChaseCoherenceTest,
	"OCF.Runtime.VehicleChaseCoherence",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FOCFVehicleChaseCoherenceTest::RunTest(const FString& /*Parameters*/)
{
	FPreviewScene Scene;
	UWorld* World = Scene.GetWorld();

	// Vehicle facing +Y (yaw 90), rolled 30° about its forward → a non-world chassis up.
	AActor* Vehicle = SpawnRefPositioned(World, FVector::ZeroVector);
	Vehicle->SetActorRotation(FRotator(0.0, 90.0, 30.0));

	UOCFTestShot* Shot = NewObject<UOCFTestShot>();
	Shot->TestFollowTarget = Vehicle;

	UOCFVehicleChasePoseSolver* Pose = NewObject<UOCFVehicleChasePoseSolver>();
	Pose->HeadingSource = EOCFVehicleHeadingSource::TargetForward;
	Pose->ArmLength = 500.f;
	Pose->PivotSmoothingTime = 0.f;       // deterministic single-frame result
	Pose->RotationSmoothingTime = 0.f;
	Pose->PitchAngle = 0.f;          // flat → simple position assertion
	Pose->BankBlend = 0.f;           // sub-case A: no banking → up = world up

	// ── A: no banking ──
	FOCFPipelineState S;
	TestTrue(TEXT("VehicleChasePose evaluates"), Pose->Evaluate_Implementation(Shot, S, kRefDT));
	S.NormalizeReferenceAfterPoseStage();

	// Heading = forward (yaw90 → +Y); camera behind along -Y. Pivot at origin → (0,-500,0).
	TestTrue(TEXT("Camera sits behind heading"), S.RawPosition.Equals(FVector(0.0, -500.0, 0.0), 1.0f));

	// One coupled solve: orientation forward == heading (the same rotation placed the camera).
	const FVector Fwd = S.RawOrientation.Quaternion().GetForwardVector();
	TestTrue(TEXT("Orientation forward == heading (single source)"),
		Fwd.Equals(FVector(0.0, 1.0, 0.0), 1.e-2f));
	TestTrue(TEXT("No banking → ReferenceUp = world up"), S.ReferenceUp.Equals(FVector::UpVector, 1.e-3f));

	// ── B: full banking → ReferenceUp follows chassis up (non-world, unit) ──
	Pose->ResetState_Implementation();
	Pose->BankBlend = 1.0f;
	Pose->MaxTiltAngle = 90.f;       // allow the full 30° chassis tilt
	FOCFPipelineState S2;
	Pose->Evaluate_Implementation(Shot, S2, kRefDT);
	S2.NormalizeReferenceAfterPoseStage();
	TestTrue(TEXT("Banking: ReferenceUp is unit"), FMath::IsNearlyEqual(S2.ReferenceUp.Size(), 1.0f, 1.e-3f));
	TestFalse(TEXT("Banking: ReferenceUp departs from world up"),
		S2.ReferenceUp.Equals(FVector::UpVector, 1.e-2f));
	TestTrue(TEXT("Banking: ReferenceUp == chassis up (BankBlend=1)"),
		S2.ReferenceUp.Equals(Vehicle->GetActorUpVector(), 1.e-2f));

	return true;
}

// ── ⑦ VehicleChasePose heading fallback chain: Velocity → PositionDelta → last-good ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFVehicleChaseHeadingFallbackTest,
	"OCF.Runtime.VehicleChaseHeadingFallback",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FOCFVehicleChaseHeadingFallbackTest::RunTest(const FString& /*Parameters*/)
{
	FPreviewScene Scene;
	UWorld* World = Scene.GetWorld();

	// Spawned actor has NO MovementComponent / physics → GetVelocity() is always zero.
	AActor* Vehicle = SpawnRefPositioned(World, FVector::ZeroVector);
	Vehicle->SetActorRotation(FRotator::ZeroRotator);   // forward +X

	UOCFTestShot* Shot = NewObject<UOCFTestShot>();
	Shot->TestFollowTarget = Vehicle;

	UOCFVehicleChasePoseSolver* Pose = NewObject<UOCFVehicleChasePoseSolver>();
	Pose->HeadingSource = EOCFVehicleHeadingSource::Velocity;
	Pose->VelocityFilterStrength = 1000.f;   // near-instant filter → deterministic
	Pose->PivotSmoothingTime = 0.f;
	Pose->RotationSmoothingTime = 0.f;
	Pose->PitchAngle = 0.f;                  // keep forward axis == heading (no look-down tilt)

	// Frame 1: initialise (GetVelocity 0, no prev pos yet → fallback to forward +X).
	FOCFPipelineState S1;
	Pose->Evaluate_Implementation(Shot, S1, kRefDT);

	// Frame 2: move +Y between frames → PositionDelta fallback derives heading +Y.
	Vehicle->SetActorLocation(FVector(0.0, 10.0, 0.0));
	FOCFPipelineState S2;
	Pose->Evaluate_Implementation(Shot, S2, kRefDT);
	const FVector Fwd2 = S2.RawOrientation.Quaternion().GetForwardVector();
	TestTrue(TEXT("GetVelocity==0 + moved → PositionDelta heading == +Y"),
		Fwd2.Equals(FVector(0.0, 1.0, 0.0), 1.e-2f));

	// Frame 3: stationary (no move) → velocity & position-delta ~0 → last-good heading retained.
	FOCFPipelineState S3;
	Pose->Evaluate_Implementation(Shot, S3, kRefDT);
	const FVector Fwd3 = S3.RawOrientation.Quaternion().GetForwardVector();
	TestTrue(TEXT("Stationary → last-good heading retained (still +Y)"),
		Fwd3.Equals(FVector(0.0, 1.0, 0.0), 1.e-2f));

	return true;
}

// ── ⑧ Blend with TILTED ReferenceUp: tilt carried through lerp + PreserveLookAtFocus ──
//    (a banking review finding locked in as a regression: a banked up vector flowing into a blend must
//    not be silently flattened to world up)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFBlendTiltedReferenceUpTest,
	"OCF.Runtime.BlendTiltedReferenceUp",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FOCFBlendTiltedReferenceUpTest::RunTest(const FString& /*Parameters*/)
{
	// (a) Both endpoints banked (non-world, non-reverse) + shared focus → blended up carries tilt,
	//     and PreserveLookAtFocus builds orientation ON the tilted up (not flattened to world up).
	{
		const FVector TiltUp = OCFSafeUp(FVector(0.0, 0.3, 1.0));   // tilted toward +Y
		const FVector Focus(1000.0, 0.0, 0.0);                     // +X focus

		FOCFPipelineState A;
		A.FinalPosition = FVector(0.0, -100.0, 0.0);
		A.ReferenceLookAt = { true, Focus };
		A.ReferenceUp = TiltUp;
		A.BlendHint = static_cast<uint8>(EOCFBlendHint::PreserveLookAtFocus);

		FOCFPipelineState B;
		B.FinalPosition = FVector(0.0, 100.0, 0.0);
		B.ReferenceLookAt = { true, Focus };
		B.ReferenceUp = TiltUp;
		B.BlendHint = static_cast<uint8>(EOCFBlendHint::PreserveLookAtFocus);

		const FOCFPipelineState R = AOCFManagerTestProxy::ProxyLerp(A, B, 0.5f);

		TestTrue(TEXT("Blended ReferenceUp is unit"),
			FMath::IsNearlyEqual(R.ReferenceUp.Size(), 1.0f, 1.e-3f));
		TestTrue(TEXT("Blended ReferenceUp carries tilt (== tilted up)"),
			R.ReferenceUp.Equals(TiltUp, 1.e-2f));
		TestFalse(TEXT("Blended ReferenceUp NOT flattened to world up"),
			R.ReferenceUp.Equals(FVector::UpVector, 1.e-2f));

		// PreserveLookAtFocus orientation must consume the tilted up, not world up.
		const FRotator ExpTilt  = FRotationMatrix::MakeFromXZ(Focus - R.FinalPosition, TiltUp).Rotator();
		const FRotator ExpWorld = FRotationMatrix::MakeFromXZ(Focus - R.FinalPosition, FVector::UpVector).Rotator();
		TestTrue(TEXT("Orientation built on tilted up"), R.FinalOrientation.Equals(ExpTilt, 0.5f));
		TestFalse(TEXT("Orientation differs from world-up build (tilt really consumed)"),
			R.FinalOrientation.Equals(ExpWorld, 0.5f));
	}

	// (b) Reverse-up degenerate: B = exact negation of A → normalize-lerp at 0.5 collapses to zero
	//     → SafeUp falls back to WorldUp. Construct B = -A explicitly so the anti-parallel singularity
	//     is guaranteed by construction (not left for the reader to verify by hand).
	{
		FOCFPipelineState A;
		A.FinalPosition = FVector::ZeroVector;
		A.ReferenceUp = OCFSafeUp(FVector(0.0, 0.3, 1.0));

		FOCFPipelineState B;
		B.FinalPosition = FVector::ZeroVector;
		B.ReferenceUp = -A.ReferenceUp;   // exact anti-parallel → Lerp(UpA, -UpA, 0.5) == 0

		const FOCFPipelineState R = AOCFManagerTestProxy::ProxyLerp(A, B, 0.5f);
		TestTrue(TEXT("Reverse-up degenerate → ReferenceUp falls back to world up"),
			R.ReferenceUp.Equals(FVector::UpVector, 1.e-2f));
	}

	return true;
}

// ── ⑨ VehicleChasePose banking clamp: over-cap tilt clamps to MaxTiltAngle; inverted → world up ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFVehicleChaseBankClampTest,
	"OCF.Runtime.VehicleChaseBankClamp",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FOCFVehicleChaseBankClampTest::RunTest(const FString& /*Parameters*/)
{
	FPreviewScene Scene;
	UWorld* World = Scene.GetWorld();

	AActor* Vehicle = SpawnRefPositioned(World, FVector::ZeroVector);
	UOCFTestShot* Shot = NewObject<UOCFTestShot>();
	Shot->TestFollowTarget = Vehicle;

	UOCFVehicleChasePoseSolver* Pose = NewObject<UOCFVehicleChasePoseSolver>();
	Pose->HeadingSource = EOCFVehicleHeadingSource::TargetForward;
	Pose->PivotSmoothingTime = 0.f;
	Pose->RotationSmoothingTime = 0.f;
	Pose->BankBlend = 1.0f;
	Pose->MaxTiltAngle = 30.f;

	// (A) chassis rolled 80° about forward → up tilts 80° from world → clamp to exactly 30°.
	Vehicle->SetActorRotation(FRotator(0.0, 90.0, 80.0));
	{
		Pose->ResetState_Implementation();
		FOCFPipelineState S;
		Pose->Evaluate_Implementation(Shot, S, kRefDT);
		S.NormalizeReferenceAfterPoseStage();
		const float AngleDeg = FMath::RadiansToDegrees(FMath::Acos(
			FMath::Clamp(static_cast<float>(FVector::DotProduct(S.ReferenceUp, FVector::UpVector)), -1.f, 1.f)));
		TestTrue(TEXT("Over-cap chassis tilt clamped to MaxTiltAngle (30°)"),
			FMath::IsNearlyEqual(AngleDeg, 30.f, 0.5f));
	}

	// (B) chassis inverted (roll 180°) → Cross(WorldUp, Up) degenerates → hard-clamp to world up,
	//     NOT an inverted / un-clamped up (the bug this test guards).
	Vehicle->SetActorRotation(FRotator(0.0, 90.0, 180.0));
	{
		Pose->ResetState_Implementation();
		FOCFPipelineState S;
		Pose->Evaluate_Implementation(Shot, S, kRefDT);
		S.NormalizeReferenceAfterPoseStage();
		TestTrue(TEXT("Inverted chassis → ReferenceUp hard-clamps to world up (never inverted)"),
			S.ReferenceUp.Equals(FVector::UpVector, 1.e-2f));
	}

	return true;
}

// ── ⑩ VehicleOrbitPose: the look offset rotates the ARM — input drives position AND orientation ──
//    (the fourth-recurrence acceptance: a look input sweeping the camera AROUND the vehicle,
//     which an orientation-only look could never express)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFVehicleOrbitPoseTest,
	"OCF.Runtime.VehicleOrbitPose",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FOCFVehicleOrbitPoseTest::RunTest(const FString& /*Parameters*/)
{
	FPreviewScene Scene;
	UWorld* World = Scene.GetWorld();

	// Vehicle at origin facing +X → chase anchor rotation is identity (flat, no banking).
	AActor* Vehicle = SpawnRefPositioned(World, FVector::ZeroVector);
	Vehicle->SetActorRotation(FRotator::ZeroRotator);

	auto MakeSolver = [&]() -> UOCFVehicleOrbitPoseSolver*
	{
		UOCFVehicleOrbitPoseSolver* P = NewObject<UOCFVehicleOrbitPoseSolver>();
		P->HeadingSource = EOCFVehicleHeadingSource::TargetForward;
		P->ArmLength = 600.f;
		P->PivotSmoothingTime = 0.f;
		P->RotationSmoothingTime = 0.f;
		P->PitchAngle = 0.f;
		P->BankBlend = 0.f;
		return P;
	};

	const FVector ChasePos(-600.0, 0.0, 0.0);   // behind the +X heading

	// (a) No input → plain chase pose (anchor): camera behind the heading, looking along it.
	{
		UOCFTestShot* Shot = NewObject<UOCFTestShot>();
		Shot->TestFollowTarget = Vehicle;

		UOCFVehicleOrbitPoseSolver* P = MakeSolver();
		FOCFPipelineState S;
		TestTrue(TEXT("VehicleOrbitPose evaluates"), P->Evaluate_Implementation(Shot, S, kRefDT));
		TestTrue(TEXT("No input → chase position (behind heading)"), S.RawPosition.Equals(ChasePos, 0.5f));
		TestTrue(TEXT("No input → chase orientation (along heading)"),
			S.RawOrientation.Equals(FRotator::ZeroRotator, 0.5f));
	}

	// (b) Active pan +90 → the ARM rotates: position sweeps AROUND the vehicle, orientation follows
	//     the same arm rotation (one coupled solve; arm length preserved).
	{
		UOCFTestShot* Shot = NewObject<UOCFTestShot>();
		Shot->TestFollowTarget = Vehicle;
		Shot->TestAimInputActive = true;
		Shot->TestAimInputDelta = FVector2D(90.0, 0.0);   // pan +90

		UOCFVehicleOrbitPoseSolver* P = MakeSolver();
		FOCFPipelineState S;
		P->Evaluate_Implementation(Shot, S, kRefDT);

		const FVector Expected = FRotator(0.0, 90.0, 0.0).Quaternion().RotateVector(FVector(-600.0, 0.0, 0.0));
		TestTrue(TEXT("Pan offset accumulated"), FMath::IsNearlyEqual(P->PanTilt.X, 90.f, 0.5f));
		TestTrue(TEXT("Look input DRIVES POSITION (camera sweeps around the vehicle)"),
			S.RawPosition.Equals(Expected, 0.5f));
		TestTrue(TEXT("Orientation rides the same arm rotation"),
			S.RawOrientation.Equals(FRotator(0.0, 90.0, 0.0), 0.5f));
		TestTrue(TEXT("Arm length preserved while orbiting"),
			FMath::IsNearlyEqual((S.RawPosition - FVector::ZeroVector).Size(), 600.0, 0.5));
	}

	// (c) Tilt clamp: a large tilt offset is clamped to MaxPitch.
	{
		UOCFTestShot* Shot = NewObject<UOCFTestShot>();
		Shot->TestFollowTarget = Vehicle;
		Shot->TestAimInputActive = true;
		Shot->TestAimInputDelta = FVector2D(0.0, 200.0);   // tilt +200 → clamp

		UOCFVehicleOrbitPoseSolver* P = MakeSolver();
		P->MaxPitch = 70.f;
		FOCFPipelineState S;
		P->Evaluate_Implementation(Shot, S, kRefDT);
		TestTrue(TEXT("Tilt clamped to MaxPitch"), FMath::IsNearlyEqual(P->PanTilt.Y, 70.f, 0.5f));
	}

	// (d) Recenter: offset accrues while active, snaps back past the wait → chase pose restored.
	{
		UOCFTestShot* Shot = NewObject<UOCFTestShot>();
		Shot->TestFollowTarget = Vehicle;

		UOCFVehicleOrbitPoseSolver* P = MakeSolver();
		P->bEnableRecentering = true;
		P->RecenterWaitTime = 0.f;        // recenter immediately on idle
		P->RecenterSmoothingTime = 0.f;   // snap to anchor
		FOCFPipelineState S;

		// Active: build a +40 pan offset.
		Shot->TestAimInputActive = true;
		Shot->TestAimInputDelta = FVector2D(40.0, 0.0);
		P->Evaluate_Implementation(Shot, S, kRefDT);
		TestTrue(TEXT("Active builds offset"), FMath::IsNearlyEqual(P->PanTilt.X, 40.f, 0.5f));

		// Idle past wait (wait=0) → snap recenter → chase pose restored (position AND orientation).
		Shot->TestAimInputActive = false;
		Shot->TestAimInputDelta = FVector2D::ZeroVector;
		P->Evaluate_Implementation(Shot, S, kRefDT);
		TestTrue(TEXT("Idle past wait → offset recentered to zero"), P->PanTilt.IsNearlyZero(0.5f));
		TestTrue(TEXT("Recentered → back at the chase position"), S.RawPosition.Equals(ChasePos, 0.5f));
	}

	// (e) Recenter wait HOLDS the offset before the wait elapses.
	{
		UOCFTestShot* Shot = NewObject<UOCFTestShot>();
		Shot->TestFollowTarget = Vehicle;

		UOCFVehicleOrbitPoseSolver* P = MakeSolver();
		P->bEnableRecentering = true;
		P->RecenterWaitTime = 100.f;   // long wait → never recenters within one frame
		FOCFPipelineState S;

		Shot->TestAimInputActive = true;
		Shot->TestAimInputDelta = FVector2D(40.0, 0.0);
		P->Evaluate_Implementation(Shot, S, kRefDT);

		Shot->TestAimInputActive = false;
		Shot->TestAimInputDelta = FVector2D::ZeroVector;
		P->Evaluate_Implementation(Shot, S, kRefDT);
		TestTrue(TEXT("Within wait → offset held (not recentered)"),
			FMath::IsNearlyEqual(P->PanTilt.X, 40.f, 0.5f));
	}

	return true;
}

// ── ⑪ Blend output normalization: a blend product carries no Raw/Correction split —
//    whatever the inputs' Raw/Correction, the output always has Raw == Final and Correction == 0.
//    A blend product is a composed result, not some Shot's intermediate pipeline state, so the
//    split has no meaning of its own here.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFBlendOutputNormalizationTest,
	"OCF.Runtime.BlendOutputNormalization",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FOCFBlendOutputNormalizationTest::RunTest(const FString& /*Parameters*/)
{
	// Inputs carry deliberately inconsistent Raw / Correction / Final layering. The blend output
	// must ignore the layering and collapse to Raw = Final, Correction = 0 (it is a composite).
	FOCFPipelineState A;
	A.RawPosition = FVector(10.0, 0.0, 0.0);
	A.PositionCorrection = FVector(0.0, 5.0, 0.0);
	A.FinalPosition = FVector(1.0, 2.0, 3.0);
	A.RawOrientation = FRotator(10.0, 0.0, 0.0);
	A.OrientationCorrection = FRotator(0.0, 5.0, 0.0);
	A.FinalOrientation = FRotator(0.0, 20.0, 0.0);

	FOCFPipelineState B;
	B.RawPosition = FVector(-10.0, 0.0, 0.0);
	B.PositionCorrection = FVector(0.0, -5.0, 0.0);
	B.FinalPosition = FVector(100.0, 0.0, 0.0);
	B.RawOrientation = FRotator(-10.0, 0.0, 0.0);
	B.OrientationCorrection = FRotator(0.0, -5.0, 0.0);
	B.FinalOrientation = FRotator(0.0, 80.0, 0.0);

	for (const float Alpha : { 0.0f, 0.5f, 1.0f })
	{
		const FOCFPipelineState R = AOCFManagerTestProxy::ProxyLerp(A, B, Alpha);
		TestTrue(FString::Printf(TEXT("alpha %.1f: RawPosition == FinalPosition"), Alpha),
			R.RawPosition.Equals(R.FinalPosition, 1.e-4f));
		TestTrue(FString::Printf(TEXT("alpha %.1f: RawOrientation == FinalOrientation"), Alpha),
			R.RawOrientation.Equals(R.FinalOrientation, 1.e-3f));
		TestTrue(FString::Printf(TEXT("alpha %.1f: PositionCorrection == 0"), Alpha),
			R.PositionCorrection.IsNearlyZero(1.e-4f));
		TestTrue(FString::Printf(TEXT("alpha %.1f: OrientationCorrection == 0"), Alpha),
			R.OrientationCorrection.IsNearlyZero(1.e-4f));
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
