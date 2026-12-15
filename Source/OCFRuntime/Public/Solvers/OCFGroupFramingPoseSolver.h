// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Core/OCFSolver.h"
#include "Core/OCFSolverDataTraits.h"
#include "Core/OCFShot.h"
#include "Solvers/OCFSolverMath.h"
#include "OCFGroupFramingPoseSolver.generated.h"

// ─────────────────────────────────────────────────────────────
// Pose solver for MultiTargetShot — follows an anchor and frames a weighted
// group of targets (Cinemachine GroupFraming isomorph, ZoomOnly).
//
// Position: follow anchor + damping. Orientation: look at the weighted centroid
// (in the ReferenceUp frame), damped; centroid published as ReferenceLookAt.
// FOV (ZoomOnly): widens/narrows S.FOV so the whole group fits the frame,
// WITHOUT moving the camera — dolly variants would be a different Pose solver.
// ─────────────────────────────────────────────────────────────

UCLASS(BlueprintType, EditInlineNew, DefaultToInstanced, DisplayName = "Group Framing (Pose)")
class OCFRUNTIME_API UOCFGroupFramingPoseSolver : public UOCFSolver
{
	GENERATED_BODY()

public:
	/** Position smoothing timescale (s). 0 = snap. Frame-rate-independent. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "GroupFraming")
	float PositionSmoothingTime = 0.08f;

	/** Orientation smoothing timescale (s) toward the look-at-centroid. 0 = snap. Frame-rate-independent. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "GroupFraming")
	float OrientationSmoothingTime = 0.1f;

	// ── FOV framing (ZoomOnly) ──

	/** Fraction of the frame the group should fill (0-1). Smaller = more margin / more zoomed out. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "GroupFraming|Framing", Meta = (ClampMin = "0.01", ClampMax = "1.0"))
	float FramingSize = 0.7f;

	/** Assumed radius (cm) used for EVERY target when framing. This is a single uniform assumption,
	 *  NOT a per-target precise radius (no per-target trait read, no actor-bounds inspection). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "GroupFraming|Framing")
	float AssumedTargetRadius = 50.f;

	/** Aspect ratio (width/height) used for the two-axis fit. NOTE: this is a framing-calculation
	 *  ASSUMPTION, NOT the real viewport aspect. With a window that differs from this, the on-screen
	 *  framing will differ. Future: inject the real aspect from the camera/viewport. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "GroupFraming|Framing")
	float AspectRatio = 16.f / 9.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "GroupFraming|Framing", Meta = (ClampMin = "1.0", ClampMax = "170.0"))
	float MinFOV = 20.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "GroupFraming|Framing", Meta = (ClampMin = "1.0", ClampMax = "170.0"))
	float MaxFOV = 110.f;

	/** FOV smoothing timescale (s). <= 0 → snap. Frame-rate-independent. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "GroupFraming|Framing")
	float FOVSmoothingTime = 0.2f;

	// ── Internal cross-frame state ──

	UPROPERTY()
	FVector DampedPosition = FVector::ZeroVector;

	UPROPERTY()
	FRotator DampedOrientation = FRotator::ZeroRotator;

	float DampedFOV = 90.f;
	bool bHasInitialised = false;   // position/orientation caches primed
	bool bHasFOVInit = false;       // FOV cache primed (first valid fit)

	// Targets at or behind this view-space depth (cm) are excluded from the FOV fit.
	// They still count toward the centroid / orientation.
	static constexpr float MinFitDepth = 1.f;

	virtual EOCFStage GetStage_Implementation() const override { return EOCFStage::Pose; }

	virtual TArray<UClass*> GetRequiredTraits_Implementation() const override
	{
		return { UOCFFollowTargetTrait::StaticClass(), UOCFTargetGroupTrait::StaticClass() };
	}

	virtual bool Evaluate_Implementation(UOCFShot* Shot, FOCFPipelineState& S, float DT) override
	{
		AActor* Follow = IOCFFollowTargetTrait::Execute_GetFollowTarget(Shot);
		if (!IsValid(Follow)) return false;

		const TArray<AActor*> Targets = IOCFTargetGroupTrait::Execute_GetTargetGroup(Shot);
		const TArray<float> Weights = IOCFTargetGroupTrait::Execute_GetTargetWeights(Shot);

		FVector Centroid;
		if (!UOCFSolverMath::WeightedCentroid(Targets, Weights, Centroid)) return false;

		// ── 1) Position: follow anchor + damping ──
		const FVector IdealPos = Follow->GetActorLocation()
			+ IOCFFollowTargetTrait::Execute_GetFollowOffset(Shot);
		if (!bHasInitialised) { DampedPosition = IdealPos; }
		else { FMath::ExponentialSmoothingApprox(DampedPosition, IdealPos, DT, PositionSmoothingTime); }
		S.RawPosition = DampedPosition;

		// ── 2) Orientation: look at centroid from the solved position, publish focus ──
		S.ReferenceLookAt = { true, Centroid };
		const FRotator Ideal = UOCFSolverMath::SolveLookAtOrientation(S.RawPosition, Centroid, S.ReferenceUp);
		if (!bHasInitialised) { DampedOrientation = Ideal; bHasInitialised = true; }
		else { DampedOrientation = UOCFSolverMath::ExpSlerpRotator(DampedOrientation, Ideal, DT, OrientationSmoothingTime); }
		S.RawOrientation = DampedOrientation;

		// ── 3) FOV (ZoomOnly): fit the group's angular extent into the frame ──
		const FTransform CamXf(DampedOrientation, S.RawPosition);
		float IdealFOV = 0.f;
		if (UOCFSolverMath::FitGroupFOV(Targets, CamXf, AssumedTargetRadius, AspectRatio,
			FramingSize, MinFOV, MaxFOV, MinFitDepth, IdealFOV))
		{
			if (!bHasFOVInit) { DampedFOV = IdealFOV; bHasFOVInit = true; }   // first valid fit → snap
			else { FMath::ExponentialSmoothingApprox(DampedFOV, IdealFOV, DT, FOVSmoothingTime); }
			S.FOV = DampedFOV;
		}
		else if (bHasFOVInit)
		{
			S.FOV = DampedFOV;   // no fittable target → hold last good (never blow up to a behind-target FOV)
		}
		// else: never had a valid fit → leave the incoming S.FOV (Shot config initial) untouched.

		return true;
	}

	virtual void ResetState_Implementation() override
	{
		DampedPosition = FVector::ZeroVector;
		DampedOrientation = FRotator::ZeroRotator;
		DampedFOV = 90.f;
		bHasInitialised = false;
		bHasFOVInit = false;
	}

	virtual void SerializeState(FArchive& Ar) override
	{
		Ar << DampedPosition;
		Ar << DampedOrientation;
		Ar << DampedFOV;
		OCFState::Ser(Ar, bHasInitialised);
		OCFState::Ser(Ar, bHasFOVInit);
	}
};
