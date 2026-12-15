// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "Core/OCFCameraClaim.h"
#include "Core/OCFSolver.h"
#include "Core/OCFExtension.h"
#include "Core/OCFViewBoundPostProcess.h"
#include "Manager/OCFManager.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Engine/World.h"
#include "TimerManager.h"
#include "OCFRuntimeModule.h"

namespace
{
	// A member counts as a visible expression (fires became/ceased) only when the Claim's final-output
	// weight exceeds this. Shared boundary with the Manager's CutContributionEpsilon (same "is it on screen").
	constexpr float VisibleContributionEpsilon = KINDA_SMALL_NUMBER;
}

UOCFCameraClaim::UOCFCameraClaim()
{
	PrimaryComponentTick.bCanEverTick = false;
}

// ─────────────────────────────────────────────────────────────
// Registration
// ─────────────────────────────────────────────────────────────

void UOCFCameraClaim::RegisterWithManager(AOCFManager* InManager)
{
	AOCFManager* Mgr = InManager ? InManager : ResolveManager();
	if (!Mgr)
	{
		// Nothing to register with YET (no controller / camera manager, or a non-OCF camera manager): queue
		// instead of dropping the request silently. An explicit InManager never queues.
		if (!InManager)
		{
			UE_LOG(LogOpenCamera, Log, TEXT("OCF: Claim [%s] has no resolvable AOCFManager yet — registration queued."), *GetName());
			QueueRegistration();
		}
		return;
	}
	// A direct registration supersedes any queued request.
	bRegistrationQueued = false;
	// RegisteredManager is maintained by the Manager side: RegisterClaim sets it on acceptance (its
	// single-residency gate may reject this call), removal completion clears it.
	Mgr->RegisterClaim(this);
}

void UOCFCameraClaim::UnregisterFromManager()
{
	// Cancel a registration that is still waiting for a Manager.
	bRegistrationQueued = false;

	if (AOCFManager* Mgr = RegisteredManager.Get())
	{
		Mgr->UnregisterClaim(this);
	}
	// RegisteredManager deliberately NOT cleared here: residency ends when the Manager processes the
	// removal (or RegisterClaim's handover completes it) — clearing early would open a window where
	// the Claim looks free while still resident.
}

void UOCFCameraClaim::SelfEvict()
{
	// Claim-level existence failure: flag for the Manager's unified pending-removal path.
	bPendingEviction = true;
}

// ─────────────────────────────────────────────────────────────
// Member
// ─────────────────────────────────────────────────────────────

UOCFShot* UOCFCameraClaim::EnsureMemberInstance()
{
	if (IsValid(MemberShotInstance)) return MemberShotInstance;
	if (*MemberShotClass)
	{
		MemberShotInstance = NewObject<UOCFShot>(this, MemberShotClass);
	}
	return MemberShotInstance;
}

bool UOCFCameraClaim::EvaluateClaim(float DeltaTime, FOCFClaimEvalResult& OutResult)
{
	// Capture this frame's one-shot input ONCE at the Claim boundary (and clear pending) so every
	// candidate member this frame reads the same immutable snapshot — a member read never clears it, and the
	// input is not replayed next frame. Then delegate to the producer (single-member default / multi-member).
	CaptureFrameInput();
	if (bMemberStateStale)
	{
		// First evaluation after a gap: never resume from stale solver / extension state.
		bMemberStateStale = false;
		RequestPreEvaluateReset();
	}
	return ProduceAndRecord(DeltaTime, OutResult);
}

bool UOCFCameraClaim::ReEvaluateClaim(float DeltaTime, FOCFClaimEvalResult& OutResult)
{
	// Same-frame re-entry (reset-and-re-evaluate): NO CaptureFrameInput — capture is once per frame,
	// and the re-evaluation must consume the same input view the first evaluation saw.
	return ProduceAndRecord(DeltaTime, OutResult);
}

