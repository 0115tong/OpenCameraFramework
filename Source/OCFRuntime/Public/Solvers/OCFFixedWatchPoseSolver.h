// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Core/OCFSolver.h"
#include "Core/OCFSolverDataTraits.h"
#include "Core/OCFShot.h"
#include "Solvers/OCFSolverMath.h"
#include "OCFFixedWatchPoseSolver.generated.h"

// ─────────────────────────────────────────────────────────────
// Pose solver for SurveillanceShot — CCTV-style: authored fixed position,
// orientation tracks a moving target (look-at in the ReferenceUp frame,
// damped), focus published on the 'Reference' channel.
// ─────────────────────────────────────────────────────────────

UCLASS(BlueprintType, EditInlineNew, DefaultToInstanced, DisplayName = "Fixed Watch (Pose)")
class OCFRUNTIME_API UOCFFixedWatchPoseSolver : public UOCFSolver
{
	GENERATED_BODY()

public:
	/** Orientation smoothing timescale (s). 0 = snap. Frame-rate-independent. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "FixedWatch")
	float OrientationSmoothingTime = 0.1f;

	UPROPERTY()
	FRotator DampedOrientation = FRotator::ZeroRotator;

	bool bHasInitialised = false;

	virtual EOCFStage GetStage_Implementation() const override { return EOCFStage::Pose; }

	virtual TArray<UClass*> GetRequiredTraits_Implementation() const override
	{
		return { UOCFFixedTransformTrait::StaticClass(), UOCFLookAtTargetTrait::StaticClass() };
	}

	virtual bool Evaluate_Implementation(UOCFShot* Shot, FOCFPipelineState& S, float DT) override
	{
		AActor* LookAt = IOCFLookAtTargetTrait::Execute_GetLookAtTarget(Shot);
		if (!IsValid(LookAt)) return false;

		S.RawPosition = IOCFFixedTransformTrait::Execute_GetFixedTransform(Shot).GetLocation();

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
		DampedOrientation = FRotator::ZeroRotator;
		bHasInitialised = false;
	}

	virtual void SerializeState(FArchive& Ar) override
	{
		Ar << DampedOrientation;
		OCFState::Ser(Ar, bHasInitialised);
	}
};
