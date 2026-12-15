// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Core/OCFSolver.h"
#include "Core/OCFSolverDataTraits.h"
#include "Core/OCFShot.h"
#include "Solvers/OCFSolverMath.h"
#include "OCFVehicleOrbitPoseSolver.generated.h"

// ─────────────────────────────────────────────────────────────
// Pose solver for VehicleFreeLookShot — vehicle free look as a TRUE orbit:
// the player's pan/tilt offset rotates the ARM, so look input drives the camera
// POSITION around the vehicle as well as the orientation (one coupled solve).
//
//   ArmRot = DampedHeadingRot × PanTiltOffset
//   position = pivot - ArmRot·arm,  orientation = ArmRot
//
// This keeps input-driven position and orientation in one Pose solve. With the offset
// recentered (input idle past the wait), the framing eases back to the chase pose.
//
// Standalone solver — NOT a VehicleChasePose branch (Solvers are not built for reuse): the
// heading/banking machinery is duplicated by design and free to diverge.
//
// AimInput is optional: with no input source this is a plain
// chase camera. The offset is a rig-anchored LOOK input (IOCFAimInputTrait) —
// semantically separate from any rig-positioning source (see IOCFAimInputTrait).
// ─────────────────────────────────────────────────────────────

UCLASS(BlueprintType, EditInlineNew, DefaultToInstanced, DisplayName = "Vehicle Orbit (Pose)")
class OCFRUNTIME_API UOCFVehicleOrbitPoseSolver : public UOCFSolver
{
	GENERATED_BODY()

public:
	// ── Heading ──

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "VehicleOrbit|Heading")
	EOCFVehicleHeadingSource HeadingSource = EOCFVehicleHeadingSource::Velocity;

	/** Exponential smoothing rate for the target velocity vector before deriving heading. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "VehicleOrbit|Heading")
	float VelocityFilterStrength = 6.f;

	// ── Arm geometry ──

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "VehicleOrbit")
	float ArmLength = 600.f;

	/** Camera-relative offset applied at the pivot BEFORE the arm. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "VehicleOrbit")
	FVector TargetOffset = FVector::ZeroVector;

	/** Camera-relative offset applied AFTER the arm. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "VehicleOrbit")
	FVector SocketOffset = FVector::ZeroVector;

	/** Fixed downward chase elevation (deg) baked into the anchor (before the look offset). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "VehicleOrbit")
	float PitchAngle = 10.f;

	// ── Damping ──

	/** Pivot (vehicle position) smoothing timescale (s). 0 = snap. Frame-rate-independent. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "VehicleOrbit|Damping")
	float PivotSmoothingTime = 0.08f;

	/** Heading-rotation smoothing timescale (s) — arm-swing trail on turns. 0 = snap. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "VehicleOrbit|Damping")
	float RotationSmoothingTime = 0.12f;

	// ── Banking (chassis-attitude visual tilt; physics stays world-Z — gravity locked) ──

	/** Blends the published up from WorldUp (0 = stable) toward chassis up (1 = full lean). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "VehicleOrbit|Banking", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float BankBlend = 0.f;

	/** Hard cap (deg) on how far the banked up may tilt away from WorldUp. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "VehicleOrbit|Banking", meta = (ClampMin = "0.0", ClampMax = "90.0"))
	float MaxTiltAngle = 30.f;

	// ── Look offset (tilt limits; pan is free for a full orbit) ──

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "VehicleOrbit|Look")
	float MinPitch = -70.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "VehicleOrbit|Look")
	float MaxPitch = 70.f;

	// ── Recenter (eases the look offset back to the chase anchor after input goes idle) ──

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "VehicleOrbit|Recenter")
	bool bEnableRecentering = true;

	/** Seconds of input inactivity before the offset starts easing back to the anchor. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "VehicleOrbit|Recenter")
	float RecenterWaitTime = 1.5f;

	/** Recenter smoothing timescale (s) once the wait elapses. 0 = snap to anchor. Frame-rate-independent. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "VehicleOrbit|Recenter")
	float RecenterSmoothingTime = 0.18f;

	// ── Internal cross-frame state (lives in solver, isolated from Pipeline State) ──

	UPROPERTY()
	FVector DampedPivot = FVector::ZeroVector;

	UPROPERTY()
	FVector FilteredVelocity = FVector::ZeroVector;

	UPROPERTY()
	FVector PrevTargetPos = FVector::ZeroVector;

	UPROPERTY()
	FVector LastGoodHeading = FVector::ZeroVector;

	/** Accumulated, clamped pan(X) / tilt(Y) look offset in degrees — owned by the solver. */
	UPROPERTY()
	FVector2D PanTilt = FVector2D::ZeroVector;

	FQuat DampedRotation = FQuat::Identity;
	float IdleTime = 0.f;
	bool bHasInitialised = false;

	static constexpr float VelocityThreshold = 5.f;

	virtual EOCFStage GetStage_Implementation() const override { return EOCFStage::Pose; }

	// AimInput is optional: with no input source this is a valid chase camera. Read inside
	// Evaluate rather than requiring the trait (which would force every host to implement it).
	virtual TArray<UClass*> GetRequiredTraits_Implementation() const override
	{
		return { UOCFFollowTargetTrait::StaticClass() };
	}

	virtual bool Evaluate_Implementation(UOCFShot* Shot, FOCFPipelineState& S, float DT) override
	{
		AActor* Target = IOCFFollowTargetTrait::Execute_GetFollowTarget(Shot);

		// Consume-once behavior: once this solver is invoked, take + clear the look
		// input BEFORE the target/solve guards. A frame that then fails (invalid target) forfeits
		// its input rather than letting it replay on the next valid frame (1-frame sample freshness).
		FOCFAimInputSample AimInput;
		if (Shot && Shot->Implements<UOCFAimInputTrait>())
		{
			AimInput = IOCFAimInputTrait::Execute_ConsumeAimInput(Shot);
		}

		if (!IsValid(Target)) return false;

		const FVector TargetLoc = Target->GetActorLocation();
		const FVector RawPivot = TargetLoc + IOCFFollowTargetTrait::Execute_GetFollowOffset(Shot);

		const FVector Heading  = ResolveHeading(Target, TargetLoc, DT);
		const FVector BankedUp = ResolveBankedUp(Target);

		// ── Chase anchor rotation: yaw+roll from heading & banked up, plus the fixed look-down pitch ──
		const FQuat YawRoll = FRotationMatrix::MakeFromXZ(Heading, BankedUp).ToQuat();
		const FQuat RawRot  = YawRoll * FRotator(-PitchAngle, 0.f, 0.f).Quaternion();

		if (!bHasInitialised)
		{
			DampedPivot = RawPivot;
			DampedRotation = RawRot;
			bHasInitialised = true;
		}
		else
		{
			FMath::ExponentialSmoothingApprox(DampedPivot, RawPivot, DT, PivotSmoothingTime);
			DampedRotation = UOCFSolverMath::ExpSlerp(DampedRotation, RawRot, DT, RotationSmoothingTime);
		}

		// ── Look offset: integrate / clamp / recenter the input consumed above ──
		UOCFSolverMath::IntegratePanTilt(PanTilt, IdleTime, AimInput.Delta, AimInput.bActive, DT,
			bEnableRecentering, RecenterWaitTime, RecenterSmoothingTime, MinPitch, MaxPitch);

		// ── One coupled solve: the offset rotates the ARM — look input drives position AND
		//    orientation around the vehicle (true orbit, not an orientation-only look) ──
		const FQuat ArmRot = DampedRotation * FRotator(PanTilt.Y, PanTilt.X, 0.f).Quaternion();
		const FVector Origin = DampedPivot + ArmRot.RotateVector(TargetOffset);
		S.RawPosition = Origin
			+ ArmRot.RotateVector(FVector(-ArmLength, 0, 0))
			+ ArmRot.RotateVector(SocketOffset);
		S.RawOrientation = ArmRot.Rotator();
		S.ReferenceUp = BankedUp;   // post-Pose SafeUp clamp

		PrevTargetPos = TargetLoc;
		return true;
	}

	virtual void ResetState_Implementation() override
	{
		DampedPivot = FVector::ZeroVector;
		DampedRotation = FQuat::Identity;
		FilteredVelocity = FVector::ZeroVector;
		PrevTargetPos = FVector::ZeroVector;
		LastGoodHeading = FVector::ZeroVector;
		PanTilt = FVector2D::ZeroVector;
		IdleTime = 0.f;
		bHasInitialised = false;
	}

	virtual void SerializeState(FArchive& Ar) override
	{
		Ar << DampedPivot;
		Ar << DampedRotation;
		Ar << FilteredVelocity;
		Ar << PrevTargetPos;
		Ar << LastGoodHeading;
		Ar << PanTilt;
		Ar << IdleTime;
		OCFState::Ser(Ar, bHasInitialised);
	}

