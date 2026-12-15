// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "Validators/OCFClaimAssetValidator.h"
#include "Validation/OCFClaimValidation.h"

#include "Core/OCFCameraClaim.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "GameFramework/Actor.h"
#include "Misc/DataValidation.h"

namespace
{
	// Every authored Claim the object carries: a direct Claim instance, a Claim-component Blueprint
	// (CDO), or an Actor Blueprint's native CDO components + SCS component templates.
	void CollectClaimsToValidate(UObject* InObject, TArray<const UOCFCameraClaim*>& OutClaims)
	{
		if (const UOCFCameraClaim* Direct = Cast<UOCFCameraClaim>(InObject))
		{
			OutClaims.Add(Direct);
			return;
		}

		const UBlueprint* BP = Cast<UBlueprint>(InObject);
		if (!BP || !BP->GeneratedClass)
		{
			return;
		}

		if (BP->GeneratedClass->IsChildOf(UOCFCameraClaim::StaticClass()))
		{
			OutClaims.Add(Cast<UOCFCameraClaim>(BP->GeneratedClass->GetDefaultObject()));
			return;
		}

		if (BP->GeneratedClass->IsChildOf(AActor::StaticClass()))
		{
			if (const AActor* CDO = Cast<AActor>(BP->GeneratedClass->GetDefaultObject()))
			{
				TInlineComponentArray<UOCFCameraClaim*> NativeClaims;
				CDO->GetComponents(NativeClaims);
				OutClaims.Append(NativeClaims);
			}
			if (const UBlueprintGeneratedClass* BPGC = Cast<UBlueprintGeneratedClass>(BP->GeneratedClass))
			{
				if (BPGC->SimpleConstructionScript)
				{
					for (const USCS_Node* Node : BPGC->SimpleConstructionScript->GetAllNodes())
					{
						if (const UOCFCameraClaim* Template = Node ? Cast<UOCFCameraClaim>(Node->ComponentTemplate) : nullptr)
						{
							OutClaims.Add(Template);
						}
					}
				}
			}
		}
	}
}

bool UOCFClaimAssetValidator::CanValidateAsset_Implementation(const FAssetData& /*InAssetData*/, UObject* InObject,
	FDataValidationContext& /*InContext*/) const
{
	TArray<const UOCFCameraClaim*> Claims;
	CollectClaimsToValidate(InObject, Claims);
	return Claims.Num() > 0;
}

EDataValidationResult UOCFClaimAssetValidator::ValidateLoadedAsset_Implementation(const FAssetData& /*InAssetData*/,
	UObject* InAsset, FDataValidationContext& /*Context*/)
{
	TArray<const UOCFCameraClaim*> Claims;
	CollectClaimsToValidate(InAsset, Claims);
	if (Claims.Num() == 0)
	{
		return EDataValidationResult::NotValidated;
	}

	for (const UOCFCameraClaim* Claim : Claims)
	{
		TArray<FOCFValidationIssue> Issues;
		OCFClaimValidation::GatherClaimIssues(Claim, Issues);

		for (const FOCFValidationIssue& Issue : Issues)
		{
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
	}

	// AssetWarning never sets the result; without this the native path ensures.
	// AssetPasses ensures if already Invalid, so guard on it.
	if (GetValidationResult() != EDataValidationResult::Invalid)
	{
		AssetPasses(InAsset);
	}
	return GetValidationResult();
}
