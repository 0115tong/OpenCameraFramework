// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "Tests/OCFGameWorldFixture.h"
#include "Tests/OCFTestShotFixtures.h"
#include "Tests/OCFPoseTestFixtures.h"

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "Components/SceneComponent.h"
#include "GameFramework/WorldSettings.h"

AOCFTestPawn::AOCFTestPawn()
{
	PrimaryActorTick.bCanEverTick = false;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
}

AOCFTestPlayerController::AOCFTestPlayerController()
{
	// The engine spawns the camera manager from this class default in PostInitializeComponents —
	// the proxy IS a real AOCFManager, plus read access to the protected pipeline state.
	PlayerCameraManagerClass = AOCFManagerTestProxy::StaticClass();
}

AOCFTestGameMode::AOCFTestGameMode()
{
	PlayerControllerClass = AOCFTestPlayerController::StaticClass();
	DefaultPawnClass = AOCFTestPawn::StaticClass();
}

AOCFTestMovingActor::AOCFTestMovingActor()
{
	PrimaryActorTick.bCanEverTick = true;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
}

void AOCFTestMovingActor::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	AddActorWorldOffset(Velocity * DeltaSeconds);
}

FOCFGameWorldFixture::FOCFGameWorldFixture()
{
	SavedFrameCounter = GFrameCounter;

	GameInstance = NewObject<UGameInstance>(GEngine);
	GameInstance->InitializeStandalone();   // world context + EWorldType::Game world + Init()
	World = GameInstance->GetWorld();

	// The engine's standalone LoadMap order: game mode first, then actor init (GameMode->InitGame),
	// then BeginPlay routing (GameMode->StartPlay).
	FURL URL;
	URL.AddOption(TEXT("game=/Script/OCFRuntimeTests.OCFTestGameMode"));
	World->SetGameMode(URL);
	World->InitializeActorsForPlay(URL);
	World->BeginPlay();

	// Real login: GameMode->Login spawns the PC (PostInitializeComponents spawns the OCF camera
	// manager), SetPlayer attaches the local player, PostLogin restarts the player onto the default
	// pawn. AddLocalPlayer tolerates the missing (headless) game viewport; CreateLocalPlayer does not.
	LocalPlayer = NewObject<ULocalPlayer>(GEngine);
	GameInstance->AddLocalPlayer(LocalPlayer, FPlatformMisc::GetPlatformUserForUserIndex(0));
	FString Error;
	PC = Cast<AOCFTestPlayerController>(
		World->SpawnPlayActor(LocalPlayer, ROLE_Authority, FURL(), FUniqueNetIdRepl(), Error));
	Manager = PC ? Cast<AOCFManagerTestProxy>(PC->PlayerCameraManager) : nullptr;
	Pawn = PC ? PC->GetPawn() : nullptr;
}

FOCFGameWorldFixture::~FOCFGameWorldFixture()
{
	// The engine's own standalone teardown order (UGameEngine::PreExit): tear-down mark, EndPlay
	// routing to every actor, GameInstance shutdown (removes the local player, deinitializes
	// subsystems, unbinds delegates), then world cleanup. Skipping any of these leaves live
	// registrations pointing into the destroyed graph.
	if (World)
	{
		World->BeginTearingDown();
		World->EndPlay(EEndPlayReason::Quit);
		if (GameInstance)
		{
			GameInstance->Shutdown();
		}
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	}
	GameInstance = nullptr;
	World = nullptr;
	LocalPlayer = nullptr;
	PC = nullptr;
	Manager = nullptr;
	Pawn = nullptr;

	// The fixture graph (world, game instance, local player, everything in-world) is unreferenced
	// now — collect it so a suite of fixture tests does not pile up dead worlds.
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);

	GFrameCounter = SavedFrameCounter;
}

void FOCFGameWorldFixture::Tick(float DeltaSeconds)
{
	// Renderer half of the frame contract: FViewport::Draw resets every camera manager's
	// bGameCameraCutThisFrame after presenting (UnrealClient.cpp). Headless has no viewport, so the
	// fixture stands in — without this the flag would latch and poison every post-cut assertion.
	if (Manager)
	{
		Manager->bGameCameraCutThisFrame = false;
	}
	++GFrameCounter;
	World->Tick(LEVELTICK_All, DeltaSeconds);
}

UOCFTestSingleMemberClaim* FOCFGameWorldFixture::MakeFixedClaim(const FVector& Position, int32 Priority)
{
	UOCFTestShot* Member = NewObject<UOCFTestShot>(World);
	UOCFTestPoseSolver* Pose = NewObject<UOCFTestPoseSolver>(Member);
	Pose->FixedPosition = Position;
	Member->PoseSolver = Pose;

	UOCFTestSingleMemberClaim* Claim = NewObject<UOCFTestSingleMemberClaim>(World);
	Claim->SetMemberInstance(Member);
	Manager->RegisterClaim(Claim);
	Claim->Priority = Priority;
	return Claim;
}
