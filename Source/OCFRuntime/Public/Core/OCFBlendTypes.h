// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Core/OCFTypes.h"
#include "Core/OCFPipelineState.h"
#include "GameplayTagContainer.h"
#include "Curves/CurveFloat.h"
#include "OCFBlendTypes.generated.h"

class UOCFShot;
class UOCFCameraClaim;

// A member that actually contributed to (and may commit for) this frame's Claim output. The
// contribution set — not a single "represented member" — is the basis for commit (contributors keep their
// evaluated state), reset targeting, and expression callbacks; the principal member is a pure diagnostic identity.
struct FOCFExpressionContribution
{
	TWeakObjectPtr<UOCFShot> ShotRef;
	FGameplayTag ShotIdentityTag;
};

// Shared easing: maps raw t in [0,1] through a blend type / custom curve. Used by BOTH the
// Manager-level FOCFBlendSession and the Claim-level local transition, so the two ease identically.
namespace OCFBlend
{
	OCFRUNTIME_API float EaseAlpha(EOCFBlendType Type, const FRuntimeFloatCurve& Curve, float T);
}

// ─────────────────────────────────────────────────────────────
// Blend Policy
// ─────────────────────────────────────────────────────────────

USTRUCT(BlueprintType)
struct OCFRUNTIME_API FOCFBlendPolicy
{
	GENERATED_BODY()

	UPROPERTY(Category = "OCF|BlendPolicy", EditAnywhere, BlueprintReadWrite)
	float BlendDuration = 1.0f;

	UPROPERTY(Category = "OCF|BlendPolicy", EditAnywhere, BlueprintReadWrite)
	EOCFBlendType BlendType = EOCFBlendType::EaseInOut;

	UPROPERTY(Category = "OCF|BlendPolicy", EditAnywhere, BlueprintReadWrite, meta = (EditCondition = "BlendType==EOCFBlendType::Custom"))
	FRuntimeFloatCurve CustomBlendCurve;

	UPROPERTY(Category = "OCF|BlendPolicy", EditAnywhere, BlueprintReadWrite)
	bool bHardCut = false;

	UPROPERTY(Category = "OCF|BlendPolicy", EditAnywhere, BlueprintReadWrite)
	bool bResetDestNodeStates = false;
};

// ─────────────────────────────────────────────────────────────
// Blend Session
// ─────────────────────────────────────────────────────────────

USTRUCT()
struct OCFRUNTIME_API FOCFBlendSession
{
	GENERATED_BODY()

	// Source / Destination are Claims: a Manager-level blend is always Claim-to-Claim.
	TWeakObjectPtr<UOCFCameraClaim> SourceClaimRef;
	FOCFPipelineState SourceSnapshot;
	EOCFTransitionEndpointKind SourceEndpointKind = EOCFTransitionEndpointKind::None;
	EOCFSnapshotOrigin SourceSnapshotOrigin = EOCFSnapshotOrigin::ShotDeparture;
	TWeakObjectPtr<UOCFCameraClaim> DestinationClaimRef;
	FGameplayTag DestinationClaimTag;

	float Duration = 0.f;
	float ElapsedTime = 0.f;
	EOCFBlendType BlendType = EOCFBlendType::EaseInOut;
	FRuntimeFloatCurve CustomBlendCurve;
	FString RuleProvenance;
	bool bActive = false;
	bool bWasInterrupted = false;

	float GetAlpha() const;

	void Advance(float DT)
	{
		ElapsedTime = FMath::Min(ElapsedTime + DT, Duration);
	}

	bool IsComplete() const
	{
		return ElapsedTime >= Duration;
	}
};

// ─────────────────────────────────────────────────────────────
// Proposal
// ─────────────────────────────────────────────────────────────

USTRUCT()
struct OCFRUNTIME_API FOCFProposal
{
	GENERATED_BODY()

	FOCFPipelineState PipelineState;

	// The Candidate (Claim) that submitted this Proposal + its Manager-level election keys.
	TWeakObjectPtr<UOCFCameraClaim> SourceClaim;
	FGameplayTag ClaimIdentityTag;
	int32 Priority = 0;
	int64 ActivationOrder = 0;

	// Principal member = diagnostic identity only (logs / debug / default UI) — NOT the cut signal,
	// NOT the sole producer, NOT the reset target. ContributingExpressions is the real participant set; the
	// Manager uses it to attribute ceased callbacks mid-blend. The Claim fires its own expression callbacks.
	TWeakObjectPtr<UOCFShot> PrincipalShotRef;
	FGameplayTag PrincipalShotIdentityTag;
	TArray<FOCFExpressionContribution> ContributingExpressions;

	// The producing Claim's declared output continuity this frame. The Manager composes this
	// into bGameCameraCutThisFrame instead of inferring a cut from member-identity changes.
	EOCFOutputContinuity Continuity = EOCFOutputContinuity::Unknown;

	bool IsValid() const { return SourceClaim.IsValid(); }
};

// ─────────────────────────────────────────────────────────────
// External Takeover Handle
// ─────────────────────────────────────────────────────────────

USTRUCT(BlueprintType)
struct OCFRUNTIME_API FOCFExternalTakeoverHandle
{
	GENERATED_BODY()

