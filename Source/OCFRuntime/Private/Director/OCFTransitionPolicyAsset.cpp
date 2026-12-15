// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "Director/OCFTransitionPolicyAsset.h"
#include "Core/OCFCameraClaim.h"
#include "Director/OCFDirectorAsset.h"

// ─────────────────────────────────────────────────────────────
// UOCFDirectorAsset (impl in this TU to avoid a dedicated .cpp)
// ─────────────────────────────────────────────────────────────

bool UOCFDirectorAsset::IsClaimActive(const UOCFCameraClaim* C) const
{
	if (!C) return false;
	if (!C->RequiredDirectorModeTag.IsValid()) return true;
	return ActiveShotModeTags.HasTag(C->RequiredDirectorModeTag);
}

// ─────────────────────────────────────────────────────────────
// UOCFTransitionPolicyAsset
// ─────────────────────────────────────────────────────────────

const FOCFTransitionRule* UOCFTransitionPolicyAsset::FindMatchingRule(
	const FGameplayTag& From,
	const FGameplayTag& To,
	int32* OutRuleIndex,
	EOCFTransitionRuleMatchTier* OutMatchTier) const
{
	const FOCFTransitionRule* Exact = nullptr;
	int32 ExactIndex = INDEX_NONE;
	const FOCFTransitionRule* Single = nullptr;
	int32 SingleIndex = INDEX_NONE;
	const FOCFTransitionRule* Double = nullptr;
	int32 DoubleIndex = INDEX_NONE;

	for (int32 Index = 0; Index < Rules.Num(); ++Index)
	{
		const FOCFTransitionRule& R = Rules[Index];
		const bool bFE = R.FromTag.IsValid() && R.FromTag == From;
		const bool bTE = R.ToTag.IsValid() && R.ToTag == To;
		const bool bFA = !R.FromTag.IsValid();
		const bool bTA = !R.ToTag.IsValid();

		if (bFE && bTE)
		{
			Exact = &R;
			ExactIndex = Index;
			break;
		}
		if ((bFE && bTA) || (bFA && bTE))
		{
			if (!Single)
			{
				Single = &R;
				SingleIndex = Index;
			}
		}
		if (bFA && bTA)
		{
			if (!Double)
			{
				Double = &R;
				DoubleIndex = Index;
			}
		}
	}

	if (Exact)
	{
		if (OutRuleIndex) *OutRuleIndex = ExactIndex;
		if (OutMatchTier) *OutMatchTier = EOCFTransitionRuleMatchTier::Exact;
		return Exact;
	}
	if (Single)
	{
		if (OutRuleIndex) *OutRuleIndex = SingleIndex;
		if (OutMatchTier) *OutMatchTier = EOCFTransitionRuleMatchTier::SingleWildcard;
		return Single;
	}
	if (Double)
	{
		if (OutRuleIndex) *OutRuleIndex = DoubleIndex;
		if (OutMatchTier) *OutMatchTier = EOCFTransitionRuleMatchTier::GlobalWildcard;
		return Double;
	}

	if (OutRuleIndex) *OutRuleIndex = INDEX_NONE;
	if (OutMatchTier) *OutMatchTier = EOCFTransitionRuleMatchTier::None;
	return nullptr;
}
