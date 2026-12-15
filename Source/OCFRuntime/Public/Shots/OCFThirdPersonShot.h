// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Core/OCFShot.h"
#include "Core/OCFSolverDataTraits.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/Controller.h"
#include "OCFThirdPersonShot.generated.h"

// ─────────────────────────────────────────────────────────────
// Player-controlled third-person orbit camera.
// ─────────────────────────────────────────────────────────────

UCLASS(BlueprintType, Blueprintable, HideDropdown, DisplayName = "Third Person Shot")
class OCFRUNTIME_API UOCFThirdPersonShot : public UOCFShot,
	public IOCFFollowTargetTrait,
	public IOCFControlRotationSourceTrait
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Target")
	TObjectPtr<AActor> FollowTarget = nullptr;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Target")
	FVector FollowOffset = FVector(0, 0, 60);

	// ── IOCFFollowTargetTrait ──

	virtual AActor* GetFollowTarget_Implementation() const override { return FollowTarget; }
	virtual FVector GetFollowOffset_Implementation() const override { return FollowOffset; }

	// ── IOCFControlRotationSourceTrait ──

	virtual FRotator GetControlRotation_Implementation() const override
	{
		if (APawn* P = Cast<APawn>(FollowTarget))
		{
			if (AController* C = P->GetController())
			{
				return C->GetControlRotation();
			}
		}
		return FRotator::ZeroRotator;
	}

};
