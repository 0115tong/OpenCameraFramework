// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "EditorValidatorBase.h"
#include "OCFTransitionPolicyAssetValidator.generated.h"

// ─────────────────────────────────────────────────────────────
// L3 Save-time validator for UOCFTransitionPolicyAsset.
//
// Warning-only quality audit. It deliberately does NOT flag empty From/To tags:
// per the transition-policy matching rules (FindMatchingRule), an empty tag is the intentional ANY wildcard.
// It instead flags degenerate or duplicate normalized rules that can never take effect.
// ─────────────────────────────────────────────────────────────

UCLASS()
class OCFEDITOR_API UOCFTransitionPolicyAssetValidator : public UEditorValidatorBase
{
	GENERATED_BODY()

public:
	virtual bool CanValidateAsset_Implementation(const FAssetData& InAssetData, UObject* InObject,
		FDataValidationContext& InContext) const override;

	virtual EDataValidationResult ValidateLoadedAsset_Implementation(const FAssetData& InAssetData, UObject* InAsset,
		FDataValidationContext& Context) override;
};
