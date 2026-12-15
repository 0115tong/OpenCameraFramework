// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "Claims/OCFMultiMemberCameraClaim.h"
#include "Core/OCFShot.h"
#include "Core/OCFBlendTypes.h"   // OCFBlend::EaseAlpha

FOCFBlendPolicy UOCFMultiMemberCameraClaim::GetIntraTransitionPolicy(
	const UOCFShot* /*From*/, const UOCFShot* /*To*/) const
{
	// Default: hard cut — a multi-member Claim that does not opt a pair in behaves like a hard switch.
	FOCFBlendPolicy Policy;
	Policy.bHardCut = true;
	Policy.BlendDuration = 0.f;
	return Policy;
}

bool UOCFMultiMemberCameraClaim::ProduceProposal(float DeltaTime, FOCFClaimEvalResult& OutResult)
{
	OutResult = FOCFClaimEvalResult();

	UOCFShot* Active = SelectActiveShot();   // stable per-expression instance (selection reads inputs only)
	if (!IsValid(Active))
	{
		bContinuityBroken = true;            // NoProposal frame is a gap; next output declares Cut
		return false;
	}

	// ── Detect a requested switch; (re)start a smooth local transition when the pair opts in ──
	UOCFShot* CurrentTarget = bLocalBlending ? LocalTo.Get() : LastContributingMember.Get();
	if (Active != CurrentTarget && IsValid(CurrentTarget))
	{
		const FOCFBlendPolicy Policy = GetIntraTransitionPolicy(CurrentTarget, Active);
		if (!Policy.bHardCut && Policy.BlendDuration > 0.f)
		{
			if (bLocalBlending)
			{
				// Mid-blend re-switch: freeze the current blend output as the new From (FrozenMidBlend),
				// keeping the local session flat instead of nesting blends.
				LocalFrom.Kind = EOCFClaimLocalSourceKind::FrozenMidBlend;
				LocalFrom.ShotRef = nullptr;
				LocalFrom.SnapshotState = LastOutput;
			}
			else
			{
				LocalFrom.Kind = EOCFClaimLocalSourceKind::LiveShot;
				LocalFrom.ShotRef = CurrentTarget;
				LocalFrom.SnapshotState = FOCFPipelineState();
			}
			LocalTo = Active;
			LocalElapsed = 0.f;
			LocalPolicy = Policy;
			bLocalBlending = true;
			ResetMemberSolverStates(Active);   // the newly selected incoming member starts from fresh solver state
		}
		else
		{
			bLocalBlending = false;            // hard switch — handled by the non-blend path below
		}
	}

	// ── Smooth local transition: evaluate To (+ From if live), blend into one output, Continuity = Continuous ──
	if (bLocalBlending)
	{
		UOCFShot* To = LocalTo.Get();
		if (IsValid(To))
		{
			if (bMemberDirty)
			{
				// Reset request (a resetting transition, or the first evaluation after a gap) arriving while locally
				// blending: the reset targets the transition target's contribution set — reset the local
				// destination, not every member. The reset output no longer connects to the Claim's prior
				// output, so this frame declares Cut (the Manager weight-gates it when we sit at alpha 0).
				ResetMemberSolverStates(To);
				bMemberDirty = false;
				bContinuityBroken = true;
			}
			InjectSelectedMemberInput(To);
			FOCFPipelineState ToState;
			if (EvaluateMember(To, DeltaTime, ToState))
			{
				FOCFPipelineState FromState;
				UOCFShot* FromShot = nullptr;
				bool bFromLive = false;
				if (LocalFrom.Kind == EOCFClaimLocalSourceKind::LiveShot && IsValid(LocalFrom.ShotRef.Get()))
				{
					FromShot = LocalFrom.ShotRef.Get();
					InjectSelectedMemberInput(FromShot);
					if (EvaluateMember(FromShot, DeltaTime, FromState)) { bFromLive = true; }
					else { FromState = LastOutput; }   // outgoing failed mid-blend → ride the last output
				}
				else
				{
					FromState = LocalFrom.SnapshotState;   // FrozenMidBlend (static, continuous)
				}

				const float Alpha = OCFBlend::EaseAlpha(
					LocalPolicy.BlendType, LocalPolicy.CustomBlendCurve,
					LocalElapsed / LocalPolicy.BlendDuration);
				const FOCFPipelineState Out = FOCFPipelineState::Blend(FromState, ToState, Alpha);

				// Contribution set = kept-state set: To always; From only when it is a live contributor. Eager
				// solvers keep their evaluated state; staged solvers receive the optional CommitState hook.
				CommitMember(To);
				if (bFromLive)
				{
					CommitMember(FromShot);
					OutResult.ContributingExpressions.Add(FOCFExpressionContribution{ FromShot, FromShot->ShotIdentityTag });
				}
				OutResult.ContributingExpressions.Add(FOCFExpressionContribution{ To, To->ShotIdentityTag });

				OutResult.PipelineState = Out;
				OutResult.PrincipalShotRef = To;
				OutResult.PrincipalShotIdentityTag = To->ShotIdentityTag;
				OutResult.bProduced = true;
				// A smooth local transition evolves continuously from the From's prior output (frozen
				// end is continuous by definition; a live From's alpha=0 equals last frame) — UNLESS a gap
				// (NoProposal / suspend set bContinuityBroken) means the From's current output may not connect
				// to the Claim's last visible output. So the FIRST smooth frame after a gap declares Cut, like
				// the non-blend path; a clean smooth switch stays Continuous. No special-case flag.
				OutResult.Continuity = bContinuityBroken ? EOCFOutputContinuity::Cut : EOCFOutputContinuity::Continuous;

				LocalElapsed += DeltaTime;
				LastOutput = Out;
				LastContributingMember = To;
				bContinuityBroken = false;
				if (LocalElapsed >= LocalPolicy.BlendDuration)
				{
					bLocalBlending = false;
					LocalFrom = FOCFClaimLocalSource{};
				}
				return true;
			}
			// To failed — abort the blend and fall through to the single-member path of Active. The failed
			// evaluation may have advanced part of To's pipeline state (a failed member is dirty): mark dirty so
			// the same-frame retry below resets FIRST instead of re-evaluating on top of a half-advanced state.
			bLocalBlending = false;
			bMemberDirty = true;
		}
		else
		{
			bLocalBlending = false;
		}
	}

	// ── Non-blend path: steady member, or a hard switch (Cut) — exactly like the step-6 single-contributor ──
	UOCFShot* Previous = LastContributingMember.Get();
	const bool bSwitched = (Active != Previous);
	bool bResetThisFrame = false;
	if (bSwitched || bMemberDirty)
	{
		ResetMemberSolverStates(Active);
		bMemberDirty = false;
		bResetThisFrame = true;
	}

	InjectSelectedMemberInput(Active);
	FOCFPipelineState State;
	if (!EvaluateMember(Active, DeltaTime, State))
	{
		bContinuityBroken = true;
		bMemberDirty = true;
		return false;
	}
	CommitMember(Active);

	OutResult.PipelineState = State;
	OutResult.PrincipalShotRef = Active;
	OutResult.PrincipalShotIdentityTag = Active->ShotIdentityTag;
	OutResult.ContributingExpressions.Add(FOCFExpressionContribution{ Active, Active->ShotIdentityTag });
	OutResult.bProduced = true;

	const bool bBroken = bContinuityBroken || bResetThisFrame;
	OutResult.Continuity = bBroken ? EOCFOutputContinuity::Cut : EOCFOutputContinuity::Continuous;
	bContinuityBroken = false;
	LastOutput = State;
	LastContributingMember = Active;
	return true;
}

