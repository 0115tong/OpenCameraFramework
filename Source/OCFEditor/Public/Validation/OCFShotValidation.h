// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class UOCFShot;

// ─────────────────────────────────────────────────────────────
// Shared validation truth-source (L2 Inline + L3 Save-time)
//
// OCF's editor feedback is organized in four layers:
//   L0 — Runtime debug: log diagnostics, debug viewport, world-space pose drawing, cvars. The final
//        check for every creation path (BP assets, C++ construction, runtime-spawned objects).
//   L1 — Picker filters: class pickers only offer Solver / Extension types compatible with the slot.
//   L2 — Inline feedback: Details-panel rows while properties are being edited.
//   L3 — Save-time validation: editor validators; Errors block the save.
//
// One issue model, gathered once. L2 (IDetailCustomization) renders every issue
// as a Details row; L3 (UEditorValidatorBase) maps issues to AssetFails /
// AssetWarning. Two orthogonal dimensions:
//   • Severity — drives the L2 icon and the L3 Fails-vs-Warning mapping.
//   • Scope    — whether L3 considers the issue at all.
// ─────────────────────────────────────────────────────────────

enum class EOCFValidationSeverity : uint8
{
	Info,     // L2 info icon; (at L3, treated as advisory if surfaced)
	Warning,  // L2 warning icon; L3 AssetWarning (advisory, non-blocking)
	Error,    // L2 warning icon; L3 AssetFails (blocks save)
};

// Orthogonal to severity: controls whether an issue enters L3 save-time validation.
enum class EOCFValidationScope : uint8
{
	InlineOnly,     // L2 Details panel only; L3 ignores it (never fires the engine's
	                // "Validation failed when saving" advisory notification).
	SaveAndInline,  // surfaced by both L2 and L3.
};

struct FOCFValidationIssue
{
	EOCFValidationSeverity Severity = EOCFValidationSeverity::Warning;
	EOCFValidationScope    Scope    = EOCFValidationScope::SaveAndInline;

	// L2 routes to this Details category (e.g. "Pipeline|Pose" / "Identity" /
	// "Extensions"). L3 ignores it.
	FName Category;

	FText Message;

	// Optional — e.g. the offending Extension element name. Empty otherwise.
	FString ObjectName;
};

namespace OCFShotValidation
{
	// AND across all required Traits: returns the names of Traits the Shot class
	// does not implement. (Shared here so L2 and L3 use a single source of truth.)
	OCFEDITOR_API TArray<FString> CollectMissingTraits(const UClass* ShotClass, const TArray<UClass*>& RequiredTraits);

	// Gather all structural + non-blocking issues for a Shot: required slots, Solver /
	// Extension Trait mismatch, identity tag, and the per-class Extension
	// validation registry results.
	OCFEDITOR_API void GatherShotIssues(const UOCFShot* Shot, TArray<FOCFValidationIssue>& OutIssues);
}
