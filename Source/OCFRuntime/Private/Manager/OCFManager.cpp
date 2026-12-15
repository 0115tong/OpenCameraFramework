// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "Manager/OCFManager.h"
#include "Core/OCFCameraClaim.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/Pawn.h"
#include "Engine/Engine.h"
#include "OCFRuntimeModule.h"

namespace
{
	template <typename TEnum>
	FString OCFEnumToString(TEnum Value)
	{
		return StaticEnum<TEnum>()->GetNameStringByValue(static_cast<int64>(Value));
	}

	// A blend endpoint transmits its Cut to the final frame only when its output weight exceeds this.
	// Deliberately conservative for now — only ~zero-weight endpoints (e.g. Destination at Alpha==0) are muted.
	constexpr float CutContributionEpsilon = KINDA_SMALL_NUMBER;

	// A produced output must declare Continuity. Unknown is a dev-time slip — signal it and treat
	// conservatively as Cut so a missed declaration never silently hides a discontinuity. Shared by the
	// collect pass and the same-frame re-evaluation path. The ensure targets a human at the debugger and
	// is suppressed under automation (the conservative conversion below IS the tested runtime contract);
	// the Warning always lands in LogOpenCamera.
	void EnsureContinuityDeclared(const UOCFCameraClaim* Claim, FOCFClaimEvalResult& Result)
	{
		if (Result.bProduced && Result.Continuity == EOCFOutputContinuity::Unknown)
		{
			ensureMsgf(GIsAutomationTesting, TEXT("OCF: Claim [%s] produced output without declaring Continuity; treating as Cut."),
				Claim ? *Claim->GetName() : TEXT("<null>"));
			UE_LOG(LogOpenCamera, Warning,
				TEXT("OCF: Claim [%s] produced output without declaring Continuity — treated as Cut."),
				Claim ? *Claim->GetName() : TEXT("<null>"));
			Result.Continuity = EOCFOutputContinuity::Cut;
		}
	}
}

#if !UE_BUILD_SHIPPING
#include "Engine/Canvas.h"
#include "DisplayDebugHelpers.h"
#include "HAL/IConsoleManager.h"

// ── L0 runtime-debug sub-category toggles (fine-grained switches, not the primary display entry point) ──
static TAutoConsoleVariable<bool> CVarOCFDebugPipeline(
	TEXT("ocf.Debug.Pipeline"), true,
	TEXT("OCF L0: draw the Pipeline State section in the debug viewport."),
	ECVF_Cheat);
static TAutoConsoleVariable<bool> CVarOCFDebugCandidates(
	TEXT("ocf.Debug.Candidates"), false,
	TEXT("OCF L0: draw the Candidate set section in the debug viewport."),
	ECVF_Cheat);
static TAutoConsoleVariable<bool> CVarOCFDebugVerbose(
	TEXT("ocf.Debug.Verbose"), false,
	TEXT("OCF L0: include Raw/Correction channel detail in the Pipeline section."),
	ECVF_Cheat);
#endif // !UE_BUILD_SHIPPING

// ─────────────────────────────────────────────────────────────
// Candidate Management
// ─────────────────────────────────────────────────────────────

void AOCFManager::RegisterClaim(UOCFCameraClaim* Claim)
{
	if (!IsValid(Claim)) return;
	if (CandidateClaims.Contains(Claim))
	{
		// Same-frame Unregister→Register: the Claim never actually left this Manager — cancel the
		// pending removal instead of letting stale bookkeeping drop it at the next arbitration.
		// Identity (ActivationOrder / CandidateStatus) is untouched: re-registering a resident
		// Claim is idempotent, not a re-entry.
		PendingRemovalClaims.Remove(Claim);
		return;
	}

	// SINGLE-RESIDENCY GATE: a Claim is resident in AT MOST ONE
	// Manager, from RegisterClaim until that Manager completes its removal. Multi-viewer residency
	// (split-screen / spectate) is explicitly out of scope for now — the evaluation model is
	// single-consumer end to end (frame-input capture clears pending, eager solver state advances per
	// evaluation, FrameContext / continuity baseline / the identity stamped below are one per Claim) —
	// so rather than defend every cross-talk, the boundary rejects here. Multi-viewer of the same
	// intent = one Claim INSTANCE per Manager, instantiated from shared configuration.
	if (AOCFManager* Current = Claim->RegisteredManager.Get())
	{
		if (Current != this && Current->GetWorld() == GetWorld())
		{
			if (Current->PendingRemovalClaims.Contains(Claim))
			{
				// The old residence is already ending (Unregister requested, not yet processed) — complete
				// the handover atomically so the Claim is never resident twice, not even for a frame.
				Current->CompleteRemoval(Claim);
			}
			else
			{
				ensureMsgf(GIsAutomationTesting,
					TEXT("OCF: RegisterClaim rejected — Claim [%s] is already resident in Manager [%s] (single-residency contract: Unregister first)."),
					*Claim->GetName(), *Current->GetName());
				UE_LOG(LogOpenCamera, Error,
					TEXT("OCF: RegisterClaim rejected — Claim [%s] is already resident in Manager [%s] (single-residency contract: Unregister first)."),
					*Claim->GetName(), *Current->GetName());
				return;
			}
		}
		// A Current in a DIFFERENT world is the seamless-travel leftover: that world is tearing down
		// and its arbitration never runs again — stealing the residency here IS the re-arm path.
	}

	// Registration is the host's lifecycle, not a statement of active intent. A Claim that is stood down
	// (or has no gameplay reason yet) enters the set on standby; the next arbitration decides whether that
	// standby is evaluated.
	const bool bEntersEngaged = !Claim->IsStoodDown() && Claim->HasGameplayReason();
	Claim->CandidateStatus = bEntersEngaged ? EOCFCandidateStatus::Candidate : EOCFCandidateStatus::Standby;
	Claim->ClearManagerStandbyBookkeeping();
	Claim->bRestampOnEngage = !bEntersEngaged;
	Claim->ActivationOrder = NextActivationOrder++;
	Claim->bPendingEviction = false;
	Claim->RegisteredManager = this;   // residency fact — held until THIS Manager releases it
	CandidateClaims.Add(Claim);
}

void AOCFManager::UnregisterClaim(UOCFCameraClaim* Claim)
{
	if (!IsValid(Claim) || !CandidateClaims.Contains(Claim)) return;
	PendingRemovalClaims.Add(Claim);
}

void AOCFManager::SetActiveDirector(UOCFDirectorAsset* InDirector)
{
	if (ActiveDirector == InDirector) return;
	ActiveDirector = InDirector;

	// Removing the Director removes the isolation concept itself: Director-suspended Claims lift
	// UNCONDITIONALLY — there is no mode left to re-ask OnDirectorModeRestored about, and without
	// this they would strand on standby forever (no Director is left to restore them).
	// A director SWAP needs no special handling: the next filter pass restores/suspends under the
	// new director through the normal callback contract.
	// Only the Director's own isolation cause is lifted here. A Claim that gameplay stood down, or whose
	// gameplay reason does not hold, stays on standby.
	if (!ActiveDirector)
	{
		for (UOCFCameraClaim* C : CandidateClaims)
		{
			if (IsValid(C) && C->bDirectorIsolated)
			{
				C->bDirectorIsolated = false;
				if (!C->IsStoodDown() && C->HasGameplayReason())
				{
					EngageClaim(C);
				}
			}
		}
	}
}

// ─────────────────────────────────────────────────────────────
// External Takeover API
// ─────────────────────────────────────────────────────────────

FOCFExternalTakeoverHandle AOCFManager::AcquireExternalTakeover(FName DeclarerIdentity)
{
	FOCFExternalTakeoverHandle H;
	H.HandleId = NextTakeoverHandleId++;
	H.DeclarerIdentity = DeclarerIdentity;
	ActiveTakeoverHandles.Add(H);
	return H;
}

void AOCFManager::ReleaseExternalTakeover(FOCFExternalTakeoverHandle Handle)
{
	ActiveTakeoverHandles.RemoveAll(
		[&](const FOCFExternalTakeoverHandle& X) { return X.HandleId == Handle.HandleId; });
}

bool AOCFManager::IsExternalTakeoverActive() const
{
	return ActiveTakeoverHandles.Num() > 0;
}

// ─────────────────────────────────────────────────────────────
// DoUpdateCamera + UpdateViewTargetInternal
// ─────────────────────────────────────────────────────────────

