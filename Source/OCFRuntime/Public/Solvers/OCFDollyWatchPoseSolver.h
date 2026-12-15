// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Components/SplineComponent.h"
#include "Core/OCFSolver.h"
#include "Core/OCFSolverDataTraits.h"
#include "Core/OCFShot.h"
#include "Solvers/OCFSolverMath.h"
#include "OCFDollyWatchPoseSolver.generated.h"

// ─────────────────────────────────────────────────────────────
// Pose solver for DollyWatchShot — rides a spline (position driven externally
// via the SplineSource trait) while tracking a target (look-at in the
// ReferenceUp frame, damped), focus published on the 'Reference' channel.
// ─────────────────────────────────────────────────────────────

UCLASS(BlueprintType, EditInlineNew, DefaultToInstanced, DisplayName = "Dolly Watch (Pose)")
class OCFRUNTIME_API UOCFDollyWatchPoseSolver : public UOCFSolver
{
	GENERATED_BODY()

public:
	/** Orientation smoothing timescale (s). 0 = snap. Frame-rate-independent. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DollyWatch")
	float OrientationSmoothingTime = 0.1f;

	UPROPERTY()
	FRotator DampedOrientation = FRotator::ZeroRotator;

	bool bHasInitialised = false;

	virtual EOCFStage GetStage_Implementation() const override { return EOCFStage::Pose; }

	virtual TArray<UClass*> GetRequiredTraits_Implementation() const override
	{
		return { UOCFSplineSourceTrait::StaticClass(), UOCFLookAtTargetTrait::StaticClass() };
	}

	virtual bool Evaluate_Implementation(UOCFShot* Shot, FOCFPipelineState& S, float DT) override
	{
		USplineComponent* Spline = IOCFSplineSourceTrait::Execute_GetSplineSource(Shot);
		AActor* LookAt = IOCFLookAtTargetTrait::Execute_GetLookAtTarget(Shot);
		if (!IsValid(Spline) || !IsValid(LookAt)) return false;

		const float Pos = IOCFSplineSourceTrait::Execute_GetSplinePosition(Shot);
		S.RawPosition = Spline->GetLocationAtDistanceAlongSpline(Pos, ESplineCoordinateSpace::World);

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
