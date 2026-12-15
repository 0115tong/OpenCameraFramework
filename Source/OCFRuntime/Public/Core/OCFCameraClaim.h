// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GameplayTagContainer.h"
#include "Core/OCFTypes.h"
#include "Core/OCFPipelineState.h"
#include "Core/OCFBlendTypes.h"   // FOCFBlendPolicy
#include "Core/OCFShot.h"         // full UOCFShot (member TObjectPtr / EvaluateMember forwarder)
#include "OCFCameraClaim.generated.h"

class AOCFManager;

// ─────────────────────────────────────────────────────────────
// Per-frame result of UOCFCameraClaim::EvaluateClaim.
//
// Whatever a Claim does internally, it collapses to ONE PipelineState per frame for the Manager, plus
// the boundary metadata the Manager needs: principal-member diagnostics, the contribution set and the
// declared output Continuity. This is a plain internal call result — NOT a USTRUCT, NOT Blueprint-exposed.
// ─────────────────────────────────────────────────────────────
struct FOCFClaimEvalResult
{
	FOCFPipelineState PipelineState;

	// Principal member = diagnostic identity only (logs / debug / default UI). NOT the cut signal,
	// NOT the sole producer, NOT the reset target — those are the contribution set + Continuity.
	TWeakObjectPtr<UOCFShot> PrincipalShotRef;
	FGameplayTag PrincipalShotIdentityTag;

	// Members that actually contributed this frame. The Claim keeps eager state only for these members and
	// invokes the optional CommitState hook for them; speculative non-contributors must be restored.
	// Single-member = 1; member smooth transition = 2.
	TArray<FOCFExpressionContribution> ContributingExpressions;

	// The Claim's declared output continuity for this frame. Must be set explicitly when
	// bProduced; Unknown is a dev-time default the Manager ensures on and treats as Cut at runtime.
	EOCFOutputContinuity Continuity = EOCFOutputContinuity::Unknown;

	bool bProduced = false;
};

// The Claim's immutable per-frame input snapshot. Captured once at the head of EvaluateClaim
// (and cleared from pending); candidate members read it read-only, so multi-candidate evaluation sees a
// single consistent input and the input is never replayed to the next frame.
struct FOCFFrameInputSnapshot
{
	FVector2D AimDelta = FVector2D::ZeroVector;
	bool bAimActive = false;

	// One-shot camera impulse (world space, cm) accumulated since the previous capture (AddImpulse).
	FVector Impulse = FVector::ZeroVector;
	bool bImpulseActive = false;
};

// Per-frame screen-role context. The Manager writes it AFTER the final image is composed
// (post-blend-advance, AOCFManager::UpdateExpressionVisibility) with the Claim's TRUE final-output
// weight (Winner = 1; blend ends = 1-alpha / alpha; NotVisible = 0). It gates that frame's visible
// expression callbacks, and the Claim reads it on its NEXT evaluation as blend-endpoint context
// (smooth / delay / Cut decisions).
struct FOCFClaimFrameContext
{
	EOCFClaimScreenRole ScreenRole = EOCFClaimScreenRole::NotVisible;
	float FinalOutputWeight = 0.f;
};

