// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/NoExportTypes.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "Core/OCFTypes.h"
#include "Core/OCFPipelineState.h"
#include "OCFExtension.generated.h"

class UOCFShot;

// ─────────────────────────────────────────────────────────────
// Extension base class
// ─────────────────────────────────────────────────────────────

UCLASS(Abstract, EditInlineNew, DefaultToInstanced, BlueprintType, Blueprintable)
class OCFRUNTIME_API UOCFExtension : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Extension",
		Meta = (Bitmask, BitmaskEnum = "/Script/OCFRuntime.EOCFStageMask"))
	uint8 DeclaredStageInterests = static_cast<uint8>(EOCFStageMask::All);

	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "OCF|Extension")
	TArray<UClass*> GetRequiredTraits() const;
	virtual TArray<UClass*> GetRequiredTraits_Implementation() const { return {}; }

	UFUNCTION(BlueprintNativeEvent, Category = "OCF|Extension")
	void OnPostStage(UOCFShot* OwningShot, EOCFStage Stage,
		UPARAM(ref) FOCFPipelineState& InOutState, float DeltaTime);
	virtual void OnPostStage_Implementation(UOCFShot* OwningShot, EOCFStage Stage,
		FOCFPipelineState& InOutState, float DeltaTime) {}

	UFUNCTION(BlueprintNativeEvent, Category = "OCF|Extension")
	void ResetState();
	virtual void ResetState_Implementation() {}

	// Optional staged-state hook, mirroring UOCFSolver::CommitState. The built-in path for
	// extensions is eager OnPostStage plus capture/restore via SerializeState; custom staged extensions can
	// still write back here. No-op by default.
	UFUNCTION(BlueprintNativeEvent, Category = "OCF|Extension")
	void CommitState();
	virtual void CommitState_Implementation() {}

	// Serialize this extension's cross-frame persistent state (write on capture, read
	// on restore). DEFAULT: full reflected-property round-trip so a BLUEPRINT extension's
	// variables participate in the capture/restore contract automatically — see
	// UOCFSolver::SerializeState for the rationale. Native extensions override precisely.
	virtual void SerializeState(FArchive& Ar)
	{
		FObjectAndNameAsStringProxyArchive Proxy(Ar, /*bInLoadIfFindFails*/ false);
		SerializeScriptProperties(Proxy);
	}

	bool IsInterestedInStage(EOCFStage S) const
	{
		return (DeclaredStageInterests & OCFStageMask::FromStage(S)) != 0;
	}
};
