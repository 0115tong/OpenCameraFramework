// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Core/OCFSolver.h"
#include "Core/OCFPipelineState.h"
#include "Manager/OCFManager.h"
#include "Tests/OCFManagerTestProxy.h"
#include "OCFGameWorldFixture.generated.h"

class UGameInstance;
class ULocalPlayer;
class UOCFTestSingleMemberClaim;

// ─────────────────────────────────────────────────────────────
// Real-workload game-world fixture: a true EWorldType::Game world with
// GameInstance + GameMode + an ENGINE-spawned PlayerController / Pawn / AOCFManager, driven through
// World->Tick — so DoUpdateCamera / UpdateViewTargetInternal / the takeover state machine /
// possession run for real instead of being white-box preset.
// ─────────────────────────────────────────────────────────────

// Hermetic pawn: bare scene root, no engine-content loads (ADefaultPawn would pull in a mesh asset).
UCLASS()
class AOCFTestPawn : public APawn
{
	GENERATED_BODY()
public:
	AOCFTestPawn();
};

UCLASS()
class AOCFTestPlayerController : public APlayerController
{
	GENERATED_BODY()
public:
	AOCFTestPlayerController();
};

UCLASS()
class AOCFTestGameMode : public AGameModeBase
{
	GENERATED_BODY()
public:
	AOCFTestGameMode();
};

// Host actor that moves itself during its actor tick. The camera update runs AFTER all actor ticks
// inside the same World->Tick, so a follow camera must already see THIS frame's movement.
UCLASS()
class AOCFTestMovingActor : public AActor
{
	GENERATED_BODY()
public:
	AOCFTestMovingActor();
	virtual void Tick(float DeltaSeconds) override;

	FVector Velocity = FVector::ZeroVector;
};

// Pose solver following a host actor's CURRENT location. Stateless on purpose — any positional lag
// it shows is tick-ordering, never smoothing.
UCLASS()
class UOCFTestFollowHostPoseSolver : public UOCFSolver
{
	GENERATED_BODY()
public:
	TWeakObjectPtr<AActor> Host;
	FVector Offset = FVector::ZeroVector;

	virtual EOCFStage GetStage_Implementation() const override { return EOCFStage::Pose; }
	virtual bool Evaluate_Implementation(UOCFShot* /*Shot*/, FOCFPipelineState& S, float /*DT*/) override
	{
		if (!Host.IsValid()) return false;
		S.RawPosition = Host->GetActorLocation() + Offset;
		return true;
	}
	virtual void ResetState_Implementation() override {}
};

// Records the Manager's takeover delegates (dynamic delegates need a UFUNCTION target).
UCLASS()
class UOCFTestTakeoverRecorder : public UObject
{
	GENERATED_BODY()
public:
	int32 BeganCount = 0;
	int32 EndedCount = 0;
	FOCFTakeoverInfo LastBegan;
	FOCFTakeoverEndedInfo LastEnded;

	void Bind(AOCFManager* Manager)
	{
		Manager->OnTakeoverBegan.AddDynamic(this, &UOCFTestTakeoverRecorder::HandleBegan);
		Manager->OnTakeoverEnded.AddDynamic(this, &UOCFTestTakeoverRecorder::HandleEnded);
	}

	UFUNCTION()
	void HandleBegan(const FOCFTakeoverInfo& Info) { ++BeganCount; LastBegan = Info; }

	UFUNCTION()
	void HandleEnded(const FOCFTakeoverEndedInfo& Info) { ++EndedCount; LastEnded = Info; }
};

// RAII fixture. Construction mirrors the engine's standalone LoadMap order (InitializeStandalone →
// SetGameMode → InitializeActorsForPlay → BeginPlay → real login via UWorld::SpawnPlayActor, which
// runs GameMode->Login/PostLogin and possesses the default pawn). Destruction tears the world down
// and collects garbage so back-to-back fixture tests do not accumulate dead worlds.
struct FOCFGameWorldFixture
{
	FOCFGameWorldFixture();
	~FOCFGameWorldFixture();

	FOCFGameWorldFixture(const FOCFGameWorldFixture&) = delete;
	FOCFGameWorldFixture& operator=(const FOCFGameWorldFixture&) = delete;

	// One engine-equivalent frame: advances GFrameCounter (the engine main loop's per-frame step that
	// World->Tick alone does not do), performs the renderer's end-of-frame bGameCameraCutThisFrame
	// reset (FViewport::Draw does it in a real client; headless automation has no viewport), then
	// ticks the world — actor ticks first, camera update last, exactly the engine order.
	// NOTE: AWorldSettings::FixupDeltaSeconds clamps the dt a world will actually consume
	// (defaults [0.0005s, 0.4s]) — keep test dt inside that range.
	void Tick(float DeltaSeconds);

	// Convenience: single-member Claim (fixed-pose member) registered with the engine-spawned Manager.
	UOCFTestSingleMemberClaim* MakeFixedClaim(const FVector& Position, int32 Priority);

	bool IsReady() const { return World && PC && Manager && Pawn; }

	UGameInstance* GameInstance = nullptr;
	UWorld* World = nullptr;
	ULocalPlayer* LocalPlayer = nullptr;
	AOCFTestPlayerController* PC = nullptr;
	AOCFManagerTestProxy* Manager = nullptr;
	APawn* Pawn = nullptr;

private:
	uint64 SavedFrameCounter = 0;
};

// ─────────────────────────────────────────────────────────────
// Continuity meter: turns "Continuity is declared" into "continuity is measured".
// Sample once after every fixture Tick. On a frame NOT flagged bGameCameraCutThisFrame the camera may
// move at most MaxSpeed * dt — a silent snap (any discontinuity the producer failed to declare) is a
// violation. Flagged frames are exempt and counted: that IS the declared-Cut protocol, and a test can
// assert cuts happened exactly where the scenario declared them.
// ─────────────────────────────────────────────────────────────
struct FOCFContinuityMeter
{
	explicit FOCFContinuityMeter(float InMaxSpeed) : MaxSpeed(InMaxSpeed) {}

	// Returns false when a NON-cut frame exceeded the speed bound (also tallied in Violations).
	bool Sample(const FOCFGameWorldFixture& Fix, float Dt)
	{
		const FVector Pos = Fix.Manager->GetCameraLocation();
		const bool bCutFrame = Fix.Manager->bGameCameraCutThisFrame;
		bool bOk = true;
		if (bCutFrame)
		{
			++DeclaredCutFrames;
		}
		else if (bHasPrev && Dt > 0.f)
		{
			const double Step = FVector::Dist(Pos, Prev);
			MaxObservedSpeed = FMath::Max(MaxObservedSpeed, Step / Dt);
			if (Step > double(MaxSpeed) * Dt + UE_KINDA_SMALL_NUMBER)
			{
				++Violations;
				bOk = false;
			}
		}
		Prev = Pos;
		bHasPrev = true;
		return bOk;
	}

	float MaxSpeed = 0.f;
	FVector Prev = FVector::ZeroVector;
	bool bHasPrev = false;
	int32 DeclaredCutFrames = 0;
	int32 Violations = 0;
	double MaxObservedSpeed = 0.0;
};
