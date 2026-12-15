// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "OCFTypes.generated.h"

// ─────────────────────────────────────────────────────────────
// Enums
// ─────────────────────────────────────────────────────────────

UENUM(BlueprintType)
enum class EOCFStage : uint8 { Pose, Noise, Finalize };

// A resident Claim is either ENGAGED (Candidate: evaluated and electable) or on STANDBY (never electable;
// evaluated only if warm or still feeding the picture). Gameplay stand-down, a gameplay reason that does not
// hold, and Director isolation are three causes of the same Standby state. Disabled = not resident.
UENUM(BlueprintType)
enum class EOCFCandidateStatus : uint8 { Candidate, Standby, Disabled };

// What a Claim costs while it is on standby: the explicit, authored warm-or-not choice.
//   Cold: not evaluated while on standby. Engaging resets the member and starts from fresh solver state.
//   Warm: evaluated every frame while on standby (whenever its data is there and no Director excludes it), so
//         engaging continues from live state. This is paid for every frame the Claim exists.
UENUM(BlueprintType)
enum class EOCFStandbyMode : uint8 { Cold, Warm };

// Resident Claims by what they cost this frame (AOCFManager::GetParticipationStats).
USTRUCT(BlueprintType)
struct OCFRUNTIME_API FOCFParticipationStats
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "OCF|Debug")
	int32 Resident = 0;

	// Engaged: evaluated and electable.
	UPROPERTY(BlueprintReadOnly, Category = "OCF|Debug")
	int32 Engaged = 0;

	// On standby but evaluated: warm, or cold and still feeding the picture.
	UPROPERTY(BlueprintReadOnly, Category = "OCF|Debug")
	int32 StandbyEvaluated = 0;

	// On standby and not evaluated.
	UPROPERTY(BlueprintReadOnly, Category = "OCF|Debug")
	int32 StandbyIdle = 0;
};

// A Claim's per-frame declaration of whether its output continuously evolves from its OWN
// previous-frame output. Continuity is declared by the producer, never inferred by the consumer
// (the Manager never diffs member identity to guess a cut). Unknown is a dev-time default only — a produced
// output left Unknown ensures (dev) and is treated as Cut (runtime). Continuous = no temporal discontinuity;
// Cut = the Manager must flag bGameCameraCutThisFrame.
//
// Plain UENUM() by design: this type only travels inside the Claim PRODUCTION layer
// (FOCFClaimEvalResult / FOCFProposal), and Claim production is C++ only — see the authoring
// boundary at UOCFCameraClaim. BlueprintType here would advertise a BP reachability that does not exist.
UENUM()
enum class EOCFOutputContinuity : uint8 { Unknown, Continuous, Cut };

// The Claim's role in a frame's FINAL image. The Manager writes it after the final output is
// composed (post-blend-advance, AOCFManager::UpdateExpressionVisibility) — it drives that frame's visible
// expression callbacks, and it is the context a Claim reads on its NEXT evaluation to decide smooth /
// delay / Cut as a blend endpoint. It is NOT a "freeze member selection" flag (an approach that was
// tried in an early prototype and abandoned).
//
// Plain UENUM() by design: production-layer type (FOCFClaimFrameContext), same rationale as
// EOCFOutputContinuity above.
UENUM()
enum class EOCFClaimScreenRole : uint8 { NotVisible, Winner, BlendSource, BlendDestination };

UENUM(BlueprintType)
enum class EOCFProduceStatus : uint8 { Active, BlendingOut, BlendingIn, Yielded };

UENUM(BlueprintType, Meta = (Bitflags, UseEnumValuesAsMaskValuesInEditor = "true"))
enum class EOCFBlendHint : uint8
{
	None                  = 0,
	NoOrientationBlend    = 1 << 0,   // Orientation is not blended; the Destination end's orientation is used throughout
	PreserveLookAtFocus   = 1 << 1,   // If both ends have a valid ReferenceLookAt, orientation looks at the blended focus point
	// Deliberately no "ignore previous damping" hint: resetting Solver cross-frame state is a state-reset
	// directive, not a blend-interpolation hint. Use FOCFTransitionRule::bResetDestNodeStates instead
	// (the Manager then resets the destination member via UOCFCameraClaim::ResetMemberSolverStates).
};
ENUM_CLASS_FLAGS(EOCFBlendHint);