	UPROPERTY(Category = "OCF|ExternalTakeoverHandle", BlueprintReadOnly)
	int32 HandleId = 0;

	UPROPERTY(Category = "OCF|ExternalTakeoverHandle", BlueprintReadOnly)
	FName DeclarerIdentity;

	bool IsValid() const { return HandleId != 0; }
};

// ─────────────────────────────────────────────────────────────
// Takeover Info
// ─────────────────────────────────────────────────────────────

USTRUCT(BlueprintType)
struct OCFRUNTIME_API FOCFTakeoverInfo
{
	GENERATED_BODY()

	UPROPERTY(Category = "OCF|TakeoverInfo", BlueprintReadOnly)
	EOCFTakeoverTrack Track = EOCFTakeoverTrack::PassiveEngineViewTarget;

	UPROPERTY(Category = "OCF|TakeoverInfo", BlueprintReadOnly)
	FName SourceIdentity;

	UPROPERTY(Category = "OCF|TakeoverInfo", BlueprintReadOnly)
	FName ExternalTargetClassName;

	UPROPERTY(Category = "OCF|TakeoverInfo", BlueprintReadOnly)
	FName ExternalTargetObjectName;

	UPROPERTY(Category = "OCF|TakeoverInfo", BlueprintReadOnly)
	TWeakObjectPtr<AActor> ExternalTarget;

	UPROPERTY(Category = "OCF|TakeoverInfo", BlueprintReadOnly)
	int32 ActiveDeclarationCount = 0;
};

USTRUCT(BlueprintType)
struct OCFRUNTIME_API FOCFTakeoverEndedInfo
{
	GENERATED_BODY()

	UPROPERTY(Category = "OCF|TakeoverEndedInfo", BlueprintReadOnly)
	FOCFTakeoverInfo PreviousTakeover;

	UPROPERTY(Category = "OCF|TakeoverEndedInfo", BlueprintReadOnly)
	EOCFTakeoverEndReason EndReason = EOCFTakeoverEndReason::EngineViewTargetReturnedToOCF;

	UPROPERTY(Category = "OCF|TakeoverEndedInfo", BlueprintReadOnly)
	FName RestoredBy;
};

// ─────────────────────────────────────────────────────────────
// Transition Endpoint & Request
// ─────────────────────────────────────────────────────────────

USTRUCT()
struct OCFRUNTIME_API FOCFTransitionEndpoint
{
	GENERATED_BODY()

	EOCFTransitionEndpointKind Kind = EOCFTransitionEndpointKind::EngineSeed;
	// The Candidate (Claim) at this endpoint. PolicyIdentityTag is fed from its ClaimIdentityTag.
	TWeakObjectPtr<UOCFCameraClaim> ClaimRef;
	FGameplayTag PolicyIdentityTag;
	bool bHasPolicyIdentity = false;
	FOCFPipelineState PipelineState;
	EOCFSnapshotOrigin SnapshotOrigin = EOCFSnapshotOrigin::ShotDeparture;

	static FOCFTransitionEndpoint MakeLiveClaim(UOCFCameraClaim* Claim, const FOCFPipelineState& Proposal);
	static FOCFTransitionEndpoint MakeFrozenSnapshot(const FGameplayTag& Tag, const FOCFPipelineState& State, EOCFSnapshotOrigin Origin);
	static FOCFTransitionEndpoint MakeEngineSeed(const FOCFPipelineState& SeedState);
};

USTRUCT()
struct OCFRUNTIME_API FOCFTransitionRequest
{
	GENERATED_BODY()

	EOCFTransitionKind Kind = EOCFTransitionKind::InitialClaim;
	FOCFTransitionEndpoint From;
	FOCFTransitionEndpoint To;
};

// ─────────────────────────────────────────────────────────────
// Transition Rule
// ─────────────────────────────────────────────────────────────

USTRUCT(BlueprintType)
struct OCFRUNTIME_API FOCFTransitionRule
{
	GENERATED_BODY()

	UPROPERTY(Category = "OCF|TransitionRule", EditAnywhere, BlueprintReadWrite)
	FGameplayTag FromTag;

	UPROPERTY(Category = "OCF|TransitionRule", EditAnywhere, BlueprintReadWrite)
	FGameplayTag ToTag;

	UPROPERTY(Category = "OCF|TransitionRule", EditAnywhere, BlueprintReadWrite)
	float BlendDuration = 1.0f;

	UPROPERTY(Category = "OCF|TransitionRule", EditAnywhere, BlueprintReadWrite)
	EOCFBlendType BlendType = EOCFBlendType::EaseInOut;

	UPROPERTY(Category = "OCF|TransitionRule", EditAnywhere, BlueprintReadWrite, meta = (EditCondition = "BlendType==EOCFBlendType::Custom"))
	FRuntimeFloatCurve CustomBlendCurve;

	UPROPERTY(Category = "OCF|TransitionRule", EditAnywhere, BlueprintReadWrite)
	bool bHardCut = false;

	UPROPERTY(Category = "OCF|TransitionRule", EditAnywhere, BlueprintReadWrite)
	bool bResetDestNodeStates = false;
};
