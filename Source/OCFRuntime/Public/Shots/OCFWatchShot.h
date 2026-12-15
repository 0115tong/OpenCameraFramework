// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Core/OCFShot.h"
#include "Core/OCFSolverDataTraits.h"
#include "OCFWatchShot.generated.h"

// ─────────────────────────────────────────────────────────────
// Fixed/anchored camera that watches a target.
// RE surveillance, Nier 2D perspective switches.
// ─────────────────────────────────────────────────────────────

UCLASS(BlueprintType, Blueprintable, HideDropdown, DisplayName = "Watch Shot")
class OCFRUNTIME_API UOCFWatchShot : public UOCFShot,
	public IOCFFollowTargetTrait,
	public IOCFLookAtTargetTrait
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Anchor")
	TObjectPtr<AActor> CameraAnchor = nullptr;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Anchor")
	FVector AnchorOffset = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Target")
	TObjectPtr<AActor> LookAtTarget = nullptr;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Target")
	FVector LookAtOffset = FVector(0, 0, 60);

	// ── IOCFFollowTargetTrait (pose position source) ──

	virtual AActor* GetFollowTarget_Implementation() const override { return CameraAnchor; }
	virtual FVector GetFollowOffset_Implementation() const override { return AnchorOffset; }

	// ── IOCFLookAtTargetTrait ──

	virtual AActor* GetLookAtTarget_Implementation() const override { return LookAtTarget; }
	virtual FVector GetLookAtOffset_Implementation() const override { return LookAtOffset; }

};
