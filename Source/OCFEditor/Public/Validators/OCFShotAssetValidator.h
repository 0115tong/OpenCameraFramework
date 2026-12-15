// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "EditorValidatorBase.h"
#include "OCFShotAssetValidator.generated.h"

// ─────────────────────────────────────────────────────────────
// L3 Save-time validator for UOCFShot assets (and BP subclasses).
//
// Maps the shared FOCFValidationIssue stream (OCFShotValidation) onto the
// UEditorValidatorBase result: Error → AssetFails (blocks save); Warning / Info
// → AssetWarning (non-blocking). Auto-collected by UEditorValidatorSubsystem.
// ─────────────────────────────────────────────────────────────

UCLASS()
class OCFEDITOR_API UOCFShotAssetValidator : public UEditorValidatorBase
{
	GENERATED_BODY()

public:
	virtual bool CanValidateAsset_Implementation(const FAssetData& InAssetData, UObject* InObject,
		FDataValidationContext& InContext) const override;

	virtual EDataValidationResult ValidateLoadedAsset_Implementation(const FAssetData& InAssetData, UObject* InAsset,
		FDataValidationContext& Context) override;
};
