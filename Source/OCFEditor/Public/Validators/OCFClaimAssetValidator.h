// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "EditorValidatorBase.h"
#include "OCFClaimAssetValidator.generated.h"

// ─────────────────────────────────────────────────────────────
// L3 save-time validator for Claim configurations. Validates every authored Claim
// a Blueprint asset carries: a Claim-component Blueprint subclass (its CDO), or an Actor Blueprint
// whose CDO / SimpleConstructionScript hosts Claim component templates. Maps the shared
// FOCFValidationIssue stream (OCFClaimValidation) exactly like the Shot validator: Error →
// AssetFails (blocks save); Warning / Info → AssetWarning.
// ─────────────────────────────────────────────────────────────

UCLASS()
class OCFEDITOR_API UOCFClaimAssetValidator : public UEditorValidatorBase
{
	GENERATED_BODY()

public:
	virtual bool CanValidateAsset_Implementation(const FAssetData& InAssetData, UObject* InObject,
		FDataValidationContext& InContext) const override;

	virtual EDataValidationResult ValidateLoadedAsset_Implementation(const FAssetData& InAssetData, UObject* InAsset,
		FDataValidationContext& Context) override;
};
