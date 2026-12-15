// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Camera/CameraTypes.h"
#include "Engine/Scene.h"   // FPostProcessSettings (the PostProcess channel payload)
#include "Core/OCFTypes.h"
#include "OCFPipelineState.generated.h"

// ─────────────────────────────────────────────────────────────
// Custom Blendable Entry
// ─────────────────────────────────────────────────────────────

USTRUCT(BlueprintType)
struct OCFRUNTIME_API FOCFCustomBlendableEntry
{
	GENERATED_BODY()

	UPROPERTY(Category = "OCF|CustomBlendableEntry", EditAnywhere, BlueprintReadWrite)
	FName Key;

	UPROPERTY(Category = "OCF|CustomBlendableEntry", EditAnywhere, BlueprintReadWrite)
	float Value = 0.f;

	UPROPERTY(Category = "OCF|CustomBlendableEntry", EditAnywhere, BlueprintReadWrite)
	EOCFBlendableBlendRule BlendRule = EOCFBlendableBlendRule::Lerp;
};

// ─────────────────────────────────────────────────────────────
// Weighted PostProcess entry — the PostProcess channel payload: a VIEW-BOUND PP CONTRIBUTION
// (PP ownership is split three ways: the world / technical-art look stays with PP volumes, gameplay
// screen FX with camera modifiers; a Claim authors only the lens/camera-expression slice, enforced by
// the view-bound allowlist sanitizer at production time — OCFViewBoundPostProcess).
// The renderer consumes camera post process as a WEIGHTED STACK (the view-target POV's settings plus
// the camera manager's cached PP blends); FPostProcessSettings has no member-wise lerp. OCF therefore
// carries PP the same way: a small list of (Settings, Weight) entries. Blending scales the two sides'
// weights by (1-Alpha)/Alpha and keeps the entries — settings are never merged.
// Weight semantics (by design): Weight is an INTENSITY the renderer consumes per entry — a
// producer's stack is NOT required to sum to 1, and no normalization is applied anywhere. The
// (1-Alpha)/Alpha crossfade preserves a unit sum whenever both ends publish one. At the engine
// handoff each entry's weight is clamped to [0,1] (mirroring the renderer); the stored value stays.
// ─────────────────────────────────────────────────────────────

USTRUCT(BlueprintType)
struct OCFRUNTIME_API FOCFWeightedPostProcess
{
	GENERATED_BODY()

	UPROPERTY(Category = "OCF|WeightedPostProcess", EditAnywhere, BlueprintReadWrite)
	FPostProcessSettings Settings;

	UPROPERTY(Category = "OCF|WeightedPostProcess", EditAnywhere, BlueprintReadWrite)
	float Weight = 1.f;
};

// ─────────────────────────────────────────────────────────────
// 'Reference' channel support types (geometric reference state)
// Defined before FOCFChannelSnapshot / FOCFPipelineState — both hold them by value.
// ─────────────────────────────────────────────────────────────

// ReferenceLookAt's explicit none — bool gate, never a special placeholder / NaN / huge coord
// (those make BP, serialization, debug HUD, and snapshot diff unreliable).
USTRUCT(BlueprintType)
struct OCFRUNTIME_API FOCFOptionalPoint
{
	GENERATED_BODY()

	UPROPERTY(Category = "OCF|OptionalPoint", BlueprintReadWrite)
	bool bValid = false;

	UPROPERTY(Category = "OCF|OptionalPoint", BlueprintReadWrite)
	FVector Value = FVector::ZeroVector;
};

// Safe up-vector: zero / non-finite (NaN/Inf) falls back to WorldUp, so ReferenceUp is always a
// valid unit vector (aligns with Cinemachine length-1 contract). Every ReferenceUp write/interp
// site routes through this (post-Pose invariant, FOCFPipelineState::Blend, pose solver look solves).
inline FVector OCFSafeUp(const FVector& In)
{
	if (In.ContainsNaN()) { return FVector::UpVector; }   // ContainsNaN also covers Inf
	const FVector N = In.GetSafeNormal();
	return N.IsNearlyZero() ? FVector::UpVector : N;
}

