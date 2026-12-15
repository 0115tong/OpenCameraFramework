// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Manager/OCFManager.h"
#include "OCFManagerTestProxy.generated.h"

// ─────────────────────────────────────────────────────────────
// Test proxy exposing AOCFManager's protected produce-status + influence-weight
// computation. BlendParams / BlendTimeToGo are public on APlayerCameraManager,
// so tests set those directly on the instance. No Runtime API change required.
// ─────────────────────────────────────────────────────────────

UCLASS()
class AOCFManagerTestProxy : public AOCFManager
{
	GENERATED_BODY()

public:
	void SetProduceStatus(EOCFProduceStatus InStatus) { CurrentProduceStatus = InStatus; }
	EOCFProduceStatus ReadProduceStatus() const { return CurrentProduceStatus; }
	float ReadInfluenceWeight() const { return ComputeOCFInfluenceWeight(); }
	bool CallShouldProduceForTarget(AActor* Target) const { return ShouldOCFProduceForTarget(Target); }
	// Residency read from the Manager side (Candidate set membership).
	bool HasCandidateForTest(const UOCFCameraClaim* Claim) const { return CandidateClaims.Contains(Claim); }
	int32 NumCandidatesForTest() const { return CandidateClaims.Num(); }
	const FMinimalViewInfo& ReadCachedView() const { return GetCameraCacheView(); }

	void RunArbitrationForTest(float DeltaTime)
	{
		bArbitrationRanThisFrame = true;
		bGameCameraCutThisFrame = false;
		RunArbitration(DeltaTime);
	}

	const FOCFPipelineState& ReadFinalPipelineState() const { return FinalPipelineState; }
	const FOCFTransitionEndpoint& ReadLastActiveEndpoint() const { return LastActiveEndpoint; }

	// Drives the protected EngineSeed capture with a crafted POV (the seed-passthrough contract:
	// engine reality crosses the boundary unsanitized).
	void SeedFromPOVForTest(const FMinimalViewInfo& POV) { SeedLastActiveEndpointFromPOV(POV); }
	const FOCFBlendSession& ReadActiveBlendSession() const { return ActiveBlendSession; }
	bool ReadCameraCutThisFrame() const { return bGameCameraCutThisFrame; }
	void SetFinalPipelineStateForTest(const FOCFPipelineState& State)
	{
		FinalPipelineState = State;
	}
	void SetLastFrameFinalPipelineStateForTest(const FOCFPipelineState& State)
	{
		LastFrameFinalPipelineState = State;
	}

	// Exposes the shared composite operator (FOCFPipelineState::Blend) for Reference-channel / BlendHint tests.
	static FOCFPipelineState ProxyLerp(const FOCFPipelineState& A, const FOCFPipelineState& B, float Alpha)
	{
		return FOCFPipelineState::Blend(A, B, Alpha);
	}
};
