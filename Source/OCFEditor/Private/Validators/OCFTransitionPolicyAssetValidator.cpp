// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "Validators/OCFTransitionPolicyAssetValidator.h"

#include "Director/OCFTransitionPolicyAsset.h"
#include "Core/OCFBlendTypes.h"
#include "Misc/DataValidation.h"

#define LOCTEXT_NAMESPACE "OCFTransitionPolicyValidator"

namespace
{
	// Normalize a rule's (From, To) into a dedup key. Empty/invalid tag → ANY
	// sentinel, exactly how FindMatchingRule treats it. Two rules with the same
	// normalized key occupy the same match priority slot, so only the first can
	// ever fire — later ones are dead.
	FString NormalizeRuleKey(const FOCFTransitionRule& R)
	{
		const FString From = R.FromTag.IsValid() ? R.FromTag.ToString() : TEXT("<ANY>");
		const FString To = R.ToTag.IsValid() ? R.ToTag.ToString() : TEXT("<ANY>");
		return From + TEXT("|") + To;
	}
}

bool UOCFTransitionPolicyAssetValidator::CanValidateAsset_Implementation(const FAssetData& /*InAssetData*/,
	UObject* InObject, FDataValidationContext& /*InContext*/) const
{
	return Cast<UOCFTransitionPolicyAsset>(InObject) != nullptr;
}

EDataValidationResult UOCFTransitionPolicyAssetValidator::ValidateLoadedAsset_Implementation(
	const FAssetData& /*InAssetData*/, UObject* InAsset, FDataValidationContext& /*Context*/)
{
	const UOCFTransitionPolicyAsset* Policy = Cast<UOCFTransitionPolicyAsset>(InAsset);
	if (!Policy)
	{
		return EDataValidationResult::NotValidated;
	}

	// Empty policy — does nothing; every transition falls back to the target Claim's BlendPolicy.
	if (Policy->Rules.Num() == 0)
	{
		AssetWarning(InAsset, LOCTEXT("EmptyRules",
			"TransitionPolicy has no rules — all transitions fall back to the target Claim's BlendPolicy."));
	}

	TSet<FString> SeenKeys;
	for (int32 i = 0; i < Policy->Rules.Num(); ++i)
	{
		const FOCFTransitionRule& R = Policy->Rules[i];

		// Degenerate blend: zero/negative duration without an explicit hard cut.
		if (R.BlendDuration <= 0.f && !R.bHardCut)
		{
			AssetWarning(InAsset, FText::Format(
				LOCTEXT("DegenerateDuration",
					"Rule #{0} has BlendDuration <= 0 but bHardCut is false — it will resolve to an instant cut without declaring intent."),
				FText::AsNumber(i)));
		}

		// Custom-curve endpoint strictness: FOCFPipelineState::Blend clamps eased alphas <= 0 /
		// >= 1 to exact endpoints, but a custom curve that does not pass through (0,0) / (1,1) makes the
		// FIRST / LAST mid frame jump away from the endpoint pose — an undeclared discontinuity the
		// producer-declared continuity model cannot see. Audit the authored curve's endpoints.
		if (R.BlendType == EOCFBlendType::Custom && R.CustomBlendCurve.GetRichCurveConst()->GetNumKeys() > 0)
		{
			const float CurveAtZero = R.CustomBlendCurve.GetRichCurveConst()->Eval(0.f);
			const float CurveAtOne = R.CustomBlendCurve.GetRichCurveConst()->Eval(1.f);
			if (!FMath::IsNearlyZero(CurveAtZero, 1.e-3f) || !FMath::IsNearlyEqual(CurveAtOne, 1.f, 1.e-3f))
			{
				AssetWarning(InAsset, FText::Format(
					LOCTEXT("CurveEndpoints",
						"Rule #{0} custom blend curve evaluates to {1} at t=0 and {2} at t=1 — a blend curve must pass through (0,0) and (1,1) or the transition jumps at its endpoints."),
					FText::AsNumber(i), FText::AsNumber(CurveAtZero), FText::AsNumber(CurveAtOne)));
			}
		}

		// Dead rule: same match-priority slot as an earlier rule (normalized key).
		const FString Key = NormalizeRuleKey(R);
		if (SeenKeys.Contains(Key))
		{
			AssetWarning(InAsset, FText::Format(
				LOCTEXT("DeadRule",
					"Rule #{0} duplicates the From/To match slot of an earlier rule and can never take effect (FindMatchingRule keeps only the first)."),
				FText::AsNumber(i)));
		}
		else
		{
			SeenKeys.Add(Key);
		}
	}

	// Warning-only validator: never fails, but must report a result.
	if (GetValidationResult() != EDataValidationResult::Invalid)
	{
		AssetPasses(InAsset);
	}
	return GetValidationResult();
}

#undef LOCTEXT_NAMESPACE
