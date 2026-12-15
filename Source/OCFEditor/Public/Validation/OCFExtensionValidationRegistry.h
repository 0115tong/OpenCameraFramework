// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Validation/OCFShotValidation.h"

class UOCFShot;
class UOCFExtension;

// ─────────────────────────────────────────────────────────────
// Per-class Extension validation registry (L3 save-time validation; editor-side only)
//
// Lives entirely in OCFEditor — Runtime Extension base classes carry NO
// validation virtuals. The framework registers built-in rules (e.g. Deoccluder)
// at module startup; downstream plugins may register rules for their own
// Extension subclasses from their own editor modules.
//
// Dispatch walks the Extension's class hierarchy upward and applies the most
// derived registered rule (subclasses inherit a base rule unless they register
// their own). Results fold into the same FOCFValidationIssue stream consumed by
// both L2 and L3.
// ─────────────────────────────────────────────────────────────

using FOCFExtensionValidatorFn = TFunction<void(const UOCFExtension* /*Ext*/, const UOCFShot* /*Shot*/, TArray<FOCFValidationIssue>& /*OutIssues*/)>;

class OCFEDITOR_API FOCFExtensionValidationRegistry
{
public:
	static FOCFExtensionValidationRegistry& Get();

	// Register a rule for an exact Extension class. A later registration for the
	// same class overwrites the previous one.
	void Register(UClass* ExtClass, FOCFExtensionValidatorFn Fn);

	// Apply the most-derived registered rule for this Extension instance (if any).
	void Validate(const UOCFExtension* Ext, const UOCFShot* Shot, TArray<FOCFValidationIssue>& OutIssues) const;

	// Register framework-provided rules (Deoccluder, ...). Idempotent.
	void RegisterBuiltins();

private:
	TMap<UClass*, FOCFExtensionValidatorFn> Rules;
	bool bBuiltinsRegistered = false;
};