// ─────────────────────────────────────────────────────────────
// Camera Claim — the unit the AOCFManager arbitrates (its Candidate).
//
// OCF separates two roles that a single Shot would otherwise conflate. The Claim is the Manager-visible
// camera INTENT: it owns the candidate identity (ClaimIdentityTag / Priority / ActivationOrder /
// CandidateStatus / Director mode / fallback BlendPolicy) and produces at most one Proposal per frame.
// The UOCFShot is the EXPRESSION / solve leaf, driven by the Claim's selected member.
//
// Hierarchy: exactly ONE abstract root (this class). The single-member machinery (one member Shot from
// MemberShotClass, fed before Evaluate) lives HERE as the default behavior. Multi-member orchestration
// (intra-Claim local transition, contribution sets) is layered on by overriding ProduceProposal
// (see UOCFMultiMemberCameraClaim).
//
// Carrier: a UActorComponent on a host Actor — reachable owner (GetOwner is the natural data source),
// a lifecycle (BeginPlay can self-register, EndPlay unregisters), editor-configurable.
//
// AUTHORING BOUNDARY (deliberate design decision): the Claim's PRODUCTION layer is C++ only —
// ProduceProposal and everything it carries (FOCFClaimEvalResult / FOCFClaimFrameContext, plain structs;
// speculative member transactions with byte-snapshot signatures) is deliberately not reflected, so a BP
// subclass structurally cannot override production. What Blueprint CAN author: CONFIGURATION
// (properties incl. MemberShotClass — the member Shot is the BP authoring path) and REACTION (the
// BlueprintNativeEvent callbacks: Director mode, Winner, expression visibility, owner possession).
// Rationale: production state must stay visible to the reset / speculative machinery, which BP
// variable state cannot be at the orchestration layer; expression-level BP authoring is BP_Shot.
// ─────────────────────────────────────────────────────────────
UCLASS(Abstract, BlueprintType, Blueprintable)
class OCFRUNTIME_API UOCFCameraClaim : public UActorComponent
{
	GENERATED_BODY()

	friend class AOCFManager;

public:
	UOCFCameraClaim();

	// ── Registration (explicit and gameplay-driven; the framework does NOT auto-discover Claims) ──

	// Register this Claim into the AOCFManager Candidate set. Resolves the Manager from the owner's
	// PlayerController when InManager is null. Idempotent while already registered with that Manager.
	// When InManager is null and no Manager can be resolved yet, the request is QUEUED and retried on the
	// next ticks (bounded, then a warning) instead of being dropped; UnregisterFromManager cancels it.
	//
	// SINGLE-RESIDENCY contract: a Claim is resident in at most one Manager.
	// Registering with a DIFFERENT same-world Manager is rejected while resident — Unregister first
	// (an already-pending removal hands over atomically inside RegisterClaim). Multi-viewer residency
	// (split-screen / spectate) is currently out of scope: express it as one Claim instance per Manager.
	UFUNCTION(BlueprintCallable, Category = "OCF|Claim")
	void RegisterWithManager(AOCFManager* InManager = nullptr);

	// Remove this Claim from the Candidate set (external-gameplay removal).
	UFUNCTION(BlueprintCallable, Category = "OCF|Claim")
	void UnregisterFromManager();

	// Self-Eviction: the Claim actively exits the Candidate set for a Claim-level existence failure
	// (a single member failing is NOT a Claim failure). Processed via the Manager's unified pending-removal path.
	UFUNCTION(BlueprintCallable, Category = "OCF|Claim")
	void SelfEvict();

	// Auto-register with the resolved AOCFManager at BeginPlay (and unregister at EndPlay).
	// Default ON so dropping a Claim component onto an Actor follows the host's lifetime out of the box;
	// set false only when managing RegisterWithManager() manually.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OCF|Claim")
	bool bAutoRegisterOnBeginPlay = true;

	// ── Stand-down / participation axis ("does this intent compete for the frame right now?") ──
	// Three separate gameplay facts, three mechanisms:
	//   - the camera EXISTS               : registration (the host's lifecycle: BeginPlay / EndPlay);
	//   - it COMPETES for the frame now   : this axis (StandDown / Engage + HasGameplayReason);
	//   - how it RANKS among competitors  : Priority (read live every frame; static or dynamic) + ActivationOrder (registration / engage recency).
	// Unregistration stays pure lifecycle. A stood-down Claim remains registered, is never electable, and what it
	// costs meanwhile is the explicit StandbyMode choice below.
	//
	// Standing down uses a NAMED REASON SET (idempotent per reason: AddUnique / Remove, NOT an integer ref-count),
	// so independent callers compose instead of overwriting each other: the Claim is stood down while ANY reason
	// is held and engages only when every reason has been released. Calling StandDown("MenuOpen") twice and
	// Engage("MenuOpen") once clears "MenuOpen". One system holds one named reason ("NotAiming", "MenuOpen", ...);
	// Engage releases only the reason it names, and releasing a reason that is not held does nothing.
	UFUNCTION(BlueprintCallable, Category = "OCF|Claim")
	void StandDown(FName Reason = NAME_None) { StandDownReasons.AddUnique(Reason); }

