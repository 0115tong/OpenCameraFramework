// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Core/OCFExtension.h"
#include "OCFImpulseListenerExtension.generated.h"

// ─────────────────────────────────────────────────────────────
// Camera shake via accumulated impulse with decay.
// ─────────────────────────────────────────────────────────────

UCLASS(BlueprintType, EditInlineNew, DefaultToInstanced, DisplayName = "Impulse Listener")
class OCFRUNTIME_API UOCFImpulseListenerExtension : public UOCFExtension
{
	GENERATED_BODY()

public:
	UOCFImpulseListenerExtension() { DeclaredStageInterests = static_cast<uint8>(EOCFStageMask::Noise); }

	virtual TArray<UClass*> GetRequiredTraits_Implementation() const override { return {}; }

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Impulse")
	float Gain = 1.f;

	/** Impulse decay timescale (s) — frame-rate-independent exp decay toward zero. 0 = snap. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Impulse")
	float DecayTime = 0.1f;

	UPROPERTY()
	FVector AccumulatedImpulse = FVector::ZeroVector;

	virtual void OnPostStage_Implementation(UOCFShot* Shot, EOCFStage Stage,
		FOCFPipelineState& S, float DT) override
	{
		if (Stage != EOCFStage::Noise) return;
		FMath::ExponentialSmoothingApprox(AccumulatedImpulse, FVector::ZeroVector, DT, DecayTime);
		S.PositionCorrection += AccumulatedImpulse * Gain;
	}

	UFUNCTION(BlueprintCallable, Category = "Impulse")
	void AddImpulse(FVector I) { AccumulatedImpulse += I; }

	virtual void ResetState_Implementation() override { AccumulatedImpulse = FVector::ZeroVector; }

	virtual void SerializeState(FArchive& Ar) override { Ar << AccumulatedImpulse; }
};