void AOCFManager::DoUpdateCamera(float DeltaTime)
{
	bOCFProducedThisFrame = false;
	bArbitrationRanThisFrame = false;
	const EOCFProduceStatus PrevStatus = CurrentProduceStatus;

	Super::DoUpdateCamera(DeltaTime);

	// PostProcess channel write-out, entries 0..N-2 (applied in array order): the LAST entry
	// rides OutVT.POV through the engine's native path (UpdateViewTargetInternal write-out); the rest
	// enter the cached-PP stack as VTBlendOrder_Base. The engine applies Base entries FIRST, then the
	// POV entry (ULocalPlayer::CalcSceneView) — so the stack's array order IS the application order,
	// and a blend product's Destination entries (appended after Source) arrive on top, matching the
	// engine's own incoming-view-target precedent. Adds can only happen HERE — ApplyCameraModifiers
	// clears the cached stack during Super; modifier/shake entries coexist (their Base entries land
	// before ours, their Override entries stay above everything OCF writes). Extras exist only
	// mid-OCF-blend between two PP-publishing Claims — a single-entry frame rides the POV alone.
	// Weights pass the engine-handoff clamp; FinalPipelineState keeps the authored values.
	if (bOCFProducedThisFrame)
	{
		for (int32 i = 0; i < FinalPipelineState.PostProcessBlends.Num() - 1; ++i)
		{
			FOCFWeightedPostProcess& Entry = FinalPipelineState.PostProcessBlends[i];
			AddCachedPPBlend(Entry.Settings, OCFEngineHandoffPPWeight(Entry.Weight), VTBlendOrder_Base);
		}
	}

	CurrentProduceStatus = DeriveProduceStatus();

	// ── Takeover state transitions ──
	if (PrevStatus != EOCFProduceStatus::Yielded && CurrentProduceStatus == EOCFProduceStatus::Yielded)
	{
		CachedTakeoverInfo = FOCFTakeoverInfo();
		if (IsExternalTakeoverActive())
		{
			CachedTakeoverInfo.Track = EOCFTakeoverTrack::ActiveDeclaration;
			CachedTakeoverInfo.SourceIdentity = ActiveTakeoverHandles.Last().DeclarerIdentity;
			CachedTakeoverInfo.ActiveDeclarationCount = ActiveTakeoverHandles.Num();
		}
		else
		{
			CachedTakeoverInfo.Track = EOCFTakeoverTrack::PassiveEngineViewTarget;
			CachedTakeoverInfo.SourceIdentity = FName("EngineViewTarget");
			AActor* ExtTarget = ViewTarget.Target;
			if (IsValid(ExtTarget))
			{
				CachedTakeoverInfo.ExternalTargetClassName = ExtTarget->GetClass()->GetFName();
				CachedTakeoverInfo.ExternalTargetObjectName = ExtTarget->GetFName();
				CachedTakeoverInfo.ExternalTarget = ExtTarget;
			}
		}
		UE_LOG(LogOpenCamera, Log,
			TEXT("Takeover began: track=%s source=%s declarations=%d"),
			*OCFEnumToString(CachedTakeoverInfo.Track),
			*CachedTakeoverInfo.SourceIdentity.ToString(),
			CachedTakeoverInfo.ActiveDeclarationCount);
		OnTakeoverBegan.Broadcast(CachedTakeoverInfo);
	}

	// Passive→Active track upgrade
	if (PrevStatus == EOCFProduceStatus::Yielded && CurrentProduceStatus == EOCFProduceStatus::Yielded)
	{
		if (CachedTakeoverInfo.Track == EOCFTakeoverTrack::PassiveEngineViewTarget
			&& IsExternalTakeoverActive())
		{
			CachedTakeoverInfo.Track = EOCFTakeoverTrack::ActiveDeclaration;
			CachedTakeoverInfo.SourceIdentity = ActiveTakeoverHandles.Last().DeclarerIdentity;
			CachedTakeoverInfo.ActiveDeclarationCount = ActiveTakeoverHandles.Num();
		}
	}

	if (PrevStatus == EOCFProduceStatus::Yielded && CurrentProduceStatus != EOCFProduceStatus::Yielded)
	{
		FOCFTakeoverEndedInfo EndInfo;
		EndInfo.PreviousTakeover = CachedTakeoverInfo;
		EndInfo.EndReason = CachedTakeoverInfo.Track == EOCFTakeoverTrack::ActiveDeclaration
			? EOCFTakeoverEndReason::ActiveDeclarationsReleased
			: EOCFTakeoverEndReason::EngineViewTargetReturnedToOCF;
		EndInfo.RestoredBy = EndInfo.EndReason == EOCFTakeoverEndReason::ActiveDeclarationsReleased
			? CachedTakeoverInfo.SourceIdentity
			: FName("EngineViewTarget");
		UE_LOG(LogOpenCamera, Log,
			TEXT("Takeover ended: reason=%s restoredBy=%s"),
			*OCFEnumToString(EndInfo.EndReason),
			*EndInfo.RestoredBy.ToString());
		OnTakeoverEnded.Broadcast(EndInfo);
		CachedTakeoverInfo = FOCFTakeoverInfo();
	}

	// ── Frame cache ──
	if (bOCFProducedThisFrame)
	{
		LastFrameFinalPipelineState = FinalPipelineState;
		bHasEverProducedValidOCFOutput = true;
	}

	// ── Output broadcast ──
	if (CurrentProduceStatus != EOCFProduceStatus::Yielded && bHasEverProducedValidOCFOutput)
	{
		const float W = ComputeOCFInfluenceWeight();
		OnViewResultApplied.Broadcast(CurrentProduceStatus, W, FinalPipelineState);
	}
}

void AOCFManager::UpdateViewTargetInternal(FTViewTarget& OutVT, float DeltaTime)
{
	if (IsExternalTakeoverActive())
	{
		Super::UpdateViewTargetInternal(OutVT, DeltaTime);
		return;
	}

	if (!ShouldOCFProduceForTarget(OutVT.Target))
	{
		Super::UpdateViewTargetInternal(OutVT, DeltaTime);
		return;
	}

	EnsureArbitrationRanThisFrame(DeltaTime);

	if (!bHasEverProducedValidOCFOutput
		&& LastActiveEndpoint.Kind == EOCFTransitionEndpointKind::EngineSeed)
	{
		// No OCF output exists yet and this frame still has no winner. Let
		// the engine produce its natural POV, then seed the frozen fallback.
		Super::UpdateViewTargetInternal(OutVT, DeltaTime);
		SeedLastActiveEndpointFromPOV(OutVT.POV);
		LastFrameFinalPipelineState = LastActiveEndpoint.PipelineState;
		return;
	}

	OutVT.POV = FinalPipelineState.ToMinimalViewInfo();
	bOCFProducedThisFrame = true;
}

void AOCFManager::EnsureArbitrationRanThisFrame(float DT)
{
	if (bArbitrationRanThisFrame) return;
	bArbitrationRanThisFrame = true;
	RunArbitration(DT);
}

// ─────────────────────────────────────────────────────────────
// Status Derivation
// ─────────────────────────────────────────────────────────────

bool AOCFManager::ShouldOCFProduceForTarget(AActor* Target) const
{
	// Contract: a NULL view target means the engine expresses no camera opinion — OCF
	// stays the producer rather than yielding to nothing, so target-less windows (e.g. before the
	// first SetViewTarget lands) never show a dead camera. Virtual so a project can narrow this.
	if (!Target) return true;
	const APlayerController* PC = GetOwningPlayerController();
	return PC && (Target == PC->GetPawn() || Target == PC);
}

EOCFProduceStatus AOCFManager::DeriveProduceStatus() const
{
	if (IsExternalTakeoverActive()) return EOCFProduceStatus::Yielded;

	const bool bVT = ShouldOCFProduceForTarget(ViewTarget.Target);
	const bool bHP = (PendingViewTarget.Target != nullptr);
	const bool bPO = bHP && ShouldOCFProduceForTarget(PendingViewTarget.Target);

	if (bVT && !bHP)         return EOCFProduceStatus::Active;
	if (bVT && bHP && bPO)   return EOCFProduceStatus::Active;
	if (bVT && bHP && !bPO)  return EOCFProduceStatus::BlendingOut;
	if (!bVT && bHP && bPO)  return EOCFProduceStatus::BlendingIn;
	return EOCFProduceStatus::Yielded;
}