bool UOCFCameraClaim::ProduceAndRecord(float DeltaTime, FOCFClaimEvalResult& OutResult)
{
	const bool bProduced = ProduceProposal(DeltaTime, OutResult);

	// View-bound PP boundary: a Claim AUTHORS only the view-bound slice of post process —
	// everything else is stripped STRUCTURALLY at this single choke point, which every produce path
	// crosses (first evaluation and the same-frame re-evaluation both come through here; EngineSeed
	// capture does not — engine reality passes through untouched). Unlike the engine-handoff weight
	// clamp, the strip mutates the produced state itself: a non-view-bound element is illegal and
	// must not exist in any downstream product (blend, snapshot, POV). Errors dedup per element.
	if (bProduced && OutResult.PipelineState.PostProcessBlends.Num() > 0)
	{
		TArray<FName> Stripped;
		OCFViewBoundPP::SanitizeAuthoredContribution(OutResult.PipelineState, Stripped);
		for (const FName& Element : Stripped)
		{
			bool bAlreadyReported = false;
			ReportedPPBoundaryStrips.Add(Element, &bAlreadyReported);
			if (!bAlreadyReported)
			{
				UE_LOG(LogOpenCamera, Error,
					TEXT("OCF view-bound PP boundary: Claim [%s] (principal expression [%s]) authored non-view-bound element [%s] — stripped. Widen via Project Settings → Open Camera Framework if intended."),
					*GetName(),
					OutResult.PrincipalShotRef.IsValid() ? *OutResult.PrincipalShotRef->GetName() : TEXT("<none>"),
					*Element.ToString());
				ensureMsgf(GIsAutomationTesting,
					TEXT("OCF view-bound PP boundary: Claim [%s] authored non-view-bound element [%s]."),
					*GetName(), *Element.ToString());
			}
		}
	}

	// Record this frame's contribution set; the Manager fires the VISIBLE became/ceased later, AFTER it knows
	// the final output weight (post-blend-advance) — see AOCFManager::UpdateExpressionVisibility. Firing here
	// (collect time, before the blend advances) would lag the visibility one frame at blend boundaries.
	FrameContributors = bProduced ? OutResult.ContributingExpressions : TArray<FOCFExpressionContribution>();
	return bProduced;
}

void UOCFCameraClaim::DriveExpressionCallbacks()
{
	TArray<TWeakObjectPtr<UOCFShot>> NowVisible;
	if (FrameContext.FinalOutputWeight > VisibleContributionEpsilon)
	{
		for (const FOCFExpressionContribution& C : FrameContributors)
		{
			if (C.ShotRef.IsValid()) NowVisible.Add(C.ShotRef);
		}
	}

	// Ceased: visible last frame, not now.
	for (const TWeakObjectPtr<UOCFShot>& Prev : LastVisibleContributors)
	{
		UOCFShot* S = Prev.Get();
		if (S && !NowVisible.Contains(Prev)) S->OnCeasedActiveExpression();
	}
	// Became: visible now, not last frame.
	for (const TWeakObjectPtr<UOCFShot>& Now : NowVisible)
	{
		UOCFShot* S = Now.Get();
		if (S && !LastVisibleContributors.Contains(Now)) S->OnBecameActiveExpression();
	}
	LastVisibleContributors = MoveTemp(NowVisible);
}

void UOCFCameraClaim::OnLeftActiveSet()
{
	bContinuityBroken = true;                       // re-entry sits across a gap → next output declares Cut
	bMemberStateStale = true;                       // ... and starts from reset member state
	FrameContext = FOCFClaimFrameContext();         // NotVisible / weight 0
	FrameContributors.Reset();
	DriveExpressionCallbacks();                     // cease all previously-visible members
}

