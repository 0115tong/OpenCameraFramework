// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "Claims/OCFVehicleClaim.h"
#include "Claims/OCFLeafClaimHelpers.h"
#include "GameFramework/Pawn.h"
#include "Shots/OCFVehicleChaseShot.h"
#include "Shots/OCFVehicleFreeLookShot.h"
#include "GameFramework/Actor.h"

UOCFVehicleClaim::UOCFVehicleClaim()
{
	// Default chase <-> free-look as a SMOOTH local transition. A smooth member switch is a
	// Continuous Claim-local blend — no Manager member-diff, no special-case flag.
	ChaseFreeLookBlend.bHardCut = false;
	ChaseFreeLookBlend.BlendType = EOCFBlendType::EaseInOut;
	ChaseFreeLookBlend.BlendDuration = 0.35f;
}

AActor* UOCFVehicleClaim::GetEffectiveVehicle() const
{
	return Vehicle ? Vehicle.Get() : GetOwner();
}

UOCFShot* UOCFVehicleClaim::EnsureChase()
{
	if (!IsValid(ChaseInstance) && *ChaseShotClass)
	{
		ChaseInstance = NewObject<UOCFShot>(this, ChaseShotClass);
	}
	return ChaseInstance;
}

UOCFShot* UOCFVehicleClaim::EnsureFreeLook()
{
	if (!IsValid(FreeLookInstance) && *FreeLookShotClass)
	{
		FreeLookInstance = NewObject<UOCFShot>(this, FreeLookShotClass);
	}
	return FreeLookInstance;
}

UOCFShot* UOCFVehicleClaim::SelectActiveShot()
{
	// Expression selection reads only the gameplay flag (never member output). Returns a STABLE instance.
	return bFreeLookActive ? EnsureFreeLook() : EnsureChase();
}

void UOCFVehicleClaim::InjectSelectedMemberInput(UOCFShot* Member)
{
	AActor* V = GetEffectiveVehicle();

	// PUSH gameplay data (typed in the leaf). The vehicle goes to both expressions; the look delta goes ONLY to the
	// free-look member, sourced from the Claim's frame-input snapshot (read-only).
	if (UOCFVehicleFreeLookShot* FreeLook = Cast<UOCFVehicleFreeLookShot>(Member))
	{
		FreeLook->FollowTarget = V;
		const FOCFFrameInputSnapshot& In = GetFrameInput();
		if (In.bAimActive)
		{
			FreeLook->AddAimInput(In.AimDelta);
		}
	}
	else if (UOCFVehicleChaseShot* Chase = Cast<UOCFVehicleChaseShot>(Member))
	{
		Chase->FollowTarget = V;
	}
	// One-shot gameplay impulse from this frame's input snapshot → the member's Impulse Listener extension.
	OCFLeafClaim::PushImpulse(Member, GetFrameInput());
}

FOCFBlendPolicy UOCFVehicleClaim::GetIntraTransitionPolicy(const UOCFShot* /*From*/, const UOCFShot* /*To*/) const
{
	return ChaseFreeLookBlend;
}

bool UOCFVehicleClaim::HasGameplayReason() const
{
	return *ChaseShotClass && *FreeLookShotClass && OCFLeafClaim::IsUsableActor(GetEffectiveVehicle());
}

void UOCFVehicleClaim::BeginPlay()
{
	Super::BeginPlay();
	// Initial possession state: a pawn possessed before BeginPlay (the game mode's default pawn) produced no
	// controller-change notification this component could receive, and an unpossessed one must start stood down.
	const APawn* OwnerPawn = Cast<APawn>(GetOwner());
	SetClaimStandDown(bStandDownUnlessLocallyPossessed
		&& !OCFLeafClaim::IsLocalPlayerController(OwnerPawn ? OwnerPawn->GetController() : nullptr));
}

void UOCFVehicleClaim::OnOwnerControllerChanged_Implementation(APawn* OwnerPawn, AController* OldController, AController* NewController)
{
	Super::OnOwnerControllerChanged_Implementation(OwnerPawn, OldController, NewController);
	// The concrete Claim's own possession response (the framework only notifies).
	SetClaimStandDown(bStandDownUnlessLocallyPossessed && !OCFLeafClaim::IsLocalPlayerController(NewController));
}
