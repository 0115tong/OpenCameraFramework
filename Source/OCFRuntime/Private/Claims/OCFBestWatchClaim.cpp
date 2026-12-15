// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "Claims/OCFBestWatchClaim.h"
#include "Claims/OCFLeafClaimHelpers.h"
#include "Shots/OCFWatchShot.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Engine/HitResult.h"
#include "CollisionQueryParams.h"
#include "UObject/ConstructorHelpers.h"

UOCFBestWatchClaim::UOCFBestWatchClaim()
{
	// Default angle expression: the plugin's assembled Watch preset (Pose = Watch). The bare C++ UOCFWatchShot is a
	// field + trait carrier with an empty Pose slot, so it is only the fallback if the preset asset is missing.
	static ConstructorHelpers::FClassFinder<UOCFWatchShot> WatchPreset(TEXT("/OpenCameraFramework/BP_OCFWatchShot"));
	AngleShotClass = WatchPreset.Succeeded() ? WatchPreset.Class : TSubclassOf<UOCFWatchShot>(UOCFWatchShot::StaticClass());
	AngleSwitchPolicy.bHardCut = true;
	AngleSwitchPolicy.BlendDuration = 0.f;
}

UOCFShot* UOCFBestWatchClaim::CreateAngleInstance(int32 /*Index*/)
{
	return *AngleShotClass ? NewObject<UOCFShot>(this, AngleShotClass) : nullptr;
}

UOCFShot* UOCFBestWatchClaim::EnsureAngleInstance(int32 Index)
{
	if (!AngleAnchors.IsValidIndex(Index)) return nullptr;
	if (AngleInstances.Num() != AngleAnchors.Num()) AngleInstances.SetNum(AngleAnchors.Num());
	if (!IsValid(AngleInstances[Index]))
	{
		AngleInstances[Index] = CreateAngleInstance(Index);
	}
	return AngleInstances[Index];
}

AActor* UOCFBestWatchClaim::FindAnchorForInstance(const UOCFShot* Member) const
{
	for (int32 i = 0; i < AngleInstances.Num(); ++i)
	{
		if (AngleInstances[i] == Member)
		{
			return AngleAnchors.IsValidIndex(i) ? AngleAnchors[i].Get() : nullptr;
		}
	}
	return nullptr;
}

bool UOCFBestWatchClaim::ProduceProposal(float DeltaTime, FOCFClaimEvalResult& OutResult)
{
	// Evaluate-then-select, entirely inside the Claim: probe -> score -> pick, then hand the pick to
	// the standard multi-member machinery (switch detection / local transition / contribution set /
	// Continuity). The probe pass is state-free (every probe restores), so the flow below performs the one
	// real state-advancing evaluation of the frame.
	RunQualityProbe(DeltaTime);
	return Super::ProduceProposal(DeltaTime, OutResult);
}

UOCFShot* UOCFBestWatchClaim::SelectActiveShot()
{
	// Selection still reads no member output at this seam: by the time the standard flow asks, the
	// selection is already a plain stable instance (the probe pass owns the quality reads).
	if (IsValid(QualitySelected)) return QualitySelected;
	return EnsureAngleInstance(0);
}

void UOCFBestWatchClaim::RunQualityProbe(float DeltaTime)
{
	UOCFShot* Incumbent = QualitySelected;
	UOCFShot* Best = nullptr;
	float BestScore = 0.f;

	for (int32 i = 0; i < AngleAnchors.Num(); ++i)
	{
		UOCFShot* Member = EnsureAngleInstance(i);
		if (!IsValid(Member)) continue;

		// Probes run from each member's LAST-KEPT state — stale for idle angles by design (only
		// contributors keep state; losers are never kept warm). Note also that the score judges the
		// PRE-reset probe, while the on-screen solve after a switch runs after the newly selected member
		// is reset. Watch rigs score on anchor-driven position, which neither staleness nor the reset
		// meaningfully moves; rigs whose probe output depends heavily on warm damping need their own
		// explicit handling before adopting this pattern.
		FOCFPipelineState Probe;
		TArray<uint8> PreEvalSnapshot;
		const bool bProbed = EvaluateMemberSpeculative(Member, DeltaTime, Probe, PreEvalSnapshot);
		DiscardSpeculativeEval(Member, PreEvalSnapshot);   // every probe rolls back — including the pick's
		if (!bProbed) continue;                            // a failing angle is not selectable this frame

		float Score = ScoreProbeOutput(Member, Probe);
		if (Member == Incumbent)
		{
			Score += IncumbentBonus;                       // explicit hysteresis (a declared tie-break input)
		}
		if (!Best || Score > BestScore)
		{
			Best = Member;
			BestScore = Score;
		}
	}

	if (Best)
	{
		QualitySelected = Best;
	}
	// No probe succeeded: keep the previous pick; the standard flow turns its failure into NoProposal /
	// dirty handling (a member failure is not a Claim failure).
}

float UOCFBestWatchClaim::ScoreProbeOutput(const UOCFShot* Member, const FOCFPipelineState& Probe) const
{
	float Score = 0.f;
	if (!IsSubjectVisibleFrom(Member, Probe.FinalPosition))
	{
		Score -= OcclusionPenalty;
	}
	if (IsValid(WatchedSubject) && PreferredDistance > 0.f && DistanceWeight > 0.f)
	{
		const float Distance = FVector::Dist(Probe.FinalPosition, WatchedSubject->GetActorLocation());
		Score -= DistanceWeight * FMath::Abs(Distance - PreferredDistance) / PreferredDistance;
	}
	return Score;
}

bool UOCFBestWatchClaim::IsSubjectVisibleFrom(const UOCFShot* /*Member*/, const FVector& ViewPosition) const
{
	if (!IsValid(WatchedSubject)) return true;
	UWorld* World = GetWorld();
	if (!World) return true;

	FCollisionQueryParams Params(SCENE_QUERY_STAT(OCFBestWatchLoS), /*bTraceComplex*/ false);
	Params.AddIgnoredActor(WatchedSubject);
	if (const AActor* Owner = GetOwner())
	{
		Params.AddIgnoredActor(Owner);
	}
	for (const TObjectPtr<AActor>& Anchor : AngleAnchors)
	{
		if (Anchor) Params.AddIgnoredActor(Anchor.Get());
	}

	FHitResult Hit;
	const bool bBlocked = World->LineTraceSingleByChannel(
		Hit, ViewPosition, WatchedSubject->GetActorLocation(), ECC_Visibility, Params);
	return !bBlocked;
}

void UOCFBestWatchClaim::InjectSelectedMemberInput(UOCFShot* Member)
{
	// PUSH gameplay data (typed in the leaf): each angle gets its own anchor; every angle watches the shared subject.
	if (UOCFWatchShot* Watch = Cast<UOCFWatchShot>(Member))
	{
		Watch->CameraAnchor = FindAnchorForInstance(Member);
		Watch->LookAtTarget = WatchedSubject;
	}
}

FOCFBlendPolicy UOCFBestWatchClaim::GetIntraTransitionPolicy(
	const UOCFShot* /*From*/, const UOCFShot* /*To*/) const
{
	return AngleSwitchPolicy;
}

bool UOCFBestWatchClaim::HasGameplayReason() const
{
	return AngleAnchors.Num() > 0 && OCFLeafClaim::IsUsableActor(WatchedSubject);
}
