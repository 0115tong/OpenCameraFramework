// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "Core/OCFBlendTypes.h"
#include "Core/OCFCameraClaim.h"

// ─────────────────────────────────────────────────────────────
// FOCFTransitionEndpoint factory methods
// ─────────────────────────────────────────────────────────────

FOCFTransitionEndpoint FOCFTransitionEndpoint::MakeLiveClaim(UOCFCameraClaim* Claim, const FOCFPipelineState& Proposal)
{
	FOCFTransitionEndpoint EP;
	EP.Kind = EOCFTransitionEndpointKind::LiveClaim;
	EP.ClaimRef = Claim;
	EP.PolicyIdentityTag = Claim ? Claim->ClaimIdentityTag : FGameplayTag();
	EP.bHasPolicyIdentity = Claim && Claim->ClaimIdentityTag.IsValid();
	EP.PipelineState = Proposal;
	return EP;
}

FOCFTransitionEndpoint FOCFTransitionEndpoint::MakeFrozenSnapshot(
	const FGameplayTag& Tag, const FOCFPipelineState& State, EOCFSnapshotOrigin Origin)
{
	FOCFTransitionEndpoint EP;
	EP.Kind = EOCFTransitionEndpointKind::FrozenSnapshot;
	EP.PolicyIdentityTag = Tag;
	EP.bHasPolicyIdentity = Tag.IsValid();
	EP.PipelineState = State;
	EP.SnapshotOrigin = Origin;
	return EP;
}

FOCFTransitionEndpoint FOCFTransitionEndpoint::MakeEngineSeed(const FOCFPipelineState& SeedState)
{
	FOCFTransitionEndpoint EP;
	EP.Kind = EOCFTransitionEndpointKind::EngineSeed;
	EP.PipelineState = SeedState;
	return EP;
}

// ─────────────────────────────────────────────────────────────
// FOCFBlendSession
// ─────────────────────────────────────────────────────────────

float OCFBlend::EaseAlpha(EOCFBlendType Type, const FRuntimeFloatCurve& Curve, float T)
{
	const float L = FMath::Clamp(T, 0.f, 1.f);
	switch (Type)
	{
	case EOCFBlendType::Linear:    return L;
	case EOCFBlendType::EaseIn:    return FMath::InterpEaseIn(0.f, 1.f, L, 2.f);
	case EOCFBlendType::EaseOut:   return FMath::InterpEaseOut(0.f, 1.f, L, 2.f);
	case EOCFBlendType::EaseInOut: return FMath::InterpEaseInOut(0.f, 1.f, L, 2.f);
	case EOCFBlendType::Custom:
		// Endpoint-exact at the easing layer: an authored curve that misses (0,0)/(1,1) must
		// not break Blend()'s endpoint passthrough — every FOCFBlendPolicy source (policy asset rule,
		// Claim fallback, intra-Claim pair) funnels through here, so forcing T<=0 -> 0 and T>=1 -> 1 is
		// the single structural closure. L3 save-time validation additionally audits the authoring; the
		// four built-in easings hit their endpoints exactly by construction.
		if (L <= 0.f) { return 0.f; }
		if (L >= 1.f) { return 1.f; }
		return Curve.GetRichCurveConst()->GetNumKeys() > 0 ? Curve.GetRichCurveConst()->Eval(L) : L;
	default: return L;
	}
}

float FOCFBlendSession::GetAlpha() const
{
	if (Duration <= 0.f) return 1.f;
	return OCFBlend::EaseAlpha(BlendType, CustomBlendCurve, ElapsedTime / Duration);
}
