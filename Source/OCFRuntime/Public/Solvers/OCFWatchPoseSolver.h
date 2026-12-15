// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Core/OCFSolver.h"
#include "Core/OCFSolverDataTraits.h"
#include "Core/OCFShot.h"
#include "Solvers/OCFSolverMath.h"
#include "OCFWatchPoseSolver.generated.h"

// ─────────────────────────────────────────────────────────────
// Pose solver for WatchShot — watch-family coupled solve:
// position and orientation are independent, so the solver naturally solves
// position first (follow + damping) and then looks at the target FROM the
// solved position (in the ReferenceUp frame), publishing the focus on the
// 'Reference' channel.
// ─────────────────────────────────────────────────────────────

UCLASS(BlueprintType, EditInlineNew, DefaultToInstanced, DisplayName = "Watch (Pose)")
class OCFRUNTIME_API UOCFWatchPoseSolver : public UOCFSolver
{
	GENERATED_BODY()

public:
	/** Position smoothing timescale (s). 0 = snap. Frame-rate-independent. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Watch")
	float PositionSmoothingTime = 0.08f;

	/** Orientation smoothing timescale (s). 0 = snap. Frame-rate-independent. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Watch")
	float OrientationSmoothingTime = 0.1f;

	UPROPERTY()
	FVector DampedPosition = FVector::ZeroVector;

	UPROPERTY()
	FRotator DampedOrientation = FRotator::ZeroRotator;

	bool bHasInitialised = false;

	virtual EOCFStage GetStage_Implementation() const override { return EOCFStage::Pose; }

	virtual TArray<UClass*> GetRequiredTraits_Implementation() const override
	{
		return { UOCFFollowTargetTrait::StaticClass(), UOCFLookAtTargetTrait::StaticClass() };
	}

	virtual bool Evaluate_Implementation(UOCFShot* Shot, FOCFPipelineState& S, float DT) override
	{
		AActor* Follow = IOCFFollowTargetTrait::Execute_GetFollowTarget(Shot);
		AActor* LookAt = IOCFLookAtTargetTrait::Execute_GetLookAtTarget(Shot);
		if (!IsValid(Follow) || !IsValid(LookAt)) return false;

		// ── 1) Position: follow + damping ──
		const FVector IdealPos = Follow->GetActorLocation()
			+ IOCFFollowTargetTrait::Execute_GetFollowOffset(Shot);
		if (!bHasInitialised) { DampedPosition = IdealPos; }
		else { FMath::ExponentialSmoothingApprox(DampedPosition, IdealPos, DT, PositionSmoothingTime); }
		S.RawPosition = DampedPosition;

		// ── 2) Orientation: look-at from the solved position (in the up frame), publish focus ──
		const FVector FocusPt = LookAt->GetActorLocation()
			+ IOCFLookAtTargetTrait::Execute_GetLookAtOffset(Shot);
		S.ReferenceLookAt = { true, FocusPt };
		const FRotator Ideal = UOCFSolverMath::SolveLookAtOrientation(S.RawPosition, FocusPt, S.ReferenceUp);
		if (!bHasInitialised) { DampedOrientation = Ideal; bHasInitialised = true; }
		else { DampedOrientation = UOCFSolverMath::ExpSlerpRotator(DampedOrientation, Ideal, DT, OrientationSmoothingTime); }
		S.RawOrientation = DampedOrientation;
		return true;
	}

	virtual void ResetState_Implementation() override
	{
		DampedPosition = FVector::ZeroVector;
		DampedOrientation = FRotator::ZeroRotator;
		bHasInitialised = false;
	}

	virtual void SerializeState(FArchive& Ar) override
	{
		Ar << DampedPosition;
		Ar << DampedOrientation;
		OCFState::Ser(Ar, bHasInitialised);
	}
};