float AOCFManager::ComputeOCFInfluenceWeight() const
{
	if (CurrentProduceStatus == EOCFProduceStatus::Active) return 1.f;
	if (CurrentProduceStatus == EOCFProduceStatus::Yielded) return 0.f;
	const float DurationPct = (BlendParams.BlendTime > 0.f)
		? FMath::Clamp(1.f - BlendTimeToGo / BlendParams.BlendTime, 0.f, 1.f)
		: 1.f;
	// Report the engine's actual eased composite weight, not raw linear time —
	// engine blends POV with BlendParams.GetBlendAlpha (default VTBlend_Cubic).
	const float A = BlendParams.GetBlendAlpha(DurationPct);
	return (CurrentProduceStatus == EOCFProduceStatus::BlendingOut) ? (1.f - A) : A;
}

// ─────────────────────────────────────────────────────────────
// Arbitration Pipeline
// ─────────────────────────────────────────────────────────────

void AOCFManager::RunArbitration(float DT)
{
	FrameProposals.Reset();
	LastNoProposalClaims.Reset();

	// ── Stale Claim cleanup ──
	for (int32 i = CandidateClaims.Num() - 1; i >= 0; --i)
	{
		UOCFCameraClaim* C = CandidateClaims[i];
		if (!IsValid(C) || !C->GetWorld())
		{
			HandleClaimLeavingActiveSet(C);
			PendingRemovalClaims.Remove(C);
			CandidateClaims.RemoveAt(i);
			// Residency release for the valid-but-worldless shape (the invalid shape needs none).
			if (IsValid(C) && C->RegisteredManager.Get() == this)
			{
				C->RegisteredManager.Reset();
			}
			// A Claim whose level was hidden by level streaming is valid but worldless and leaves through THIS path,
			// not through pending removal — reset its CandidateStatus so it no longer reads Candidate / Standby
			// while it is no longer resident anywhere.
			if (IsValid(C))
			{
				C->CandidateStatus = EOCFCandidateStatus::Disabled;
				C->ClearManagerStandbyBookkeeping();
			}
		}
	}

	UpdateParticipation();
	CollectProposals(DT);
	ProcessPendingRemovals();

	// ── Winner arbitration + transition ──
	UOCFCameraClaim* NewWinner = ElectWinner();

	if (!NewWinner)
	{
		// Nobody is engaged. A standby Claim that still holds the Winner endpoint has nobody to hand over to,
		// so the endpoint freezes here. A cold (draining) Claim stops evaluating; a warm one keeps evaluating
		// off screen, and only its hold on the picture is released.
		for (UOCFCameraClaim* C : CandidateClaims)
		{
			if (!IsValid(C) || PendingRemovalClaims.Contains(C)) continue;
			if (C->CandidateStatus != EOCFCandidateStatus::Standby || !C->bEvaluatedInStandby) continue;
			if (!IsClaimFeedingFinalImage(C)) continue;
			if (C->StandbyMode == EOCFStandbyMode::Warm)
			{
				HandleClaimLeavingActiveSet(C, /*bClaimStopsEvaluating*/ false);
			}
			else
			{
				StopEvaluatingStandbyClaim(C);
			}
		}

		// Empty set: freeze the previous complete output and cancel any in-flight blend.
		FinalPipelineState = LastFrameFinalPipelineState;
		if (ActiveBlendSession.bActive)
		{
			ActiveBlendSession.bActive = false;
			ClearBlendSession();
		}
	}
	else if (NewWinner == LastActiveEndpoint.ClaimRef.Get())
	{
		// Same Winner Claim re-elected: the output source is unchanged at the Manager boundary, so there
		// is no Manager-level cut. (A cut is never inferred from a member-identity diff — a Claim whose
		// output jumps internally declares it via Continuity, composed in ComposeContinuityCut.)
		if (ActiveBlendSession.bActive) AdvanceBlendSession(DT);
	}
	else
	{
		const FOCFTransitionRequest Request = BuildTransitionRequest(NewWinner);
		HandleWinnerTransition(Request, DT);
	}

	ProduceFinalOutput();
	ComposeContinuityCut();
	UpdateExpressionVisibility();
}

// Participation pass: one pass decides, for every resident Claim, whether it competes this frame.
//
// A resident Claim is ENGAGED (CandidateStatus Candidate: evaluated, electable) or on STANDBY (evaluated or not,
// never electable). Three things put a Claim on standby:
//   - gameplay told it to stand down                       (UOCFCameraClaim::StandDown, the push)
//   - its own gameplay reason does not hold                (HasGameplayReason() == false, the pull)
//   - the active Director's mode excludes it               (Director isolation, a notification)
// What standby COSTS is the Claim's explicit, authored choice (StandbyMode):
//   - Warm: keeps evaluating every frame. Only possible while its data is there and no Director excludes it.
//   - Cold: not evaluated. A cold Claim that still feeds the final image (the Winner being replaced, the live
//           Source of a running blend) keeps evaluating until that contribution ends, then stops ("drain").
// A Claim whose reason is gone, or that a Director excludes, is always cold and never drains: it has nothing to
// evaluate with / the Director put its whole group to sleep.
// Resuming evaluation after ANY gap resets the member first (the Claim marks its own state stale when it leaves
// the evaluated set, see UOCFCameraClaim::OnLeftActiveSet), so the warm / cold choice is also the reset choice. Engaging after a gameplay-caused standby stamps a fresh
// ActivationOrder (most recently ENGAGED wins a Priority tie); a pure Director restore keeps the old stamp.
void AOCFManager::UpdateParticipation()
{
	for (UOCFCameraClaim* C : CandidateClaims)
	{
		if (!IsValid(C) || PendingRemovalClaims.Contains(C) || C->bPendingEviction) continue;

		const bool bHasReason = C->HasGameplayReason();
		const bool bGameplayOut = C->IsStoodDown() || !bHasReason;
		const bool bDirectorAllows = !ActiveDirector || ActiveDirector->IsClaimActive(C);

		if (bGameplayOut)
		{
			// The Director question is moot while gameplay keeps the Claim out; it is asked afresh on engage.
			C->bDirectorIsolated = false;
			C->bRestampOnEngage = true;
		}
		else if (!bDirectorAllows && !C->bDirectorIsolated)
		{
			// Isolation is a notification: the Claim goes on standby, its residency is never touched here.
			C->bDirectorIsolated = true;
			C->OnDirectorModeIsolation(ActiveDirector->DirectorModeTag);
			if (C->bPendingEviction) continue;   // the Claim chose to leave for good in its notification
		}
		else if (bDirectorAllows && C->bDirectorIsolated)
		{
			if (!ActiveDirector || C->OnDirectorModeRestored(ActiveDirector->DirectorModeTag))
			{
				C->bDirectorIsolated = false;
			}
		}

		const bool bWasEvaluating = C->CandidateStatus == EOCFCandidateStatus::Candidate || C->bEvaluatedInStandby;

		if (!bGameplayOut && !C->bDirectorIsolated)
		{
			EngageClaim(C);
			continue;
		}

		// -- Standby --
		const bool bDataAndModeOk = bHasReason && bDirectorAllows && !C->bDirectorIsolated;
		const bool bWarm = bDataAndModeOk && C->StandbyMode == EOCFStandbyMode::Warm;
		const bool bDrain = bDataAndModeOk && !bWarm && bWasEvaluating && IsClaimFeedingFinalImage(C);
		const bool bEvaluate = bWarm || bDrain;

		C->CandidateStatus = EOCFCandidateStatus::Standby;
		if (bWasEvaluating && !bEvaluate)
		{
			StopEvaluatingStandbyClaim(C);
		}
		C->bEvaluatedInStandby = bEvaluate;
	}
}

void AOCFManager::EngageClaim(UOCFCameraClaim* Claim)
{
	if (Claim->CandidateStatus == EOCFCandidateStatus::Candidate) return;

	Claim->CandidateStatus = EOCFCandidateStatus::Candidate;
	if (Claim->bRestampOnEngage)
	{
		Claim->ActivationOrder = NextActivationOrder++;
		Claim->bRestampOnEngage = false;
	}
	// No reset decision here: a Claim that stopped evaluating marked its own member state stale (OnLeftActiveSet)
	// and resets on its next evaluation; one that stayed warm or was still draining simply continues.
	Claim->bEvaluatedInStandby = false;
}

void AOCFManager::StopEvaluatingStandbyClaim(UOCFCameraClaim* Claim)
{
	Claim->bEvaluatedInStandby = false;
	HandleClaimLeavingActiveSet(Claim);
}