#if !UE_BUILD_SHIPPING
bool UOCFMultiMemberCameraClaim::GetDebugIntraBlendSummary(FString& OutSummary) const
{
	if (!bLocalBlending || LocalPolicy.BlendDuration <= 0.f)
	{
		return false;
	}

	const float ClampedElapsed = FMath::Clamp(LocalElapsed, 0.f, LocalPolicy.BlendDuration);
	const float Alpha = OCFBlend::EaseAlpha(
		LocalPolicy.BlendType, LocalPolicy.CustomBlendCurve,
		ClampedElapsed / LocalPolicy.BlendDuration);
	const FString FromName = (LocalFrom.Kind == EOCFClaimLocalSourceKind::LiveShot && LocalFrom.ShotRef.IsValid())
		? LocalFrom.ShotRef->GetName()
		: TEXT("<FrozenMidBlend>");
	const FString ToName = LocalTo.IsValid() ? LocalTo->GetName() : TEXT("<none>");
	const FString TypeName = StaticEnum<EOCFBlendType>()->GetNameStringByValue(static_cast<int64>(LocalPolicy.BlendType));

	OutSummary = FString::Printf(TEXT("%s -> %s  alpha=%.2f  %.2f/%.2fs  type=%s  rule=%s::GetIntraTransitionPolicy"),
		*FromName, *ToName, Alpha, ClampedElapsed, LocalPolicy.BlendDuration, *TypeName, *GetClass()->GetName());
	return true;
}
#endif
