// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Core/OCFSolver.h"
#include "Core/OCFPipelineState.h"
#include "Shots/OCFThirdPersonShot.h"
#include "Tests/OCFTestShotFixtures.h"
#include "OCFLifecycleLabFixtures.generated.h"

// ─────────────────────────────────────────────────────────────
// Lifecycle lab fixtures.
// The lab runs the SAME lifecycle scenarios (level streaming out / shown again, map teardown, Director
// isolation, possession) through the three ways a host can say "my camera is idle right now":
//   PrioritySwitch — the Claim stays a Candidate and the host writes Priority (idle = 0);
//   StandbyCold    — Priority stays the authored value; the host calls StandDown / Engage; StandbyMode = Cold;
//   StandbyWarm    — the same actions, StandbyMode = Warm.
// ─────────────────────────────────────────────────────────────
enum class EOCFLabModel : uint8 { PrioritySwitch, StandbyCold, StandbyWarm };

// Counting pose solver. Follows Host (+Offset) when set, else sits at FixedPosition. LagSpeed > 0 makes it
// STATEFUL (exponential follow), so a stale-vs-warm-vs-reset start is measurable.
UCLASS()
class UOCFLabPoseSolver : public UOCFSolver
{
	GENERATED_BODY()
public:
	TWeakObjectPtr<AActor> Host;
	FVector Offset = FVector::ZeroVector;
	FVector FixedPosition = FVector::ZeroVector;
	bool bRequireHost = false;
	float LagSpeed = 0.f;

	bool bHasState = false;
	FVector Smoothed = FVector::ZeroVector;
	int32 EvalCount = 0;
	int32 ResetCount = 0;

	FVector IdealPosition() const { return Host.IsValid() ? Host->GetActorLocation() + Offset : FixedPosition; }

	virtual EOCFStage GetStage_Implementation() const override { return EOCFStage::Pose; }
	virtual bool Evaluate_Implementation(UOCFShot* /*Shot*/, FOCFPipelineState& S, float DT) override
	{
		++EvalCount;
		if (bRequireHost && !Host.IsValid()) return false;
		const FVector Ideal = IdealPosition();
		if (LagSpeed <= 0.f || !bHasState)
		{
			Smoothed = Ideal;
			bHasState = true;
		}
		else
		{
			Smoothed = FMath::VInterpTo(Smoothed, Ideal, DT, LagSpeed);
		}
		S.RawPosition = Smoothed;
		return true;
	}
	virtual void ResetState_Implementation() override
	{
		bHasState = false;
		++ResetCount;
	}
};

// A camera host as a level designer would place it: an Actor carrying one Claim that registers with the host's
// lifecycle (bAutoRegisterOnBeginPlay). SetWanted is the gameplay event ("the player entered / left").
UCLASS()
class AOCFLabCameraHost : public AActor
{
	GENERATED_BODY()
public:
	AOCFLabCameraHost();

	// Call BEFORE FinishSpawning (deferred spawn): the idle state must be in place when BeginPlay registers.
	void Configure(EOCFLabModel InModel, int32 InActivePriority, const FVector& CameraPosition);
	void SetWanted(bool bWanted);

	UPROPERTY()
	TObjectPtr<UOCFTestSingleMemberClaim> Claim;

	UPROPERTY()
	TObjectPtr<UOCFTestShot> Member;

	UPROPERTY()
	TObjectPtr<UOCFLabPoseSolver> Pose;

	EOCFLabModel Model = EOCFLabModel::PrioritySwitch;
	int32 ActivePriority = 150;
	int32 BeginPlayCount = 0;
	int32 EndPlayCount = 0;
	TEnumAsByte<EEndPlayReason::Type> LastEndPlayReason = EEndPlayReason::Destroyed;

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
};

// Third-person member with a working Pose slot (the C++ UOCFThirdPersonShot is a field + trait carrier).
UCLASS()
class UOCFLabThirdPersonShot : public UOCFThirdPersonShot
{
	GENERATED_BODY()
public:
	UOCFLabThirdPersonShot();
};
