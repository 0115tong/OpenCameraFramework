// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Core/OCFShot.h"
#include "Core/OCFSolverDataTraits.h"
#include "Components/SplineComponent.h"
#include "OCFDollyWatchShot.generated.h"

// ─────────────────────────────────────────────────────────────
// Dolly camera that rides a spline while tracking a target.
// Cinematic rail shots, cutscene dollies.
// Pose: DollyWatchPoseSolver
// SplinePosition driven externally (Timeline, Blueprint, Extension).
// ─────────────────────────────────────────────────────────────

UCLASS(BlueprintType, Blueprintable, HideDropdown, DisplayName = "Dolly Watch Shot")
class OCFRUNTIME_API UOCFDollyWatchShot : public UOCFShot,
	public IOCFSplineSourceTrait,
	public IOCFLookAtTargetTrait
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Spline")
	TObjectPtr<AActor> SplineActor = nullptr;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Spline")
	float SplinePosition = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Target")
	TObjectPtr<AActor> LookAtTarget = nullptr;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Target")
	FVector LookAtOffset = FVector(0, 0, 60);

	// ── IOCFSplineSourceTrait ──

	virtual USplineComponent* GetSplineSource_Implementation() const override
	{
		return SplineActor ? SplineActor->FindComponentByClass<USplineComponent>() : nullptr;
	}

	virtual float GetSplinePosition_Implementation() const override { return SplinePosition; }

	// ── IOCFLookAtTargetTrait ──

	virtual AActor* GetLookAtTarget_Implementation() const override { return LookAtTarget; }
	virtual FVector GetLookAtOffset_Implementation() const override { return LookAtOffset; }

};
