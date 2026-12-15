// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Core/OCFExtension.h"
#include "Core/OCFSolverDataTraits.h"
#include "Core/OCFShot.h"
#include "OCFRuntimeModule.h"
#include "Engine/World.h"
#include "Engine/HitResult.h"
#include "CollisionQueryParams.h"
#include "OCFDeoccluderExtension.generated.h"

// ─────────────────────────────────────────────────────────────
// Camera deocclusion via sphere sweep.
// Works with any Shot that implements FollowTarget or LookAtTarget.
// ─────────────────────────────────────────────────────────────

UCLASS(BlueprintType, EditInlineNew, DefaultToInstanced, DisplayName = "Deoccluder")
class OCFRUNTIME_API UOCFDeoccluderExtension : public UOCFExtension
{
	GENERATED_BODY()

public:
	UOCFDeoccluderExtension() { DeclaredStageInterests = static_cast<uint8>(EOCFStageMask::Finalize); }

	virtual TArray<UClass*> GetRequiredTraits_Implementation() const override { return {}; }

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deoccluder")
	TEnumAsByte<ECollisionChannel> CollisionChannel = ECC_Camera;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deoccluder")
	float CameraRadius = 15.f;

	/** Recovery (pull-OUT) smoothing timescale (s). Pull-IN is instant. 0 = snap. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Deoccluder")
	float RecoverySmoothingTime = 0.15f;

	UPROPERTY()
	float CurrentPullback = 0.f;

	virtual void OnPostStage_Implementation(UOCFShot* Shot, EOCFStage Stage,
		FOCFPipelineState& S, float DT) override
	{
		if (Stage != EOCFStage::Finalize) return;

		AActor* SweepOriginActor = nullptr;
		FVector SweepOriginOffset = FVector::ZeroVector;

		if (Shot->GetClass()->ImplementsInterface(UOCFFollowTargetTrait::StaticClass()))
		{
			SweepOriginActor = IOCFFollowTargetTrait::Execute_GetFollowTarget(Shot);
			SweepOriginOffset = IOCFFollowTargetTrait::Execute_GetFollowOffset(Shot);
		}

		if (!IsValid(SweepOriginActor)
			&& Shot->GetClass()->ImplementsInterface(UOCFLookAtTargetTrait::StaticClass()))
		{
			SweepOriginActor = IOCFLookAtTargetTrait::Execute_GetLookAtTarget(Shot);
			SweepOriginOffset = IOCFLookAtTargetTrait::Execute_GetLookAtOffset(Shot);
		}

		if (!IsValid(SweepOriginActor))
		{
			UE_LOG(LogOpenCamera, Warning,
				TEXT("OCF: Deoccluder on Shot [%s] — no FollowTarget or LookAtTarget. Skipping."),
				*Shot->GetName());
			return;
		}

		const FVector CamPos = S.RawPosition + S.PositionCorrection;
		const FVector TgtPos = SweepOriginActor->GetActorLocation() + SweepOriginOffset;
		const FVector Dir = CamPos - TgtPos;
		const float Len = Dir.Size();

		FHitResult Hit;
		FCollisionQueryParams Params;
		Params.AddIgnoredActor(SweepOriginActor);

		const bool bHit = Shot->GetWorld()->SweepSingleByChannel(
			Hit, TgtPos, CamPos, FQuat::Identity,
			CollisionChannel, FCollisionShape::MakeSphere(CameraRadius), Params);

		float Want = bHit ? (Len - (Hit.Location - TgtPos).Size()) : 0.f;
		// Asymmetric: pull IN instantly (never clip through the obstacle); recover OUT smoothly.
		// v1 edge note: a flickering obstacle edge can make the instant pull-in jitter slightly —
		// acceptable for v1; stabilise later with hysteresis / min-hold / multi-feeler, NOT by
		// damping the pull-in (that re-introduces clipping).
		if (Want > CurrentPullback) { CurrentPullback = Want; }
		else { FMath::ExponentialSmoothingApprox(CurrentPullback, Want, DT, RecoverySmoothingTime); }
		if (CurrentPullback > KINDA_SMALL_NUMBER)
		{
			S.PositionCorrection += -Dir.GetSafeNormal() * CurrentPullback;
		}
	}

	virtual void ResetState_Implementation() override { CurrentPullback = 0.f; }

	virtual void SerializeState(FArchive& Ar) override { Ar << CurrentPullback; }
};
