// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "Misc/DataValidation.h"

#include "Claims/OCFBestWatchClaim.h"
#include "Claims/OCFFixedCameraZoneClaim.h"
#include "Claims/OCFMultiTargetClaim.h"
#include "Claims/OCFVehicleClaim.h"
#include "Claims/OCFThirdPersonClaim.h"
#include "Core/OCFShot.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "Shots/OCFWatchShot.h"
#include "Shots/OCFFixedViewShot.h"
#include "Shots/OCFVehicleChaseShot.h"
#include "Shots/OCFVehicleFreeLookShot.h"
#include "Validation/OCFClaimValidation.h"
#include "Validators/OCFClaimAssetValidator.h"
#include "OCFSyntheticTags.h"

#if WITH_DEV_AUTOMATION_TESTS

// ─────────────────────────────────────────────────────────────
// Claim-layer validation: zone-slot ZoneKey duplicates / null ShotClass, BestWatch empty AngleAnchors /
// null AngleShotClass, MultiTarget Targets/Weights arity — plus the L3 validator wrapper mapping.
// ─────────────────────────────────────────────────────────────

namespace
{
	int32 CountErrors(const TArray<FOCFValidationIssue>& Issues)
	{
		int32 N = 0;
		for (const FOCFValidationIssue& I : Issues)
		{
			if (I.Severity == EOCFValidationSeverity::Error) ++N;
		}
		return N;
	}

	bool HasErrorContaining(const TArray<FOCFValidationIssue>& Issues, const TCHAR* Needle)
	{
		for (const FOCFValidationIssue& I : Issues)
		{
			if (I.Severity == EOCFValidationSeverity::Error && I.Message.ToString().Contains(Needle)) return true;
		}
		return false;
	}

	// The plugin's assembled Shot presets (Pose solver authored on the class defaults). The L3 Pose check reads
	// those defaults, so loading the shipped presets here also guards that they stay assembled.
	UClass* LoadPreset(const TCHAR* AssetName)
	{
		return LoadClass<UOCFShot>(nullptr, *FString::Printf(TEXT("/OpenCameraFramework/%s.%s_C"), AssetName, AssetName));
	}
}

// ── ① Fixed-camera-zone slots: duplicate ZoneKey + null ShotClass are Errors; a clean zone is not ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFClaimValidationZoneTest,
	"OCF.Editor.ClaimValidation.ZoneSlots",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FOCFClaimValidationZoneTest::RunTest(const FString& /*Parameters*/)
{
	const FGameplayTag KeyA = OCFTestUtils::MakeSyntheticTag(TEXT("OCF.Test.Zone.A"));
	const FGameplayTag KeyB = OCFTestUtils::MakeSyntheticTag(TEXT("OCF.Test.Zone.B"));
	UClass* WatchPreset = LoadPreset(TEXT("BP_OCFWatchShot"));
	UClass* FixPreset = LoadPreset(TEXT("BP_OCFFixedViewShot"));
	if (!TestNotNull(TEXT("Watch preset loads"), WatchPreset) || !TestNotNull(TEXT("FixedView preset loads"), FixPreset))
	{
		return false;
	}

	UOCFFixedCameraZoneClaim* Zone = NewObject<UOCFFixedCameraZoneClaim>();
	FOCFZoneCameraSlot SlotA;                            // valid
	SlotA.ZoneKey = KeyA;
	SlotA.ShotClass = WatchPreset;
	FOCFZoneCameraSlot SlotDupA;                         // duplicate key
	SlotDupA.ZoneKey = KeyA;
	SlotDupA.ShotClass = FixPreset;
	FOCFZoneCameraSlot SlotNoShot;                       // null ShotClass
	SlotNoShot.ZoneKey = KeyB;
	Zone->Slots = { SlotA, SlotDupA, SlotNoShot };

	TArray<FOCFValidationIssue> Issues;
	OCFClaimValidation::GatherClaimIssues(Zone, Issues);
	TestEqual(TEXT("exactly the two authored defects are Errors"), CountErrors(Issues), 2);
	TestTrue(TEXT("duplicate ZoneKey reported"), HasErrorContaining(Issues, TEXT("Duplicate ZoneKey")));
	TestTrue(TEXT("null ShotClass reported"), HasErrorContaining(Issues, TEXT("no ShotClass")));

	Zone->Slots = { SlotA };
	Issues.Reset();
	OCFClaimValidation::GatherClaimIssues(Zone, Issues);
	TestEqual(TEXT("clean zone has no Errors"), CountErrors(Issues), 0);
	return true;
}

