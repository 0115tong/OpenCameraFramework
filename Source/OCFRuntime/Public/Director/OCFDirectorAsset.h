// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "GameplayTagContainer.h"
#include "OCFDirectorAsset.generated.h"

class UOCFCameraClaim;

// ─────────────────────────────────────────────────────────────
// Director Asset
// ─────────────────────────────────────────────────────────────

UCLASS(BlueprintType)
class OCFRUNTIME_API UOCFDirectorAsset : public UDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Director")
	FGameplayTag DirectorModeTag;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Director")
	FGameplayTagContainer ActiveShotModeTags;

	bool IsClaimActive(const UOCFCameraClaim* C) const;
};
