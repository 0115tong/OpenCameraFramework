// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "Claims/OCFFixedCameraZoneClaim.h"
#include "Shots/OCFWatchShot.h"
#include "Shots/OCFDollyWatchShot.h"
#include "Shots/OCFSurveillanceShot.h"
#include "Shots/OCFFixedViewShot.h"
#include "GameFramework/Actor.h"

UOCFFixedCameraZoneClaim::UOCFFixedCameraZoneClaim()
{
}

int32 UOCFFixedCameraZoneClaim::FindActiveSlotIndex() const
{
	for (int32 i = 0; i < Slots.Num(); ++i)
	{
		if (Slots[i].ZoneKey == ActiveZoneKey) return i;
	}
	return INDEX_NONE;
}

UOCFShot* UOCFFixedCameraZoneClaim::EnsureSlotInstance(int32 Index)
{
	if (!Slots.IsValidIndex(Index)) return nullptr;
	if (SlotInstances.Num() != Slots.Num()) SlotInstances.SetNum(Slots.Num());
	if (!IsValid(SlotInstances[Index]) && *Slots[Index].ShotClass)
	{
		SlotInstances[Index] = NewObject<UOCFShot>(this, Slots[Index].ShotClass);
	}
	return SlotInstances[Index];
}

const FOCFZoneCameraSlot* UOCFFixedCameraZoneClaim::FindSlotForInstance(const UOCFShot* Member) const
{
	for (int32 i = 0; i < SlotInstances.Num(); ++i)
	{
		if (SlotInstances[i] == Member) return Slots.IsValidIndex(i) ? &Slots[i] : nullptr;
	}
	return nullptr;
}

UOCFShot* UOCFFixedCameraZoneClaim::SelectActiveShot()
{
	// Selection reads only the zone key (never member output). Returns a STABLE per-slot instance.
	return EnsureSlotInstance(FindActiveSlotIndex());
}

void UOCFFixedCameraZoneClaim::InjectSelectedMemberInput(UOCFShot* Member)
{
	const FOCFZoneCameraSlot* Slot = FindSlotForInstance(Member);
	if (!Slot) return;

	// PUSH gameplay data (typed in the leaf): each angle type gets its own position source from the
	// slot; the watching angles share the Claim's WatchedSubject as their look-at target.
	if (UOCFWatchShot* Watch = Cast<UOCFWatchShot>(Member))
	{
		Watch->CameraAnchor = Slot->CameraAnchor;
		Watch->LookAtTarget = WatchedSubject;
	}
	else if (UOCFDollyWatchShot* Dolly = Cast<UOCFDollyWatchShot>(Member))
	{
		Dolly->SplineActor = Slot->SplineActor;
		Dolly->LookAtTarget = WatchedSubject;
	}
	else if (UOCFSurveillanceShot* Surveillance = Cast<UOCFSurveillanceShot>(Member))
	{
		Surveillance->CameraTransform = Slot->CameraTransform;
		Surveillance->LookAtTarget = WatchedSubject;
	}
	else if (UOCFFixedViewShot* Fixed = Cast<UOCFFixedViewShot>(Member))
	{
		Fixed->CameraTransform = Slot->CameraTransform;
	}
}

bool UOCFFixedCameraZoneClaim::HasGameplayReason() const
{
	// Re-participate only if the currently-selected zone resolves to an authored angle.
	const int32 Index = FindActiveSlotIndex();
	return Slots.IsValidIndex(Index) && Slots[Index].ShotClass != nullptr;
}
