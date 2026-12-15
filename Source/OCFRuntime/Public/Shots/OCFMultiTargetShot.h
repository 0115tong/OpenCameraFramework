// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Core/OCFShot.h"
#include "Core/OCFSolverDataTraits.h"
#include "OCFMultiTargetShot.generated.h"

// ─────────────────────────────────────────────────────────────
// Follow camera that frames multiple targets.
// Boss arenas, multiplayer event cameras.
// Pose: GroupFramingPoseSolver
// ─────────────────────────────────────────────────────────────

UCLASS(BlueprintType, Blueprintable, HideDropdown, DisplayName = "Multi-Target Shot")
class OCFRUNTIME_API UOCFMultiTargetShot : public UOCFShot,
	public IOCFFollowTargetTrait,
	public IOCFTargetGroupTrait
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Follow")
	TObjectPtr<AActor> FollowTarget = nullptr;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Follow")
	FVector FollowOffset = FVector(0, 0, 100);

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Targets")
	TArray<TObjectPtr<AActor>> Targets;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Targets")
	TArray<float> Weights;

	// ── IOCFFollowTargetTrait ──

	virtual AActor* GetFollowTarget_Implementation() const override { return FollowTarget; }
	virtual FVector GetFollowOffset_Implementation() const override { return FollowOffset; }

	// ── IOCFTargetGroupTrait ──

	virtual TArray<AActor*> GetTargetGroup_Implementation() const override
	{
		TArray<AActor*> Result;
		for (const TObjectPtr<AActor>& T : Targets)
		{
			Result.Add(T.Get());
		}
		return Result;
	}

	virtual TArray<float> GetTargetWeights_Implementation() const override { return Weights; }

};
