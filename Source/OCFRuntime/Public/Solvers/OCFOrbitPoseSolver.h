// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Core/OCFSolver.h"
#include "Core/OCFSolverDataTraits.h"
#include "Core/OCFShot.h"
#include "Solvers/OCFSolverMath.h"
#include "OCFOrbitPoseSolver.generated.h"

// ─────────────────────────────────────────────────────────────
// Pose solver for ThirdPersonShot — rig-family coupled solve:
// the rig rotation is damped ONCE and that same rotation both derives RawPosition
// (pivot - arm) and IS RawOrientation. Position and orientation share one source,
// so the old two-stage same-input double-damping desync is unrepresentable.
// ─────────────────────────────────────────────────────────────

UCLASS(BlueprintType, EditInlineNew, DefaultToInstanced, DisplayName = "Orbit (Pose)")
class OCFRUNTIME_API UOCFOrbitPoseSolver : public UOCFSolver
{
	GENERATED_BODY()

public:
	// ── Arm geometry ──

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Orbit")
	float ArmLength = 400.f;

	/** Camera-relative offset applied at the pivot BEFORE the arm.
	 *  Typical use: over-the-shoulder shift (e.g., FVector(0, 60, 0)). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Orbit")
	FVector TargetOffset = FVector::ZeroVector;

	/** Camera-relative offset applied AFTER the arm. Fine-tune final camera position. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Orbit")
	FVector SocketOffset = FVector::ZeroVector;

	// ── Damping ──

	/** Pivot (character position) smoothing timescale (s). Default 0 = snap — do NOT default-enable:
	 *  pivot + rotation double-lag easily causes motion sickness. Frame-rate-independent. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Orbit|Damping")
	float PivotSmoothingTime = 0.f;

	/** Rig-rotation smoothing timescale (s) — drives the arm-swing trail. 0 = snap. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Orbit|Damping")
	float RotationSmoothingTime = 0.06f;

	// ── Internal cross-frame state (lives in solver, physically isolated from Pipeline State) ──

	UPROPERTY()
	FVector DampedPivot = FVector::ZeroVector;

	UPROPERTY()
	FQuat DampedRotation = FQuat::Identity;

	bool bHasInitialised = false;

	virtual EOCFStage GetStage_Implementation() const override { return EOCFStage::Pose; }

	virtual TArray<UClass*> GetRequiredTraits_Implementation() const override
	{
		return { UOCFFollowTargetTrait::StaticClass(), UOCFControlRotationSourceTrait::StaticClass() };
	}

	virtual bool Evaluate_Implementation(UOCFShot* Shot, FOCFPipelineState& S, float DT) override
	{
		AActor* Target = IOCFFollowTargetTrait::Execute_GetFollowTarget(Shot);
		if (!IsValid(Target)) return false;

		const FVector RawPivot = Target->GetActorLocation()
			+ IOCFFollowTargetTrait::Execute_GetFollowOffset(Shot);
		const FQuat RawRot = IOCFControlRotationSourceTrait::Execute_GetControlRotation(Shot).Quaternion();

		// ── Damp once: frame-rate-independent exp smoothing (position) + exp slerp (rotation);
		//    SmoothingTime <= 0 → snap. ──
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

		// ── One coupled solve: the SAME damped rotation derives position AND is the orientation ──
		const FVector Origin = DampedPivot + DampedRotation.RotateVector(TargetOffset);
		S.RawPosition = Origin
			+ DampedRotation.RotateVector(FVector(-ArmLength, 0, 0))
			+ DampedRotation.RotateVector(SocketOffset);
		S.RawOrientation = DampedRotation.Rotator();
		S.ReferenceUp = FVector::UpVector;   // rig up is WorldUp here; post-Pose SafeUp clamp
		return true;
	}

	virtual void ResetState_Implementation() override
	{
		DampedPivot = FVector::ZeroVector;
		DampedRotation = FQuat::Identity;
		bHasInitialised = false;
	}

	virtual void SerializeState(FArchive& Ar) override
	{
		Ar << DampedPivot;
		Ar << DampedRotation;
		OCFState::Ser(Ar, bHasInitialised);
	}
};
