// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "Misc/DataValidation.h"
#include "AssetRegistry/AssetData.h"

#include "Validation/OCFShotValidation.h"
#include "Validation/OCFExtensionValidationRegistry.h"
#include "Validators/OCFShotAssetValidator.h"

#include "Shots/OCFWatchShot.h"
#include "Shots/OCFFixedViewShot.h"
#include "Solvers/OCFWatchPoseSolver.h"
#include "Extensions/OCFDeoccluderExtension.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	int32 CountSeverity(const TArray<FOCFValidationIssue>& Issues, EOCFValidationSeverity Sev)
	{
		int32 N = 0;
		for (const FOCFValidationIssue& I : Issues) { if (I.Severity == Sev) ++N; }
		return N;
	}

	bool HasIssueContaining(const TArray<FOCFValidationIssue>& Issues, EOCFValidationSeverity Sev, const TCHAR* Needle)
	{
		for (const FOCFValidationIssue& I : Issues)
		{
			if (I.Severity == Sev && I.Message.ToString().Contains(Needle)) return true;
		}
		return false;
	}
}

// ── GatherShotIssues: required slots, trait mismatch, blend-policy, identity ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFShotIssueGatherTest,
	"OCF.Editor.ShotIssueGather",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FOCFShotIssueGatherTest::RunTest(const FString& /*Parameters*/)
{
	// Empty Shot → Pose required-slot Error, plus an InlineOnly identity hint.
	{
		UOCFWatchShot* Shot = NewObject<UOCFWatchShot>();
		TArray<FOCFValidationIssue> Issues;
		OCFShotValidation::GatherShotIssues(Shot, Issues);
		TestTrue(TEXT("empty Pose → Error"), HasIssueContaining(Issues, EOCFValidationSeverity::Error, TEXT("Pose Solver is empty")));

		// Unset ShotIdentityTag → Info severity AND InlineOnly scope (L2-only hint).
		bool bHasInlineIdentityInfo = false;
		for (const FOCFValidationIssue& I : Issues)
		{
			if (I.Severity == EOCFValidationSeverity::Info
				&& I.Scope == EOCFValidationScope::InlineOnly
				&& I.Category == FName(TEXT("Identity")))
			{
				bHasInlineIdentityInfo = true;
			}
		}
		TestTrue(TEXT("unset identity → Info + InlineOnly (L2-only hint)"), bHasInlineIdentityInfo);
	}

	// Clean WatchShot (WatchPose, both required traits implemented) → no Errors.
	{
		UOCFWatchShot* Shot = NewObject<UOCFWatchShot>();
		Shot->PoseSolver = NewObject<UOCFWatchPoseSolver>(Shot);
		TArray<FOCFValidationIssue> Issues;
		OCFShotValidation::GatherShotIssues(Shot, Issues);
		TestEqual(TEXT("assembled valid Shot has no Errors"), CountSeverity(Issues, EOCFValidationSeverity::Error), 0);
	}

	// Trait mismatch: WatchPose on a Shot that lacks its required traits → Error.
	{
		UOCFFixedViewShot* Shot = NewObject<UOCFFixedViewShot>();   // implements FixedTransform only
		Shot->PoseSolver = NewObject<UOCFWatchPoseSolver>(Shot);    // requires FollowTarget + LookAtTarget
		TArray<FOCFValidationIssue> Issues;
		OCFShotValidation::GatherShotIssues(Shot, Issues);
		TestTrue(TEXT("pose trait mismatch → Error naming the missing trait"),
			HasIssueContaining(Issues, EOCFValidationSeverity::Error, TEXT("OCFLookAtTargetTrait")));
	}

	return true;
}

// ── Per-class Extension registry: Deoccluder optional-capability rule ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFDeoccluderRuleTest,
	"OCF.Editor.DeoccluderValidationRule",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FOCFDeoccluderRuleTest::RunTest(const FString& /*Parameters*/)
{
	FOCFExtensionValidationRegistry::Get().RegisterBuiltins(); // idempotent

	// FixedViewShot implements neither FollowTarget nor LookAtTarget → Warning.
	{
		UOCFFixedViewShot* Shot = NewObject<UOCFFixedViewShot>();
		Shot->Extensions.Add(NewObject<UOCFDeoccluderExtension>(Shot));
		TArray<FOCFValidationIssue> Issues;
		OCFShotValidation::GatherShotIssues(Shot, Issues);
		TestTrue(TEXT("Deoccluder on origin-less Shot → Warning"),
			HasIssueContaining(Issues, EOCFValidationSeverity::Warning, TEXT("Deoccluder")));
	}

	// WatchShot implements both Follow and LookAt → no Deoccluder warning.
	{
		UOCFWatchShot* Shot = NewObject<UOCFWatchShot>();
		Shot->Extensions.Add(NewObject<UOCFDeoccluderExtension>(Shot));
		TArray<FOCFValidationIssue> Issues;
		OCFShotValidation::GatherShotIssues(Shot, Issues);
		TestFalse(TEXT("Deoccluder on Follow/LookAt Shot → no Deoccluder warning"),
			HasIssueContaining(Issues, EOCFValidationSeverity::Warning, TEXT("Deoccluder")));
	}

	return true;
}

// ── L3 validator wrapper: Error blocks (Invalid), clean passes (Valid) ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFShotAssetValidatorTest,
	"OCF.Editor.ShotAssetValidator",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FOCFShotAssetValidatorTest::RunTest(const FString& /*Parameters*/)
{
	const FAssetData AssetData;

	// Empty Shot → required-slot Error → Invalid (blocks save).
	{
		UOCFWatchShot* Shot = NewObject<UOCFWatchShot>();
		UOCFShotAssetValidator* Validator = NewObject<UOCFShotAssetValidator>();
		FDataValidationContext Context;
		const EDataValidationResult Result = Validator->ValidateLoadedAsset(AssetData, Shot, Context);
		TestEqual(TEXT("empty Shot is Invalid"), Result, EDataValidationResult::Invalid);
		TestTrue(TEXT("empty Shot reports errors"), Context.GetNumErrors() >= 1);
	}

	// Clean Shot → Valid (warnings allowed, no errors).
	{
		UOCFWatchShot* Shot = NewObject<UOCFWatchShot>();
		Shot->PoseSolver = NewObject<UOCFWatchPoseSolver>(Shot);
		UOCFShotAssetValidator* Validator = NewObject<UOCFShotAssetValidator>();
		FDataValidationContext Context;
		const EDataValidationResult Result = Validator->ValidateLoadedAsset(AssetData, Shot, Context);
		TestEqual(TEXT("clean Shot is Valid"), Result, EDataValidationResult::Valid);
		TestEqual(TEXT("clean Shot has no errors"), (int32)Context.GetNumErrors(), 0);
		// Unset identity emits an InlineOnly Info → must NOT surface as a save-time warning.
		TestEqual(TEXT("InlineOnly identity hint is not surfaced at save time"), (int32)Context.GetNumWarnings(), 0);
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
