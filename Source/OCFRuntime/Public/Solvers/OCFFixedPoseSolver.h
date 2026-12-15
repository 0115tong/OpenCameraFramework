// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Core/OCFSolver.h"
#include "Core/OCFSolverDataTraits.h"
#include "Core/OCFShot.h"
#include "Solvers/OCFSolverMath.h"
#include "OCFFixedPoseSolver.generated.h"

// ─────────────────────────────────────────────────────────────
// Pose solver for FixedViewShot — completely static camera (RE fixed angles).
// Position and orientation both come from the authored transform; orientation
// optionally damped (default snap — a fixed view normally cuts hard).
// ─────────────────────────────────────────────────────────────

UCLASS(BlueprintType, EditInlineNew, DefaultToInstanced, DisplayName = "Fixed (Pose)")
class OCFRUNTIME_API UOCFFixedPoseSolver : public UOCFSolver
{
	GENERATED_BODY()

public:
	/** Orientation smoothing timescale (s). 0 = snap (default for a fixed view). Frame-rate-independent. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Fixed")
	float OrientationSmoothingTime = 0.f;

	UPROPERTY()
	FRotator DampedOrientation = FRotator::ZeroRotator;

	bool bHasInitialised = false;

	virtual EOCFStage GetStage_Implementation() const override { return EOCFStage::Pose; }

	virtual TArray<UClass*> GetRequiredTraits_Implementation() const override
	{
		return { UOCFFixedTransformTrait::StaticClass() };
	}

	virtual bool Evaluate_Implementation(UOCFShot* Shot, FOCFPipelineState& S, float DT) override
	{
		const FTransform T = IOCFFixedTransformTrait::Execute_GetFixedTransform(Shot);
		S.RawPosition = T.GetLocation();

		const FRotator Ideal = T.Rotator();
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
