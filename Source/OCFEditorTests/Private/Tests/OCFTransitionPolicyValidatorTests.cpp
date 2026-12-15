// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "Misc/DataValidation.h"

#include "Core/OCFBlendTypes.h"
#include "Director/OCFTransitionPolicyAsset.h"
#include "Validators/OCFTransitionPolicyAssetValidator.h"
#include "OCFSyntheticTags.h"

#if WITH_DEV_AUTOMATION_TESTS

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

// ── Validator: unreachable duplicate detection via normalized (From,To) key across all forms ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFTransitionPolicyValidatorTest,
	"OCF.Editor.TransitionPolicyValidator",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FOCFTransitionPolicyValidatorTest::RunTest(const FString& /*Parameters*/)
{
	const FGameplayTag A = OCFTestUtils::MakeSyntheticTag(TEXT("OCF.Test.A"));
	const FGameplayTag B = OCFTestUtils::MakeSyntheticTag(TEXT("OCF.Test.B"));
	const FGameplayTag ANY;

	UOCFTransitionPolicyAsset* Policy = NewObject<UOCFTransitionPolicyAsset>();
	// Four normalized-key forms, each duplicated once → 4 duplicate-rule warnings.
	Policy->Rules = {
		MakeRule(A,   B),   MakeRule(A,   B),     // exact dup
		MakeRule(ANY, B),   MakeRule(ANY, B),     // single-wildcard dup
		MakeRule(A,   ANY), MakeRule(A,   ANY),   // single-wildcard dup
		MakeRule(ANY, ANY), MakeRule(ANY, ANY),   // double-wildcard dup
	};

	UOCFTransitionPolicyAssetValidator* Validator = NewObject<UOCFTransitionPolicyAssetValidator>();
	FDataValidationContext Context;
	const FAssetData AssetData;
	const EDataValidationResult Result = Validator->ValidateLoadedAsset(AssetData, Policy, Context);

	// Warning-only: never blocks save, but reports a result (not NotValidated).
	TestEqual(TEXT("Warning-only validator passes (no Errors)"), Result, EDataValidationResult::Valid);
	TestEqual(TEXT("one duplicate-rule warning per duplicated key"), (int32)Context.GetNumWarnings(), 4);
	TestEqual(TEXT("no errors"), (int32)Context.GetNumErrors(), 0);

	// A policy with no duplicates produces no duplicate-rule warnings.
	Policy->Rules = { MakeRule(A, B), MakeRule(ANY, B), MakeRule(A, ANY), MakeRule(ANY, ANY) };
	UOCFTransitionPolicyAssetValidator* Clean = NewObject<UOCFTransitionPolicyAssetValidator>();
	FDataValidationContext CleanCtx;
	const EDataValidationResult CleanResult = Clean->ValidateLoadedAsset(AssetData, Policy, CleanCtx);
	TestEqual(TEXT("clean policy passes"), CleanResult, EDataValidationResult::Valid);
	TestEqual(TEXT("clean policy has no warnings"), (int32)CleanCtx.GetNumWarnings(), 0);

	return true;
}

// ── Validator: custom-curve endpoint audit — a curve missing (0,0)/(1,1) warns; a
// well-formed curve does not. The runtime is endpoint-forced regardless (OCFBlend::EaseAlpha); this
// audit is the authoring-time feedback half of the closure. ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFTransitionPolicyCurveEndpointAuditTest,
	"OCF.Editor.TransitionPolicyCurveEndpointAudit",   // sibling path — a child path would turn the
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)   // existing leaf test into a shadowed group node

bool FOCFTransitionPolicyCurveEndpointAuditTest::RunTest(const FString& /*Parameters*/)
{
	const FGameplayTag A = OCFTestUtils::MakeSyntheticTag(TEXT("OCF.Test.A"));
	const FGameplayTag B = OCFTestUtils::MakeSyntheticTag(TEXT("OCF.Test.B"));

	auto MakeCustomCurveRule = [&](float ValueAtZero, float ValueAtOne)
	{
		FOCFTransitionRule R = MakeRule(A, B);
		R.BlendType = EOCFBlendType::Custom;
		FRichCurve* Rich = R.CustomBlendCurve.GetRichCurve();
		Rich->AddKey(0.f, ValueAtZero);
		Rich->AddKey(1.f, ValueAtOne);
		return R;
	};

	UOCFTransitionPolicyAsset* Policy = NewObject<UOCFTransitionPolicyAsset>();
	Policy->Rules = { MakeCustomCurveRule(0.2f, 0.8f) };   // misses both endpoints

	UOCFTransitionPolicyAssetValidator* Validator = NewObject<UOCFTransitionPolicyAssetValidator>();
	FDataValidationContext Context;
	const FAssetData AssetData;
	const EDataValidationResult Result = Validator->ValidateLoadedAsset(AssetData, Policy, Context);
	TestEqual(TEXT("warning-only (no errors)"), Result, EDataValidationResult::Valid);
	TestEqual(TEXT("one endpoint warning for the bad curve"), (int32)Context.GetNumWarnings(), 1);

	Policy->Rules = { MakeCustomCurveRule(0.f, 1.f) };     // passes through (0,0)/(1,1)
	UOCFTransitionPolicyAssetValidator* Clean = NewObject<UOCFTransitionPolicyAssetValidator>();
	FDataValidationContext CleanCtx;
	const EDataValidationResult CleanResult = Clean->ValidateLoadedAsset(AssetData, Policy, CleanCtx);
	TestEqual(TEXT("well-formed curve passes"), CleanResult, EDataValidationResult::Valid);
	TestEqual(TEXT("no warnings for the well-formed curve"), (int32)CleanCtx.GetNumWarnings(), 0);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
