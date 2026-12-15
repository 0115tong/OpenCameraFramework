// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Camera/PlayerCameraManager.h"
#include "Core/OCFTypes.h"
#include "Core/OCFPipelineState.h"
#include "Core/OCFBlendTypes.h"
#include "Core/OCFCameraClaim.h"
#include "Director/OCFDirectorAsset.h"
#include "Director/OCFTransitionPolicyAsset.h"
#include "OCFManager.generated.h"

// ─────────────────────────────────────────────────────────────
// Delegates
// ─────────────────────────────────────────────────────────────

DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(
	FOnViewResultApplied,
	EOCFProduceStatus, Status,
	float, OCFInfluenceWeight,
	const FOCFPipelineState&, FinalState);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(
	FOnTakeoverBegan,
	const FOCFTakeoverInfo&, Info);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(
	FOnTakeoverEnded,
	const FOCFTakeoverEndedInfo&, Info);

// ─────────────────────────────────────────────────────────────
// AOCFManager
// ─────────────────────────────────────────────────────────────

UCLASS()
class OCFRUNTIME_API AOCFManager : public APlayerCameraManager
{
	GENERATED_BODY()

public:
	// ── Public API ──
	// The Manager Candidate is a UOCFCameraClaim (the camera intent), not a UOCFShot. A Claim drives
	// one or more member Shots internally and submits at most one Proposal per frame.

	UFUNCTION(BlueprintCallable, Category = "OCF")
	void RegisterClaim(UOCFCameraClaim* Claim);

	UFUNCTION(BlueprintCallable, Category = "OCF")
	void UnregisterClaim(UOCFCameraClaim* Claim);

	UFUNCTION(BlueprintCallable, Category = "OCF|Takeover")
	FOCFExternalTakeoverHandle AcquireExternalTakeover(FName DeclarerIdentity);

	UFUNCTION(BlueprintCallable, Category = "OCF|Takeover")
	void ReleaseExternalTakeover(FOCFExternalTakeoverHandle Handle);

	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "OCF|Takeover")
	bool IsExternalTakeoverActive() const;

	// Blueprint helper: whether an FOCFExternalTakeoverHandle is valid. A USTRUCT cannot expose UFUNCTIONs,
	// so without this BP holders would have to compare HandleId != 0 by hand.
	UFUNCTION(BlueprintPure, Category = "OCF|Takeover")
	static bool IsTakeoverHandleValid(const FOCFExternalTakeoverHandle& Handle) { return Handle.IsValid(); }

	// ── Director / TransitionPolicy runtime API ──
	// The PlayerCameraManager is spawned at runtime, so EditAnywhere properties alone would only be
	// settable on the class defaults; these setters allow per-instance changes. Both take effect at the
	// next arbitration (the filter and the rule query read them live). Clearing the Director lifts
	// Director suspensions unconditionally — see the setter body for the rationale.
	UFUNCTION(BlueprintCallable, Category = "OCF|Director")
	void SetActiveDirector(UOCFDirectorAsset* InDirector);

	UFUNCTION(BlueprintPure, Category = "OCF|Director")
	UOCFDirectorAsset* GetActiveDirector() const { return ActiveDirector; }

	UFUNCTION(BlueprintCallable, Category = "OCF|Transition")
	void SetTransitionPolicyAsset(UOCFTransitionPolicyAsset* InPolicyAsset) { TransitionPolicyAsset = InPolicyAsset; }

	UFUNCTION(BlueprintPure, Category = "OCF|Transition")
	UOCFTransitionPolicyAsset* GetTransitionPolicyAsset() const { return TransitionPolicyAsset; }

	// How many resident Claims compete / are evaluated on standby / cost nothing, as of the last
	// arbitration. The per-frame member-evaluation cost is Engaged + StandbyEvaluated.
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "OCF|Debug")
	FOCFParticipationStats GetParticipationStats() const;

	// Return the first blocking gate explaining why Claim is not currently the elected Winner
	// (or EOCFClaimBlockReason::None with OutExplanation = "WINNER" when it is winning).
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "OCF|Debug")
	EOCFClaimBlockReason DiagnoseClaim(const UOCFCameraClaim* Claim, FString& OutExplanation) const;

	// ── Events ──

	UPROPERTY(BlueprintAssignable, Category = "OCF|Events")
	FOnViewResultApplied OnViewResultApplied;

	UPROPERTY(BlueprintAssignable, Category = "OCF|Events")
	FOnTakeoverBegan OnTakeoverBegan;

	UPROPERTY(BlueprintAssignable, Category = "OCF|Events")
	FOnTakeoverEnded OnTakeoverEnded;

#if !UE_BUILD_SHIPPING
	// ── L0 Runtime debug viewport ──
	void DrawOCFDebug(class UCanvas* Canvas, const class FDebugDisplayInfo& DisplayInfo, float& YL, float& YPos) const;
#endif