FOCFParticipationStats AOCFManager::GetParticipationStats() const
{
	FOCFParticipationStats Stats;
	for (const UOCFCameraClaim* C : CandidateClaims)
	{
		if (!IsValid(C)) continue;
		++Stats.Resident;
		if (C->CandidateStatus == EOCFCandidateStatus::Candidate) ++Stats.Engaged;
		else if (C->bEvaluatedInStandby) ++Stats.StandbyEvaluated;
		else ++Stats.StandbyIdle;
	}
	return Stats;
}

EOCFClaimBlockReason AOCFManager::DiagnoseClaim(const UOCFCameraClaim* Claim, FString& OutExplanation) const
{
	if (!IsValid(Claim))
	{
		OutExplanation = TEXT("Claim is null or invalid");
		return EOCFClaimBlockReason::InvalidClaim;
	}

	if (IsExternalTakeoverActive())
	{
		const FName Src = ActiveTakeoverHandles.Last().DeclarerIdentity;
		OutExplanation = FString::Printf(TEXT("External takeover active (declarer=%s, count=%d)"),
			*Src.ToString(), ActiveTakeoverHandles.Num());
		return EOCFClaimBlockReason::ExternalTakeover;
	}

	if (CurrentProduceStatus == EOCFProduceStatus::Yielded
		|| (!ShouldOCFProduceForTarget(ViewTarget.Target)
			&& CurrentProduceStatus != EOCFProduceStatus::BlendingOut
			&& CurrentProduceStatus != EOCFProduceStatus::BlendingIn))
	{
		OutExplanation = FString::Printf(TEXT("Yielded to external ViewTarget (%s)"),
			IsValid(ViewTarget.Target) ? *ViewTarget.Target->GetName() : TEXT("<none>"));
		return EOCFClaimBlockReason::ExternalTakeover;
	}

	if (!CandidateClaims.Contains(Claim))
	{
		if (Claim->RegisteredManager.IsValid() && Claim->RegisteredManager.Get() != this)
		{
			OutExplanation = FString::Printf(TEXT("Registered with a different Manager (%s)"),
				*Claim->RegisteredManager->GetName());
		}
		else if (Claim->IsRegistrationQueued())
		{
			OutExplanation = TEXT("Registration queued (waiting for AOCFManager to resolve)");
		}
		else if (!Claim->bAutoRegisterOnBeginPlay)
		{
			OutExplanation = TEXT("Not registered (bAutoRegisterOnBeginPlay=false and RegisterWithManager not called)");
		}
		else
		{
			OutExplanation = TEXT("Not registered with this Manager");
		}
		return EOCFClaimBlockReason::NotRegistered;
	}

	if (PendingRemovalClaims.Contains(Claim) || Claim->bPendingEviction)
	{
		OutExplanation = Claim->bPendingEviction ? TEXT("Pending SelfEvict") : TEXT("Pending UnregisterClaim");
		return EOCFClaimBlockReason::PendingRemoval;
	}

	if (Claim->IsStoodDownByClaimResponse())
	{
		OutExplanation = TEXT("Not locally possessed (bStandDownUnlessLocallyPossessed=true)");
		return EOCFClaimBlockReason::NotLocallyPossessed;
	}

	if (Claim->StandDownReasons.Num() > 0)
	{
		TArray<FString> Tokens;
		Tokens.Reserve(Claim->StandDownReasons.Num());
		for (const FName& Reason : Claim->StandDownReasons)
		{
			Tokens.Add(Reason.IsNone() ? TEXT("<None>") : Reason.ToString());
		}
		OutExplanation = FString::Printf(TEXT("StoodDown [%s]"), *FString::Join(Tokens, TEXT(", ")));
		return EOCFClaimBlockReason::StoodDownByGameplay;
	}

	if (!Claim->HasGameplayReason())
	{
		OutExplanation = TEXT("HasGameplayReason() is false (missing ShotClass, target, anchor, or active zone)");
		return EOCFClaimBlockReason::MissingGameplayData;
	}

	if (Claim->bDirectorIsolated || (ActiveDirector && !ActiveDirector->IsClaimActive(Claim)))
	{
		OutExplanation = FString::Printf(TEXT("Director-isolated (director=%s, required=%s)"),
			ActiveDirector ? *ActiveDirector->DirectorModeTag.ToString() : TEXT("<none>"),
			Claim->RequiredDirectorModeTag.IsValid() ? *Claim->RequiredDirectorModeTag.ToString() : TEXT("<none>"));
		return EOCFClaimBlockReason::DirectorIsolated;
	}

	if (Claim->CandidateStatus == EOCFCandidateStatus::Candidate && LastNoProposalClaims.Contains(Claim))
	{
		OutExplanation = TEXT("NoProposal (Shot evaluation failed — check PoseSolver and solver inputs)");
		return EOCFClaimBlockReason::NoProposalProduced;
	}

	const UOCFCameraClaim* Winner = (LastActiveEndpoint.Kind == EOCFTransitionEndpointKind::LiveClaim)
		? LastActiveEndpoint.ClaimRef.Get()
		: nullptr;
	if (Winner == Claim)
	{
		OutExplanation = TEXT("WINNER");
		return EOCFClaimBlockReason::None;
	}

	if (IsValid(Winner))
	{
		if (Winner->Priority > Claim->Priority)
		{
			OutExplanation = FString::Printf(TEXT("Outranked by %s (prio %d < %d)"),
				*Winner->GetName(), Claim->Priority, Winner->Priority);
			return EOCFClaimBlockReason::LowerPriority;
		}
		if (Winner->Priority == Claim->Priority && Winner->ActivationOrder >= Claim->ActivationOrder)
		{
			OutExplanation = FString::Printf(TEXT("Tied prio %d, lower ActivationOrder than %s (%lld < %lld)"),
				Claim->Priority, *Winner->GetName(), Claim->ActivationOrder, Winner->ActivationOrder);
			return EOCFClaimBlockReason::TieBreakActivationOrder;
		}
	}

	OutExplanation = TEXT("Engaged (awaiting next arbitration tick)");
	return EOCFClaimBlockReason::None;
}

bool AOCFManager::IsClaimFeedingFinalImage(const UOCFCameraClaim* Claim) const
{
	// The Winner whose replacement has not been elected yet, or the LIVE source of a running blend. A blend
	// Destination that stands down is the current Winner too, so it is kept for exactly this frame: the
	// election replaces it now, the interrupted-blend path freezes the mid-blend picture as the new From, and
	// from the next frame on it feeds nothing.
	if (LastActiveEndpoint.Kind == EOCFTransitionEndpointKind::LiveClaim && LastActiveEndpoint.ClaimRef == Claim)
	{
		return true;
	}
	return ActiveBlendSession.bActive
		&& !ActiveBlendSession.bWasInterrupted
		&& ActiveBlendSession.SourceClaimRef == Claim;
}

void AOCFManager::CollectProposals(float DT)
{
	for (UOCFCameraClaim* C : CandidateClaims)
	{
		if (!IsValid(C) || PendingRemovalClaims.Contains(C)) continue;
		// Engaged Claims, plus standby Claims that are kept evaluating (warm, or cold and still feeding the image).
		const bool bEvaluate = C->CandidateStatus == EOCFCandidateStatus::Candidate
			|| (C->CandidateStatus == EOCFCandidateStatus::Standby && C->bEvaluatedInStandby);
		if (!bEvaluate) continue;

		FOCFClaimEvalResult Result;
		if (C->EvaluateClaim(DT, Result) && Result.bProduced)
		{
			EnsureContinuityDeclared(C, Result);

			FOCFProposal P;
			P.PipelineState = Result.PipelineState;
			P.SourceClaim = C;
			P.ClaimIdentityTag = C->ClaimIdentityTag;
			P.Priority = C->Priority;
			P.ActivationOrder = C->ActivationOrder;
			P.Continuity = Result.Continuity;
			P.PrincipalShotRef = Result.PrincipalShotRef;
			P.PrincipalShotIdentityTag = Result.PrincipalShotIdentityTag;
			P.ContributingExpressions = Result.ContributingExpressions;
			FrameProposals.Add(P);
		}
		else if (C->CandidateStatus == EOCFCandidateStatus::Candidate)
		{
			LastNoProposalClaims.Add(C);
		}
	}
}

void AOCFManager::ProcessPendingRemovals()
{
	for (int32 i = CandidateClaims.Num() - 1; i >= 0; --i)
	{
		UOCFCameraClaim* C = CandidateClaims[i];
		if (!IsValid(C))
		{
			HandleClaimLeavingActiveSet(C);
			PendingRemovalClaims.Remove(C);
			CandidateClaims.RemoveAt(i);
			continue;
		}
		if (!(C->bPendingEviction || PendingRemovalClaims.Contains(C))) continue;

		CompleteRemoval(C);
	}
}