	UFUNCTION(BlueprintCallable, Category = "OCF|Claim")
	void Engage(FName Reason = NAME_None) { StandDownReasons.Remove(Reason); }

	// Stood down by any gameplay reason, or by the concrete Claim's own built-in response (see SetClaimStandDown).
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "OCF|Claim")
	bool IsStoodDown() const { return bStoodDownByClaim || StandDownReasons.Num() > 0; }

	// Whether the concrete Claim's own built-in response (e.g. bStandDownUnlessLocallyPossessed) currently holds it out.
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "OCF|Claim")
	bool IsStoodDownByClaimResponse() const { return bStoodDownByClaim; }

	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "OCF|Claim")
	bool HasStandDownReason(FName Reason) const { return StandDownReasons.Contains(Reason); }

	// Copy of all currently held gameplay stand-down reasons (for diagnostics / UI inspection).
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "OCF|Claim")
	TArray<FName> GetStandDownReasons() const { return TArray<FName>(StandDownReasons); }

	// The warm-or-not choice. Cold (default): free while on standby, engages from a reset member. Warm: evaluated
	// every frame while on standby, engages from live state. A property of the CAMERA (a damped follow rig wants
	// warm, a fixed angle does not), so it is authored here rather than passed by whoever calls StandDown.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OCF|Claim")
	EOCFStandbyMode StandbyMode = EOCFStandbyMode::Cold;

	// Authored initial state, applied at every BeginPlay (the Claim starts holding StartStandDownReason): standing
	// down is gameplay STATE, so it restarts with the host's lifecycle (a streamed-out level that is shown again
	// starts from the authored value, not from whatever reasons the Claim held when it left).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OCF|Claim")
	bool bStartStoodDown = false;

	// Reason token inserted at BeginPlay when bStartStoodDown is true. Defaults to NAME_None for simple single-caller
	// toggles; set a named reason (e.g. "NotAiming", "OutsideZone") so bare Engage() calls from other systems cannot
	// accidentally release the initial hold, and Engage(StartStandDownReason) wakes it cleanly.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OCF|Claim", meta = (EditCondition = "bStartStoodDown"))
	FName StartStandDownReason = NAME_None;

	// PULL half of the axis: "does my gameplay reason hold?", the data-readiness predicate of a concrete intent
	// (follow target in the world, an active zone that resolves, ...). Asked by the Manager once per arbitration,
	// before any evaluation; it must be cheap and side-effect free. False puts the Claim on COLD standby whatever
	// its StandbyMode (there is nothing to evaluate with), and it freezes instead of draining. It is the same
	// question OnDirectorModeRestored asks, so that callback defaults to it.
	virtual bool HasGameplayReason() const { return true; }

	// ── Manager-level candidate identity (owned by the Claim, not by its member Shots) ──
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Identity")
	FGameplayTag ClaimIdentityTag;

	// Election primary key, read live every frame during CollectProposals (higher wins; runtime writes take
	// effect on the next arbitration and trigger normal TransitionPolicy blending on a Winner change). The
	// framework itself never modifies Priority. Note: lowering Priority alone keeps the Claim engaged (still
	// evaluated every frame and electable if nothing higher competes), and writing Priority does NOT restamp
	// ActivationOrder (equal-Priority ties still resolve by registration / last-Engage order).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Identity")
	int32 Priority = 0;

	// Election tie-break key: a MONOTONIC per-Manager registration serial, stamped in
	// AOCFManager::RegisterClaim; never refreshed by an intra-Claim member switch. Equal
	// Priority resolves to the LATER-registered Claim (higher order wins) — declared semantics, and
	// deterministic under replay/lockstep, which a wall-clock timestamp would not be. A
	// per-Manager serial is safe on a Claim field because of the single-residency contract — exactly
	// one Manager ever stamps a resident Claim (see RegisterWithManager).
	UPROPERTY(BlueprintReadOnly, Category = "Identity")
	int64 ActivationOrder = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Identity")
	EOCFCandidateStatus CandidateStatus = EOCFCandidateStatus::Disabled;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Identity")
	FGameplayTag RequiredDirectorModeTag;

	// ── Manager-level transition fallback policy (a Manager-level blend is always Claim-to-Claim) ──
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Blend")
	FOCFBlendPolicy BlendPolicy;

	// ── Member (single-member default; a multi-member Claim overrides ProduceProposal) ──
	// The expression class this Claim drives. Authored as a BP_Shot class (a Blueprint subclass of
	// UOCFShot with its solver assembly); the Claim instantiates ONE owned instance at runtime.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Member")
	TSubclassOf<UOCFShot> MemberShotClass;

	// ── Director mode callbacks (Claim-level) ──
	// Director isolation is a NOTIFICATION: a Director that excludes this Claim's mode puts it on standby and
	// nothing else. Isolation never ends a residency (that belongs to the host's lifecycle; a Claim removed
	// while its host lives would never come back, as its BeginPlay does not fire again). An intent that is really
	// over calls SelfEvict or UnregisterFromManager itself, here or anywhere else.
	UFUNCTION(BlueprintNativeEvent, Category = "OCF|Claim")
	void OnDirectorModeIsolation(const FGameplayTag& DirectorModeTag);
	virtual void OnDirectorModeIsolation_Implementation(const FGameplayTag& /*DirectorModeTag*/) {}

	UFUNCTION(BlueprintNativeEvent, Category = "OCF|Claim")
	bool OnDirectorModeRestored(const FGameplayTag& DirectorModeTag);
	virtual bool OnDirectorModeRestored_Implementation(const FGameplayTag& /*DirectorModeTag*/)
	{
		// "Does the gameplay reason still hold?" is the participation axis's own question, so the default
		// answer is the Claim's HasGameplayReason(). (A Claim gameplay keeps out is not asked: the Director
		// question is put afresh when it engages.) Override only to answer differently per Director mode.
		return HasGameplayReason();
	}

	// ── Owner possession notification (lifecycle contract) ──
	// The Claim's lifetime is DECOUPLED from possession: a possession change never evicts or
	// migrates a Claim (registration stays explicit and gameplay-driven). This hook is
	// the framework's whole involvement — a concrete Claim may respond (e.g. SelfEvict when its
	// pawn is released, or re-resolve data sources on the new controller). Fires only when the
	// owner is an APawn; both controllers may be null (unpossess / first possess).
	UFUNCTION(BlueprintNativeEvent, Category = "OCF|Claim")
	void OnOwnerControllerChanged(APawn* OwnerPawn, AController* OldController, AController* NewController);
	virtual void OnOwnerControllerChanged_Implementation(APawn* /*OwnerPawn*/, AController* /*OldController*/, AController* /*NewController*/) {}

	// ── Manager-level Winner callbacks (Claim-level events; member-level expression callbacks live on UOCFShot) ──
	UFUNCTION(BlueprintNativeEvent, Category = "OCF|Claim")
	void OnBecameWinner();
	virtual void OnBecameWinner_Implementation() {}

	UFUNCTION(BlueprintNativeEvent, Category = "OCF|Claim")
	void OnCeasedWinner();
	virtual void OnCeasedWinner_Implementation() {}

	// ── Member reachability (PULL seam) ──
	// The live member instance, reachable so gameplay can read / configure it directly. Returns null
	// before the instance is created; call EnsureMemberInstance to force creation.
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "OCF|Claim")
	UOCFShot* GetMemberShotInstance() const { return MemberShotInstance; }

	// Force-create the member instance from MemberShotClass if it does not exist yet, and return it.
	UFUNCTION(BlueprintCallable, Category = "OCF|Claim")
	UOCFShot* EnsureMemberInstance();

	// ── Frame input: the Claim owns the once-per-frame input ──
	// Gameplay pushes per-frame aim/look input here; it accumulates until the next frame-head capture.
	UFUNCTION(BlueprintCallable, Category = "OCF|Claim")
	void AddAimInput(FVector2D Delta, bool bActive = true);

	// Gameplay pushes a one-shot camera impulse here (world space, cm — a landing, a hit, an explosion).
	// Same contract as AddAimInput: accumulates until the next frame-head capture, enters this frame's
	// input snapshot, consumed once. A concrete Claim forwards it to its selected member in
	// InjectSelectedMemberInput (Third Person, Vehicle and Cockpit Claims push it to the member's Impulse
	// Listener extension); Claims that do not consume impulses ignore it.
	UFUNCTION(BlueprintCallable, Category = "OCF|Claim")
	void AddImpulse(FVector Impulse);

	// Whether a registration request is currently queued waiting for an AOCFManager to resolve.
	bool IsRegistrationQueued() const { return bRegistrationQueued; }