// ── ② BestWatch: empty AngleAnchors and null AngleShotClass are Errors ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFClaimValidationBestWatchTest,
	"OCF.Editor.ClaimValidation.BestWatchAngles",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FOCFClaimValidationBestWatchTest::RunTest(const FString& /*Parameters*/)
{
	UOCFBestWatchClaim* BestWatch = NewObject<UOCFBestWatchClaim>();
	BestWatch->AngleShotClass = nullptr;   // both defects at once

	TArray<FOCFValidationIssue> Issues;
	OCFClaimValidation::GatherClaimIssues(BestWatch, Issues);
	TestTrue(TEXT("empty AngleAnchors reported"), HasErrorContaining(Issues, TEXT("AngleAnchors is empty")));
	TestTrue(TEXT("null AngleShotClass reported"), HasErrorContaining(Issues, TEXT("AngleShotClass is not set")));
	return true;
}

// ── ③ MultiTarget: Weights/Targets arity mismatch is an Error; empty Weights (uniform) is clean ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFClaimValidationMultiTargetTest,
	"OCF.Editor.ClaimValidation.MultiTargetArity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FOCFClaimValidationMultiTargetTest::RunTest(const FString& /*Parameters*/)
{
	UOCFMultiTargetClaim* Multi = NewObject<UOCFMultiTargetClaim>();

	TArray<FOCFValidationIssue> Issues;
	OCFClaimValidation::GatherClaimIssues(Multi, Issues);
	TestTrue(TEXT("empty Targets reported"), HasErrorContaining(Issues, TEXT("Targets is empty")));

	Multi->Targets = { nullptr, nullptr, nullptr };   // 3 targets (identity irrelevant to arity)
	Multi->Weights = { 1.f, 2.f };                    // 2 weights → misalignment
	Issues.Reset();
	OCFClaimValidation::GatherClaimIssues(Multi, Issues);
	TestTrue(TEXT("arity mismatch reported"), HasErrorContaining(Issues, TEXT("does not match Targets")));

	Multi->Weights.Reset();                           // empty = uniform weighting, valid
	Issues.Reset();
	OCFClaimValidation::GatherClaimIssues(Multi, Issues);
	TestEqual(TEXT("uniform weighting (empty Weights) is clean"), CountErrors(Issues), 0);
	return true;
}

// ── ④ L3 wrapper: Errors block (Invalid), clean passes (Valid) — the Shot-validator mapping ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFClaimAssetValidatorTest,
	"OCF.Editor.ClaimValidation.AssetValidatorMapping",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FOCFClaimAssetValidatorTest::RunTest(const FString& /*Parameters*/)
{
	const FAssetData AssetData;

	// Defective: empty BestWatch → Invalid (blocks save).
	{
		UOCFBestWatchClaim* Bad = NewObject<UOCFBestWatchClaim>();
		UOCFClaimAssetValidator* Validator = NewObject<UOCFClaimAssetValidator>();
		FDataValidationContext Context;
		TestEqual(TEXT("defective claim is Invalid"),
			Validator->ValidateLoadedAsset(AssetData, Bad, Context), EDataValidationResult::Invalid);
		TestTrue(TEXT("errors reported"), Context.GetNumErrors() >= 1);
	}

	// Clean: a zone with one well-formed slot → Valid.
	{
		UOCFFixedCameraZoneClaim* Clean = NewObject<UOCFFixedCameraZoneClaim>();
		FOCFZoneCameraSlot Slot;
		Slot.ZoneKey = OCFTestUtils::MakeSyntheticTag(TEXT("OCF.Test.Zone.Clean"));
		Slot.ShotClass = LoadPreset(TEXT("BP_OCFWatchShot"));
		TestNotNull(TEXT("Watch preset loads"), Slot.ShotClass.Get());
		Clean->Slots = { Slot };
		UOCFClaimAssetValidator* Validator = NewObject<UOCFClaimAssetValidator>();
		FDataValidationContext Context;
		TestEqual(TEXT("clean claim is Valid"),
			Validator->ValidateLoadedAsset(AssetData, Clean, Context), EDataValidationResult::Valid);
		TestEqual(TEXT("no errors"), (int32)Context.GetNumErrors(), 0);
	}
	return true;
}

