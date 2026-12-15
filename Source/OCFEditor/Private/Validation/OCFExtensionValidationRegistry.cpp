// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "Validation/OCFExtensionValidationRegistry.h"

#include "Core/OCFShot.h"
#include "Core/OCFExtension.h"
#include "Core/OCFSolverDataTraits.h"
#include "Extensions/OCFDeoccluderExtension.h"

#define LOCTEXT_NAMESPACE "OCFExtensionValidation"

FOCFExtensionValidationRegistry& FOCFExtensionValidationRegistry::Get()
{
	static FOCFExtensionValidationRegistry Singleton;
	return Singleton;
}

void FOCFExtensionValidationRegistry::Register(UClass* ExtClass, FOCFExtensionValidatorFn Fn)
{
	if (ExtClass && Fn)
	{
		Rules.Add(ExtClass, MoveTemp(Fn));
	}
}

void FOCFExtensionValidationRegistry::Validate(const UOCFExtension* Ext, const UOCFShot* Shot,
	TArray<FOCFValidationIssue>& OutIssues) const
{
	if (!Ext || !Shot) return;

	// Walk up the Extension class chain; first (most-derived) registered rule wins.
	for (const UClass* C = Ext->GetClass(); C && C->IsChildOf(UOCFExtension::StaticClass()); C = C->GetSuperClass())
	{
		if (const FOCFExtensionValidatorFn* Fn = Rules.Find(const_cast<UClass*>(C)))
		{
			(*Fn)(Ext, Shot, OutIssues);
			return;
		}
	}
}

void FOCFExtensionValidationRegistry::RegisterBuiltins()
{
	if (bBuiltinsRegistered) return;
	bBuiltinsRegistered = true;

	// Deoccluder optional-capability rule: it needs a sweep origin, which it derives
	// from FollowTarget or LookAtTarget. A Shot implementing neither makes the
	// Extension a per-frame no-op (Runtime logs an L0 Warning). Surface it early.
	Register(UOCFDeoccluderExtension::StaticClass(),
		[](const UOCFExtension* Ext, const UOCFShot* Shot, TArray<FOCFValidationIssue>& Out)
		{
			const UClass* ShotClass = Shot->GetClass();
			const bool bHasFollow = ShotClass->ImplementsInterface(UOCFFollowTargetTrait::StaticClass());
			const bool bHasLookAt = ShotClass->ImplementsInterface(UOCFLookAtTargetTrait::StaticClass());
			if (bHasFollow || bHasLookAt) return;

			FOCFValidationIssue Issue;
			Issue.Severity = EOCFValidationSeverity::Warning;
			Issue.Category = FName(TEXT("Extensions"));
			Issue.ObjectName = Ext->GetName();
			Issue.Message = FText::Format(
				LOCTEXT("DeoccluderNoOrigin",
					"Deoccluder [{0}] needs a sweep origin: this Shot implements neither FollowTarget nor LookAtTarget, so the Extension will no-op at runtime."),
				FText::FromString(Ext->GetName()));
			Out.Add(MoveTemp(Issue));
		});
}

#undef LOCTEXT_NAMESPACE