void AOCFManager::CompleteRemoval(UOCFCameraClaim* Claim)
{
	HandleClaimLeavingActiveSet(Claim);
	Claim->CandidateStatus = EOCFCandidateStatus::Disabled;
	Claim->ClearManagerStandbyBookkeeping();
	// bPendingEviction survives the removal: re-entry is a deliberate act, so only a fresh
	// RegisterClaim resets the mark — SelfEvict stays idempotent across the Disabled gap.
	PendingRemovalClaims.Remove(Claim);
	CandidateClaims.Remove(Claim);
	FrameProposals.RemoveAll(
		[Claim](const FOCFProposal& P) { return P.SourceClaim == Claim; });

	// Residency release (single-residency contract): the Claim may now register anywhere again.
	if (Claim->RegisteredManager.Get() == this)
	{
		Claim->RegisteredManager.Reset();
	}
}

UOCFCameraClaim* AOCFManager::ElectWinner()
{
	if (FrameProposals.Num() == 0) return nullptr;
	FrameProposals.Sort([](const FOCFProposal& A, const FOCFProposal& B)
	{
		// Priority DESC; ties resolve to the LATER-registered Claim (higher ActivationOrder) —
		// deterministic registration order, never wall clock (replay / lockstep safe).
		return A.Priority != B.Priority
			? A.Priority > B.Priority
			: A.ActivationOrder > B.ActivationOrder;
	});
	// A standby Claim may still produce (warm, or feeding the outgoing side of the picture) but it is never
	// electable: only engaged Claims compete.
	for (const FOCFProposal& P : FrameProposals)
	{
		UOCFCameraClaim* C = P.SourceClaim.Get();
		if (C && C->CandidateStatus == EOCFCandidateStatus::Candidate) return C;
	}
	return nullptr;
}

// ─────────────────────────────────────────────────────────────
// Winner Transition & BlendSession
// ─────────────────────────────────────────────────────────────

FOCFTransitionRequest AOCFManager::BuildTransitionRequest(UOCFCameraClaim* NewWinner)
{
	FOCFTransitionRequest Request;

	if (ActiveBlendSession.bActive)
	{
		const float Alpha = ActiveBlendSession.GetAlpha();
		const FOCFPipelineState* Source = GetBlendSourceState();
		const FOCFPipelineState* Destination = GetBlendDestState();
		const FOCFPipelineState Mid = (Source && Destination)
			? FOCFPipelineState::Blend(*Source, *Destination, Alpha)
			: FinalPipelineState;

		Request.From = FOCFTransitionEndpoint::MakeFrozenSnapshot(
			ActiveBlendSession.DestinationClaimTag,
			Mid,
			EOCFSnapshotOrigin::InterruptedBlend);

		ActiveBlendSession.bActive = false;
		ClearBlendSession();
	}
	else
	{
		Request.From = LastActiveEndpoint;
	}

	const FOCFProposal* Proposal = FindProposalForClaim(NewWinner);
	Request.To = FOCFTransitionEndpoint::MakeLiveClaim(
		NewWinner,
		Proposal ? Proposal->PipelineState : FOCFPipelineState());

	if (Request.From.Kind == EOCFTransitionEndpointKind::EngineSeed)
		Request.Kind = EOCFTransitionKind::InitialClaim;
	else if (Request.From.Kind == EOCFTransitionEndpointKind::FrozenSnapshot)
		Request.Kind = EOCFTransitionKind::FromFrozen;
	else
		Request.Kind = EOCFTransitionKind::ClaimToClaim;

	return Request;
}

void AOCFManager::HandleWinnerTransition(const FOCFTransitionRequest& Request, float DeltaTime)
{
	UOCFCameraClaim* NewWinner = Request.To.ClaimRef.Get();
	UOCFCameraClaim* PreviousWinner = LastActiveEndpoint.ClaimRef.Get();

	const FOCFTransitionRule* Rule = nullptr;
	FOCFTransitionRule Fallback;
	FString RuleProvenance;

	if (Request.Kind == EOCFTransitionKind::InitialClaim)
	{
		Fallback.bHardCut = true;
		Rule = &Fallback;
		RuleProvenance = TEXT("InitialClaim/HardCut");
	}
	else if (Request.From.bHasPolicyIdentity && Request.To.bHasPolicyIdentity)
	{
		int32 MatchedRuleIndex = INDEX_NONE;
		EOCFTransitionRuleMatchTier MatchTier = EOCFTransitionRuleMatchTier::None;
		Rule = QueryTransitionRule(
			Request.From.PolicyIdentityTag, Request.To.PolicyIdentityTag,
			&MatchedRuleIndex, &MatchTier);
		if (!Rule)
		{
			Fallback = BuildRuleFromBlendPolicy(NewWinner->BlendPolicy);
			Rule = &Fallback;
			RuleProvenance = FString::Printf(TEXT("%s.BlendPolicy(%s)"),
				IsValid(NewWinner) ? *NewWinner->GetName() : TEXT("Claim"),
				TransitionPolicyAsset ? TEXT("no-policy-match") : TEXT("no-policy-asset"));
		}
		else
		{
			const FString PatternFrom = Rule->FromTag.IsValid() ? Rule->FromTag.ToString() : TEXT("*");
			const FString PatternTo = Rule->ToTag.IsValid() ? Rule->ToTag.ToString() : TEXT("*");
			RuleProvenance = FString::Printf(TEXT("TransitionPolicy.Rules[%d](%s: %s -> %s)"),
				MatchedRuleIndex,
				*OCFEnumToString(MatchTier),
				*PatternFrom,
				*PatternTo);
		}
	}
	else
	{
		Fallback = BuildRuleFromBlendPolicy(NewWinner->BlendPolicy);
		Rule = &Fallback;
		RuleProvenance = FString::Printf(TEXT("%s.BlendPolicy(no-identity)"),
			IsValid(NewWinner) ? *NewWinner->GetName() : TEXT("Claim"));
	}

	if (IsValid(PreviousWinner)) PreviousWinner->OnCeasedWinner();

	if (Rule->bResetDestNodeStates)
	{
		// Reset-and-re-evaluate in the SAME frame — a resetting transition must not ship a stale first
		// frame. Unified for hard cut AND blend: on a hard cut the first visible frame is the post-reset
		// solve; on a blend the post-reset destination enters at alpha 0, so its declared Cut is
		// weight-gated out (see ComposeContinuityCut) and the blend starts from fresh destination state.
		// The re-evaluation reuses this frame's input snapshot (ReEvaluateClaim does not re-capture).
		NewWinner->RequestPreEvaluateReset();
		FOCFClaimEvalResult Fresh;
		if (NewWinner->ReEvaluateClaim(DeltaTime, Fresh) && Fresh.bProduced)
		{
			EnsureContinuityDeclared(NewWinner, Fresh);
			ReplaceProposalForClaim(NewWinner, Fresh);
		}
		else
		{
			UE_LOG(LogOpenCamera, Warning,
				TEXT("OCF: Claim [%s] failed its post-reset same-frame re-evaluation — keeping its pre-reset proposal for this frame."),
				*NewWinner->GetName());
			// The stale proposal stays on screen, but the failed re-evaluation cleared the claim's frame
			// contribution record — re-align it with what is actually shown, or the visibility pass would
			// cease members that are still on screen (and miss their became on a fresh winner).
			if (const FOCFProposal* KeptProposal = FindProposalForClaim(NewWinner))
			{
				NewWinner->AdoptFrameContributors(KeptProposal->ContributingExpressions);
			}
		}
	}

	NewWinner->OnBecameWinner();

	const FOCFProposal* WinnerProposal = FindProposalForClaim(NewWinner);
	LastActiveEndpoint = FOCFTransitionEndpoint::MakeLiveClaim(
		NewWinner,
		WinnerProposal ? WinnerProposal->PipelineState : FOCFPipelineState());

	const bool bHardCut = Rule->bHardCut || Rule->BlendDuration <= 0.f;
	const FString OutcomeText = bHardCut
		? TEXT("hard-cut")
		: FString::Printf(TEXT("blend %.2fs %s"), Rule->BlendDuration, *OCFEnumToString(Rule->BlendType));
	LastTransitionSummary = FString::Printf(TEXT("%s -> %s | %s | %s"),
		Request.From.bHasPolicyIdentity ? *Request.From.PolicyIdentityTag.ToString() : *OCFEnumToString(Request.From.Kind),
		Request.To.bHasPolicyIdentity ? *Request.To.PolicyIdentityTag.ToString() : (IsValid(NewWinner) ? *NewWinner->GetName() : TEXT("<none>")),
		*OutcomeText,
		*RuleProvenance);

	if (bHardCut)
	{
		bGameCameraCutThisFrame = true;
	}
	else
	{
		CreateBlendSession(Request.From, NewWinner, Rule, RuleProvenance);
	}

	UE_LOG(LogOpenCamera, Log,
		TEXT("Winner switch [%s]: From(%s, %s) -> To(%s, %s) claim=%s | rule=%s | %s"),
		*OCFEnumToString(Request.Kind),
		*OCFEnumToString(Request.From.Kind),
		Request.From.bHasPolicyIdentity ? *Request.From.PolicyIdentityTag.ToString() : TEXT("<no-identity>"),
		*OCFEnumToString(Request.To.Kind),
		Request.To.bHasPolicyIdentity ? *Request.To.PolicyIdentityTag.ToString() : TEXT("<no-identity>"),
		IsValid(NewWinner) ? *NewWinner->GetName() : TEXT("<none>"),
		*RuleProvenance,
		*OutcomeText);
}

