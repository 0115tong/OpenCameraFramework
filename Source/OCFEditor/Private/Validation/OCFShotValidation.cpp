// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "Validation/OCFShotValidation.h"
#include "Validation/OCFExtensionValidationRegistry.h"

#include "Core/OCFShot.h"
#include "Core/OCFSolver.h"
#include "Core/OCFExtension.h"

#define LOCTEXT_NAMESPACE "OCFShotValidation"

namespace OCFShotValidation
{
	TArray<FString> CollectMissingTraits(const UClass* ShotClass, const TArray<UClass*>& RequiredTraits)
	{
		TArray<FString> Missing;
		if (!ShotClass) return Missing;
		for (const UClass* Trait : RequiredTraits)
		{
			if (Trait && !ShotClass->ImplementsInterface(Trait))
			{
				Missing.Add(Trait->GetName());
			}
		}
		return Missing;
	}

	static void AddIssue(TArray<FOCFValidationIssue>& Out, EOCFValidationSeverity Sev,
		const TCHAR* Category, const FText& Message,
		EOCFValidationScope Scope = EOCFValidationScope::SaveAndInline,
		const FString& ObjectName = FString())
	{
		FOCFValidationIssue Issue;
		Issue.Severity = Sev;
		Issue.Scope = Scope;
		Issue.Category = FName(Category);
		Issue.Message = Message;
		Issue.ObjectName = ObjectName;
		Out.Add(MoveTemp(Issue));
	}

	static void CheckSolverTraits(const UOCFSolver* Solver, const UClass* ShotClass,
		const TCHAR* Category, const FText& SlotLabel, TArray<FOCFValidationIssue>& Out)
	{
		if (!Solver) return;
		const TArray<FString> Missing = CollectMissingTraits(ShotClass, Solver->GetRequiredTraits());
		if (Missing.Num() == 0) return;

		AddIssue(Out, EOCFValidationSeverity::Error, Category,
			FText::Format(
				LOCTEXT("SolverTraitMismatch", "{0} requires Traits this Shot does not implement: {1}."),
				SlotLabel, FText::FromString(FString::Join(Missing, TEXT(", ")))));
	}

	void GatherShotIssues(const UOCFShot* Shot, TArray<FOCFValidationIssue>& Out)
	{
		if (!Shot) return;
		const UClass* ShotClass = Shot->GetClass();

		// ── Required slot (the Pose stage is mandatory) → Error ──
		if (Shot->PoseSolver == nullptr)
		{
			AddIssue(Out, EOCFValidationSeverity::Error, TEXT("Pipeline|Pose"),
				LOCTEXT("PoseEmpty", "Pose Solver is empty — this Shot will fail the required-slot check at runtime."));
		}

		// ── Solver Trait mismatch (the Shot does not provide a trait the solver requires) → Error ──
		CheckSolverTraits(Shot->PoseSolver, ShotClass, TEXT("Pipeline|Pose"), LOCTEXT("PoseSlot", "Pose Solver"), Out);
		CheckSolverTraits(Shot->NoiseSolver, ShotClass, TEXT("Pipeline|Noise"), LOCTEXT("NoiseSlot", "Noise Solver"), Out);
		CheckSolverTraits(Shot->FinalizeSolver, ShotClass, TEXT("Pipeline|Finalize"), LOCTEXT("FinalizeSlot", "Finalize Solver"), Out);

		// ── Expression identity tag → Info, InlineOnly: L2 hint only, not a save-time check ──
		// ShotIdentityTag is the EXPRESSION identity (logs / contribution diagnostics / expression
		// callbacks). Manager-level transition matching uses the owning Claim's ClaimIdentityTag.
		if (!Shot->ShotIdentityTag.IsValid())
		{
			AddIssue(Out, EOCFValidationSeverity::Info, TEXT("Identity"),
				LOCTEXT("IdentityEmpty", "ShotIdentityTag is unset — this expression will be anonymous in logs and contribution diagnostics (Manager-level transition matching uses the owning Claim's ClaimIdentityTag instead)."),
				EOCFValidationScope::InlineOnly);
		}

		// ── Extensions: Trait mismatch (Error) + per-class non-blocking rules (registry) ──
		for (int32 i = 0; i < Shot->Extensions.Num(); ++i)
		{
			const UOCFExtension* Ext = Shot->Extensions[i];
			if (!Ext) continue;

			const TArray<FString> Missing = CollectMissingTraits(ShotClass, Ext->GetRequiredTraits());
			if (Missing.Num() > 0)
			{
				AddIssue(Out, EOCFValidationSeverity::Error, TEXT("Extensions"),
					FText::Format(
						LOCTEXT("ExtTraitMismatch", "Extension [{0}] requires Traits this Shot does not implement: {1}."),
						FText::FromString(Ext->GetName()),
						FText::FromString(FString::Join(Missing, TEXT(", ")))),
					EOCFValidationScope::SaveAndInline, Ext->GetName());
			}

			FOCFExtensionValidationRegistry::Get().Validate(Ext, Shot, Out);
		}
	}
}

#undef LOCTEXT_NAMESPACE