bool UOCFCameraClaim::ProduceProposal(float DeltaTime, FOCFClaimEvalResult& OutResult)
{
	OutResult = FOCFClaimEvalResult();

	UOCFShot* Member = SelectActiveShot();         // expression selection (reads inputs only, never member output)
	if (!IsValid(Member))                          // NoProposal — the Claim stays registered
	{
		bContinuityBroken = true;                  // a no-output frame is a gap: next output declares Cut
		return false;
	}

	bool bResetThisFrame = false;
	if (bMemberDirty)
	{
		ResetMemberSolverStates(Member);           // a newly selected / dirty member resets before Evaluate
		bMemberDirty = false;
		bResetThisFrame = true;                    // a reset breaks continuity from the pre-reset output
	}

	InjectSelectedMemberInput(Member);             // PUSH gameplay data (root: no-op)

	FOCFPipelineState State;
	if (!EvaluateMember(Member, DeltaTime, State))
	{
		bContinuityBroken = true;                  // member failure = gap; next output declares Cut
		bMemberDirty = true;                       // expression unavailable; the Claim itself stays registered
		return false;
	}

	// Single-member: the sole member is this frame's contributor, so its eager state is kept and any optional
	// staged write-back hook runs. Multi-member Claims do this only for visible contributors.
	CommitMember(Member);

	OutResult.PipelineState = State;
	OutResult.PrincipalShotRef = Member;
	OutResult.PrincipalShotIdentityTag = Member->ShotIdentityTag;
	OutResult.ContributingExpressions.Add(FOCFExpressionContribution{ Member, Member->ShotIdentityTag });
	OutResult.bProduced = true;

	// Structural continuity: Continuous only if this output evolves from the Claim's OWN prior
	// output — i.e. there was no gap (bContinuityBroken) and no reset this frame. Single-member has no
	// internal member switch, so steady frames are Continuous and only first/reset/gap frames are Cut.
	const bool bBroken = bContinuityBroken || bResetThisFrame;
	OutResult.Continuity = bBroken ? EOCFOutputContinuity::Cut : EOCFOutputContinuity::Continuous;
	bContinuityBroken = false;
	return true;
}

bool UOCFCameraClaim::EvaluateMember(UOCFShot* Member, float DeltaTime, FOCFPipelineState& OutState)
{
	// UOCFCameraClaim is a friend of UOCFShot, so it can drive the protected fixed-pipeline entry.
	return IsValid(Member) ? Member->Evaluate(DeltaTime, OutState) : false;
}

void UOCFCameraClaim::CommitMember(UOCFShot* Member)
{
	if (IsValid(Member)) Member->Commit();
}

bool UOCFCameraClaim::EvaluateMemberSpeculative(UOCFShot* Member, float DeltaTime,
	FOCFPipelineState& OutState, TArray<uint8>& OutPreEvalSnapshot)
{
	if (!IsValid(Member)) return false;
	Member->CaptureSolverState(OutPreEvalSnapshot);
	InjectSelectedMemberInput(Member);
	return EvaluateMember(Member, DeltaTime, OutState);
}

void UOCFCameraClaim::DiscardSpeculativeEval(UOCFShot* Member, const TArray<uint8>& PreEvalSnapshot)
{
	if (IsValid(Member)) Member->RestoreSolverState(PreEvalSnapshot);
}

// ─────────────────────────────────────────────────────────────
// Frame input
// ─────────────────────────────────────────────────────────────

void UOCFCameraClaim::AddAimInput(FVector2D Delta, bool bActive)
{
	PendingAimDelta += Delta;
	bPendingAimActive |= bActive;
}

void UOCFCameraClaim::AddImpulse(FVector Impulse)
{
	PendingImpulse += Impulse;
	bPendingImpulse = true;
}

void UOCFCameraClaim::CaptureFrameInput()
{
	FrameInput.AimDelta = PendingAimDelta;
	FrameInput.bAimActive = bPendingAimActive;
	FrameInput.Impulse = PendingImpulse;
	FrameInput.bImpulseActive = bPendingImpulse;
	PendingAimDelta = FVector2D::ZeroVector;
	bPendingAimActive = false;
	PendingImpulse = FVector::ZeroVector;
	bPendingImpulse = false;
}

void UOCFCameraClaim::ResetMemberSolverStates(UOCFShot* Member)
{
	if (!IsValid(Member)) return;
	if (Member->PoseSolver)     Member->PoseSolver->ResetState();
	if (Member->NoiseSolver)    Member->NoiseSolver->ResetState();
	if (Member->FinalizeSolver) Member->FinalizeSolver->ResetState();
	for (UOCFExtension* Ext : Member->Extensions)
	{
		if (IsValid(Ext)) Ext->ResetState();
	}
}