void AOCFManager::HandleClaimLeavingActiveSet(UOCFCameraClaim* Claim, bool bClaimStopsEvaluating)
{
	// The Claim's next produced output (if it re-enters) sits across an evaluation gap, so it declares Cut.
	// (A WARM standby Claim releasing the Winner endpoint keeps evaluating, so there is no gap on its side.)
	if (IsValid(Claim) && bClaimStopsEvaluating) Claim->OnLeftActiveSet();

	bool bMidBlendCaptured = false;
	FOCFPipelineState MidBlendState;

	if (ActiveBlendSession.bActive
		&& ActiveBlendSession.DestinationClaimRef == Claim
		&& LastActiveEndpoint.Kind == EOCFTransitionEndpointKind::LiveClaim
		&& LastActiveEndpoint.ClaimRef == Claim)
	{
		const FOCFPipelineState* Source = GetBlendSourceState();
		const FOCFPipelineState* Destination = GetBlendDestState();
		MidBlendState = (Source && Destination)
			? FOCFPipelineState::Blend(*Source, *Destination, ActiveBlendSession.GetAlpha())
			: LastFrameFinalPipelineState;
		bMidBlendCaptured = true;
	}

	if (ActiveBlendSession.bActive)
	{
		if (ActiveBlendSession.DestinationClaimRef == Claim)
		{
			UE_LOG(LogOpenCamera, Warning,
				TEXT("Claim [%s] left active set while it was the blend Destination — aborting blend (alpha=%.2f)."),
				IsValid(Claim) ? *Claim->GetName() : TEXT("<stale>"),
				ActiveBlendSession.GetAlpha());
			ActiveBlendSession.bActive = false;
			ClearBlendSession();
		}
		else if (ActiveBlendSession.SourceClaimRef == Claim)
		{
			UE_LOG(LogOpenCamera, Warning,
				TEXT("Claim [%s] left active set while it was the blend Source — snapshot locked, blend continues."),
				IsValid(Claim) ? *Claim->GetName() : TEXT("<stale>"));
			ActiveBlendSession.SourceClaimRef.Reset();
		}
	}

	if (LastActiveEndpoint.Kind == EOCFTransitionEndpointKind::LiveClaim
		&& LastActiveEndpoint.ClaimRef == Claim)
	{
		if (IsValid(Claim)) Claim->OnCeasedWinner();

		if (bMidBlendCaptured)
		{
			LastActiveEndpoint = FOCFTransitionEndpoint::MakeFrozenSnapshot(
				LastActiveEndpoint.PolicyIdentityTag,
				MidBlendState,
				EOCFSnapshotOrigin::InterruptedBlend);
		}
		else
		{
			const FOCFProposal* Proposal = IsValid(Claim) && bArbitrationRanThisFrame
				? FindProposalForClaim(Claim)
				: nullptr;
			const FOCFPipelineState& CapturedState = Proposal
				? Proposal->PipelineState
				: LastActiveEndpoint.PipelineState;

			LastActiveEndpoint = FOCFTransitionEndpoint::MakeFrozenSnapshot(
				LastActiveEndpoint.PolicyIdentityTag,
				CapturedState,
				EOCFSnapshotOrigin::ShotDeparture);
		}
	}
}

const FOCFTransitionRule* AOCFManager::QueryTransitionRule(
	const FGameplayTag& From,
	const FGameplayTag& To,
	int32* OutRuleIndex,
	EOCFTransitionRuleMatchTier* OutMatchTier) const
{
	return TransitionPolicyAsset
		? TransitionPolicyAsset->FindMatchingRule(From, To, OutRuleIndex, OutMatchTier)
		: nullptr;
}

FOCFTransitionRule AOCFManager::BuildRuleFromBlendPolicy(const FOCFBlendPolicy& Policy) const
{
	FOCFTransitionRule Rule;
	Rule.BlendDuration = Policy.BlendDuration;
	Rule.BlendType = Policy.BlendType;
	Rule.CustomBlendCurve = Policy.CustomBlendCurve;
	Rule.bHardCut = Policy.bHardCut;
	Rule.bResetDestNodeStates = Policy.bResetDestNodeStates;
	return Rule;
}

// ─────────────────────────────────────────────────────────────
// BlendSession Operations
// ─────────────────────────────────────────────────────────────

void AOCFManager::CreateBlendSession(
	const FOCFTransitionEndpoint& FromEndpoint,
	UOCFCameraClaim* Destination,
	const FOCFTransitionRule* Rule,
	const FString& InRuleProvenance)
{
	ActiveBlendSession = FOCFBlendSession();
	ActiveBlendSession.bActive = true;

	ActiveBlendSession.SourceClaimRef = FromEndpoint.ClaimRef;
	ActiveBlendSession.SourceSnapshot = FromEndpoint.PipelineState;
	ActiveBlendSession.SourceEndpointKind = FromEndpoint.Kind;
	ActiveBlendSession.SourceSnapshotOrigin = FromEndpoint.SnapshotOrigin;
	ActiveBlendSession.bWasInterrupted =
		FromEndpoint.SnapshotOrigin == EOCFSnapshotOrigin::InterruptedBlend;

	ActiveBlendSession.DestinationClaimRef = Destination;
	ActiveBlendSession.DestinationClaimTag = Destination->ClaimIdentityTag;

	ActiveBlendSession.Duration = Rule->BlendDuration;
	ActiveBlendSession.BlendType = Rule->BlendType;
	ActiveBlendSession.CustomBlendCurve = Rule->CustomBlendCurve;
	ActiveBlendSession.RuleProvenance = InRuleProvenance;
}

void AOCFManager::AdvanceBlendSession(float DeltaTime)
{
	ActiveBlendSession.Advance(DeltaTime);

	if (!ActiveBlendSession.bWasInterrupted && ActiveBlendSession.SourceClaimRef.IsValid())
	{
		if (const FOCFProposal* Proposal = FindProposalForClaim(ActiveBlendSession.SourceClaimRef.Get()))
		{
			ActiveBlendSession.SourceSnapshot = Proposal->PipelineState;
		}
	}

	if (ActiveBlendSession.IsComplete())
	{
		ActiveBlendSession.bActive = false;
		ClearBlendSession();
	}
}

void AOCFManager::ClearBlendSession()
{
	ActiveBlendSession.SourceSnapshot = FOCFPipelineState();
	ActiveBlendSession.SourceClaimRef.Reset();
	ActiveBlendSession.DestinationClaimRef.Reset();
	ActiveBlendSession.bActive = false;
}

void AOCFManager::ReplaceProposalForClaim(UOCFCameraClaim* Claim, const FOCFClaimEvalResult& Fresh)
{
	FOCFProposal* Proposal = FrameProposals.FindByPredicate(
		[Claim](const FOCFProposal& Entry) { return Entry.SourceClaim == Claim; });
	if (!Proposal) return;

	Proposal->PipelineState = Fresh.PipelineState;
	Proposal->Continuity = Fresh.Continuity;
	Proposal->PrincipalShotRef = Fresh.PrincipalShotRef;
	Proposal->PrincipalShotIdentityTag = Fresh.PrincipalShotIdentityTag;
	Proposal->ContributingExpressions = Fresh.ContributingExpressions;
}

