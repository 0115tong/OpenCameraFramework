// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Core/OCFCameraClaim.h"
#include "Core/OCFBlendTypes.h"     // FOCFBlendPolicy
#include "Core/OCFPipelineState.h"
#include "OCFMultiMemberCameraClaim.generated.h"

// ─────────────────────────────────────────────────────────────
// Local transition source — the From end of a Claim-INTERNAL transition. This is NOT a Manager
// FOCFTransitionEndpoint and never enters Claim<->Claim transition-rule matching.
//   • LiveShot       — From is a re-evaluatable outgoing member (re-evaluated each blend frame for continuity).
//   • FrozenMidBlend — From is a frozen intermediate output, captured when a local blend was interrupted by a
//                      new switch. It cannot Evaluate; it is a static value and is continuous by definition.
// ─────────────────────────────────────────────────────────────
enum class EOCFClaimLocalSourceKind : uint8
{
	LiveShot,
	FrozenMidBlend
};

struct FOCFClaimLocalSource
{
	EOCFClaimLocalSourceKind Kind = EOCFClaimLocalSourceKind::LiveShot;
	TWeakObjectPtr<UOCFShot> ShotRef;
	FOCFPipelineState SnapshotState;   // valid when Kind == FrozenMidBlend
};

// ─────────────────────────────────────────────────────────────
// A Claim that orchestrates 0..N member Shots and still collapses to ONE Proposal per frame.
//
// A member switch is either a HARD cut (default) or a SMOOTH local transition (when GetIntraTransitionPolicy
// opts the From/To pair in). A smooth transition blends the two members' outputs INSIDE the Claim and declares
// Continuity = Continuous — no Manager member-diff, no special-case "this is a local blend" flag (an approach
// an early prototype tried and abandoned). Interrupting a smooth transition freezes the current blend output
// as a FrozenMidBlend From and starts a new transition from it, keeping the local session FLAT (no unbounded
// blend tree).
// ─────────────────────────────────────────────────────────────
UCLASS(Abstract, BlueprintType, Blueprintable)
class OCFRUNTIME_API UOCFMultiMemberCameraClaim : public UOCFCameraClaim
{
	GENERATED_BODY()

public:
#if !UE_BUILD_SHIPPING
	virtual bool GetDebugIntraBlendSummary(FString& OutSummary) const override;
#endif

protected:
	// Must return a STABLE per-expression instance (cache it) so reference identity detects a member switch
	// across frames (expression selection reads no member output / quality).
	virtual UOCFShot* SelectActiveShot() override
		PURE_VIRTUAL(UOCFMultiMemberCameraClaim::SelectActiveShot, return nullptr;);

	// The intra-Claim transition policy for a member pair. DEFAULT = hard cut (a multi-member
	// Claim that does not opt in behaves like a hard switch). Return bHardCut=false + BlendDuration>0 to smooth
	// a specific From/To pair. Pair completeness CANNOT be checked by save-time asset validation: the policy
	// is a C++ virtual over live Shot instances — save time has nothing to enumerate. The guarantee is
	// carried by this default (an undeclared pair is a hard cut, never undefined) plus the
	// intra-transition test matrix.
	virtual FOCFBlendPolicy GetIntraTransitionPolicy(const UOCFShot* From, const UOCFShot* To) const;

	// Overrides the producer (NOT EvaluateClaim — frame-input capture stays centralized on the base).
	virtual bool ProduceProposal(float DeltaTime, FOCFClaimEvalResult& OutResult) override;

	// The member that contributed last frame (steady) / the local-transition target — drives switch detection.
	TWeakObjectPtr<UOCFShot> LastContributingMember;

	// Local transition state: a flat From/To/Alpha session — NOT a Manager BlendSession, NOT nested
	// arbitration. Interrupting a blend freezes the current output as a FrozenMidBlend From.
	bool bLocalBlending = false;
	FOCFClaimLocalSource LocalFrom;
	TWeakObjectPtr<UOCFShot> LocalTo;
	float LocalElapsed = 0.f;
	FOCFBlendPolicy LocalPolicy;
	FOCFPipelineState LastOutput;   // last produced output — frozen as the From on a mid-blend re-switch
};