// ─────────────────────────────────────────────────────────────
// Component lifecycle
// ─────────────────────────────────────────────────────────────

void UOCFCameraClaim::BeginPlay()
{
	Super::BeginPlay();
	// Standing down is gameplay state, so it restarts from the authored value with the host's lifecycle
	// (BeginPlay also re-fires when a hidden streaming level is shown again).
	StandDownReasons.Reset();
	if (bStartStoodDown)
	{
		StandDownReasons.Add(StartStandDownReason);
	}
	if (bAutoRegisterOnBeginPlay)
	{
		QueueRegistration();
	}
	// Possession decoupling (lifecycle contract): the framework only NOTIFIES — it never
	// evicts or migrates a Claim on possession change.
	if (APawn* OwnerPawn = Cast<APawn>(GetOwner()))
	{
		OwnerPawn->ReceiveControllerChangedDelegate.AddDynamic(this, &UOCFCameraClaim::HandleOwnerControllerChanged);
	}
}

void UOCFCameraClaim::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	// Cease any members still recorded as visible (EndPlay / destroy path).
	FrameContext = FOCFClaimFrameContext();
	FrameContributors.Reset();
	DriveExpressionCallbacks();

	if (APawn* OwnerPawn = Cast<APawn>(GetOwner()))
	{
		OwnerPawn->ReceiveControllerChangedDelegate.RemoveDynamic(this, &UOCFCameraClaim::HandleOwnerControllerChanged);
	}

	UnregisterFromManager();
	Super::EndPlay(EndPlayReason);
}

void UOCFCameraClaim::OnRegister()
{
	Super::OnRegister();

	// Seamless-travel re-arm: a carried component re-registers in the NEW world with
	// bHasBegunPlay still true (no BeginPlay re-fire), so the BeginPlay registration path never runs
	// again — while the old world's Manager is gone. Detect a registration that no longer matches
	// this world and restart the bounded retry.
	if (bAutoRegisterOnBeginPlay && HasBegunPlay())
	{
		AOCFManager* Mgr = RegisteredManager.Get();
		if (!Mgr || Mgr->GetWorld() != GetWorld())
		{
			QueueRegistration();
		}
	}
}

void UOCFCameraClaim::HandleOwnerControllerChanged(APawn* OwnerPawn, AController* OldController, AController* NewController)
{
	OnOwnerControllerChanged(OwnerPawn, OldController, NewController);
}

AOCFManager* UOCFCameraClaim::ResolveManager() const
{
	if (const APawn* Pawn = Cast<APawn>(GetOwner()))
	{
		if (const APlayerController* PC = Cast<APlayerController>(Pawn->GetController()))
		{
			return Cast<AOCFManager>(PC->PlayerCameraManager);
		}
	}
	if (const UWorld* World = GetWorld())
	{
		if (const APlayerController* PC = World->GetFirstPlayerController())
		{
			return Cast<AOCFManager>(PC->PlayerCameraManager);
		}
	}
	return nullptr;
}

void UOCFCameraClaim::QueueRegistration()
{
	const bool bAlreadyQueued = bRegistrationQueued;
	bRegistrationQueued = true;
	RegistrationRetries = 0;
	if (!bAlreadyQueued)
	{
		TryRegister();
	}
}

void UOCFCameraClaim::TryRegister()
{
	// Cancelled (UnregisterFromManager) or satisfied by a direct registration meanwhile.
	if (!bRegistrationQueued) return;

	if (AOCFManager* Mgr = ResolveManager())
	{
		RegisterWithManager(Mgr);   // clears bRegistrationQueued
		return;
	}

	// The APlayerCameraManager may not exist yet during early BeginPlay — retry next tick, bounded.
	if (RegistrationRetries++ < 8)
	{
		if (UWorld* World = GetWorld())
		{
			World->GetTimerManager().SetTimerForNextTick(this, &UOCFCameraClaim::TryRegister);
		}
	}
	else
	{
		bRegistrationQueued = false;
		UE_LOG(LogOpenCamera, Warning,
			TEXT("OCF: Claim [%s] could not resolve an AOCFManager to register with (queued registration given up)."), *GetName());
	}
}
