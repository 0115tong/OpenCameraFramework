// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Core/OCFSolver.h"
#include "Core/OCFSolverDataTraits.h"
#include "Core/OCFShot.h"
#include "Solvers/OCFSolverMath.h"
#include "OCFVehicleChasePoseSolver.generated.h"

// ─────────────────────────────────────────────────────────────
// Pose solver for VehicleChaseShot — speed-driven chase camera, rig-family
// coupled solve: ONE damped heading-derived rotation both places the camera
// behind the direction of travel AND is the camera orientation (no free look).
//
// Standalone solver — NOT an OrbitPose branch (Solvers are not built for reuse): heading
// resolution + banking are vehicle-specific and tuned independently.
//   1. Orientation source = computed *heading* (direction of travel), not ControlRotation.
//   2. Published up = chassis-attitude *banking* up, not hardcoded WorldUp.
//
// Gravity is LOCKED to world Z (UE physics is world-Z bound: Chaos world gravity is a Z-scalar;
// Chaos vehicles bind to it). Banking here is COSMETIC ONLY — the camera leans with the chassis on
// slopes / cornering, but physics gravity stays world Z. `BankBlend` caps how far the up leaves
// WorldUp; `MaxTiltAngle` hard-clamps it. OCF does not model custom-gravity / planet-surface up.
// ─────────────────────────────────────────────────────────────

