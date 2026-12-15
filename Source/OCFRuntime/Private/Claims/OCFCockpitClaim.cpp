// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "Claims/OCFCockpitClaim.h"
#include "Claims/OCFLeafClaimHelpers.h"
#include "GameFramework/Pawn.h"
#include "Shots/OCFCockpitShot.h"
#include "GameFramework/Actor.h"

UOCFCockpitClaim::UOCFCockpitClaim()
{
}

AActor* UOCFCockpitClaim::GetEffectiveHost() const
{
	return MountHost ? MountHost.Get() : GetOwner();
}

void UOCFCockpitClaim::InjectSelectedMemberInput(UOCFShot* Member)
{
	// PUSH gameplay data, typed in the leaf. Host + socket go to the member; the look delta is sourced from the
	// Claim's read-only frame-input snapshot and pushed to the member's per-frame aim buffer.
	if (UOCFCockpitShot* Cockpit = Cast<UOCFCockpitShot>(Member))
	{
		Cockpit->FollowTarget = GetEffectiveHost();
		Cockpit->CameraSocketName = CameraSocketName;
		const FOCFFrameInputSnapshot& In = GetFrameInput();
		if (In.bAimActive)
		{
			Cockpit->AddAimInput(In.AimDelta);
		}
	}
	// One-shot gameplay impulse from this frame's input snapshot → the member's Impulse Listener extension.
	OCFLeafClaim::PushImpulse(Member, GetFrameInput());
}

bool UOCFCockpitClaim::HasGameplayReason() const
{
	return MemberShotClass != nullptr && OCFLeafClaim::IsUsableActor(GetEffectiveHost());
}

void UOCFCockpitClaim::BeginPlay()
{
	Super::BeginPlay();
	// Initial possession state: a pawn possessed before BeginPlay (the game mode's default pawn) produced no
	// controller-change notification this component could receive, and an unpossessed one must start stood down.
	const APawn* OwnerPawn = Cast<APawn>(GetOwner());
	SetClaimStandDown(bStandDownUnlessLocallyPossessed
		&& !OCFLeafClaim::IsLocalPlayerController(OwnerPawn ? OwnerPawn->GetController() : nullptr));
}

void UOCFCockpitClaim::OnOwnerControllerChanged_Implementation(APawn* OwnerPawn, AController* OldController, AController* NewController)
{
	Super::OnOwnerControllerChanged_Implementation(OwnerPawn, OldController, NewController);
	// The concrete Claim's own possession response (the framework only notifies).
	SetClaimStandDown(bStandDownUnlessLocallyPossessed && !OCFLeafClaim::IsLocalPlayerController(NewController));
}