// PostProcess ENGINE-HANDOFF weight: mirrors what FSceneView::OverridePostProcessSettings
// will do with the value — clamp to [0,1] (a per-entry blend factor) and treat non-finite as
// no-contribution — at OCF's side of the boundary, so the contract has no silent gap. Applied ONLY
// at the two hand-off points (ToMinimalViewInfo POV entry, cached-PP injection); the authored value
// inside the Pipeline State is preserved for blending, snapshots and diagnostics. The dev ensure
// signals the authoring slip once per call site.
inline float OCFEngineHandoffPPWeight(float Weight)
{
	if (!FMath::IsFinite(Weight))
	{
		ensureMsgf(GIsAutomationTesting,
			TEXT("OCF: non-finite PostProcess entry weight at the engine handoff — delivered as 0."));
		return 0.f;
	}
	if (Weight < 0.f || Weight > 1.f)
	{
		ensureMsgf(GIsAutomationTesting,
			TEXT("OCF: PostProcess entry weight %f outside [0,1] at the engine handoff — clamped (the renderer clamps per-entry weights)."), Weight);
		return FMath::Clamp(Weight, 0.f, 1.f);
	}
	return Weight;
}

// ─────────────────────────────────────────────────────────────
// Pipeline State
// ─────────────────────────────────────────────────────────────

USTRUCT(BlueprintType)
struct OCFRUNTIME_API FOCFPipelineState
{
	GENERATED_BODY()

	// Raw channel (Pose writes)
	UPROPERTY(Category = "OCF|PipelineState", BlueprintReadWrite)
	FVector RawPosition = FVector::ZeroVector;

	UPROPERTY(Category = "OCF|PipelineState", BlueprintReadWrite)
	FRotator RawOrientation = FRotator::ZeroRotator;

	// Correction channel (Noise / Finalize / Extension write)
	UPROPERTY(Category = "OCF|PipelineState", BlueprintReadWrite)
	FVector PositionCorrection = FVector::ZeroVector;

	UPROPERTY(Category = "OCF|PipelineState", BlueprintReadWrite)
	FRotator OrientationCorrection = FRotator::ZeroRotator;

	// Final (computed by ComputeFinal, read-only to pipeline participants)
	UPROPERTY(Category = "OCF|PipelineState", BlueprintReadOnly)
	FVector FinalPosition = FVector::ZeroVector;

	UPROPERTY(Category = "OCF|PipelineState", BlueprintReadOnly)
	FRotator FinalOrientation = FRotator::ZeroRotator;

	// FOV and blend hints: seeded from the Shot's config every frame; any solver or extension may override
	// them (no channel protection — FOV multi-writes are reported by FOCFWriteTracker).
	UPROPERTY(Category = "OCF|PipelineState", BlueprintReadWrite)
	float FOV = 90.f;

	UPROPERTY(Category = "OCF|PipelineState", BlueprintReadWrite, Meta = (Bitmask, BitmaskEnum = "/Script/OCFRuntime.EOCFBlendHint"))
	uint8 BlendHint = 0;

	// Lens channel (OCFChannel::Lens, Pose|Finalize legal): the engine-boundary view
	// attributes OCF AUTHORS while it produces (a lossless boundary, not a wider ownership claim —
	// the world / technical-art look stays with the volume system). Seeded from the Shot's lens config (like
	// FOV) and written out in full by ToMinimalViewInfo, so the engine boundary never silently
	// re-defaults them again. Engine-seeded states capture them from the real POV (passthrough).
	UPROPERTY(Category = "OCF|PipelineState", BlueprintReadWrite)
	float AspectRatio = 1.777778f;

	UPROPERTY(Category = "OCF|PipelineState", BlueprintReadWrite)
	bool bConstrainAspectRatio = false;

	UPROPERTY(Category = "OCF|PipelineState", BlueprintReadWrite)
	TEnumAsByte<ECameraProjectionMode::Type> ProjectionMode = ECameraProjectionMode::Perspective;

	UPROPERTY(Category = "OCF|PipelineState", BlueprintReadWrite)
	float OrthoWidth = 512.f;

