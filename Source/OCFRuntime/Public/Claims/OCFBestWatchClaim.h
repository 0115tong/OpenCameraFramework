// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Templates/SubclassOf.h"
#include "Claims/OCFMultiMemberCameraClaim.h"
#include "Core/OCFBlendTypes.h"
#include "OCFBestWatchClaim.generated.h"

class UOCFWatchShot;

// ─────────────────────────────────────────────────────────────
// Concrete intent Claim: QUALITY-SELECTED multi-angle watch — the reference use of evaluate-then-select
// (a "clear shot" style camera: pick the best of several rigs serving the same intent by self-evaluated quality).
//
// Per frame the Claim runs a speculative PROBE pass over every authored angle: capture -> inject -> eager
// evaluate -> geometric score -> RESTORE. Every probe rolls back — losers AND the eventual pick — so the
// probe pass is state-free and the single real evaluation below is the only state advance this frame
// (contribution set == kept-state set; a discarded probe never happened). The pick then flows
// through the standard multi-member machinery: switch detection, intra-Claim transition policy (default
// hard cut), contribution set, Continuity declaration.
//
// Evaluate-then-select rules, all honored here:
//   • selection is Claim-internal — probe outputs never touch Priority / ActivationOrder / Manager order;
//   • every probe reads the same frame-input view (watch angles consume none, but the discipline holds);
//   • the geometric score judges THIS frame's probe output only (line-of-sight + distance fit);
//   • the warm/stale asymmetry is EXPLICIT: probes run from each member's last-kept state (stale for idle
//     angles — fine for watch rigs, whose position is anchor-driven), and the incumbent must be beaten by
//     IncumbentBonus before a switch (hysteresis as a declared tie-break input, not an implicit warm bias).
//
// Cost: N probes + 1 real evaluation per frame (N = angle count; intended for small N).
// ─────────────────────────────────────────────────────────────
UCLASS(ClassGroup = (OCF), meta = (BlueprintSpawnableComponent), DisplayName = "OCF Best Watch Claim")
class OCFRUNTIME_API UOCFBestWatchClaim : public UOCFMultiMemberCameraClaim
{
	GENERATED_BODY()

public:
	UOCFBestWatchClaim();

	// Angle anchors; one owned member Shot is instanced per anchor (index-aligned).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OCF|BestWatch")
	TArray<TObjectPtr<AActor>> AngleAnchors;

	// The subject every angle watches — the look-at target and the line-of-sight / distance reference.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OCF|BestWatch")
	TObjectPtr<AActor> WatchedSubject = nullptr;

	// The expression class instanced per angle (a BP watch-shot with its solver assembly in production).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OCF|BestWatch")
	TSubclassOf<UOCFWatchShot> AngleShotClass;

	// ── Geometric quality knobs (the score judges this frame's probe output only) ──

	// Score penalty when the subject is occluded from the probed camera position (the dominant term).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OCF|BestWatch|Quality")
	float OcclusionPenalty = 10.f;

	// Preferred camera-to-subject distance; deviation is penalized proportionally (0 disables the term).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OCF|BestWatch|Quality")
	float PreferredDistance = 600.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OCF|BestWatch|Quality")
	float DistanceWeight = 1.f;

	// Hysteresis: a challenger must beat the incumbent by this margin (the explicit warm/stale tie-break).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OCF|BestWatch|Quality")
	float IncumbentBonus = 0.25f;

	// Intra-Claim policy for angle switches. Default hard cut (deliberate RE-style angle changes);
	// opt into a smooth local transition by setting bHardCut = false + a duration.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OCF|BestWatch")
	FOCFBlendPolicy AngleSwitchPolicy;

protected:
	// Probe-then-select runs FIRST, then the standard multi-member flow executes the pick.
	virtual bool ProduceProposal(float DeltaTime, FOCFClaimEvalResult& OutResult) override;
	virtual UOCFShot* SelectActiveShot() override;
	virtual void InjectSelectedMemberInput(UOCFShot* Member) override;
	virtual FOCFBlendPolicy GetIntraTransitionPolicy(const UOCFShot* From, const UOCFShot* To) const override;
	// Data-readiness predicate for this intent. Also answers OnDirectorModeRestored (base default).
	virtual bool HasGameplayReason() const override;

	// Line-of-sight check from a probed camera position to the subject (ECC_Visibility trace, ignoring
	// the subject / owner / anchors). Virtual so tests script visibility without a collision world.
	virtual bool IsSubjectVisibleFrom(const UOCFShot* Member, const FVector& ViewPosition) const;

	// Instance creation seam: production instances AngleShotClass; tests substitute fixture members.
	virtual UOCFShot* CreateAngleInstance(int32 Index);

	// The speculative probe pass (capture -> inject -> evaluate -> score -> restore, every angle).
	// Updates QualitySelected; keeps the previous pick when no probe succeeds this frame.
	void RunQualityProbe(float DeltaTime);
	float ScoreProbeOutput(const UOCFShot* Member, const FOCFPipelineState& Probe) const;

	UOCFShot* EnsureAngleInstance(int32 Index);
	AActor* FindAnchorForInstance(const UOCFShot* Member) const;

	// Per-angle owned members, index-aligned with AngleAnchors (stable instances — reference identity
	// drives the multi-member switch detection).
	UPROPERTY(Transient)
	TArray<TObjectPtr<UOCFShot>> AngleInstances;

	// This frame's quality pick, consumed by SelectActiveShot.
	UPROPERTY(Transient)
	TObjectPtr<UOCFShot> QualitySelected = nullptr;
};
