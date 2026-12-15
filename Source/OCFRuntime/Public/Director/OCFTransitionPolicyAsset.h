// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "Core/OCFBlendTypes.h"
#include "OCFTransitionPolicyAsset.generated.h"

// ─────────────────────────────────────────────────────────────
// Transition Policy Asset
// ─────────────────────────────────────────────────────────────

UCLASS(BlueprintType)
class OCFRUNTIME_API UOCFTransitionPolicyAsset : public UDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Transition Rules")
	TArray<FOCFTransitionRule> Rules;

	const FOCFTransitionRule* FindMatchingRule(
		const FGameplayTag& From,
		const FGameplayTag& To,
		int32* OutRuleIndex = nullptr,
		EOCFTransitionRuleMatchTier* OutMatchTier = nullptr) const;
};
