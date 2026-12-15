// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "Validation/OCFClaimValidation.h"

#include "Claims/OCFBestWatchClaim.h"
#include "Claims/OCFCockpitClaim.h"
#include "Claims/OCFFixedCameraZoneClaim.h"
#include "Claims/OCFMultiTargetClaim.h"
#include "Claims/OCFThirdPersonClaim.h"
#include "Claims/OCFVehicleClaim.h"
#include "Core/OCFCameraClaim.h"
#include "Core/OCFShot.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "Shots/OCFWatchShot.h"   // complete type for TSubclassOf<UOCFWatchShot> checks
#include "Shots/OCFVehicleChaseShot.h"
#include "Shots/OCFVehicleFreeLookShot.h"

namespace
{
	void AddIssue(TArray<FOCFValidationIssue>& OutIssues, EOCFValidationSeverity Severity, EOCFValidationScope Scope,
		FName Category, FString Message, FString ObjectName = FString())
	{
		FOCFValidationIssue& Issue = OutIssues.AddDefaulted_GetRef();
		Issue.Severity = Severity;
		Issue.Scope = Scope;
		Issue.Category = Category;
		Issue.Message = FText::FromString(MoveTemp(Message));
		Issue.ObjectName = MoveTemp(ObjectName);
	}

	void AddError(TArray<FOCFValidationIssue>& OutIssues, FName Category, FString Message, FString ObjectName = FString())
	{
		AddIssue(OutIssues, EOCFValidationSeverity::Error, EOCFValidationScope::SaveAndInline,
			Category, MoveTemp(Message), MoveTemp(ObjectName));
	}

	// Resolve the owning Actor class for live instances, native CDO components, and Blueprint SCS component templates.
	const UClass* ResolveHostActorClass(const UOCFCameraClaim* Claim)
	{
		if (const AActor* Owner = Claim->GetOwner())
		{
			return Owner->GetClass();
		}
		if (const UClass* OuterClass = Cast<UClass>(Claim->GetOuter()))
		{
			if (OuterClass->IsChildOf(AActor::StaticClass()))
			{
				return OuterClass;
			}
		}
		return nullptr;
	}

	bool HasPossessionStandDownEnabled(const UOCFCameraClaim* Claim)
	{
		if (const UOCFThirdPersonClaim* TP = Cast<UOCFThirdPersonClaim>(Claim))
		{
			return TP->bStandDownUnlessLocallyPossessed;
		}
		if (const UOCFVehicleClaim* Veh = Cast<UOCFVehicleClaim>(Claim))
		{
			return Veh->bStandDownUnlessLocallyPossessed;
		}
		if (const UOCFCockpitClaim* Cock = Cast<UOCFCockpitClaim>(Claim))
		{
			return Cock->bStandDownUnlessLocallyPossessed;
		}
		return false;
	}

	// A referenced Shot class whose defaults leave the mandatory Pose slot empty instantiates members that fail
	// the required-slot check every frame (§1.2). Reported on the Claim, where the class is chosen — the Shot
	// asset itself is covered by the Shot validator. (Bare C++ built-in Shots are field + trait carriers; use
	// an assembled asset such as a BP_OCF*Shot preset.)
	void CheckShotClassHasPose(UClass* ShotClass, FName Category, const TCHAR* PropertyLabel,
		TArray<FOCFValidationIssue>& OutIssues, FString ObjectName = FString())
	{
		if (!ShotClass || !ShotClass->IsChildOf(UOCFShot::StaticClass()))
		{
			return;
		}
		const UOCFShot* ShotDefaults = GetDefault<UOCFShot>(ShotClass);
		if (ShotDefaults && ShotDefaults->PoseSolver == nullptr)
		{
			AddError(OutIssues, Category,
				FString::Printf(TEXT("%s '%s' has an empty Pose Solver — every member it instantiates fails the required Pose slot at runtime. Use an assembled Shot asset (e.g. a BP_OCF*Shot preset)."),
					PropertyLabel, *ShotClass->GetName()),
				MoveTemp(ObjectName));
		}
	}
}