const FOCFProposal* AOCFManager::FindProposalForClaim(const UOCFCameraClaim* Claim) const
{
	check(bArbitrationRanThisFrame);
	return FrameProposals.FindByPredicate(
		[Claim](const FOCFProposal& Proposal) { return Proposal.SourceClaim == Claim; });
}

const FOCFPipelineState* AOCFManager::GetBlendSourceState() const
{
	if (!ActiveBlendSession.bWasInterrupted && ActiveBlendSession.SourceClaimRef.IsValid())
	{
		if (const FOCFProposal* Proposal = FindProposalForClaim(ActiveBlendSession.SourceClaimRef.Get()))
		{
			return &Proposal->PipelineState;
		}
	}
	return &ActiveBlendSession.SourceSnapshot;
}

const FOCFPipelineState* AOCFManager::GetBlendDestState() const
{
	if (ActiveBlendSession.DestinationClaimRef.IsValid())
	{
		if (const FOCFProposal* Proposal = FindProposalForClaim(ActiveBlendSession.DestinationClaimRef.Get()))
		{
			return &Proposal->PipelineState;
		}
	}
	return nullptr;
}

// ─────────────────────────────────────────────────────────────
// ProduceFinalOutput
// ─────────────────────────────────────────────────────────────

void AOCFManager::ProduceFinalOutput()
{
	if (ActiveBlendSession.bActive)
	{
		const FOCFPipelineState* Source = GetBlendSourceState();
		const FOCFPipelineState* Destination = GetBlendDestState();
		FinalPipelineState = (Source && Destination)
			? FOCFPipelineState::Blend(*Source, *Destination, ActiveBlendSession.GetAlpha())
			: (Destination ? *Destination : LastFrameFinalPipelineState);
	}
	else if (LastActiveEndpoint.Kind == EOCFTransitionEndpointKind::LiveClaim
		&& LastActiveEndpoint.ClaimRef.IsValid())
	{
		const FOCFProposal* Proposal = FindProposalForClaim(LastActiveEndpoint.ClaimRef.Get());
		FinalPipelineState = Proposal ? Proposal->PipelineState : LastFrameFinalPipelineState;

		if (Proposal)
		{
			LastActiveEndpoint.PipelineState = Proposal->PipelineState;
		}
	}
	else
	{
		FinalPipelineState = LastFrameFinalPipelineState;
	}
}

void AOCFManager::ComposeContinuityCut()
{
	// Read a live end's declared continuity from this frame's Proposal. A missing proposal means the end is
	// frozen / not producing this frame, and a frozen endpoint is Continuous by definition.
	auto LiveContinuity = [this](const UOCFCameraClaim* Claim) -> EOCFOutputContinuity
	{
		if (!Claim) return EOCFOutputContinuity::Continuous;
		const FOCFProposal* P = FindProposalForClaim(Claim);
		return P ? P->Continuity : EOCFOutputContinuity::Continuous;
	};

	if (ActiveBlendSession.bActive)
	{
		const float Alpha = ActiveBlendSession.GetAlpha();
		const float SourceWeight = 1.f - Alpha;
		const float DestWeight = Alpha;

		// A frozen / engine Source end is Continuous by definition; only a live Source reads its Proposal.
		const bool bSourceLive = ActiveBlendSession.SourceEndpointKind == EOCFTransitionEndpointKind::LiveClaim
			&& ActiveBlendSession.SourceClaimRef.IsValid();
		const EOCFOutputContinuity SourceC = bSourceLive
			? LiveContinuity(ActiveBlendSession.SourceClaimRef.Get())
			: EOCFOutputContinuity::Continuous;
		const EOCFOutputContinuity DestC = LiveContinuity(ActiveBlendSession.DestinationClaimRef.Get());

		// Weight-gated OR: an end transmits its Cut only while it actually contributes to the final
		// image — so a Destination jump at Alpha==0 (DestWeight≈0) does not cut the current POV.
		if (SourceWeight > CutContributionEpsilon && SourceC != EOCFOutputContinuity::Continuous)
			bGameCameraCutThisFrame = true;
		if (DestWeight > CutContributionEpsilon && DestC != EOCFOutputContinuity::Continuous)
			bGameCameraCutThisFrame = true;
	}
	else if (LastActiveEndpoint.Kind == EOCFTransitionEndpointKind::LiveClaim
		&& LastActiveEndpoint.ClaimRef.IsValid())
	{
		// Non-blend live Winner: compose its declared output continuity. Cuts are never inferred from a
		// member-identity diff: a re-elected Claim whose output jumps internally declares Cut itself.
		if (const FOCFProposal* P = FindProposalForClaim(LastActiveEndpoint.ClaimRef.Get()))
		{
			if (P->Continuity != EOCFOutputContinuity::Continuous)
				bGameCameraCutThisFrame = true;
		}
	}
}

void AOCFManager::UpdateExpressionVisibility()
{
	// Post-output (after the blend advanced and the final image is composed): give each Claim its TRUE
	// final-output weight this frame and fire its visible expression became/ceased. Doing this here — not at
	// collect time — keeps a blend Destination's became / Source's ceased on the exact frame their final
	// contribution crosses the visibility epsilon, instead of one frame behind the blend advance.
	for (UOCFCameraClaim* C : CandidateClaims)
	{
		if (!IsValid(C)) continue;

		FOCFClaimFrameContext Ctx;
		if (ActiveBlendSession.bActive)
		{
			const float Alpha = ActiveBlendSession.GetAlpha();
			if (ActiveBlendSession.SourceClaimRef.Get() == C)
			{
				Ctx.ScreenRole = EOCFClaimScreenRole::BlendSource;
				Ctx.FinalOutputWeight = 1.f - Alpha;
			}
			else if (ActiveBlendSession.DestinationClaimRef.Get() == C)
			{
				Ctx.ScreenRole = EOCFClaimScreenRole::BlendDestination;
				Ctx.FinalOutputWeight = Alpha;
			}
		}
		else if (LastActiveEndpoint.Kind == EOCFTransitionEndpointKind::LiveClaim
			&& LastActiveEndpoint.ClaimRef.Get() == C)
		{
			Ctx.ScreenRole = EOCFClaimScreenRole::Winner;
			Ctx.FinalOutputWeight = 1.f;
		}
		C->SetFrameContext(Ctx);
		C->DriveExpressionCallbacks();
	}
}

void AOCFManager::SeedLastActiveEndpointFromPOV(const FMinimalViewInfo& POV)
{
	LastActiveEndpoint.Kind = EOCFTransitionEndpointKind::EngineSeed;
	LastActiveEndpoint.PipelineState.RawPosition = POV.Location;
	LastActiveEndpoint.PipelineState.RawOrientation = POV.Rotation;
	LastActiveEndpoint.PipelineState.FinalPosition = POV.Location;
	LastActiveEndpoint.PipelineState.FinalOrientation = POV.Rotation;
	LastActiveEndpoint.PipelineState.FOV = POV.FOV;
	LastActiveEndpoint.PipelineState.ReferenceUp = FVector::UpVector;
	LastActiveEndpoint.PipelineState.ReferenceLookAt = FOCFOptionalPoint{};

	// The seed captures the engine's WHOLE view — lens block and the POV's post process —
	// so the frozen fallback (and any blend departing from it) preserves what the engine actually
	// showed, not struct defaults.
	LastActiveEndpoint.PipelineState.AspectRatio = POV.AspectRatio;
	LastActiveEndpoint.PipelineState.bConstrainAspectRatio = POV.bConstrainAspectRatio;
	LastActiveEndpoint.PipelineState.ProjectionMode = POV.ProjectionMode;
	LastActiveEndpoint.PipelineState.OrthoWidth = POV.OrthoWidth;
	LastActiveEndpoint.PipelineState.PostProcessBlends.Reset();
	if (POV.PostProcessBlendWeight > KINDA_SMALL_NUMBER)
	{
		FOCFWeightedPostProcess Seeded;
		Seeded.Settings = POV.PostProcessSettings;
		Seeded.Weight = POV.PostProcessBlendWeight;
		LastActiveEndpoint.PipelineState.PostProcessBlends.Add(MoveTemp(Seeded));
	}
}


// ─────────────────────────────────────────────────────────────
// L0 Runtime Debug Viewport
// ─────────────────────────────────────────────────────────────

#if !UE_BUILD_SHIPPING

