// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Core/OCFShot.h"
#include "Core/OCFSolverDataTraits.h"
#include "OCFFixedViewShot.generated.h"

// ─────────────────────────────────────────────────────────────
// Completely static camera — fixed position and orientation.
// RE fixed camera angles, Nier 2D perspective switches.
// Pose: FixedPoseSolver
// ─────────────────────────────────────────────────────────────

UCLASS(BlueprintType, Blueprintable, HideDropdown, DisplayName = "Fixed View Shot")
class OCFRUNTIME_API UOCFFixedViewShot : public UOCFShot,
	public IOCFFixedTransformTrait
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Camera")
	FTransform CameraTransform;

	// ── IOCFFixedTransformTrait ──

	virtual FTransform GetFixedTransform_Implementation() const override { return CameraTransform; }

};