UENUM(BlueprintType)
enum class EOCFBlendType : uint8 { Linear, EaseIn, EaseOut, EaseInOut, Custom };

// Per-entry blend rule for a scalar CustomBlendable. There is deliberately no Slerp rule: spherical
// interpolation has no meaning for a single float, and a BP-visible enum value that silently lerps would
// be a dead surface (what is unsupported must be a structural fact, not a comment). An angular blendable,
// if one ever exists, gets its own explicit rule.
UENUM(BlueprintType)
enum class EOCFBlendableBlendRule : uint8 { Lerp, Step };

// ─────────────────────────────────────────────────────────────
// Runtime-internal transition state (endpoint kinds / snapshot origins / request kinds) — NOT a
// Blueprint API surface. Plain UENUM() keeps reflection for StaticEnum debug printing and UHT while
// shrinking the BP type surface: no downstream BP variable of these types can exist, which makes the
// internal-only status a structural fact rather than a comment. The C++ headers stay public.
// ─────────────────────────────────────────────────────────────

UENUM()
enum class EOCFTransitionEndpointKind : uint8
{
	None,              // No endpoint
	LiveClaim,         // An active Claim that has a Proposal this frame
	FrozenSnapshot,    // A frozen Pipeline State snapshot
	EngineSeed         // The engine's native POV — OCF has not produced a view yet
};

UENUM()
enum class EOCFSnapshotOrigin : uint8
{
	ShotDeparture,     // Captured when an endpoint (a Claim) departs (historical name: it predates Claims)
	InterruptedBlend,  // The mid-blend frame captured when a blend is interrupted
	ExternalCapture    // Reserved
};

UENUM()
enum class EOCFTransitionKind : uint8
{
	InitialClaim,      // EngineSeed → LiveClaim
	ClaimToClaim,      // LiveClaim → LiveClaim
	FromFrozen         // FrozenSnapshot → LiveClaim
};

UENUM(BlueprintType, Meta = (Bitflags, UseEnumValuesAsMaskValuesInEditor = "true"))
enum class EOCFStageMask : uint8
{
	None     = 0        UMETA(Hidden),
	Pose     = 1 << 0,
	Noise    = 1 << 1,
	Finalize = 1 << 2,
	All      = Pose | Noise | Finalize
};
ENUM_CLASS_FLAGS(EOCFStageMask);

// Heading source for the vehicle-family Pose solvers (VehicleChasePose / VehicleOrbitPose).
// Lives in the shared types header: the solvers intentionally do not share a solver base,
// but a BP-facing enum must have exactly one definition.
UENUM(BlueprintType)
enum class EOCFVehicleHeadingSource : uint8
{
	// Direction of travel from the target's velocity. Falls back to frame-to-frame PositionDelta
	// when GetVelocity() is unreliable (e.g. SetActorLocation-moved actors with no MovementComponent
	// / physics return zero), then to the last good heading when truly stationary.
	Velocity        UMETA(DisplayName = "Velocity (PositionDelta + last-good fallback)"),
	// The target's facing direction (GetActorForwardVector). Always valid — no fallback needed.
	TargetForward   UMETA(DisplayName = "Target Forward"),
};

UENUM(BlueprintType)
enum class EOCFTakeoverTrack : uint8
{
	PassiveEngineViewTarget,
	ActiveDeclaration
};

UENUM(BlueprintType)
enum class EOCFTakeoverEndReason : uint8
{
	EngineViewTargetReturnedToOCF,
	ActiveDeclarationsReleased
};