void OCFClaimValidation::GatherClaimIssues(const UOCFCameraClaim* Claim, TArray<FOCFValidationIssue>& OutIssues)
{
	if (!Claim)
	{
		return;
	}

	static const FName ClaimCategory(TEXT("OCF|Claim"));
	if (!Claim->bAutoRegisterOnBeginPlay)
	{
		AddIssue(OutIssues, EOCFValidationSeverity::Info, EOCFValidationScope::InlineOnly, ClaimCategory,
			TEXT("Auto Register On Begin Play is disabled — this Claim will not participate until RegisterWithManager() is called manually."));
	}

	if (HasPossessionStandDownEnabled(Claim))
	{
		if (const UClass* HostClass = ResolveHostActorClass(Claim))
		{
			if (!HostClass->IsChildOf(APawn::StaticClass()))
			{
				AddIssue(OutIssues, EOCFValidationSeverity::Warning, EOCFValidationScope::SaveAndInline, ClaimCategory,
					FString::Printf(TEXT("Stand Down Unless Locally Possessed is enabled on non-Pawn host '%s' — non-Pawn actors are never possessed, so this Claim will stay permanently stood down unless unchecked."),
						*HostClass->GetName()));
			}
		}
	}

	static const FName MemberCategory(TEXT("Member"));
	CheckShotClassHasPose(Claim->MemberShotClass, MemberCategory, TEXT("MemberShotClass"), OutIssues);
	if (const UOCFVehicleClaim* VehicleClaim = Cast<UOCFVehicleClaim>(Claim))
	{
		static const FName VehicleCategory(TEXT("OCF|Vehicle"));
		CheckShotClassHasPose(VehicleClaim->ChaseShotClass, VehicleCategory, TEXT("ChaseShotClass"), OutIssues);
		CheckShotClassHasPose(VehicleClaim->FreeLookShotClass, VehicleCategory, TEXT("FreeLookShotClass"), OutIssues);
	}

	if (const UOCFFixedCameraZoneClaim* Zone = Cast<UOCFFixedCameraZoneClaim>(Claim))
	{
		static const FName ZoneCategory(TEXT("OCF|Zone"));
		TSet<FGameplayTag> SeenKeys;
		for (int32 Index = 0; Index < Zone->Slots.Num(); ++Index)
		{
			const FOCFZoneCameraSlot& Slot = Zone->Slots[Index];
			const FString SlotName = FString::Printf(TEXT("Slots[%d]"), Index);

			if (!*Slot.ShotClass)
			{
				AddError(OutIssues, ZoneCategory,
					FString::Printf(TEXT("Zone slot %d ('%s') has no ShotClass — the angle can never instantiate."),
						Index, *Slot.ZoneKey.ToString()),
					SlotName);
			}
			CheckShotClassHasPose(Slot.ShotClass, ZoneCategory, TEXT("Zone slot ShotClass"), OutIssues, SlotName);
			if (Slot.ZoneKey.IsValid())
			{
				bool bAlreadySeen = false;
				SeenKeys.Add(Slot.ZoneKey, &bAlreadySeen);
				if (bAlreadySeen)
				{
					AddError(OutIssues, ZoneCategory,
						FString::Printf(TEXT("Duplicate ZoneKey '%s' at slot %d — zone selection is ambiguous (an earlier slot already claims this key)."),
							*Slot.ZoneKey.ToString(), Index),
						SlotName);
				}
			}
		}
	}
	else if (const UOCFBestWatchClaim* BestWatch = Cast<UOCFBestWatchClaim>(Claim))
	{
		static const FName BestWatchCategory(TEXT("OCF|BestWatch"));
		if (BestWatch->AngleAnchors.Num() == 0)
		{
			AddError(OutIssues, BestWatchCategory,
				TEXT("AngleAnchors is empty — the claim has no angles to probe and can never produce."));
		}
		if (!*BestWatch->AngleShotClass)
		{
			AddError(OutIssues, BestWatchCategory,
				TEXT("AngleShotClass is not set — no angle member can ever instantiate."));
		}
		CheckShotClassHasPose(BestWatch->AngleShotClass, BestWatchCategory, TEXT("AngleShotClass"), OutIssues);
	}
	else if (const UOCFMultiTargetClaim* MultiTarget = Cast<UOCFMultiTargetClaim>(Claim))
	{
		static const FName MultiTargetCategory(TEXT("OCF|MultiTarget"));
		if (MultiTarget->Targets.Num() == 0)
		{
			AddError(OutIssues, MultiTargetCategory,
				TEXT("Targets is empty — there is nothing to frame."));
		}
		else if (MultiTarget->Weights.Num() > 0 && MultiTarget->Weights.Num() != MultiTarget->Targets.Num())
		{
			AddError(OutIssues, MultiTargetCategory,
				FString::Printf(TEXT("Weights (%d) does not match Targets (%d) — weights silently misalign (leave Weights empty for uniform weighting)."),
					MultiTarget->Weights.Num(), MultiTarget->Targets.Num()));
		}
	}
}
