// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "Misc/AutomationTest.h"

#include "Core/OCFBlendTypes.h"
#include "Director/OCFTransitionPolicyAsset.h"
#include "OCFSyntheticTags.h"

#if WITH_DEV_AUTOMATION_TESTS

// Validator-side coverage (duplicate rules, curve endpoint audit) lives in
// OCFEditorTests/OCFTransitionPolicyValidatorTests.cpp.

namespace
{
	FOCFTransitionRule MakeRule(const FGameplayTag& From, const FGameplayTag& To, float Duration = 1.f)
	{
		FOCFTransitionRule R;
		R.FromTag = From;
		R.ToTag = To;
		R.BlendDuration = Duration;
		return R;
	}
}

// ── FindMatchingRule priority: exact > single wildcard > double wildcard ──
// Also locks the source-of-truth: an empty tag IS the ANY wildcard (intentional).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFTransitionMatchPriorityTest,
	"OCF.Runtime.TransitionMatchPriority",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FOCFTransitionMatchPriorityTest::RunTest(const FString& /*Parameters*/)
{
	const FGameplayTag A = OCFTestUtils::MakeSyntheticTag(TEXT("OCF.Test.A"));
	const FGameplayTag B = OCFTestUtils::MakeSyntheticTag(TEXT("OCF.Test.B"));
	const FGameplayTag ANY; // invalid == wildcard

	UOCFTransitionPolicyAsset* Policy = NewObject<UOCFTransitionPolicyAsset>();

	// Deliberately out of priority order to prove priority is by specificity, not index.
	Policy->Rules = {
		MakeRule(ANY, ANY, 3.f),  // double wildcard
		MakeRule(ANY, B,   2.f),  // single wildcard
		MakeRule(A,   B,   1.f),  // exact
	};

	int32 MatchedIdx = INDEX_NONE;
	EOCFTransitionRuleMatchTier Tier = EOCFTransitionRuleMatchTier::None;
	const FOCFTransitionRule* M = Policy->FindMatchingRule(A, B, &MatchedIdx, &Tier);
	TestNotNull(TEXT("exact (A,B) matches"), M);
	if (M)
	{
		TestEqual(TEXT("exact rule chosen (Duration 1)"), M->BlendDuration, 1.f, KINDA_SMALL_NUMBER);
		TestEqual(TEXT("exact rule index reported"), MatchedIdx, 2);
		TestEqual(TEXT("exact match tier reported"), Tier, EOCFTransitionRuleMatchTier::Exact);
	}

	// Remove the exact rule → single wildcard wins.
	Policy->Rules = { MakeRule(ANY, ANY, 3.f), MakeRule(ANY, B, 2.f) };
	M = Policy->FindMatchingRule(A, B, &MatchedIdx, &Tier);
	TestNotNull(TEXT("single wildcard (ANY,B) matches"), M);
	if (M)
	{
		TestEqual(TEXT("single wildcard chosen (Duration 2)"), M->BlendDuration, 2.f, KINDA_SMALL_NUMBER);
		TestEqual(TEXT("single wildcard index reported"), MatchedIdx, 1);
		TestEqual(TEXT("single wildcard tier reported"), Tier, EOCFTransitionRuleMatchTier::SingleWildcard);
	}

	// Only the double wildcard remains → catch-all.
	Policy->Rules = { MakeRule(ANY, ANY, 3.f) };
	M = Policy->FindMatchingRule(A, B, &MatchedIdx, &Tier);
	TestNotNull(TEXT("double wildcard (ANY,ANY) matches as catch-all"), M);
	if (M)
	{
		TestEqual(TEXT("double wildcard chosen (Duration 3)"), M->BlendDuration, 3.f, KINDA_SMALL_NUMBER);
		TestEqual(TEXT("double wildcard index reported"), MatchedIdx, 0);
		TestEqual(TEXT("global wildcard tier reported"), Tier, EOCFTransitionRuleMatchTier::GlobalWildcard);
	}

	// No rules → no match (falls back to the target Claim's BlendPolicy at runtime).
	Policy->Rules.Empty();
	TestNull(TEXT("empty policy returns null"), Policy->FindMatchingRule(A, B, &MatchedIdx, &Tier));
	TestEqual(TEXT("no-match index is INDEX_NONE"), MatchedIdx, INDEX_NONE);
	TestEqual(TEXT("no-match tier is None"), Tier, EOCFTransitionRuleMatchTier::None);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