#if !UE_BUILD_SHIPPING
	// Optional L0 debug summary for multi-member Claims currently running an internal shot-to-shot blend.
	virtual bool GetDebugIntraBlendSummary(FString& /*OutSummary*/) const { return false; }
#endif

protected:
	// Self-eviction mark, processed by the resident Manager's next arbitration. Survives the
	// removal itself — re-entry is a deliberate act, so only a fresh RegisterClaim resets the mark,
	// keeping SelfEvict idempotent across the Disabled gap. Unregister bookkeeping is per-Manager
	// state (AOCFManager::PendingRemovalClaims), not a Claim field.
	bool bPendingEviction = false;

	// Participation axis (PUSH half): gameplay reasons (StandDown / Engage) and the concrete Claim's
	// own built-in response are stored apart, so neither can clear the other.
	TArray<FName, TInlineAllocator<2>> StandDownReasons;
	bool bStoodDownByClaim = false;

	// The concrete Claim's OWN stand-down response (e.g. "not locally possessed"). Protected on purpose: gameplay
	// cannot reach it, so an Engage call can never undo a response the Claim was configured to make, and the
	// response can never release a reason gameplay holds.
	void SetClaimStandDown(bool bInStoodDown) { bStoodDownByClaim = bInStoodDown; }

	// Manager-side standby bookkeeping, kept on the Claim for the same reason ActivationOrder is: single residency
	// means exactly one Manager ever writes it.
	bool bDirectorIsolated = false;     // the active Director excludes this Claim and it answered Suspend
	bool bEvaluatedInStandby = false;   // on standby but evaluated this frame (warm, or cold and still feeding the image)
	bool bRestampOnEngage = false;      // the current standby had a gameplay cause: engaging stamps a fresh ActivationOrder
	void ClearManagerStandbyBookkeeping()
	{
		bDirectorIsolated = false;
		bEvaluatedInStandby = false;
		bRestampOnEngage = false;
	}

	// Manager-facing per-frame entry, called while the Manager collects Proposals. NON-virtual: it
	// captures this frame's input snapshot once at the Claim boundary, then delegates to ProduceProposal.
	// Returns true + fills OutResult on a successful Proposal; false = NoProposal.
	bool EvaluateClaim(float DeltaTime, FOCFClaimEvalResult& OutResult);

	// Manager-driven SAME-FRAME re-evaluation (reset-and-re-evaluate: a transition that resets its
	// destination must not ship a stale first frame). Re-runs the producer WITHOUT re-capturing frame input —
	// the frame-head snapshot stays this frame's single input view, so one-shot input is still
	// consumed exactly once. Claims whose InjectSelectedMemberInput pushes accumulating one-shot input into a
	// member slot rely on the member consuming per evaluation (all production shots do).
	bool ReEvaluateClaim(float DeltaTime, FOCFClaimEvalResult& OutResult);

	// The overridable producer. Base = single-member: SelectActiveShot -> reset-if-needed ->
	// InjectSelectedMemberInput (push gameplay data) -> EvaluateMember -> CommitMember -> declare Continuity. A
	// multi-member Claim overrides THIS (not EvaluateClaim), so frame-input capture stays centralized.
	virtual bool ProduceProposal(float DeltaTime, FOCFClaimEvalResult& OutResult);

	// Reset the selected member's solver/extension short-history before its next Evaluate.
	// The Manager drives this for transition-time bResetDestNodeStates; the Claim itself requests it on its
	// first evaluation after any gap (bMemberStateStale).
	virtual void RequestPreEvaluateReset() { bMemberDirty = true; }

	// Called by the Manager when this Claim leaves the active set (Director suspend / removal). The next
	// produced output sits across an evaluation gap → it declares Cut; and the Claim is no longer
	// visible, so its last visible contributors receive OnCeasedActiveExpression.
	void OnLeftActiveSet();

	// Expression-selection input only: never reads member PipelineState / quality. The default
	// single-member form returns the one owned member, instantiating it on first use.
	virtual UOCFShot* SelectActiveShot() { return EnsureMemberInstance(); }

	// Optional pre-Evaluate hook (PUSH seam): a concrete intent Claim overrides this to write its
	// runtime gameplay data into the selected member (typed Cast in the leaf). The root does nothing.
	virtual void InjectSelectedMemberInput(UOCFShot* /*Member*/) {}

	// Protected forwarder so the Claim can drive UOCFShot::Evaluate (which is protected and friends only
	// UOCFCameraClaim). Keeps the Shot's fixed-pipeline entry closed to arbitrary callers.
	static bool EvaluateMember(UOCFShot* Member, float DeltaTime, FOCFPipelineState& OutState);

	// Keep a contributing member's evaluated state and invoke its optional staged write-back hook. For eager
	// production solvers this is normally a no-op; speculative non-contributors must instead be restored from
	// their pre-evaluate snapshot.
	static void CommitMember(UOCFShot* Member);

	// ── Speculative member evaluation — the evaluate-then-select transaction pair ──
	// SCOPE: a SOLVER/EXTENSION state transaction. Captures the member's solver/extension cross-frame
	// state, injects this frame's input view, then evaluates eagerly. A member that ends up CONTRIBUTING
	// keeps its advanced state (CommitMember); EVERY other probed member — including one whose probe
	// returned false (a failed probe may have advanced partial state) — must be handed back to
	// DiscardSpeculativeEval, which restores the pre-eval snapshot: no dirty, no continuity-baseline
	// change, and — under the frame-input contract (Claim-owned frame snapshot, consume-per-eval member
	// slots) — no lingering input effect. Shot-LOCAL transients (pending input slots, frame stamps) are
	// NOT part of the snapshot: a Claim that injects one-shot input into members whose solvers may skip
	// consumption owns that residue itself. Selection stays Claim-internal: probe outputs never
	// touch Manager ordering.
	bool EvaluateMemberSpeculative(UOCFShot* Member, float DeltaTime,
		FOCFPipelineState& OutState, TArray<uint8>& OutPreEvalSnapshot);
	static void DiscardSpeculativeEval(UOCFShot* Member, const TArray<uint8>& PreEvalSnapshot);

	// Reset a member's Pose/Noise/Finalize solvers + Extensions. Touches only public solver
	// slots — no Shot friendship needed.
	static void ResetMemberSolverStates(UOCFShot* Member);

	// ── Component lifecycle: self-register with the AOCFManager (carrier = ActorComponent) ──
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	// Lifecycle contract: seamless travel carries the host actor into a NEW world WITHOUT
	// re-running BeginPlay — the component is merely re-registered there (UnregisterComponent never
	// EndPlays), while RegisteredManager still points into the dead world. Re-arm the bounded
	// registration retry whenever we come up registered in a world our current registration does not
	// match. Claims that opted out of auto-registration keep owning re-registration themselves.
	virtual void OnRegister() override;

	// Resolve the AOCFManager this Claim registers with. Default: the owner's controller's
	// PlayerCameraManager, falling back to the first local player controller for ownerless hosts.
	// Virtual so a project can override discovery.
	virtual AOCFManager* ResolveManager() const;

	// The Claim's owned member instance, created lazily from MemberShotClass (not authored directly).
	UPROPERTY(Transient)
	TObjectPtr<UOCFShot> MemberShotInstance = nullptr;

	bool bMemberDirty = false;

	// Set when this Claim stops being evaluated (standby that is not kept warm, Director isolation, removal,
	// or a hidden streaming level). The next evaluation resets the member first, so solver / extension state
	// never resumes across an evaluation gap, whichever way the gap came about.
	bool bMemberStateStale = false;

	// True when the next produced output cannot prove continuity from this Claim's own prior
	// output (first production, after a member reset, or after a gap where the Claim left the active set).
	// Starts true so the first production declares Cut.
	bool bContinuityBroken = true;

	// Frame input: the captured snapshot for this frame.
	FOCFFrameInputSnapshot FrameInput;

	// Capture pending input into FrameInput and clear pending (atomic frame-head capture). Read FrameInput
	// read-only via GetFrameInput — a read never clears it, so multiple candidate members see one input.
	void CaptureFrameInput();
	const FOCFFrameInputSnapshot& GetFrameInput() const { return FrameInput; }

	// The Manager writes this frame's screen-role context (with the POST-blend-advance final
	// output weight) AFTER the final image is composed — see AOCFManager::UpdateExpressionVisibility.
	FOCFClaimFrameContext FrameContext;
	void SetFrameContext(const FOCFClaimFrameContext& InContext) { FrameContext = InContext; }

	// Fire OnBecameActiveExpression / OnCeasedActiveExpression by diffing this frame's VISIBLE contribution
	// set (FrameContributors gated by FrameContext.FinalOutputWeight) against last frame's. The Manager calls
	// this AFTER the final output weight is known, so a blend Destination's became / Source's ceased land on
	// the exact frame their final-image contribution crosses the visibility epsilon — not a frame late.
	void DriveExpressionCallbacks();

	// Manager-side visibility re-sync (failure path of reset-and-re-evaluate): when a post-reset same-frame
	// re-evaluation fails, the Manager keeps the pre-reset Proposal on screen — the frame's visible-
	// contribution record must follow what is actually shown, not the failed re-evaluation's empty set
	// (otherwise the still-showing members would receive a bogus ceased / miss their became).
	void AdoptFrameContributors(const TArray<FOCFExpressionContribution>& InContributors)
	{
		FrameContributors = InContributors;
	}

	// This frame's contribution set, recorded by EvaluateClaim and consumed by DriveExpressionCallbacks.
	TArray<FOCFExpressionContribution> FrameContributors;
	TArray<TWeakObjectPtr<UOCFShot>> LastVisibleContributors;

