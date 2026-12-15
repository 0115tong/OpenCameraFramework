// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Core/OCFCameraClaim.h"
#include "Core/OCFShot.h"
#include "Core/OCFExtension.h"
#include "Extensions/OCFImpulseListenerExtension.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"

// ─────────────────────────────────────────────────────────────
// Helpers shared by the pawn-attached intent Claims (Third Person, Vehicle, Cockpit). They are NOT framework-
// base behaviour: the base only notifies possession changes and captures frame input. Each concrete Claim opts
// in and calls these from its own overrides (possession response in OnOwnerControllerChanged, typed push of
// gameplay input in InjectSelectedMemberInput).
// ─────────────────────────────────────────────────────────────
namespace OCFLeafClaim
{
	// "Valid" is not "in the world": an actor whose streaming level was hidden still passes IsValid, even
	// though it has had its EndPlay and belongs to no world. A gameplay reason needs an actor that is actually there.
	inline bool IsUsableActor(const AActor* Actor)
	{
		return IsValid(Actor) && Actor->GetWorld() != nullptr;
	}

	// True only when Controller is a LOCAL PlayerController. Pawn-attached Claims with
	// bStandDownUnlessLocallyPossessed stand down whenever this returns false.
	inline bool IsLocalPlayerController(const AController* Controller)
	{
		const APlayerController* PC = Cast<APlayerController>(Controller);
		return PC && PC->IsLocalController();
	}

	// Forward this frame's one-shot impulse (frame-input snapshot) to the member's Impulse Listener extensions.
	// Same-frame re-evaluation runs after a destination reset (which clears the listener), and speculative
	// probes restore extension state, so the impulse lands exactly once.
	inline void PushImpulse(UOCFShot* Member, const FOCFFrameInputSnapshot& In)
	{
		if (!In.bImpulseActive || !IsValid(Member))
		{
			return;
		}
		for (UOCFExtension* Ext : Member->Extensions)
		{
			if (UOCFImpulseListenerExtension* Listener = Cast<UOCFImpulseListenerExtension>(Ext))
			{
				Listener->AddImpulse(In.Impulse);
			}
		}
	}
}