	// PostProcess channel (masked — OCFChannel::PostProcess; Pose and Finalize may write).
	// ARRAY ORDER IS APPLICATION ORDER: the engine consumes camera PP as Base cached
	// entries first, then the POV entry (ULocalPlayer::CalcSceneView) — so the Manager feeds entries
	// 0..N-2 into the cached-PP stack as VTBlendOrder_Base and the LAST entry rides the view-target
	// POV. A blend product appends Destination entries after Source, so the incoming side arrives on
	// top — the engine's own incoming-view-target precedent. Engine Override entries (pending view
	// target, modern camera shakes) stay above ALL OCF entries.
	// NOT READABLE outside its writers: a mask-external pipeline call (Noise solver, any Extension)
	// sees an EMPTY array — the enforcement snapshot moves the payload out for the call's duration
	// (FOCFChannelSnapshot) instead of deep-copying multi-KB settings around every call.
	UPROPERTY(Category = "OCF|PipelineState", BlueprintReadWrite)
	TArray<FOCFWeightedPostProcess> PostProcessBlends;

	// 'Reference' channel (geometric reference state) —
	// independent of Raw/Correction, no Correction counterpart, NOT part of ComputeFinal / ToMinimalViewInfo.
	UPROPERTY(Category = "OCF|PipelineState", BlueprintReadWrite)
	FVector ReferenceUp = FVector::UpVector;        // invariant: SafeUp-clamped after the Pose stage

	UPROPERTY(Category = "OCF|PipelineState", BlueprintReadWrite)
	FOCFOptionalPoint ReferenceLookAt;              // bValid gates PreserveLookAtFocus

	// Extension payload: blendable entries that are opaque to the pipeline and arbitration layers; each
	// entry carries its own blend rule.
	UPROPERTY(Category = "OCF|PipelineState", BlueprintReadWrite)
	TArray<FOCFCustomBlendableEntry> CustomBlendables;

	// ReferenceUp normalization after the Pose stage (the ReferenceUp invariant): the Pose solver is the
	// sole legal up writer, and the up it solves with is the same local value it publishes (one coupled
	// solve). Solvers that publish no up keep the WorldUp initial value — the clamp still applies.
	void NormalizeReferenceAfterPoseStage()
	{
		ReferenceUp = OCFSafeUp(ReferenceUp);
	}

	// Position: additive. Orientation: quaternion compose. 'Reference' channel does NOT participate
	// in composition — it is geometric reference state, not a POV component.
	void ComputeFinal()
	{
		FinalPosition = RawPosition + PositionCorrection;
		FinalOrientation = FRotator(RawOrientation.Quaternion() * OrientationCorrection.Quaternion());
	}

	// Full engine-boundary write-out: transform + the whole lens block + the LAST
	// PostProcess entry (array-order application: the engine applies Base cached entries
	// BEFORE the POV entry, so the tail is the top of the stack — see the field comment). Only one
	// entry can ride a single FMinimalViewInfo; the Manager pushes entries 0..N-2 into the engine's
	// cached-PP stack after modifiers run. The weight passes the engine-handoff clamp; the stored
	// authored value is preserved.
	FMinimalViewInfo ToMinimalViewInfo() const
	{
		FMinimalViewInfo Info;
		Info.Location = FinalPosition;
		Info.Rotation = FinalOrientation;
		Info.FOV = FOV;
		Info.AspectRatio = AspectRatio;
		Info.bConstrainAspectRatio = bConstrainAspectRatio;
		Info.ProjectionMode = ProjectionMode;
		Info.OrthoWidth = OrthoWidth;
		if (PostProcessBlends.Num() > 0)
		{
			Info.PostProcessSettings = PostProcessBlends.Last().Settings;
			Info.PostProcessBlendWeight = OCFEngineHandoffPPWeight(PostProcessBlends.Last().Weight);
		}
		else
		{
			Info.PostProcessBlendWeight = 0.f;
		}
		return Info;
	}

