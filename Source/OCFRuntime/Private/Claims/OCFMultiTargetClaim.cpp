// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "Claims/OCFMultiTargetClaim.h"
#include "Claims/OCFLeafClaimHelpers.h"
#include "Shots/OCFMultiTargetShot.h"
#include "GameFramework/Actor.h"

UOCFMultiTargetClaim::UOCFMultiTargetClaim()
{
}

AActor* UOCFMultiTargetClaim::GetEffectiveAnchor() const
{
	return FollowAnchor ? FollowAnchor.Get() : GetOwner();
}

void UOCFMultiTargetClaim::InjectSelectedMemberInput(UOCFShot* Member)
{
	if (UOCFMultiTargetShot* MultiTarget = Cast<UOCFMultiTargetShot>(Member))
	{
		MultiTarget->FollowTarget = GetEffectiveAnchor();
		MultiTarget->Targets = Targets;
		MultiTarget->Weights = Weights;
	}
}

bool UOCFMultiTargetClaim::HasGameplayReason() const
{
	return MemberShotClass != nullptr && OCFLeafClaim::IsUsableActor(GetEffectiveAnchor()) && Targets.Num() > 0;
}