// First blocking gate explaining why a Claim is not currently the Manager's elected Winner
// (returned by AOCFManager::DiagnoseClaim and displayed in `showdebug OCF` + `ocf.Debug.Candidates`).
UENUM(BlueprintType)
enum class EOCFClaimBlockReason : uint8
{
	None,                       // Claim is the current Winner (or engaged awaiting first arbitration tick)
	InvalidClaim,               // Claim pointer is null or invalid
	ExternalTakeover,           // OCF yielded to Sequencer / external ViewTarget / AcquireExternalTakeover
	NotRegistered,              // Not resident in this Manager's Candidate set
	PendingRemoval,             // UnregisterClaim or SelfEvict is pending
	NotLocallyPossessed,        // bStandDownUnlessLocallyPossessed is true and owner is not locally possessed
	StoodDownByGameplay,        // StandDownReasons holds one or more gameplay stand-down tokens
	MissingGameplayData,        // HasGameplayReason() returned false (missing ShotClass, target, anchor, or zone)
	DirectorIsolated,           // ActiveDirector excludes RequiredDirectorModeTag
	NoProposalProduced,         // Engaged, but Shot evaluation failed (e.g. missing PoseSolver or solver returned false)
	LowerPriority,              // Outranked by a higher-Priority Claim
	TieBreakActivationOrder     // Equal Priority, lost deterministic tie-break to a higher ActivationOrder Claim
};

// Specificity tier matched inside UOCFTransitionPolicyAsset::FindMatchingRule.
UENUM()
enum class EOCFTransitionRuleMatchTier : uint8
{
	None,
	Exact,
	SingleWildcard,
	GlobalWildcard
};

// ─────────────────────────────────────────────────────────────
// Stage mask helpers
// ─────────────────────────────────────────────────────────────

namespace OCFStageMask
{
	inline uint8 FromStage(EOCFStage S) { return 1 << static_cast<uint8>(S); }
}

// ─────────────────────────────────────────────────────────────
// Channel masks — runtime write-protection legal masks
// ─────────────────────────────────────────────────────────────

namespace OCFChannel
{
	constexpr uint8 RawPosition           = 1 << 0;
	constexpr uint8 RawOrientation        = 1 << 1;
	constexpr uint8 CorrectionPosition    = 1 << 2;
	constexpr uint8 CorrectionOrientation = 1 << 3;
	// 'Reference' channel (geometric reference state) — independent of Raw/Correction.
	constexpr uint8 ReferenceUp           = 1 << 4;
	constexpr uint8 ReferenceLookAt       = 1 << 5;
	// PostProcess channel: the view-bound PP contribution stack on the Pipeline State
	// (weighted entries; semantic boundary and enforcement: see OCFViewBoundPostProcess.h).
	constexpr uint8 PostProcess           = 1 << 6;
	// Lens channel: AspectRatio / bConstrainAspectRatio / ProjectionMode / OrthoWidth — the
	// engine-boundary view attributes ToMinimalViewInfo writes out in full. Same writers as PostProcess
	// (both are lens-adjacent view configuration). FOV is deliberately NOT a channel: any solver or extension
	// may write it (last writer wins), and conflicts are surfaced by FOCFWriteTracker multi-writer detection instead.
	constexpr uint8 Lens                  = 1 << 7;
	constexpr uint8 Raw                   = RawPosition | RawOrientation;
	constexpr uint8 Correction            = CorrectionPosition | CorrectionOrientation;
	constexpr uint8 Reference             = ReferenceUp | ReferenceLookAt;

	inline uint8 GetLegalMaskForStage(EOCFStage Stage)
	{
		switch (Stage)
		{
		case EOCFStage::Pose:      return Raw | ReferenceUp | ReferenceLookAt | PostProcess | Lens;  // full pose + reference; lens + lens-driven PP (e.g. DoF)
		case EOCFStage::Noise:     return Correction;                                                // transform noise only
		case EOCFStage::Finalize:  return Correction | PostProcess | Lens;                           // grading / final PP + lens trims (e.g. letterboxing)
		default:                   return 0;
		}
	}
}