UCLASS(BlueprintType, EditInlineNew, DefaultToInstanced, DisplayName = "Vehicle Chase (Pose)")
class OCFRUNTIME_API UOCFVehicleChasePoseSolver : public UOCFSolver
{
	GENERATED_BODY()

public:
	// ── Heading ──

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "VehicleChase|Heading")
	EOCFVehicleHeadingSource HeadingSource = EOCFVehicleHeadingSource::Velocity;

	/** Exponential smoothing rate for the target velocity vector before deriving heading.
	 *  Raw velocity is noisy → heading jitters without this. Higher = snappier, lower = smoother. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "VehicleChase|Heading")
	float VelocityFilterStrength = 6.f;

	// ── Arm geometry ──

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "VehicleChase")
	float ArmLength = 600.f;

	/** Camera-relative offset applied at the pivot BEFORE the arm. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "VehicleChase")
	FVector TargetOffset = FVector::ZeroVector;

	/** Camera-relative offset applied AFTER the arm. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "VehicleChase")
	FVector SocketOffset = FVector::ZeroVector;

	/** Fixed downward chase elevation (deg). Heading gives yaw; this gives the look-down pitch.
	 *  Positive = camera looks down at the vehicle. (Heading carries no pitch on flat travel.) */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "VehicleChase")
	float PitchAngle = 10.f;

	// ── Damping ──

	/** Pivot (vehicle position) smoothing timescale (s). 0 = snap. Frame-rate-independent. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "VehicleChase|Damping")
	float PivotSmoothingTime = 0.08f;

	/** Heading-rotation smoothing timescale (s) — arm-swing trail on turns. 0 = snap. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "VehicleChase|Damping")
	float RotationSmoothingTime = 0.12f;

	// ── Banking (chassis-attitude visual tilt; physics stays world-Z — gravity locked) ──

	/** Blends the published up from WorldUp (0 = stable) toward chassis up (1 = full lean). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "VehicleChase|Banking", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float BankBlend = 0.f;

	/** Hard cap (deg) on how far the banked up may tilt away from WorldUp. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "VehicleChase|Banking", meta = (ClampMin = "0.0", ClampMax = "90.0"))
	float MaxTiltAngle = 30.f;

	// ── Internal cross-frame state (lives in solver, isolated from Pipeline State) ──

	UPROPERTY()
	FVector DampedPivot = FVector::ZeroVector;

	UPROPERTY()
	FVector FilteredVelocity = FVector::ZeroVector;

	UPROPERTY()
	FVector PrevTargetPos = FVector::ZeroVector;

	UPROPERTY()
	FVector LastGoodHeading = FVector::ZeroVector;

	FQuat DampedRotation = FQuat::Identity;
	bool bHasInitialised = false;

	// Below this horizontal speed (cm/s) a velocity sample is treated as unreliable / stationary.
	static constexpr float VelocityThreshold = 5.f;

	virtual EOCFStage GetStage_Implementation() const override { return EOCFStage::Pose; }

	virtual TArray<UClass*> GetRequiredTraits_Implementation() const override
	{
		// Heading + chassis attitude are read directly off the Follow target Actor
		// (GetVelocity / GetActorForwardVector / GetActorUpVector) — no extra Trait.
		return { UOCFFollowTargetTrait::StaticClass() };
	}

	virtual bool Evaluate_Implementation(UOCFShot* Shot, FOCFPipelineState& S, float DT) override
	{
		AActor* Target = IOCFFollowTargetTrait::Execute_GetFollowTarget(Shot);
		if (!IsValid(Target)) return false;

		const FVector TargetLoc = Target->GetActorLocation();
		const FVector RawPivot = TargetLoc + IOCFFollowTargetTrait::Execute_GetFollowOffset(Shot);

		const FVector Heading  = ResolveHeading(Target, TargetLoc, DT);
		const FVector BankedUp = ResolveBankedUp(Target);

		// Compose the rig rotation: yaw+roll from heading & banked up, plus a fixed look-down pitch.
		const FQuat YawRoll = FRotationMatrix::MakeFromXZ(Heading, BankedUp).ToQuat();
		const FQuat RawRot  = YawRoll * FRotator(-PitchAngle, 0.f, 0.f).Quaternion();

		// Damp once: frame-rate-independent exp smoothing (position) + exp slerp (rotation);
		// SmoothingTime <= 0 → snap.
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

		// One coupled solve: the SAME damped rotation places the camera behind the heading
		// AND is the camera orientation.
		const FVector Origin = DampedPivot + DampedRotation.RotateVector(TargetOffset);
		S.RawPosition = Origin
			+ DampedRotation.RotateVector(FVector(-ArmLength, 0, 0))
			+ DampedRotation.RotateVector(SocketOffset);
		S.RawOrientation = DampedRotation.Rotator();
		S.ReferenceUp = BankedUp;   // banked up published for blend; post-Pose SafeUp clamp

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
		bHasInitialised = false;
	}

	virtual void SerializeState(FArchive& Ar) override
	{
		Ar << DampedPivot;
		Ar << DampedRotation;
		Ar << FilteredVelocity;
		Ar << PrevTargetPos;
		Ar << LastGoodHeading;
		OCFState::Ser(Ar, bHasInitialised);
	}

private:
	// Heading resolution with the Velocity → PositionDelta → last-good fallback chain.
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

		// Velocity mode. GetVelocity() is zero for SetActorLocation-moved actors (no MovementComponent
		// / physics) → fall back to frame-to-frame PositionDelta.
		FVector RawVel = Target->GetVelocity();
		if (RawVel.SizeSquared() < FMath::Square(VelocityThreshold) && bHasInitialised && DT > KINDA_SMALL_NUMBER)
		{
			RawVel = (TargetLoc - PrevTargetPos) / DT;
		}

		// Velocity filter: exponential (frame-rate-independent) smoothing of the velocity vector.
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

	// Stationary / unreliable → keep the last good heading; first frame → target forward.
	FVector FallbackHeading(AActor* Target) const
	{
		if (!LastGoodHeading.IsNearlyZero()) return LastGoodHeading;
		FVector Fwd = Target->GetActorForwardVector();
		Fwd.Z = 0.f;
		const FVector N = Fwd.GetSafeNormal();
		return N.IsNearlyZero() ? FVector::ForwardVector : N;
	}

	// Chassis-attitude banked up, clamped to MaxTiltAngle away from WorldUp.
	FVector ResolveBankedUp(AActor* Target) const
	{
		const FVector ChassisUp = Target->GetActorUpVector();
		FVector Up = FMath::Lerp(FVector::UpVector, ChassisUp, FMath::Clamp(BankBlend, 0.f, 1.f)).GetSafeNormal();
		if (Up.IsNearlyZero()) return FVector::UpVector;

		const float CapDeg = FMath::Clamp(MaxTiltAngle, 0.f, 90.f);
		const float CosMax = FMath::Cos(FMath::DegreesToRadians(CapDeg));
		if (FVector::DotProduct(Up, FVector::UpVector) >= CosMax)
		{
			return Up;   // within the tilt cap (also the Up ≈ +WorldUp case) — post-Pose SafeUp clamps again.
		}

		// Over the cap → tilt WorldUp toward Up by exactly CapDeg around their common-perpendicular axis.
		// When Up ≈ -WorldUp (inverted chassis) the axis degenerates (Cross ≈ 0 — no meaningful lean
		// direction); hard-clamp to WorldUp so an inverted chassis never yields an inverted / un-clamped up.
		const FVector Axis = FVector::CrossProduct(FVector::UpVector, Up);
		if (Axis.IsNearlyZero())
		{
			return FVector::UpVector;
		}
		return FVector::UpVector.RotateAngleAxis(CapDeg, Axis.GetSafeNormal());
	}
};