// ── ⑤ ShotClass Pose check: a bare C++ Shot (empty Pose slot) referenced by a Claim is an Error on every
//      ShotClass property; the assembled presets — including BestWatch's default AngleShotClass — are clean ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFClaimValidationShotPoseTest,
	"OCF.Editor.ClaimValidation.ShotClassPose",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FOCFClaimValidationShotPoseTest::RunTest(const FString& /*Parameters*/)
{
	// Single-member path: MemberShotClass.
	{
		UOCFThirdPersonClaim* Claim = NewObject<UOCFThirdPersonClaim>();   // concrete single-member Claim
		Claim->MemberShotClass = UOCFWatchShot::StaticClass();
		TArray<FOCFValidationIssue> Issues;
		OCFClaimValidation::GatherClaimIssues(Claim, Issues);
		TestTrue(TEXT("bare MemberShotClass flagged"), HasErrorContaining(Issues, TEXT("empty Pose Solver")));

		Claim->MemberShotClass = LoadPreset(TEXT("BP_OCFThirdPersonShot"));
		Issues.Reset();
		OCFClaimValidation::GatherClaimIssues(Claim, Issues);
		TestEqual(TEXT("assembled MemberShotClass is clean"), CountErrors(Issues), 0);
	}

	// Multi-member path: Vehicle Chase / FreeLook, with the matching presets.
	{
		UOCFVehicleClaim* Vehicle = NewObject<UOCFVehicleClaim>();
		Vehicle->ChaseShotClass = UOCFVehicleChaseShot::StaticClass();
		Vehicle->FreeLookShotClass = UOCFVehicleFreeLookShot::StaticClass();
		TArray<FOCFValidationIssue> Issues;
		OCFClaimValidation::GatherClaimIssues(Vehicle, Issues);
		TestTrue(TEXT("bare ChaseShotClass flagged"), HasErrorContaining(Issues, TEXT("ChaseShotClass")));
		TestTrue(TEXT("bare FreeLookShotClass flagged"), HasErrorContaining(Issues, TEXT("FreeLookShotClass")));

		Vehicle->ChaseShotClass = LoadPreset(TEXT("BP_OCFVehicleChaseShot"));
		Vehicle->FreeLookShotClass = LoadPreset(TEXT("BP_OCFVehicleFreeLookShot"));
		TestNotNull(TEXT("Chase preset loads"), Vehicle->ChaseShotClass.Get());
		TestNotNull(TEXT("FreeLook preset loads"), Vehicle->FreeLookShotClass.Get());
		Issues.Reset();
		OCFClaimValidation::GatherClaimIssues(Vehicle, Issues);
		TestEqual(TEXT("assembled vehicle presets are clean"), CountErrors(Issues), 0);
	}

	// Zone slot: a bare class is flagged once (the slot has a class, so only the Pose check fires).
	{
		UOCFFixedCameraZoneClaim* Zone = NewObject<UOCFFixedCameraZoneClaim>();
		FOCFZoneCameraSlot Slot;
		Slot.ZoneKey = OCFTestUtils::MakeSyntheticTag(TEXT("OCF.Test.Zone.Bare"));
		Slot.ShotClass = UOCFFixedViewShot::StaticClass();
		Zone->Slots = { Slot };
		TArray<FOCFValidationIssue> Issues;
		OCFClaimValidation::GatherClaimIssues(Zone, Issues);
		TestEqual(TEXT("bare zone slot class is exactly one Error"), CountErrors(Issues), 1);
		TestTrue(TEXT("bare zone slot class flagged"), HasErrorContaining(Issues, TEXT("empty Pose Solver")));
	}

	// BestWatch default: the constructor points AngleShotClass at the Watch preset, so the only remaining
	// authored defect of a fresh BestWatch is the empty AngleAnchors list.
	{
		UOCFBestWatchClaim* BestWatch = NewObject<UOCFBestWatchClaim>();
		TestTrue(TEXT("default AngleShotClass is the Watch preset"),
			BestWatch->AngleShotClass.Get() == LoadPreset(TEXT("BP_OCFWatchShot")));
		TArray<FOCFValidationIssue> Issues;
		OCFClaimValidation::GatherClaimIssues(BestWatch, Issues);
		TestFalse(TEXT("default AngleShotClass not flagged"), HasErrorContaining(Issues, TEXT("empty Pose Solver")));
	}
	return true;
}

