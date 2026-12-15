// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "Validators/OCFShotAssetValidator.h"
#include "Validation/OCFShotValidation.h"

#include "Core/OCFShot.h"
#include "Engine/Blueprint.h"
#include "Misc/DataValidation.h"

namespace
{
	// Resolve the UOCFShot to validate: a direct instance, or a Blueprint asset
	// whose generated class derives from UOCFShot (validate its CDO — solver slots
	// and defaults live there).
	const UOCFShot* ResolveShotCDO(UObject* InObject)
	{
		if (const UOCFShot* Shot = Cast<UOCFShot>(InObject))
		{
			return Shot;
		}
		if (const UBlueprint* BP = Cast<UBlueprint>(InObject))
		{
			if (BP->GeneratedClass && BP->GeneratedClass->IsChildOf(UOCFShot::StaticClass()))
			{
				return Cast<UOCFShot>(BP->GeneratedClass->GetDefaultObject());
			}
		}
		return nullptr;
	}
}

bool UOCFShotAssetValidator::CanValidateAsset_Implementation(const FAssetData& /*InAssetData*/, UObject* InObject,
	FDataValidationContext& /*InContext*/) const
{
	return ResolveShotCDO(InObject) != nullptr;
}

EDataValidationResult UOCFShotAssetValidator::ValidateLoadedAsset_Implementation(const FAssetData& /*InAssetData*/,
	UObject* InAsset, FDataValidationContext& /*Context*/)
{
	const UOCFShot* Shot = ResolveShotCDO(InAsset);
	if (!Shot)
	{
		return EDataValidationResult::NotValidated;
	}

	TArray<FOCFValidationIssue> Issues;
	OCFShotValidation::GatherShotIssues(Shot, Issues);

	for (const FOCFValidationIssue& Issue : Issues)
	{
		// InlineOnly issues are L2 Details hints; save-time validation ignores them
		// so they never trigger the engine's "Validation failed when saving" notice.
		if (Issue.Scope == EOCFValidationScope::InlineOnly)
		{
			continue;
		}

		if (Issue.Severity == EOCFValidationSeverity::Error)
		{
			AssetFails(InAsset, Issue.Message);
		}
		else
		{
			AssetWarning(InAsset, Issue.Message);
		}
	}

	// AssetWarning never sets the result; without this the native path ensures.
	// AssetPasses ensures if already Invalid, so guard on it.
	if (GetValidationResult() != EDataValidationResult::Invalid)
	{
		AssetPasses(InAsset);
	}
	return GetValidationResult();
}
