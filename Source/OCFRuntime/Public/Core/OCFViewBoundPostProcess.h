// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

struct FOCFPipelineState;

// ─────────────────────────────────────────────────────────────
// View-bound PostProcess boundary (a deliberate design decision — the three-way PP split):
//   1. World / TA look (volumes, global LUT, grading, weather)  → NOT OCF's; volumes stay upstream.
//   2. View-bound contribution (lens & camera expression)        → what a Claim may AUTHOR.
//   3. Gameplay screen FX                                        → camera modifiers / gameplay systems.
// The type system cannot tell shot-local grading from world grading (same bOverride_ fields), so the
// boundary is a FIELD-CAPABILITY allowlist: it cannot prove intent, but it makes crossing the line a
// deliberate, recorded project decision (UOCFRuntimeSettings widening) instead of a drive-by write.
// Enforcement is STRUCTURAL and lives at the single choke point every produce path crosses
// (UOCFCameraClaim::ProduceAndRecord — first evaluation AND same-frame re-evaluation); EngineSeed
// capture deliberately bypasses it: engine reality passes through untouched.
// ─────────────────────────────────────────────────────────────

namespace OCFViewBoundPP
{
	// The framework's default view-bound allowlist: bOverride_ flag names of FPostProcessSettings a
	// Claim may author without project widening. Lens / camera-expression fields only.
	OCFRUNTIME_API const TArray<FName>& GetFrameworkDefaultAllowlist();

	// Strips every non-view-bound authored element from ALL PostProcess entries of State, in place:
	// clears bOverride_ flags outside the combined allowlist (framework default + project widening),
	// empties WeightedBlendables (no override gate in the engine — arbitrary IBlendableInterface
	// execution is a bypass, never an authored contribution), and defensively clears the editor-only
	// PreviewBlendable. Each stripped element's name lands ONCE in OutStripped (the caller owns
	// attribution and dedup across frames). Game-thread only.
	OCFRUNTIME_API void SanitizeAuthoredContribution(FOCFPipelineState& State, TArray<FName>& OutStripped);
}
