// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Templates/SubclassOf.h"
#include "Claims/OCFMultiMemberCameraClaim.h"
#include "OCFFixedCameraZoneClaim.generated.h"

// One fixed-camera angle in a zone: a ShotClass selected by ZoneKey, plus the position source the angle type
// needs (anchor for Watch, spline for DollyWatch, transform for FixedView / Surveillance). The watched subject
// is shared across angles on the Claim, not stored per slot.
USTRUCT(BlueprintType)
struct OCFRUNTIME_API FOCFZoneCameraSlot
{
	GENERATED_BODY()

	UPROPERTY(Category = "OCF|ZoneCameraSlot", EditAnywhere, BlueprintReadWrite)
	FGameplayTag ZoneKey;

	UPROPERTY(Category = "OCF|ZoneCameraSlot", EditAnywhere, BlueprintReadWrite)
	TSubclassOf<UOCFShot> ShotClass;

	// Position source (only the one the angle type uses is read):
	UPROPERTY(Category = "OCF|ZoneCameraSlot", EditAnywhere, BlueprintReadWrite)
	TObjectPtr<AActor> CameraAnchor = nullptr;   // Watch

	UPROPERTY(Category = "OCF|ZoneCameraSlot", EditAnywhere, BlueprintReadWrite)
	TObjectPtr<AActor> SplineActor = nullptr;    // DollyWatch

	UPROPERTY(Category = "OCF|ZoneCameraSlot", EditAnywhere, BlueprintReadWrite)
	FTransform CameraTransform;                  // FixedView / Surveillance
};

// ─────────────────────────────────────────────────────────────
// Concrete intent Claim: a fixed-camera zone (RE-style). Multi-member — N angle Shots (FixedView / Watch /
// Surveillance / DollyWatch) selected by ActiveZoneKey, with a shared WatchedSubject as the look-at target.
// Angle switches are HARD cuts by default (the base GetIntraTransitionPolicy default), matching deliberate
// RE-style camera changes. World-anchored: its residency is its level's lifecycle; Director isolation only puts it on standby.
// ─────────────────────────────────────────────────────────────
UCLASS(ClassGroup = (OCF), meta = (BlueprintSpawnableComponent), DisplayName = "OCF Fixed Camera Zone Claim")
class OCFRUNTIME_API UOCFFixedCameraZoneClaim : public UOCFMultiMemberCameraClaim
{
	GENERATED_BODY()

public:
	UOCFFixedCameraZoneClaim();

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OCF|Zone")
	TArray<FOCFZoneCameraSlot> Slots;

	// Gameplay sets which angle is live (e.g. on zone-trigger overlap).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OCF|Zone")
	FGameplayTag ActiveZoneKey;

	// The subject the watching angles look at (shared across all angles; not the per-angle position source).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OCF|Zone")
	TObjectPtr<AActor> WatchedSubject = nullptr;

protected:
	virtual UOCFShot* SelectActiveShot() override;
	virtual void InjectSelectedMemberInput(UOCFShot* Member) override;
	// Data-readiness predicate for this intent. Also answers OnDirectorModeRestored (base default).
	virtual bool HasGameplayReason() const override;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UOCFShot>> SlotInstances;   // index-aligned with Slots, created lazily

	int32 FindActiveSlotIndex() const;
	UOCFShot* EnsureSlotInstance(int32 Index);
	const FOCFZoneCameraSlot* FindSlotForInstance(const UOCFShot* Member) const;
};
