// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/NoExportTypes.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "Core/OCFTypes.h"
#include "Core/OCFPipelineState.h"
#include "OCFSolver.generated.h"

class UOCFShot;

// Bidirectional bool (de)serialization for UOCFSolver::SerializeState — FArchive has no portable operator<<
// for bool. The same call writes on capture (FMemoryWriter) and reads on restore (FMemoryReader).
namespace OCFState { inline void Ser(FArchive& Ar, bool& B) { uint8 V = B ? 1 : 0; Ar << V; B = (V != 0); } }

// ─────────────────────────────────────────────────────────────
// Solver base class
// ─────────────────────────────────────────────────────────────

UCLASS(Abstract, EditInlineNew, DefaultToInstanced, BlueprintType, Blueprintable)
class OCFRUNTIME_API UOCFSolver : public UObject
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "OCF|Solver")
	EOCFStage GetStage() const;
	virtual EOCFStage GetStage_Implementation() const { return EOCFStage::Pose; }

	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "OCF|Solver")
	TArray<UClass*> GetRequiredTraits() const;
	virtual TArray<UClass*> GetRequiredTraits_Implementation() const { return {}; }

	UFUNCTION(BlueprintNativeEvent, Category = "OCF|Solver")
	bool Evaluate(UOCFShot* OwningShot, UPARAM(ref) FOCFPipelineState& InOutState, float DeltaTime);
	virtual bool Evaluate_Implementation(UOCFShot* OwningShot, FOCFPipelineState& InOutState, float DeltaTime) { return false; }

	UFUNCTION(BlueprintNativeEvent, Category = "OCF|Solver")
	void ResetState();
	virtual void ResetState_Implementation() {}

	// Optional staged-state hook. The built-in solvers are eager: Evaluate may advance damping /
	// integration state, and speculative safety is provided by UOCFShot::CaptureSolverState /
	// RestoreSolverState around loser evaluations. A custom solver may still choose a pure stage/commit
	// discipline and write back here; eager / stateless solvers leave this as a no-op.
	UFUNCTION(BlueprintNativeEvent, Category = "OCF|Solver")
	void CommitState();
	virtual void CommitState_Implementation() {}

	// Serialize this solver's cross-frame persistent state to/from an archive (the SAME
	// method writes on capture and reads on restore). A Claim that speculatively evaluates candidate members
	// snapshots before eager Evaluate and restores losers, so unselected damping / integration state is rolled
	// back.
	//
	// DEFAULT: a full reflected-property round-trip. A BLUEPRINT solver's variables ARE script
	// properties, so BP-authored cross-frame state participates in the capture/restore contract
	// automatically — SerializeState cannot be a BlueprintNativeEvent (FArchive has no BP
	// representation), so the contract is honored FOR the BP author instead of BY them. Native
	// production solvers never lean on the default: a stateful one overrides with precise member
	// serialization, a stateless one declares that with an explicit empty override.
	virtual void SerializeState(FArchive& Ar)
	{
		FObjectAndNameAsStringProxyArchive Proxy(Ar, /*bInLoadIfFindFails*/ false);
		SerializeScriptProperties(Proxy);
	}
};