private:
	// Heading resolution with the Velocity → PositionDelta → last-good fallback chain.
	// Duplicated from VehicleChasePose by design (no shared base; free to diverge).
	FVector ResolveHeading(AActor* Target, const FVector& TargetLoc, float DT)
	{
		if (HeadingSource == EOCFVehicleHeadingSource::TargetForward)
		{
			FVector Fwd = Target->GetActorForwardVector();
			Fwd.Z = 0.f;
			if (!Fwd.IsNearlyZero())
			{
				LastGoodHeading = Fwd.GetSafeNormal();
				return LastGoodHeading;
			}
			return FallbackHeading(Target);
		}

		FVector RawVel = Target->GetVelocity();
		if (RawVel.SizeSquared() < FMath::Square(VelocityThreshold) && bHasInitialised && DT > KINDA_SMALL_NUMBER)
		{
			RawVel = (TargetLoc - PrevTargetPos) / DT;
		}

		FilteredVelocity = bHasInitialised
			? FilteredVelocity + (RawVel - FilteredVelocity) * (1.f - FMath::Exp(-VelocityFilterStrength * DT))
			: RawVel;

		FVector V = FilteredVelocity;
		V.Z = 0.f;
		if (V.SizeSquared() >= FMath::Square(VelocityThreshold))
		{
			LastGoodHeading = V.GetSafeNormal();
			return LastGoodHeading;
		}
		return FallbackHeading(Target);
	}

	FVector FallbackHeading(AActor* Target) const
	{
		if (!LastGoodHeading.IsNearlyZero()) return LastGoodHeading;
		FVector Fwd = Target->GetActorForwardVector();
		Fwd.Z = 0.f;
		const FVector N = Fwd.GetSafeNormal();
		return N.IsNearlyZero() ? FVector::ForwardVector : N;
	}

	FVector ResolveBankedUp(AActor* Target) const
	{
		const FVector ChassisUp = Target->GetActorUpVector();
		FVector Up = FMath::Lerp(FVector::UpVector, ChassisUp, FMath::Clamp(BankBlend, 0.f, 1.f)).GetSafeNormal();
		if (Up.IsNearlyZero()) return FVector::UpVector;

		const float CapDeg = FMath::Clamp(MaxTiltAngle, 0.f, 90.f);
		const float CosMax = FMath::Cos(FMath::DegreesToRadians(CapDeg));
		if (FVector::DotProduct(Up, FVector::UpVector) >= CosMax)
		{
			return Up;
		}

		const FVector Axis = FVector::CrossProduct(FVector::UpVector, Up);
		if (Axis.IsNearlyZero())
		{
			return FVector::UpVector;
		}
		return FVector::UpVector.RotateAngleAxis(CapDeg, Axis.GetSafeNormal());
	}
};