protected:
	// ── State ──

	UPROPERTY()
	TArray<TObjectPtr<UOCFCameraClaim>> CandidateClaims;

	// Pending removal is MANAGER bookkeeping, never Claim state — a same-frame Unregister→Register
	// pair must cancel cleanly instead of dropping the Claim one arbitration later. (Cross-talk between
	// two Managers sharing one Claim is structurally unreachable: the
	// single-residency gate in RegisterClaim rejects a second same-world residence outright.)
	UPROPERTY()
	TSet<TObjectPtr<UOCFCameraClaim>> PendingRemovalClaims;

	// The election tie-break stamp — a frame-order-independent monotonic serial (never wall
	// clock, which is a replay/lockstep hazard). Later registration = higher order = wins ties.
	int64 NextActivationOrder = 1;

	UPROPERTY(EditAnywhere, Category = "OCF|Director")
	TObjectPtr<UOCFDirectorAsset> ActiveDirector;

	UPROPERTY(EditAnywhere, Category = "OCF|Transition")
	TObjectPtr<UOCFTransitionPolicyAsset> TransitionPolicyAsset;

	FOCFTransitionEndpoint LastActiveEndpoint;
	FOCFBlendSession ActiveBlendSession;

	UPROPERTY()
	FOCFPipelineState LastFrameFinalPipelineState;

	UPROPERTY()
	FOCFPipelineState FinalPipelineState;

	EOCFProduceStatus CurrentProduceStatus = EOCFProduceStatus::Active;
	bool bOCFProducedThisFrame = false;
	bool bArbitrationRanThisFrame = false;
	bool bHasEverProducedValidOCFOutput = false;

	TArray<FOCFExternalTakeoverHandle> ActiveTakeoverHandles;
	int32 NextTakeoverHandleId = 1;
	TArray<FOCFProposal> FrameProposals;
	TSet<TWeakObjectPtr<const UOCFCameraClaim>> LastNoProposalClaims;
	FOCFTakeoverInfo CachedTakeoverInfo;
	FString LastTransitionSummary;

	// ── Engine overrides ──

	virtual void DoUpdateCamera(float DeltaTime) override;
	virtual void UpdateViewTargetInternal(FTViewTarget& OutVT, float DeltaTime) override;
#if !UE_BUILD_SHIPPING
	virtual void DisplayDebug(class UCanvas* Canvas, const FDebugDisplayInfo& DebugDisplay, float& YL, float& YPos) override;
#endif

	// ── Arbitration pipeline ──

	void EnsureArbitrationRanThisFrame(float DeltaTime);
	void RunArbitration(float DT);

	// Participation pass: decides who is engaged vs on standby this frame by combining gameplay
	// stand-down, the Claim's own gameplay reason, and Director isolation, with the warm / cold standby choice.
	void UpdateParticipation();
	void EngageClaim(UOCFCameraClaim* Claim);
	void StopEvaluatingStandbyClaim(UOCFCameraClaim* Claim);
	bool IsClaimFeedingFinalImage(const UOCFCameraClaim* Claim) const;
	void CollectProposals(float DT);
	void ProcessPendingRemovals();

	// Complete a Claim's removal from THIS Manager right now: leave-active-set handling, Disabled,
	// bookkeeping cleanup, proposal purge, and residency release (single-residency contract). Shared
	// by ProcessPendingRemovals and RegisterClaim's atomic Unregister→re-home handover.
	void CompleteRemoval(UOCFCameraClaim* Claim);
	UOCFCameraClaim* ElectWinner();
	FOCFTransitionRequest BuildTransitionRequest(UOCFCameraClaim* NewWinner);
	void HandleWinnerTransition(const FOCFTransitionRequest& Request, float DeltaTime);
	void ProduceFinalOutput();

	// Compose the participating Claims' declared Continuity into bGameCameraCutThisFrame. Non-blend
	// period reads the Winner's Proposal; blend period weight-gates the Source/Dest ends (frozen = Continuous).
	void ComposeContinuityCut();

	// AFTER the final image is composed, write each Claim's screen-role context (with the
	// POST-advance final output weight) and fire its visible expression became/ceased — so callbacks land on
	// the exact frame a member's final contribution crosses the visibility epsilon, not a frame late.
	void UpdateExpressionVisibility();

	// ── Blend session management ──

	void CreateBlendSession(const FOCFTransitionEndpoint& FromEndpoint, UOCFCameraClaim* Dst, const FOCFTransitionRule* Rule, const FString& InRuleProvenance = FString());
	void AdvanceBlendSession(float DeltaTime);
	void ClearBlendSession();

	// ── Helpers ──

	// Reset-and-re-evaluate: overwrite a Claim's already-collected proposal payload with a same-frame
	// re-evaluation result (post-reset), so a resetting transition never ships a stale first frame.
	void ReplaceProposalForClaim(UOCFCameraClaim* Claim, const FOCFClaimEvalResult& Fresh);

	const FOCFProposal* FindProposalForClaim(const UOCFCameraClaim* Claim) const;
	const FOCFPipelineState* GetBlendSourceState() const;
	const FOCFPipelineState* GetBlendDestState() const;
	const FOCFTransitionRule* QueryTransitionRule(
		const FGameplayTag& From,
		const FGameplayTag& To,
		int32* OutRuleIndex = nullptr,
		EOCFTransitionRuleMatchTier* OutMatchTier = nullptr) const;
	FOCFTransitionRule BuildRuleFromBlendPolicy(const FOCFBlendPolicy& P) const;
	void HandleClaimLeavingActiveSet(UOCFCameraClaim* Claim, bool bClaimStopsEvaluating = true);
	void SeedLastActiveEndpointFromPOV(const FMinimalViewInfo& POV);

	// ── Status derivation ──

	virtual bool ShouldOCFProduceForTarget(AActor* Target) const;
	EOCFProduceStatus DeriveProduceStatus() const;
	float ComputeOCFInfluenceWeight() const;
};
