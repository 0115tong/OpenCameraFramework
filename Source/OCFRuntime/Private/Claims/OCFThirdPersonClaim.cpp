// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "Claims/OCFThirdPersonClaim.h"
#include "Claims/OCFLeafClaimHelpers.h"
#include "GameFramework/Pawn.h"
#include "Shots/OCFThirdPersonShot.h"
#include "GameFramework/Actor.h"

UOCFThirdPersonClaim::UOCFThirdPersonClaim()
{
}

AActor* UOCFThirdPersonClaim::GetEffectiveFollowTarget() const
{
	return FollowTarget ? FollowTarget.Get() : GetOwner();
}

void UOCFThirdPersonClaim::InjectSelectedMemberInput(UOCFShot* Member)
{
	// PUSH gameplay data: the typed Cast lives here in the leaf intent Claim; the base never Casts to a concrete Shot.
	if (UOCFThirdPersonShot* ThirdPerson = Cast<UOCFThirdPersonShot>(Member))
	{
		ThirdPerson->FollowTarget = GetEffectiveFollowTarget();
	}
	// One-shot gameplay impulse from this frame's input snapshot → the member's Impulse Listener extension.
	OCFLeafClaim::PushImpulse(Member, GetFrameInput());
}

bool UOCFThirdPersonClaim::HasGameplayReason() const
{
	// Re-participate only if the gameplay reason still holds: a member to drive + a valid follow target.
	return MemberShotClass != nullptr && OCFLeafClaim::IsUsableActor(GetEffectiveFollowTarget());
}

void UOCFThirdPersonClaim::BeginPlay()
{
	Super::BeginPlay();
	// Initial possession state: a pawn possessed before BeginPlay (the game mode's default pawn) produced no
	// controller-change notification this component could receive, and an unpossessed one must start stood down.
	const APawn* OwnerPawn = Cast<APawn>(GetOwner());
	SetClaimStandDown(bStandDownUnlessLocallyPossessed
		&& !OCFLeafClaim::IsLocalPlayerController(OwnerPawn ? OwnerPawn->GetController() : nullptr));
}

void UOCFThirdPersonClaim::OnOwnerControllerChanged_Implementation(APawn* OwnerPawn, AController* OldController, AController* NewController)
{
	Super::OnOwnerControllerChanged_Implementation(OwnerPawn, OldController, NewController);
	// The concrete Claim's own possession response (the framework only notifies).
	SetClaimStandDown(bStandDownUnlessLocallyPossessed && !OCFLeafClaim::IsLocalPlayerController(NewController));
}