// ── ⑥ Possession-on-non-Pawn warning + InlineOnly auto-register Info hint ──
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOCFClaimValidationPossessionHostAndAutoRegHintTest,
	"OCF.Editor.ClaimValidation.PossessionOnNonPawnAndAutoRegisterHint",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FOCFClaimValidationPossessionHostAndAutoRegHintTest::RunTest(const FString& /*Parameters*/)
{
	UClass* Preset = LoadPreset(TEXT("BP_OCFThirdPersonShot"));
	if (!TestNotNull(TEXT("ThirdPerson preset loads"), Preset)) return false;

	// Non-Pawn host class (mirrors SCS template outer or CDO owner) with bStandDownUnlessLocallyPossessed=true → Warning.
	{
		UOCFThirdPersonClaim* NonPawnClaim = NewObject<UOCFThirdPersonClaim>(AActor::StaticClass());
		NonPawnClaim->MemberShotClass = Preset;
		TArray<FOCFValidationIssue> Issues;
		OCFClaimValidation::GatherClaimIssues(NonPawnClaim, Issues);
		bool bHasPossessionWarning = false;
		for (const FOCFValidationIssue& I : Issues)
		{
			if (I.Severity == EOCFValidationSeverity::Warning
				&& I.Scope == EOCFValidationScope::SaveAndInline
				&& I.Message.ToString().Contains(TEXT("non-Pawn host")))
			{
				bHasPossessionWarning = true;
			}
		}
		TestTrue(TEXT("bStandDownUnlessLocallyPossessed on non-Pawn host emits Warning"), bHasPossessionWarning);
	}

	// Pawn host class with bStandDownUnlessLocallyPossessed=true → clean (0 warnings, 0 errors).
	{
		UOCFThirdPersonClaim* PawnClaim = NewObject<UOCFThirdPersonClaim>(APawn::StaticClass());
		PawnClaim->MemberShotClass = Preset;
		TArray<FOCFValidationIssue> Issues;
		OCFClaimValidation::GatherClaimIssues(PawnClaim, Issues);
		TestEqual(TEXT("Pawn host with default flags has 0 issues"), Issues.Num(), 0);

		// Disabling bAutoRegisterOnBeginPlay adds an InlineOnly Info hint without failing L3 save validation.
		PawnClaim->bAutoRegisterOnBeginPlay = false;
		Issues.Reset();
		OCFClaimValidation::GatherClaimIssues(PawnClaim, Issues);
		TestEqual(TEXT("disabling auto-register produces 1 InlineOnly Info hint"), Issues.Num(), 1);
		if (Issues.Num() == 1)
		{
			TestEqual(TEXT("severity is Info"), Issues[0].Severity, EOCFValidationSeverity::Info);
			TestEqual(TEXT("scope is InlineOnly"), Issues[0].Scope, EOCFValidationScope::InlineOnly);
		}

		UOCFClaimAssetValidator* Validator = NewObject<UOCFClaimAssetValidator>();
		FDataValidationContext Context;
		TestEqual(TEXT("InlineOnly hint passes L3 asset validator"),
			Validator->ValidateLoadedAsset(FAssetData(), PawnClaim, Context), EDataValidationResult::Valid);
		TestEqual(TEXT("no L3 warnings"), (int32)Context.GetNumWarnings(), 0);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