	// Blend two finalized Pipeline States at an already-eased Alpha (the caller applies the easing curve).
	// The single shared composite operator for BOTH the Manager-level Claim<->Claim blend and the
	// Claim-level intra-expression transition, so the two never diverge on ReferenceLookAt / BlendHint /
	// CustomBlendables. Position lerp, orientation slerp honoring NoOrientationBlend / PreserveLookAtFocus,
	// ReferenceUp, FOV and CustomBlendables. Writes Raw = Final on the result (a blended state is a
	// finished pose).
	//
	// ENDPOINT-EXACT: Alpha <= 0 returns A and Alpha >= 1 returns B exactly (in Final /
	// 'Reference' / lens space, normalized like every blend product). Every transition's Continuous
	// declaration rests on Blend(From, To, 0) == From — the hint-derived orientation paths do not
	// satisfy that, so endpoints never enter them. Same-side duplicate CustomBlendable keys collapse
	// deterministically in every blend product, endpoints included (first position, last-writer value).
	static FOCFPipelineState Blend(const FOCFPipelineState& A, const FOCFPipelineState& B, float Alpha);
};

// ─────────────────────────────────────────────────────────────
// Channel Snapshot — pre/post capture for write validation.
//
// USAGE CONTRACT: capture → (solver/extension call) → DiffAgainst → RestoreIllegalChannels, all on
// the SAME state with the SAME legal mask. The PostProcess channel relies on this pairing (see below).
// ─────────────────────────────────────────────────────────────

USTRUCT()
struct OCFRUNTIME_API FOCFChannelSnapshot
{
	GENERATED_BODY()

	FVector RawPosition = FVector::ZeroVector;
	FRotator RawOrientation = FRotator::ZeroRotator;
	FVector PositionCorrection = FVector::ZeroVector;
	FRotator OrientationCorrection = FRotator::ZeroRotator;
	// 'Reference' channel — folded into the same over-reach diff system.
	FVector ReferenceUp = FVector::UpVector;
	FOCFOptionalPoint ReferenceLookAt;
	// Lens channel: plain POD copies, same diff/rollback treatment as the transform channels.
	float AspectRatio = 1.777778f;
	bool bConstrainAspectRatio = false;
	TEnumAsByte<ECameraProjectionMode::Type> ProjectionMode = ECameraProjectionMode::Perspective;
	float OrthoWidth = 512.f;
	// PostProcess channel — held by MOVE, not copy (the payload is multi-KB FPostProcessSettings; a
	// per-call deep copy was the pipeline's only non-trivial snapshot cost). When PostProcess is
	// OUTSIDE the legal mask, CaptureFrom swaps the array out of the state — the callee sees an EMPTY
	// PostProcessBlends (the channel is not readable outside its writers), any entry present post-call
	// was authored by the callee (a violation the diff now detects EXACTLY, in-place mutations
	// included, since there is nothing in place to mutate), and RestoreIllegalChannels moves the
	// original back. When PostProcess is INSIDE the mask nothing is captured — no diff, no rollback,
	// no cost.
	TArray<FOCFWeightedPostProcess> PostProcessBlends;

	// Captures for a specific legal mask (the PostProcess handling is mask-dependent, see above) —
	// NON-const State: a mask-external capture moves the PostProcess array out for the call.
	void CaptureFrom(FOCFPipelineState& State, uint8 LegalChannelMask);
	TArray<FName> DiffAgainst(const FOCFPipelineState& State, uint8 LegalChannelMask) const;

	// Structural enforcement: restore EVERY channel outside the legal mask from this snapshot —
	// identity when the writer behaved, rollback when it did not (including diff-invisible
	// mutations). An illegal write can never propagate downstream, Shipping included.
	// NON-const: hands the moved-out PostProcess array back to the state.
	void RestoreIllegalChannels(FOCFPipelineState& State, uint8 LegalChannelMask);
};

// ─────────────────────────────────────────────────────────────
// Write Tracker — per-frame FOV/Correction multi-writer detection
// ─────────────────────────────────────────────────────────────

USTRUCT()
struct OCFRUNTIME_API FOCFWriteTracker
{
	GENERATED_BODY()

	FName LastFOVWriter = NAME_None;
	float PreCallFOV = 0.f;
	FName LastCorrectionWriter = NAME_None;

	void BeginCall(const FOCFPipelineState& State);
	void EndCall(const FOCFPipelineState& State, FName WriterName);
	void ResetPerStage();
	void TrackCorrectionWrite(const FOCFChannelSnapshot& Pre, const FOCFPipelineState& Post,
		FName WriterName, EOCFStage Stage);
};