void AOCFManager::DisplayDebug(UCanvas* Canvas, const FDebugDisplayInfo& DebugDisplay, float& YL, float& YPos)
{
	// `showdebug camera` reaches here via APlayerController::DisplayDebug under NAME_Camera.
	Super::DisplayDebug(Canvas, DebugDisplay, YL, YPos);

	// Avoid double-draw when both `showdebug camera` and `showdebug OCF` are active:
	// the OCF flag is serviced by FOCFRuntimeModule::OnShowDebugInfo, so only draw the
	// OCF section from this camera path when the OCF flag is NOT on.
	if (!DebugDisplay.IsDisplayOn(FName(TEXT("OCF"))))
	{
		DrawOCFDebug(Canvas, DebugDisplay, YL, YPos);
	}
}

void AOCFManager::DrawOCFDebug(UCanvas* Canvas, const FDebugDisplayInfo& DisplayInfo, float& YL, float& YPos) const
{
	if (!Canvas) return;

	FDisplayDebugManager& DM = Canvas->DisplayDebugManager;
	DM.SetFont(GEngine->GetSmallFont());
	DM.SetYPos(YPos);

	auto Line = [&DM](const FColor& Color, const FString& Text)
	{
		DM.SetDrawColor(Color);
		DM.DrawString(Text);
	};

	const FColor HeaderColor(255, 200, 60);
	const FColor LabelColor(180, 220, 255);
	const FColor ValueColor(220, 220, 220);

	Line(HeaderColor, TEXT("=== OpenCameraFramework ==="));

	// ── Header: produce status / influence weight / participation / director / takeover ──
	const FOCFParticipationStats Stats = GetParticipationStats();
	Line(ValueColor, FString::Printf(TEXT("ProduceStatus: %s   InfluenceWeight: %.2f   Claims: %d resident (%d engaged, %d warm/drain, %d idle)"),
		*OCFEnumToString(CurrentProduceStatus), ComputeOCFInfluenceWeight(),
		Stats.Resident, Stats.Engaged, Stats.StandbyEvaluated, Stats.StandbyIdle));

	if (ActiveDirector)
	{
		Line(ValueColor, FString::Printf(TEXT("Director: %s (allowed: %s)"),
			*ActiveDirector->DirectorModeTag.ToString(),
			*ActiveDirector->ActiveShotModeTags.ToStringSimple()));
	}

	if (CurrentProduceStatus == EOCFProduceStatus::BlendingOut || CurrentProduceStatus == EOCFProduceStatus::BlendingIn)
	{
		const float Elapsed = FMath::Max(0.f, BlendParams.BlendTime - BlendTimeToGo);
		Line(ValueColor, FString::Printf(TEXT("EngineViewTargetBlend: %.2f/%.2fs (SetViewTargetWithBlend)"),
			Elapsed, BlendParams.BlendTime));
	}

	if (IsExternalTakeoverActive() || CurrentProduceStatus == EOCFProduceStatus::Yielded)
	{
		Line(ValueColor, FString::Printf(TEXT("Takeover: track=%s source=%s declarations=%d"),
			*OCFEnumToString(CachedTakeoverInfo.Track),
			*CachedTakeoverInfo.SourceIdentity.ToString(),
			CachedTakeoverInfo.ActiveDeclarationCount));
	}

	// ── Winner ──
	const UOCFCameraClaim* WinnerClaim = LastActiveEndpoint.ClaimRef.Get();
	{
		Line(LabelColor, FString::Printf(TEXT("Winner: kind=%s claim=%s tag=%s"),
			*OCFEnumToString(LastActiveEndpoint.Kind),
			WinnerClaim ? *WinnerClaim->GetName() : TEXT("<none>"),
			LastActiveEndpoint.bHasPolicyIdentity ? *LastActiveEndpoint.PolicyIdentityTag.ToString() : TEXT("<no-identity>")));
	}

	// ── Blend session & rule provenance ──
	if (ActiveBlendSession.bActive)
	{
		const UOCFCameraClaim* Src = ActiveBlendSession.SourceClaimRef.Get();
		Line(LabelColor, FString::Printf(TEXT("Blend: %s -> %s  alpha=%.2f  %.2f/%.2fs  type=%s"),
			Src ? *Src->GetName() : TEXT("<inferred>"),
			*ActiveBlendSession.DestinationClaimTag.ToString(),
			ActiveBlendSession.GetAlpha(),
			ActiveBlendSession.ElapsedTime, ActiveBlendSession.Duration,
			*OCFEnumToString(ActiveBlendSession.BlendType)));
		Line(ValueColor, FString::Printf(TEXT("  rule=%s  sourceKind=%s  origin=%s  interrupted=%s"),
			ActiveBlendSession.RuleProvenance.IsEmpty() ? TEXT("?") : *ActiveBlendSession.RuleProvenance,
			*OCFEnumToString(ActiveBlendSession.SourceEndpointKind),
			*OCFEnumToString(ActiveBlendSession.SourceSnapshotOrigin),
			ActiveBlendSession.bWasInterrupted ? TEXT("true") : TEXT("false")));
	}
	else if (!LastTransitionSummary.IsEmpty())
	{
		Line(ValueColor, FString::Printf(TEXT("LastTransition: %s"), *LastTransitionSummary));
	}

	// ── Intra-Claim blend (multi-member local transition) ──
	if (WinnerClaim)
	{
		FString IntraSummary;
		if (WinnerClaim->GetDebugIntraBlendSummary(IntraSummary))
		{
			Line(LabelColor, FString::Printf(TEXT("IntraBlend: %s"), *IntraSummary));
		}
	}

	// ── Pipeline state ──
	if (CVarOCFDebugPipeline.GetValueOnAnyThread())
	{
		Line(LabelColor, FString::Printf(TEXT("Pipeline: pos=%s  rot=%s  fov=%.1f  blendHint=0x%02X"),
			*FinalPipelineState.FinalPosition.ToCompactString(),
			*FinalPipelineState.FinalOrientation.ToCompactString(),
			FinalPipelineState.FOV,
			FinalPipelineState.BlendHint));

		if (CVarOCFDebugVerbose.GetValueOnAnyThread())
		{
			Line(ValueColor, FString::Printf(TEXT("  raw  pos=%s rot=%s"),
				*FinalPipelineState.RawPosition.ToCompactString(),
				*FinalPipelineState.RawOrientation.ToCompactString()));
			Line(ValueColor, FString::Printf(TEXT("  corr pos=%s rot=%s"),
				*FinalPipelineState.PositionCorrection.ToCompactString(),
				*FinalPipelineState.OrientationCorrection.ToCompactString()));
		}

		// World-space dual of the Pipeline text above: the Winner Claim's PRINCIPAL member self-draws its
		// solved pose (frustum + ReferenceUp + ReferenceLookAt). The principal comes from this frame's
		// Proposal (covers multi-member claims whose base single-member slot is empty), falling back to
		// the base member slot. Winner may be null (EngineSeed / external takeover) — then no OCF pose.
		if (WinnerClaim)
		{
			const FOCFProposal* WinnerProposal = bArbitrationRanThisFrame
				? FindProposalForClaim(WinnerClaim)
				: nullptr;
			const UOCFShot* WinnerMember = WinnerProposal && WinnerProposal->PrincipalShotRef.IsValid()
				? WinnerProposal->PrincipalShotRef.Get()
				: WinnerClaim->GetMemberShotInstance();
			if (WinnerMember)
			{
				if (const UWorld* World = GetWorld())
				{
					WinnerMember->DrawDebugPose(World, FinalPipelineState);
				}
			}
		}
	}

	// ── Candidate set ──
	if (CVarOCFDebugCandidates.GetValueOnAnyThread())
	{
		Line(HeaderColor, FString::Printf(TEXT("Candidates (%d):"), CandidateClaims.Num()));
		for (const UOCFCameraClaim* C : CandidateClaims)
		{
			if (!IsValid(C)) continue;
			FString StatusLabel = OCFEnumToString(C->CandidateStatus);
			if (C->CandidateStatus == EOCFCandidateStatus::Standby)
			{
				StatusLabel += C->bEvaluatedInStandby ? TEXT("(warm/drain)") : TEXT("(idle)");
			}
			FString Explanation;
			DiagnoseClaim(C, Explanation);
			Line(ValueColor, FString::Printf(TEXT("  %s  status=%s  prio=%d  order=%lld  tag=%s  | %s"),
				*C->GetName(),
				*StatusLabel,
				C->Priority,
				C->ActivationOrder,
				C->ClaimIdentityTag.IsValid() ? *C->ClaimIdentityTag.ToString() : TEXT("<none>"),
				*Explanation));
		}
	}

	// Hand the running cursor back so the engine continues below the OCF section.
	YPos = DM.GetYPos();
}

#endif // !UE_BUILD_SHIPPING
