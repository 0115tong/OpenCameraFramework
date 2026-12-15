// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/NoExportTypes.h"
#include "GameplayTagContainer.h"
#include "Core/OCFTypes.h"
#include "Core/OCFPipelineState.h"
#include "Core/OCFSolver.h"
#include "Core/OCFExtension.h"
#include "Core/OCFBlendTypes.h"
#include "OCFShot.generated.h"

class UWorld;

// ─────────────────────────────────────────────────────────────
// Shot base class — expression / solve leaf
//
// The Shot is a pure expression / solve unit, not a Manager Candidate. Manager-level
// candidate identity (Priority / ActivationOrder / CandidateStatus / RequiredDirectorModeTag /
// fallback BlendPolicy) and the Winner callbacks live on UOCFCameraClaim. The Shot owns its
// expression identity (ShotIdentityTag), its solver assembly, its lens config, and the fixed
// Pose -> Noise -> Finalize pipeline. It is driven by the owning Claim, not the Manager.
// ─────────────────────────────────────────────────────────────

UCLASS(Abstract, BlueprintType, Blueprintable)
class OCFRUNTIME_API UOCFShot : public UObject
{
	GENERATED_BODY()

	// The owning Claim drives the protected fixed-pipeline entry (the Manager never touches Shots directly).
	friend class UOCFCameraClaim;

public:
	// ── Pipeline solver slots ──
	UPROPERTY(EditAnywhere, Instanced, BlueprintReadOnly, Category = "Pipeline|Pose")
	TObjectPtr<UOCFSolver> PoseSolver = nullptr;

	UPROPERTY(EditAnywhere, Instanced, BlueprintReadOnly, Category = "Pipeline|Noise")
	TObjectPtr<UOCFSolver> NoiseSolver = nullptr;

	UPROPERTY(EditAnywhere, Instanced, BlueprintReadOnly, Category = "Pipeline|Finalize")
	TObjectPtr<UOCFSolver> FinalizeSolver = nullptr;

	UPROPERTY(EditAnywhere, Instanced, BlueprintReadOnly, Category = "Extensions")
	TArray<TObjectPtr<UOCFExtension>> Extensions;

	// ── Expression identity (diagnostics / contribution; NOT the Manager candidate identity) ──
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Identity")
	FGameplayTag ShotIdentityTag;

	// ── Lens (the Shot authors the COMPLETE view attributes — a lossless engine boundary
	//    that re-defaults nothing; view-bound scope only, see OCFViewBoundPostProcess.h) ──
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Lens")
	float DefaultFOV = 90.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Lens",
		Meta = (Bitmask, BitmaskEnum = "/Script/OCFRuntime.EOCFBlendHint"))
	uint8 DefaultBlendHint = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Lens")
	float DefaultAspectRatio = 1.777778f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Lens")
	bool bDefaultConstrainAspectRatio = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Lens")
	TEnumAsByte<ECameraProjectionMode::Type> DefaultProjectionMode = ECameraProjectionMode::Perspective;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Lens")
	float DefaultOrthoWidth = 512.f;

	// Director-mode ownership lives on UOCFCameraClaim: the Manager's Director filter calls the
	// Claim's OnDirectorModeIsolation / OnDirectorModeRestored. A Shot is a pure expression / solve leaf and
	// has no Director hooks.

	// ── Expression callbacks: the member-level "I am / am no longer the on-screen expression"
	// hooks. Fired by the OWNING CLAIM based on visible contribution (FinalOutputWeight > epsilon), never by
	// the Manager and never inferred from raw member-identity changes. Default no-ops. ──
	UFUNCTION(BlueprintNativeEvent, Category = "OCF|Shot")
	void OnBecameActiveExpression();
	virtual void OnBecameActiveExpression_Implementation() {}

	UFUNCTION(BlueprintNativeEvent, Category = "OCF|Shot")
	void OnCeasedActiveExpression();
	virtual void OnCeasedActiveExpression_Implementation() {}

	// Speculative safety (capture/restore): snapshot all solver/extension cross-frame state to
	// bytes and restore it. A Claim snapshots a member before a speculative Evaluate and rolls it back if the
	// member is not chosen — Evaluate stays eager; this is the no-pollution mechanism.
	void CaptureSolverState(TArray<uint8>& OutBytes);
	void RestoreSolverState(const TArray<uint8>& InBytes);

#if !UE_BUILD_SHIPPING
	// L0 runtime debug — Pipeline State spatial visualization: draws this Shot's solved camera pose into the
	// world (frustum + ReferenceUp line + ReferenceLookAt focus line). The owning Claim resolves the
	// member and calls this with the world + Pipeline State.
	virtual void DrawDebugPose(const UWorld* World, const FOCFPipelineState& State) const;
#endif

protected:
	// Fixed pipeline entry: leaf Shots cannot bypass stage ordering or channel validation. Returns false
	// on stage failure; the owning Claim decides what a member failure means — the Shot carries no
	// candidate-removal state.
	bool Evaluate(float DeltaTime, FOCFPipelineState& OutState);

	// Optional write-back hook for solvers/extensions that explicitly stage state. The built-in solvers use
	// eager Evaluate and rely on capture/restore for speculative safety; the owning Claim still invokes this
	// only for members that contribute, so custom staged solvers can participate in the same contribution set.
	void Commit();

	void InitializePipelineStateFromConfig(FOCFPipelineState& S) const
	{
		S.FOV = DefaultFOV;
		S.BlendHint = DefaultBlendHint;
		S.AspectRatio = DefaultAspectRatio;
		S.bConstrainAspectRatio = bDefaultConstrainAspectRatio;
		S.ProjectionMode = DefaultProjectionMode;
		S.OrthoWidth = DefaultOrthoWidth;
	}

	bool ExecuteStage(EOCFStage Stage, UOCFSolver* Solver,
		FOCFPipelineState& State, float DeltaTime, FOCFWriteTracker& WT);

	// Diagnose AND structurally enforce the per-stage channel contract — every channel outside
	// the legal mask is restored from the pre-call snapshot after the call, so an illegal write can
	// never propagate (Shipping included). Pre is CONSUMED: the restore hands the moved-out
	// PostProcess payload back to Post (see FOCFChannelSnapshot).
	void EnforceChannelWrites(FOCFChannelSnapshot& Pre, FOCFPipelineState& Post,
		uint8 Mask, FName Writer, EOCFStage Stage, const TCHAR* Cat);

	// Drives SerializeState across all solvers + extensions (write on capture, read on restore).
	void SerializeSolverState(FArchive& Ar);

	// Per-stage "failure already reported" bits (see ExecuteStage). Diagnostic state only — it is
	// deliberately NOT part of the speculative capture/restore snapshot.
	uint8 SolverFailureReportedMask = 0;
};
