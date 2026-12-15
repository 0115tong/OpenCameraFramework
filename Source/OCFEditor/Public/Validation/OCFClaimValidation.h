// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Validation/OCFShotValidation.h"   // FOCFValidationIssue — one issue model across Shot and Claim

class UOCFCameraClaim;

// ─────────────────────────────────────────────────────────────
// Claim-layer validation truth source. Shares the FOCFValidationIssue model with OCFShotValidation so L2
// Details customization and L3 save-time validation stay aligned. Checks:
//   • Registration hint    — InlineOnly Info when bAutoRegisterOnBeginPlay is disabled.
//   • Possession mismatch  — Warning when bStandDownUnlessLocallyPossessed is enabled on a non-Pawn Actor host.
//   • Bare ShotClass       — Error when any referenced ShotClass leaves PoseSolver empty.
//   • FixedCameraZoneClaim — duplicate ZoneKey across slots (ambiguous selection), null slot ShotClass.
//   • BestWatchClaim       — empty AngleAnchors, null AngleShotClass (either: no angle can ever exist).
//   • MultiTargetClaim     — empty Targets; Weights/Targets arity mismatch (silent mis-weighting).
// ─────────────────────────────────────────────────────────────

namespace OCFClaimValidation
{
	OCFEDITOR_API void GatherClaimIssues(const UOCFCameraClaim* Claim, TArray<FOCFValidationIssue>& OutIssues);
}
