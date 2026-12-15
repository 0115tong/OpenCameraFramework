// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Core/OCFShot.h"
#include "Core/OCFSolverDataTraits.h"
#include "OCFSurveillanceShot.generated.h"

// ─────────────────────────────────────────────────────────────
// Fixed-position camera that tracks a moving target.
// RE surveillance cameras, CCTV-style.
// Pose: FixedWatchPoseSolver
// ─────────────────────────────────────────────────────────────

UCLASS(BlueprintType, Blueprintable, HideDropdown, DisplayName = "Surveillance Shot")
class OCFRUNTIME_API UOCFSurveillanceShot : public UOCFShot,
	public IOCFFixedTransformTrait,
	public IOCFLookAtTargetTrait
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Camera")
	FTransform CameraTransform;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Target")
	TObjectPtr<AActor> LookAtTarget = nullptr;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Target")
	FVector LookAtOffset = FVector(0, 0, 60);

	// ── IOCFFixedTransformTrait ──

	virtual FTransform GetFixedTransform_Implementation() const override { return CameraTransform; }

	// ── IOCFLookAtTargetTrait ──

	virtual AActor* GetLookAtTarget_Implementation() const override { return LookAtTarget; }
	virtual FVector GetLookAtOffset_Implementation() const override { return LookAtOffset; }

};