private:
	// Shared body of EvaluateClaim / ReEvaluateClaim: run the producer, enforce the view-bound PP
	// boundary on its output (the single choke point both paths cross), and record this frame's
	// contribution set for the Manager's post-output visibility pass.
	bool ProduceAndRecord(float DeltaTime, FOCFClaimEvalResult& OutResult);

	// View-bound PP boundary report dedup: elements already reported by THIS Claim (a config mistake
	// produces per-frame, the Error must not).
	TSet<FName> ReportedPPBoundaryStrips;

	// Register once the Manager is resolvable. The engine spawns the APlayerCameraManager during
	// controller init, whose order relative to a gameplay actor's BeginPlay is not guaranteed — retry
	// on the next tick up to a bounded number of attempts, then warn. Serves both the BeginPlay auto-
	// registration and an explicit RegisterWithManager() that could not resolve a Manager yet; the queued
	// request still goes through AOCFManager::RegisterClaim (single residency, ActivationOrder stamped at
	// the actual registration) and UnregisterFromManager cancels it.
	void QueueRegistration();
	void TryRegister();
	bool bRegistrationQueued = false;

	// Forwards the owner pawn's controller-change broadcast into OnOwnerControllerChanged.
	UFUNCTION()
	void HandleOwnerControllerChanged(APawn* OwnerPawn, AController* OldController, AController* NewController);

	// The Manager whose Candidate set currently holds this Claim — the single-residency FACT, owned
	// by the MANAGER side: RegisterClaim sets it on acceptance, removal completion clears it. Claim
	// code only reads it (UnregisterFromManager routing, OnRegister travel re-arm detection); clearing
	// it early on the Claim side would re-open the two-Manager window the gate exists to close.
	TWeakObjectPtr<AOCFManager> RegisteredManager;
	int32 RegistrationRetries = 0;

	// Pending per-frame input accumulator (gameplay writes via AddAimInput; captured + cleared each frame).
	FVector2D PendingAimDelta = FVector2D::ZeroVector;
	bool bPendingAimActive = false;
	FVector PendingImpulse = FVector::ZeroVector;
	bool bPendingImpulse = false;
};
