// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "Misc/OutputDevice.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Engine/World.h"
#include "Engine/Level.h"
#include "Model.h"
#include "Components/SceneComponent.h"
#include "UObject/StrongObjectPtr.h"

#include "Claims/OCFThirdPersonClaim.h"
#include "Director/OCFDirectorAsset.h"
#include "OCFSyntheticTags.h"
#include "Tests/OCFGameWorldFixture.h"
#include "Tests/OCFLifecycleLabFixtures.h"
#include "Tests/OCFManagerTestProxy.h"
#include "Tests/OCFPoseTestFixtures.h"
#include "Tests/OCFTestShotFixtures.h"

// ─────────────────────────────────────────────────────────────
// Fixture implementations
// ─────────────────────────────────────────────────────────────

AOCFLabCameraHost::AOCFLabCameraHost()
{
	PrimaryActorTick.bCanEverTick = false;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	Claim = CreateDefaultSubobject<UOCFTestSingleMemberClaim>(TEXT("Claim"));
	Claim->bAutoRegisterOnBeginPlay = true;   // registration = the host's lifecycle
	Claim->BlendPolicy.BlendDuration = 0.5f;
}

void AOCFLabCameraHost::Configure(EOCFLabModel InModel, int32 InActivePriority, const FVector& CameraPosition)
{
	Model = InModel;
	ActivePriority = InActivePriority;

	Member = NewObject<UOCFTestShot>(this);
	Pose = NewObject<UOCFLabPoseSolver>(Member);
	Pose->FixedPosition = CameraPosition;
	Member->PoseSolver = Pose;
	Claim->SetMemberInstance(Member);

	if (Model == EOCFLabModel::PrioritySwitch)
	{
		Claim->Priority = 0;                  // idle = lowest priority, still a Candidate
	}
	else
	{
		Claim->Priority = ActivePriority;     // authored once, never written at runtime
		Claim->bStartStoodDown = true;        // idle = stood down
		Claim->StandbyMode = Model == EOCFLabModel::StandbyWarm ? EOCFStandbyMode::Warm : EOCFStandbyMode::Cold;
	}
}

void AOCFLabCameraHost::SetWanted(bool bWanted)
{
	if (Model == EOCFLabModel::PrioritySwitch)
	{
		Claim->Priority = bWanted ? ActivePriority : 0;
	}
	else if (bWanted)
	{
		Claim->Engage();
	}
	else
	{
		Claim->StandDown();
	}
}

void AOCFLabCameraHost::BeginPlay()
{
	Super::BeginPlay();
	++BeginPlayCount;
}

void AOCFLabCameraHost::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	++EndPlayCount;
	LastEndPlayReason = EndPlayReason;
	Super::EndPlay(EndPlayReason);
}

UOCFLabThirdPersonShot::UOCFLabThirdPersonShot()
{
	PoseSolver = CreateDefaultSubobject<UOCFLabPoseSolver>(TEXT("LabPose"));
}

#if WITH_DEV_AUTOMATION_TESTS

DEFINE_LOG_CATEGORY_STATIC(LogOCFLab, Log, All);

// ─────────────────────────────────────────────────────────────
// Lifecycle lab.
// Each scenario runs once per model (PrioritySwitch / StandbyCold / StandbyWarm) in a real game world, with real
// level streaming transitions (UWorld::AddToWorld / RemoveFromWorld on a sublevel — the calls ULevelStreaming
// makes) and real world teardown. Invariants that must hold under EVERY model are asserted; where the models are
// expected to differ the difference is asserted per model, so the lab documents it. Every scenario also prints
// one "LAB|scenario|model|variant|key=value..." line for a side-by-side table.
// ─────────────────────────────────────────────────────────────

namespace OCFLab
{
	constexpr float kDT = 1.f / 60.f;
	constexpr float kTol = 1.f;
	constexpr float kMaxSpeed = 12000.f;   // well above the fastest 0.5 s blend between the lab's cameras

	const FVector kPlayerPos(0, 0, 100);
	const FVector kZonePos(2000, 0, 100);

	const EOCFLabModel kModels[] = { EOCFLabModel::PrioritySwitch, EOCFLabModel::StandbyCold, EOCFLabModel::StandbyWarm };
	const EOCFLabModel kStandbyModels[] = { EOCFLabModel::StandbyCold, EOCFLabModel::StandbyWarm };

	bool IsPriority(EOCFLabModel Model) { return Model == EOCFLabModel::PrioritySwitch; }
	bool IsCold(EOCFLabModel Model) { return Model == EOCFLabModel::StandbyCold; }
	// Models that keep an idle camera evaluating every frame.
	bool KeepsIdleWarm(EOCFLabModel Model) { return Model != EOCFLabModel::StandbyCold; }

	const TCHAR* ModelName(EOCFLabModel Model)
	{
		switch (Model)
		{
		case EOCFLabModel::PrioritySwitch: return TEXT("PrioritySwitch");
		case EOCFLabModel::StandbyCold:    return TEXT("StandbyCold");
		default:                           return TEXT("StandbyWarm");
		}
	}

	const TCHAR* StatusName(EOCFCandidateStatus Status)
	{
		switch (Status)
		{
		case EOCFCandidateStatus::Candidate: return TEXT("Candidate");
		case EOCFCandidateStatus::Standby:   return TEXT("Standby");
		default:                             return TEXT("Disabled");
		}
	}

	void Report(const TCHAR* Scenario, EOCFLabModel Model, const FString& Variant, const FString& KeyValues)
	{
		UE_LOG(LogOCFLab, Display, TEXT("LAB|%s|%s|%s|%s"), Scenario, ModelName(Model), *Variant, *KeyValues);
	}

	// Counts what OCF itself logs while a scenario runs.
	struct FLogCounter : public FOutputDevice
	{
		int32 Warnings = 0;
		int32 Errors = 0;

		FLogCounter() { GLog->AddOutputDevice(this); }
		virtual ~FLogCounter() override { GLog->RemoveOutputDevice(this); }

		virtual void Serialize(const TCHAR* /*V*/, ELogVerbosity::Type Verbosity, const FName& Category) override
		{
			static const FName OpenCamera(TEXT("LogOpenCamera"));
			if (Category != OpenCamera) return;
			if (Verbosity == ELogVerbosity::Warning) ++Warnings;
			else if (Verbosity <= ELogVerbosity::Error) ++Errors;
		}
	};

	// A streaming sublevel in the fixture world. Show / Hide are the engine's own level-visibility transitions:
	// Hide routes EndPlay(RemovedFromWorld) through every actor of the level and unregisters their components;
	// Show on a level that was hidden re-registers the SAME actor instances and re-runs their BeginPlay.
	struct FSubLevel
	{
		explicit FSubLevel(UWorld* InWorld) : World(InWorld)
		{
			ULevel* NewLevel = NewObject<ULevel>(World, NAME_None, RF_Transient);
			NewLevel->Initialize(FURL(nullptr));
			NewLevel->Model = NewObject<UModel>(NewLevel);
			NewLevel->Model->Initialize(nullptr, true);
			NewLevel->OwningWorld = World;
			NewLevel->bClientOnlyVisible = true;   // no server visibility handshake in a standalone fixture
			Level.Reset(NewLevel);
		}

		~FSubLevel()
		{
			if (IsVisible()) Hide();
		}

		bool IsVisible() const { return Level.IsValid() && Level->bIsVisible; }
		void Show() { World->AddToWorld(Level.Get(), FTransform::Identity, /*bConsiderTimeLimit*/ false); }
		void Hide() { World->RemoveFromWorld(Level.Get(), /*bAllowIncrementalRemoval*/ false); }

		UWorld* World = nullptr;
		TStrongObjectPtr<ULevel> Level;
	};

	// Spawn a camera host into Level (null = the persistent level), configured before its BeginPlay.
	AOCFLabCameraHost* SpawnHost(UWorld* World, ULevel* Level, EOCFLabModel Model, int32 ActivePriority, const FVector& CameraPos)
	{
		FActorSpawnParameters Params;
		Params.OverrideLevel = Level;
		Params.bDeferConstruction = true;
		const FTransform Xf(CameraPos);
		AOCFLabCameraHost* Host = World->SpawnActor<AOCFLabCameraHost>(AOCFLabCameraHost::StaticClass(), Xf, Params);
		if (Host)
		{
			Host->Configure(Model, ActivePriority, CameraPos);
			Host->FinishSpawning(Xf);
		}
		return Host;
	}

	// The always-on player camera every scenario falls back to.
	UOCFTestSingleMemberClaim* MakePlayerClaim(FOCFGameWorldFixture& Fix)
	{
		UOCFTestSingleMemberClaim* Player = Fix.MakeFixedClaim(kPlayerPos, 100);
		Player->BlendPolicy.BlendDuration = 0.5f;
		return Player;
	}

	void Run(FOCFGameWorldFixture& Fix, int32 Frames, FOCFContinuityMeter* Meter = nullptr)
	{
		for (int32 i = 0; i < Frames; ++i)
		{
			Fix.Tick(kDT);
			if (Meter) Meter->Sample(Fix, kDT);
		}
	}

	bool CameraAt(const FOCFGameWorldFixture& Fix, const FVector& Pos)
	{
		return Fix.Manager->GetCameraLocation().Equals(Pos, kTol);
	}

	UOCFDirectorAsset* MakeDirector(const FGameplayTag& DirectorTag, const FGameplayTag& ActiveMode)
	{
		UOCFDirectorAsset* Director = NewObject<UOCFDirectorAsset>();
		Director->DirectorModeTag = DirectorTag;
		Director->ActiveShotModeTags.AddTag(ActiveMode);
		return Director;
	}
}

// Lab tests count OCF's own log output themselves; a logged Warning is an observation here, not a failure.
class FOCFLabTestBase : public FAutomationTestBase
{
public:
	FOCFLabTestBase(const FString& InName, const bool bInComplexTask) : FAutomationTestBase(InName, bInComplexTask) {}
	virtual bool ElevateLogWarningsToErrors() override { return false; }
};

#define OCF_LAB_TEST(ClassName, PrettyName) \
	IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(ClassName, FOCFLabTestBase, "OCF.Runtime.LifecycleLab." PrettyName, \
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

// ── A. A level streams out while its camera is on screen (steady Winner / blend Destination / blend Source) ──
OCF_LAB_TEST(FOCFLabStreamOutOnScreenTest, "A_StreamOutWhileOnScreen")
bool FOCFLabStreamOutOnScreenTest::RunTest(const FString& /*Parameters*/)
{
	using namespace OCFLab;
	const TCHAR* RoleNames[] = { TEXT("SteadyWinner"), TEXT("BlendDestination"), TEXT("BlendSource") };

	for (EOCFLabModel Model : kModels)
	{
		for (int32 Role = 0; Role < 3; ++Role)
		{
			FLogCounter Log;
			FOCFGameWorldFixture Fix;
			if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;
			MakePlayerClaim(Fix);
			FSubLevel Sub(Fix.World);
			Sub.Show();
			AOCFLabCameraHost* Zone = SpawnHost(Fix.World, Sub.Level.Get(), Model, 150, kZonePos);
			if (!TestNotNull(TEXT("zone host spawned into the sublevel"), Zone)) return false;
			Run(Fix, 5);
			TestTrue(FString::Printf(TEXT("[%s/%s] idle zone does not take the frame"), ModelName(Model), RoleNames[Role]),
				CameraAt(Fix, kPlayerPos));

			Zone->SetWanted(true);
			Run(Fix, Role == 1 ? 10 : 60);
			if (Role == 2)
			{
				Zone->SetWanted(false);
				Run(Fix, 8);
			}
			const bool bBlendingAtHide = Fix.Manager->ReadActiveBlendSession().bActive;
			const bool bLiveSourceAtHide = Fix.Manager->ReadActiveBlendSession().SourceClaimRef.IsValid();

			FOCFContinuityMeter Meter(kMaxSpeed);
			Meter.Sample(Fix, kDT);
			Sub.Hide();
			Run(Fix, 60, &Meter);

			const FString Tag = FString::Printf(TEXT("[%s/%s] "), ModelName(Model), RoleNames[Role]);
			TestEqual(Tag + TEXT("host got exactly one EndPlay"), Zone->EndPlayCount, 1);
			TestEqual(Tag + TEXT("EndPlay reason is RemovedFromWorld"),
				int32(Zone->LastEndPlayReason.GetValue()), int32(EEndPlayReason::RemovedFromWorld));
			TestFalse(Tag + TEXT("streamed-out Claim left the Candidate set"), Fix.Manager->HasCandidateForTest(Zone->Claim));
			TestEqual(Tag + TEXT("streamed-out Claim is Disabled"), Zone->Claim->CandidateStatus, EOCFCandidateStatus::Disabled);
			TestTrue(Tag + TEXT("camera settled back on the player claim"), CameraAt(Fix, kPlayerPos));
			TestEqual(Tag + TEXT("no undeclared camera snap while the level left"), Meter.Violations, 0);
			TestEqual(Tag + TEXT("OCF logged no Error"), Log.Errors, 0);

			Report(TEXT("A_StreamOutWhileOnScreen"), Model, RoleNames[Role], FString::Printf(
				TEXT("blendingAtHide=%d liveSourceAtHide=%d declaredCuts=%d violations=%d maxSpeed=%.0f ocfWarnings=%d"),
				bBlendingAtHide, bLiveSourceAtHide, Meter.DeclaredCutFrames, Meter.Violations, Meter.MaxObservedSpeed, Log.Warnings));
		}
	}
	return true;
}

// ── B. A hidden level is shown again: the SAME Claim instances get a second BeginPlay ──
OCF_LAB_TEST(FOCFLabReShowTest, "B_ReShowSameInstances")
bool FOCFLabReShowTest::RunTest(const FString& /*Parameters*/)
{
	using namespace OCFLab;
	for (EOCFLabModel Model : kModels)
	{
		for (int32 bSameFrame = 0; bSameFrame < 2; ++bSameFrame)
		{
			FLogCounter Log;
			FOCFGameWorldFixture Fix;
			if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;
			MakePlayerClaim(Fix);
			FSubLevel Sub(Fix.World);
			Sub.Show();
			AOCFLabCameraHost* Zone = SpawnHost(Fix.World, Sub.Level.Get(), Model, 150, kZonePos);
			if (!TestNotNull(TEXT("zone host"), Zone)) return false;

			Zone->SetWanted(true);         // the player is inside when the level goes away
			Run(Fix, 60);
			const int64 OrderBefore = Zone->Claim->ActivationOrder;
			const int32 NumBefore = Fix.Manager->NumCandidatesForTest();

			Sub.Hide();
			if (!bSameFrame) Run(Fix, 60);
			Sub.Show();                    // nobody told the host anything: no SetWanted call after this point
			Run(Fix, 60);

			const FString Tag = FString::Printf(TEXT("[%s/%s] "), ModelName(Model), bSameFrame ? TEXT("SameFrame") : TEXT("Later"));
			TestEqual(Tag + TEXT("BeginPlay ran twice on the same host"), Zone->BeginPlayCount, 2);
			TestTrue(Tag + TEXT("the Claim is resident again"), Fix.Manager->HasCandidateForTest(Zone->Claim));
			TestEqual(Tag + TEXT("and resident exactly once"), Fix.Manager->NumCandidatesForTest(), NumBefore);
			const bool bWinsUnasked = CameraAt(Fix, kZonePos);
			const EOCFCandidateStatus StatusAfterReShow = Zone->Claim->CandidateStatus;
			// The models differ here, by construction: a written Priority is state that survives the round trip;
			// standing down restarts from its authored value at BeginPlay.
			TestEqual(Tag + TEXT("re-shown camera takes the frame without a gameplay event"), bWinsUnasked, IsPriority(Model));

			Zone->SetWanted(true);
			Run(Fix, 60);
			TestTrue(Tag + TEXT("the re-shown camera wins once it is wanted"), CameraAt(Fix, kZonePos));
			TestEqual(Tag + TEXT("OCF logged no Error"), Log.Errors, 0);

			Report(TEXT("B_ReShowSameInstances"), Model, bSameFrame ? TEXT("SameFrame") : TEXT("Later"), FString::Printf(
				TEXT("winsUnaskedAfterReShow=%d statusAfterReShow=%s orderBefore=%lld orderAfter=%lld solverResets=%d ocfWarnings=%d"),
				bWinsUnasked, StatusName(StatusAfterReShow), OrderBefore, Zone->Claim->ActivationOrder,
				Zone->Pose->ResetCount, Log.Warnings));
		}
	}
	return true;
}

// ── C. Forty idle cameras stream in: per-frame cost, and who takes the frame when nobody wants it ──
OCF_LAB_TEST(FOCFLabIdleCostTest, "C_IdleCostAndNobodyWants")
bool FOCFLabIdleCostTest::RunTest(const FString& /*Parameters*/)
{
	using namespace OCFLab;
	constexpr int32 kNumHosts = 40;
	constexpr int32 kFrames = 10;

	for (EOCFLabModel Model : kModels)
	{
		FLogCounter Log;
		FOCFGameWorldFixture Fix;
		if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;
		UOCFTestSingleMemberClaim* Player = MakePlayerClaim(Fix);
		FSubLevel Sub(Fix.World);
		Sub.Show();
		TArray<AOCFLabCameraHost*> Hosts;
		for (int32 i = 0; i < kNumHosts; ++i)
		{
			Hosts.Add(SpawnHost(Fix.World, Sub.Level.Get(), Model, 150, kZonePos + FVector(0, 100.f * i, 0)));
		}
		Run(Fix, 5);

		auto TotalEvals = [&Hosts]() { int32 Sum = 0; for (AOCFLabCameraHost* H : Hosts) Sum += H->Pose->EvalCount; return Sum; };
		const int32 Before = TotalEvals();
		Run(Fix, kFrames);
		const int32 IdleEvalsPerFrame = (TotalEvals() - Before) / kFrames;

		const FString Tag = FString::Printf(TEXT("[%s] "), ModelName(Model));
		TestTrue(Tag + TEXT("idle cameras never take the frame from the player"), CameraAt(Fix, kPlayerPos));
		// Warm is the explicit choice to pay this; cold pays nothing.
		TestEqual(Tag + TEXT("idle member evaluations per frame"), IdleEvalsPerFrame, KeepsIdleWarm(Model) ? kNumHosts : 0);

		// Nobody wants the frame: the player camera goes away (death, unpossess, ...).
		Fix.Manager->UnregisterClaim(Player);
		Run(Fix, 60);
		int32 WinningIdleHost = INDEX_NONE;
		for (int32 i = 0; i < kNumHosts; ++i)
		{
			if (CameraAt(Fix, Hosts[i]->Pose->FixedPosition)) WinningIdleHost = i;
		}
		if (IsPriority(Model))
		{
			TestEqual(Tag + TEXT("an idle camera takes over: the LAST one whose BeginPlay ran"), WinningIdleHost, kNumHosts - 1);
		}
		else
		{
			// Standby is never electable — warm or cold.
			TestEqual(Tag + TEXT("no idle camera takes over"), WinningIdleHost, int32(INDEX_NONE));
			TestTrue(Tag + TEXT("the last picture is held"), CameraAt(Fix, kPlayerPos));
		}
		TestEqual(Tag + TEXT("OCF logged no Error"), Log.Errors, 0);

		Report(TEXT("C_IdleCostAndNobodyWants"), Model, TEXT("40Hosts"), FString::Printf(
			TEXT("idleEvalsPerFrame=%d idleHostOnScreenWhenNobodyWants=%d ocfWarnings=%d"),
			IdleEvalsPerFrame, WinningIdleHost, Log.Warnings));
	}
	return true;
}

// ── D. Two same-priority zones overlap: which one wins? Also: engaging is not registering ──
OCF_LAB_TEST(FOCFLabOverlapTest, "D_OverlapLastEnteredWins")
bool FOCFLabOverlapTest::RunTest(const FString& /*Parameters*/)
{
	using namespace OCFLab;
	const FVector PosA(2000, 0, 100);
	const FVector PosB(0, 2000, 100);

	for (EOCFLabModel Model : kModels)
	{
		FOCFGameWorldFixture Fix;
		if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;
		MakePlayerClaim(Fix);
		FSubLevel Sub(Fix.World);
		Sub.Show();
		AOCFLabCameraHost* A = SpawnHost(Fix.World, Sub.Level.Get(), Model, 150, PosA);   // BeginPlay first
		AOCFLabCameraHost* B = SpawnHost(Fix.World, Sub.Level.Get(), Model, 150, PosB);   // BeginPlay second
		Run(Fix, 5);
		const int32 NumResident = Fix.Manager->NumCandidatesForTest();

		// Enter A, then B.
		A->SetWanted(true); Run(Fix, 5);
		B->SetWanted(true); Run(Fix, 60);
		const TCHAR* AThenB = CameraAt(Fix, PosB) ? TEXT("B") : (CameraAt(Fix, PosA) ? TEXT("A") : TEXT("?"));

		A->SetWanted(false); B->SetWanted(false); Run(Fix, 60);

		// Enter B, then A.
		B->SetWanted(true); Run(Fix, 5);
		A->SetWanted(true); Run(Fix, 60);
		const TCHAR* BThenA = CameraAt(Fix, PosA) ? TEXT("A") : (CameraAt(Fix, PosB) ? TEXT("B") : TEXT("?"));

		const FString Tag = FString::Printf(TEXT("[%s] "), ModelName(Model));
		TestEqual(Tag + TEXT("enter A then B"), FString(AThenB), FString(TEXT("B")));
		// PrioritySwitch resolves the tie by registration (BeginPlay) order, whatever the player did.
		TestEqual(Tag + TEXT("enter B then A"), FString(BThenA), FString(IsPriority(Model) ? TEXT("B") : TEXT("A")));
		TestEqual(Tag + TEXT("residency never changed while cameras went in and out"), Fix.Manager->NumCandidatesForTest(), NumResident);
		TestEqual(Tag + TEXT("authored Priority is intact"), A->Claim->Priority, 150);

		Report(TEXT("D_OverlapLastEnteredWins"), Model, TEXT("SamePriority"), FString::Printf(
			TEXT("enterAThenB=%s enterBThenA=%s"), AThenB, BThenA));
	}
	return true;
}

// ── E. Director isolation meets lifecycle registration ──
OCF_LAB_TEST(FOCFLabDirectorTest, "E_DirectorIsolationVsLifecycle")
bool FOCFLabDirectorTest::RunTest(const FString& /*Parameters*/)
{
	using namespace OCFLab;
	const FGameplayTag ModeGameplay = OCFTestUtils::MakeSyntheticTag(TEXT("OCF.Test.Lab.Mode.Gameplay"));
	const FGameplayTag ModeCine = OCFTestUtils::MakeSyntheticTag(TEXT("OCF.Test.Lab.Mode.Cine"));

	for (EOCFLabModel Model : kModels)
	{
		for (int32 bWantedDuringIsolation = 0; bWantedDuringIsolation < 2; ++bWantedDuringIsolation)
		{
			FLogCounter Log;
			FOCFGameWorldFixture Fix;
			if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;
			MakePlayerClaim(Fix);   // untagged: participates under every Director
			UOCFDirectorAsset* CineDirector = MakeDirector(ModeCine, ModeCine);
			UOCFDirectorAsset* GameplayDirector = MakeDirector(ModeGameplay, ModeGameplay);

			// A cutscene Director is running while the level with the zone streams in.
			Fix.Manager->SetActiveDirector(CineDirector);
			Run(Fix, 3);
			FSubLevel Sub(Fix.World);
			Sub.Show();
			AOCFLabCameraHost* Zone = SpawnHost(Fix.World, Sub.Level.Get(), Model, 150, kZonePos);
			if (!TestNotNull(TEXT("zone host"), Zone)) return false;
			Zone->Claim->RequiredDirectorModeTag = ModeGameplay;
			if (bWantedDuringIsolation) Zone->SetWanted(true);
			Run(Fix, 5);
			const EOCFCandidateStatus StatusDuring = Zone->Claim->CandidateStatus;
			const int32 EvalsBefore = Zone->Pose->EvalCount;
			Run(Fix, 5);
			const int32 EvalsUnderIsolation = Zone->Pose->EvalCount - EvalsBefore;
			TestTrue(TEXT("isolated zone never shows under the cutscene Director"), CameraAt(Fix, kPlayerPos));

			// The cutscene ends: the gameplay Director comes back (a SWAP, so restoration goes through the callback).
			Fix.Manager->SetActiveDirector(GameplayDirector);
			Run(Fix, 3);
			Zone->SetWanted(true);   // the player is (still, or now) inside
			Run(Fix, 60);

			const bool bResident = Fix.Manager->HasCandidateForTest(Zone->Claim);
			const bool bOnScreen = CameraAt(Fix, kZonePos);
			const FString Variant = bWantedDuringIsolation ? TEXT("WantedDuringIsolation") : TEXT("IdleDuringIsolation");
			const FString Tag = FString::Printf(TEXT("[%s/%s] "), ModelName(Model), *Variant);
			// Isolation is a notification: it can no longer end a residency, under any model.
			TestTrue(Tag + TEXT("isolation never removes a Claim whose host is alive"), bResident);
			TestTrue(Tag + TEXT("zone camera on screen after the cutscene"), bOnScreen);
			// A Director puts the whole group to sleep: not even a warm standby is evaluated under it.
			TestEqual(Tag + TEXT("no evaluation while the Director excludes the Claim"), EvalsUnderIsolation, 0);

			Report(TEXT("E_DirectorIsolationVsLifecycle"), Model, Variant, FString::Printf(
				TEXT("statusDuringIsolation=%s evalsPer5FramesUnderIsolation=%d residentAfter=%d onScreenAfter=%d ocfWarnings=%d"),
				StatusName(StatusDuring), EvalsUnderIsolation, bResident, bOnScreen, Log.Warnings));
		}
	}

	// Standby models only: the three causes of standby stay independent.
	for (EOCFLabModel Model : kStandbyModels)
	{
		FOCFGameWorldFixture Fix;
		if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;
		MakePlayerClaim(Fix);
		AOCFLabCameraHost* Zone = SpawnHost(Fix.World, nullptr, Model, 150, kZonePos);
		Zone->Claim->RequiredDirectorModeTag = ModeGameplay;
		Zone->SetWanted(true);
		Run(Fix, 60);
		const FString Tag = FString::Printf(TEXT("[%s] "), ModelName(Model));
		TestTrue(Tag + TEXT("zone on screen before the Director"), CameraAt(Fix, kZonePos));
		const int64 OrderBeforeDirector = Zone->Claim->ActivationOrder;

		// (1) Pure Director round trip: standby and back, WITHOUT a fresh ActivationOrder.
		Fix.Manager->SetActiveDirector(MakeDirector(ModeCine, ModeCine));
		Run(Fix, 40);
		TestEqual(Tag + TEXT("engaged zone is on standby under the Director"), Zone->Claim->CandidateStatus, EOCFCandidateStatus::Standby);
		Fix.Manager->SetActiveDirector(nullptr);
		TestEqual(Tag + TEXT("removing the Director re-engages it at the setter"), Zone->Claim->CandidateStatus, EOCFCandidateStatus::Candidate);
		Run(Fix, 60);
		TestTrue(Tag + TEXT("zone back on screen after the Director"), CameraAt(Fix, kZonePos));
		TestEqual(Tag + TEXT("a Director round trip does not restamp ActivationOrder"), Zone->Claim->ActivationOrder, OrderBeforeDirector);

		// (2) Stood down WHILE the Director excludes it: removing the Director must not engage it.
		Fix.Manager->SetActiveDirector(MakeDirector(ModeCine, ModeCine));
		Run(Fix, 3);
		Zone->SetWanted(false);
		Run(Fix, 3);
		Fix.Manager->SetActiveDirector(nullptr);
		TestEqual(Tag + TEXT("a stood-down Claim stays on standby when the Director goes"), Zone->Claim->CandidateStatus, EOCFCandidateStatus::Standby);
		const int32 ResetsBefore = Zone->Pose->ResetCount;
		const int32 EvalsBefore = Zone->Pose->EvalCount;
		Run(Fix, 60);
		TestEqual(Tag + TEXT("still on standby a second later"), Zone->Claim->CandidateStatus, EOCFCandidateStatus::Standby);
		TestTrue(Tag + TEXT("and the player keeps the frame"), CameraAt(Fix, kPlayerPos));
		const int32 EvalsAfterDirector = Zone->Pose->EvalCount - EvalsBefore;
		// Warm standby resumes evaluating once nothing excludes it — from a RESET member, because it had a gap.
		TestEqual(Tag + TEXT("evaluations in the 60 frames after the Director left"), EvalsAfterDirector, IsCold(Model) ? 0 : 60);
		TestEqual(Tag + TEXT("member resets when warm evaluation resumes after the gap"),
			Zone->Pose->ResetCount - ResetsBefore, IsCold(Model) ? 0 : 1);

		// (3) Engaging after a gameplay stand-down DOES restamp.
		Zone->SetWanted(true);
		Run(Fix, 60);
		TestTrue(Tag + TEXT("engage after stand-down stamps a fresh ActivationOrder"), Zone->Claim->ActivationOrder > OrderBeforeDirector);
		TestTrue(Tag + TEXT("zone on screen again"), CameraAt(Fix, kZonePos));
	}
	return true;
}

// ── F. Re-engaging a camera whose member has damping state: warm or reset — never stale ──
OCF_LAB_TEST(FOCFLabWakeStateTest, "F_EngageWarmOrReset")
bool FOCFLabWakeStateTest::RunTest(const FString& /*Parameters*/)
{
	using namespace OCFLab;
	for (EOCFLabModel Model : kModels)
	{
		FOCFGameWorldFixture Fix;
		if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;
		MakePlayerClaim(Fix);
		AOCFTestMovingActor* Target = Fix.World->SpawnActor<AOCFTestMovingActor>(FVector(3000, 0, 0), FRotator::ZeroRotator);
		Target->Velocity = FVector(600, 0, 0);
		AOCFLabCameraHost* Follow = SpawnHost(Fix.World, nullptr, Model, 150, FVector::ZeroVector);
		Follow->Pose->Host = Target;
		Follow->Pose->Offset = FVector(0, 0, 300);
		Follow->Pose->LagSpeed = 4.f;

		Follow->SetWanted(true);  Run(Fix, 60);     // acquires damping state
		Follow->SetWanted(false);
		const int32 EvalsAtIdle = Follow->Pose->EvalCount;
		const int32 ResetsAtIdle = Follow->Pose->ResetCount;
		Run(Fix, 180);                              // 3 s idle: the target travels 1800 units
		const int32 IdleEvals = Follow->Pose->EvalCount - EvalsAtIdle;

		Follow->SetWanted(true);
		FOCFContinuityMeter Meter(40000.f);   // the follow camera is far away: only a gross snap counts here
		Meter.Sample(Fix, kDT);
		Fix.Tick(kDT);
		Meter.Sample(Fix, kDT);
		const double LagAtEngage = FVector::Dist(Follow->Pose->Smoothed, Follow->Pose->IdealPosition());
		const bool bCutAtEngage = Fix.Manager->bGameCameraCutThisFrame;
		Run(Fix, 60, &Meter);
		const int32 ResetsOnEngage = Follow->Pose->ResetCount - ResetsAtIdle;

		const FString Tag = FString::Printf(TEXT("[%s] "), ModelName(Model));
		if (KeepsIdleWarm(Model))
		{
			TestTrue(Tag + TEXT("kept warm: engages at its steady-state lag"), LagAtEngage > 50.0 && LagAtEngage < 250.0);
			TestTrue(Tag + TEXT("warmth is paid for every idle frame"), IdleEvals >= 170);
			TestEqual(Tag + TEXT("warm engage does not reset"), ResetsOnEngage, 0);
		}
		else
		{
			TestTrue(Tag + TEXT("cold: engages on its ideal pose (reset), never on stale damping state"), LagAtEngage < 50.0);
			TestTrue(Tag + TEXT("cold: evaluated only while it was still feeding the blend-out"), IdleEvals < 40);
			TestEqual(Tag + TEXT("cold engage resets exactly once"), ResetsOnEngage, 1);
		}
		TestEqual(Tag + TEXT("blending in is not flagged as a camera cut"), bCutAtEngage, false);
		TestEqual(Tag + TEXT("no gross snap while blending in"), Meter.Violations, 0);

		Report(TEXT("F_EngageWarmOrReset"), Model, TEXT("3sIdle"), FString::Printf(
			TEXT("idleEvals=%d lagAtEngage=%.0f cutAtEngage=%d resetsOnEngage=%d"),
			IdleEvals, LagAtEngage, bCutAtEngage, ResetsOnEngage));
	}
	return true;
}

// ── G. Standing down while on screen: the outgoing side of the blend must stay LIVE; re-engaging mid-blend ──
OCF_LAB_TEST(FOCFLabBlendOutTest, "G_BlendOutStaysLive")
bool FOCFLabBlendOutTest::RunTest(const FString& /*Parameters*/)
{
	using namespace OCFLab;
	for (EOCFLabModel Model : kModels)
	{
		FLogCounter Log;
		FOCFGameWorldFixture Fix;
		if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;
		MakePlayerClaim(Fix);
		AOCFTestMovingActor* Target = Fix.World->SpawnActor<AOCFTestMovingActor>(FVector(3000, 0, 0), FRotator::ZeroRotator);
		Target->Velocity = FVector(0, 600, 0);
		AOCFLabCameraHost* Follow = SpawnHost(Fix.World, nullptr, Model, 150, FVector::ZeroVector);
		Follow->Pose->Host = Target;

		Follow->SetWanted(true); Run(Fix, 60);
		const FString Tag = FString::Printf(TEXT("[%s] "), ModelName(Model));

		// Leave: 0.5 s blend back to the player.
		Follow->SetWanted(false);
		int32 Before = Follow->Pose->EvalCount;
		Run(Fix, 1);
		const bool bLiveSource = Fix.Manager->ReadActiveBlendSession().bActive
			&& Fix.Manager->ReadActiveBlendSession().SourceClaimRef.Get() == Follow->Claim;
		Run(Fix, 19);
		const int32 EvalsDuringBlendOut = Follow->Pose->EvalCount - Before;
		TestTrue(Tag + TEXT("the outgoing camera is the blend's LIVE source"), bLiveSource);
		TestEqual(Tag + TEXT("and keeps evaluating every frame of the blend-out"), EvalsDuringBlendOut, 20);

		Run(Fix, 40);   // blend finished long ago
		Before = Follow->Pose->EvalCount;
		Run(Fix, 20);
		const int32 EvalsAfterBlendOut = Follow->Pose->EvalCount - Before;
		TestEqual(Tag + TEXT("evaluations per 20 frames once it is off screen"), EvalsAfterBlendOut, KeepsIdleWarm(Model) ? 20 : 0);
		if (!IsPriority(Model))
		{
			TestEqual(Tag + TEXT("stood-down Claim is on standby"), Follow->Claim->CandidateStatus, EOCFCandidateStatus::Standby);
		}

		// Enter, leave, and re-enter 5 frames into the blend-out: the camera never left the picture, so it must
		// come back without a reset and without a declared cut.
		Follow->SetWanted(true); Run(Fix, 60);
		const int32 ResetsBefore = Follow->Pose->ResetCount;
		FOCFContinuityMeter Meter(kMaxSpeed);
		Meter.Sample(Fix, kDT);
		Follow->SetWanted(false); Run(Fix, 5, &Meter);
		Follow->SetWanted(true);  Run(Fix, 60, &Meter);
		TestTrue(Tag + TEXT("re-entered camera is back on screen"), CameraAt(Fix, Follow->Pose->IdealPosition()));
		TestEqual(Tag + TEXT("re-entry mid-blend did not reset the member"), Follow->Pose->ResetCount, ResetsBefore);
		TestEqual(Tag + TEXT("re-entry mid-blend declared no cut"), Meter.DeclaredCutFrames, 0);
		TestEqual(Tag + TEXT("re-entry mid-blend had no undeclared snap"), Meter.Violations, 0);
		TestEqual(Tag + TEXT("OCF logged no Error"), Log.Errors, 0);

		Report(TEXT("G_BlendOutStaysLive"), Model, TEXT("LeaveThenReenter"), FString::Printf(
			TEXT("liveSource=%d evalsDuringBlendOut=%d evalsPer20FramesOffScreen=%d reentryCuts=%d reentryViolations=%d ocfWarnings=%d"),
			bLiveSource, EvalsDuringBlendOut, EvalsAfterBlendOut, Meter.DeclaredCutFrames, Meter.Violations, Log.Warnings));
	}
	return true;
}

// ── H. Map teardown with Claims in every state, then a fresh map ──
OCF_LAB_TEST(FOCFLabLoadMapTest, "H_LoadMapTeardownAndFreshWorld")
bool FOCFLabLoadMapTest::RunTest(const FString& /*Parameters*/)
{
	using namespace OCFLab;
	const FGameplayTag ModeGameplay = OCFTestUtils::MakeSyntheticTag(TEXT("OCF.Test.Lab.Mode.Gameplay"));
	const FGameplayTag ModeCine = OCFTestUtils::MakeSyntheticTag(TEXT("OCF.Test.Lab.Mode.Cine"));

	for (EOCFLabModel Model : kModels)
	{
		FLogCounter Log;
		TWeakObjectPtr<UOCFCameraClaim> OldIdle, OldLeaving, OldIsolated;
		{
			FOCFGameWorldFixture Fix;
			if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;
			MakePlayerClaim(Fix);
			FSubLevel Sub(Fix.World);
			Sub.Show();
			AOCFLabCameraHost* Idle = SpawnHost(Fix.World, Sub.Level.Get(), Model, 150, kZonePos);
			AOCFLabCameraHost* Leaving = SpawnHost(Fix.World, nullptr, Model, 160, kZonePos + FVector(0, 500, 0));
			AOCFLabCameraHost* Isolated = SpawnHost(Fix.World, nullptr, Model, 140, kZonePos + FVector(0, 900, 0));
			Isolated->Claim->RequiredDirectorModeTag = ModeGameplay;
			Isolated->SetWanted(true);
			Leaving->SetWanted(true);
			Run(Fix, 60);

			Fix.Manager->SetActiveDirector(MakeDirector(ModeCine, ModeCine));   // Isolated → Director standby
			Leaving->SetWanted(false);                                          // Leaving → mid blend-out (live source)
			Run(Fix, 5);

			OldIdle = Idle->Claim; OldLeaving = Leaving->Claim; OldIsolated = Isolated->Claim;
			Report(TEXT("H_LoadMapTeardown"), Model, TEXT("StatesAtTeardown"), FString::Printf(
				TEXT("idle=%s leaving=%s isolated=%s blending=%d"),
				StatusName(Idle->Claim->CandidateStatus), StatusName(Leaving->Claim->CandidateStatus),
				StatusName(Isolated->Claim->CandidateStatus), Fix.Manager->ReadActiveBlendSession().bActive));
			// Scope exit: sublevel hidden, then the world's EndPlay / GameInstance shutdown / world destruction.
		}
		const FString Tag = FString::Printf(TEXT("[%s] "), ModelName(Model));
		TestEqual(Tag + TEXT("teardown logged no OCF Error"), Log.Errors, 0);
		TestFalse(Tag + TEXT("old world's Claims are gone after teardown"),
			OldIdle.IsValid() || OldLeaving.IsValid() || OldIsolated.IsValid());

		// The next map.
		FOCFGameWorldFixture Fresh;
		if (!TestTrue(TEXT("fresh fixture ready"), Fresh.IsReady())) return false;
		TestEqual(Tag + TEXT("fresh Manager starts with an empty Candidate set"), Fresh.Manager->NumCandidatesForTest(), 0);
		MakePlayerClaim(Fresh);
		AOCFLabCameraHost* Zone = SpawnHost(Fresh.World, nullptr, Model, 150, kZonePos);
		Run(Fresh, 5);
		TestTrue(Tag + TEXT("fresh world: player camera"), CameraAt(Fresh, kPlayerPos));
		Zone->SetWanted(true);
		Run(Fresh, 60);
		TestTrue(Tag + TEXT("fresh world: zone camera when wanted"), CameraAt(Fresh, kZonePos));

		Report(TEXT("H_LoadMapTeardown"), Model, TEXT("AfterTeardown"), FString::Printf(
			TEXT("ocfErrors=%d ocfWarnings=%d"), Log.Errors, Log.Warnings));
	}
	return true;
}

// ── I. Possession as a stand-down: two pawns, same authored Priority, a BLENDED handover ──
OCF_LAB_TEST(FOCFLabPossessionTest, "I_PossessionHandover")
bool FOCFLabPossessionTest::RunTest(const FString& /*Parameters*/)
{
	using namespace OCFLab;
	for (EOCFLabModel Model : kStandbyModels)
	{
		FLogCounter Log;
		FOCFGameWorldFixture Fix;
		if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;
		APawn* PawnA = Fix.Pawn;
		APawn* PawnB = Fix.World->SpawnActor<AOCFTestPawn>(FVector(1000, 0, 0), FRotator::ZeroRotator);
		const FVector PosA(0, 0, 500), PosB(1000, 0, 500);

		auto MakeClaim = [&Fix, Model](APawn* Host, const FVector& CameraPos)
		{
			UOCFThirdPersonClaim* Claim = NewObject<UOCFThirdPersonClaim>(Host);
			Claim->Priority = 100;                               // the SAME authored value on both pawns
			Claim->bStandDownUnlessLocallyPossessed = true;
			Claim->StandbyMode = IsCold(Model) ? EOCFStandbyMode::Cold : EOCFStandbyMode::Warm;
			Claim->MemberShotClass = UOCFLabThirdPersonShot::StaticClass();
			Claim->BlendPolicy.BlendDuration = 0.5f;
			Claim->RegisterComponent();
			Claim->RegisterWithManager(Fix.Manager);             // lifecycle registration, regardless of possession
			CastChecked<UOCFLabPoseSolver>(Claim->EnsureMemberInstance()->PoseSolver)->FixedPosition = CameraPos;
			return Claim;
		};
		auto PoseOf = [](UOCFThirdPersonClaim* Claim) { return CastChecked<UOCFLabPoseSolver>(Claim->EnsureMemberInstance()->PoseSolver); };

		UOCFThirdPersonClaim* A = MakeClaim(PawnA, PosA);
		UOCFThirdPersonClaim* B = MakeClaim(PawnB, PosB);
		Run(Fix, 3);
		const FString Tag = FString::Printf(TEXT("[%s] "), ModelName(Model));
		TestEqual(Tag + TEXT("possessed pawn's Claim is engaged"), A->CandidateStatus, EOCFCandidateStatus::Candidate);
		TestEqual(Tag + TEXT("unpossessed pawn's Claim is on standby"), B->CandidateStatus, EOCFCandidateStatus::Standby);
		TestTrue(Tag + TEXT("camera on the possessed pawn"), CameraAt(Fix, PosA));

		// The handover (getting into the car): blended, and the released pawn's camera must keep feeding it.
		Fix.PC->Possess(PawnB);
		int32 Before = PoseOf(A)->EvalCount;
		Run(Fix, 1);
		const bool bLiveSource = Fix.Manager->ReadActiveBlendSession().bActive
			&& Fix.Manager->ReadActiveBlendSession().SourceClaimRef.Get() == A;
		Run(Fix, 19);
		const int32 SourceEvalsDuringHandover = PoseOf(A)->EvalCount - Before;
		TestTrue(Tag + TEXT("the released pawn's camera is the handover blend's LIVE source"), bLiveSource);
		TestEqual(Tag + TEXT("and is evaluated on every frame of the handover"), SourceEvalsDuringHandover, 20);

		Run(Fix, 40);
		TestEqual(Tag + TEXT("after the handover the new pawn's Claim is engaged"), B->CandidateStatus, EOCFCandidateStatus::Candidate);
		TestEqual(Tag + TEXT("and the released pawn's Claim is on standby"), A->CandidateStatus, EOCFCandidateStatus::Standby);
		TestTrue(Tag + TEXT("camera on the newly possessed pawn"), CameraAt(Fix, PosB));
		Before = PoseOf(A)->EvalCount;
		Run(Fix, 20);
		const int32 ReleasedEvals = PoseOf(A)->EvalCount - Before;
		TestEqual(Tag + TEXT("released pawn's camera evaluations per 20 frames"), ReleasedEvals, IsCold(Model) ? 0 : 20);
		TestEqual(Tag + TEXT("authored Priority untouched (A)"), A->Priority, 100);
		TestEqual(Tag + TEXT("authored Priority untouched (B)"), B->Priority, 100);
		TestTrue(Tag + TEXT("both Claims stayed resident"), Fix.Manager->HasCandidateForTest(A) && Fix.Manager->HasCandidateForTest(B));

		// Nobody possessed (the player controller lets go): no parked pawn's camera takes over.
		Fix.PC->UnPossess();
		Run(Fix, 30);
		TestEqual(Tag + TEXT("unpossessed: B on standby"), B->CandidateStatus, EOCFCandidateStatus::Standby);
		TestTrue(Tag + TEXT("unpossessed: the last picture is held"), CameraAt(Fix, PosB));
		TestEqual(Tag + TEXT("OCF logged no Error"), Log.Errors, 0);

		Report(TEXT("I_PossessionHandover"), Model, TEXT("TwoPawns"), FString::Printf(
			TEXT("liveSourceDuringHandover=%d sourceEvalsIn20Frames=%d releasedEvalsPer20Frames=%d ocfWarnings=%d"),
			bLiveSource, SourceEvalsDuringHandover, ReleasedEvals, Log.Warnings));
	}
	return true;
}

// ── K. A registered Claim whose data is not there (yet / any more): always cold, never noisy ──
OCF_LAB_TEST(FOCFLabDataReadinessTest, "K_RegisteredWithoutData")
bool FOCFLabDataReadinessTest::RunTest(const FString& /*Parameters*/)
{
	using namespace OCFLab;
	for (EOCFLabModel Model : kStandbyModels)
	{
		FLogCounter Log;
		FOCFGameWorldFixture Fix;
		if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;
		MakePlayerClaim(Fix);
		const FString Tag = FString::Printf(TEXT("[%s] "), ModelName(Model));

		AActor* Host = Fix.World->SpawnActor<AActor>();
		UOCFTestBestWatchClaimProxy* Watch = NewObject<UOCFTestBestWatchClaimProxy>(Host);
		TArray<UOCFLabPoseSolver*> AnglePoses;
		for (int32 i = 0; i < 3; ++i)
		{
			Watch->AngleAnchors.Add(Fix.World->SpawnActor<AActor>());
			UOCFTestShot* Angle = NewObject<UOCFTestShot>(Watch);
			UOCFLabPoseSolver* Pose = NewObject<UOCFLabPoseSolver>(Angle);
			Pose->bRequireHost = true;                      // like a Watch solver: no subject, no solve
			Pose->Offset = FVector(0, 300.f * (i + 1), 200);
			Angle->PoseSolver = Pose;
			Watch->PrefabAngles.Add(Angle);
			AnglePoses.Add(Pose);
		}
		Watch->Priority = 150;
		Watch->DistanceWeight = 0.f;
		Watch->BlendPolicy.bHardCut = true;
		Watch->StandbyMode = IsCold(Model) ? EOCFStandbyMode::Cold : EOCFStandbyMode::Warm;
		Watch->RegisterComponent();
		Watch->RegisterWithManager(Fix.Manager);

		auto TotalEvals = [&AnglePoses]() { int32 Sum = 0; for (UOCFLabPoseSolver* P : AnglePoses) Sum += P->EvalCount; return Sum; };

		// 1) Registered with the level, subject not there yet (frame 0 of a map; subject in a level still loading).
		//    Warm cannot help here: there is nothing to evaluate with.
		Run(Fix, 60);
		TestEqual(Tag + TEXT("no subject: on standby, not failing"), Watch->CandidateStatus, EOCFCandidateStatus::Standby);
		TestEqual(Tag + TEXT("no subject: nothing evaluated, whatever the StandbyMode"), TotalEvals(), 0);
		TestEqual(Tag + TEXT("no subject: OCF logged nothing"), Log.Warnings + Log.Errors, 0);

		// 2) The subject arrives with a streamed level.
		FSubLevel Sub(Fix.World);
		Sub.Show();
		FActorSpawnParameters Params;
		Params.OverrideLevel = Sub.Level.Get();
		AActor* Subject = Fix.World->SpawnActor<AOCFTestMovingActor>(FVector(4000, 0, 0), FRotator::ZeroRotator, Params);
		Watch->WatchedSubject = Subject;
		for (UOCFLabPoseSolver* P : AnglePoses) P->Host = Subject;
		Run(Fix, 5);
		TestEqual(Tag + TEXT("subject present: engaged"), Watch->CandidateStatus, EOCFCandidateStatus::Candidate);
		TestFalse(Tag + TEXT("subject present: the watch camera has the frame"), CameraAt(Fix, kPlayerPos));

		// 3) The subject's level is hidden: the actor object still exists (IsValid), it is just not in the world.
		//    The Watch Claim is the Winner at this moment, and its reason to exist just went away.
		const int32 EvalsBeforeHide = TotalEvals();
		Sub.Hide();
		Run(Fix, 60);
		const bool bSubjectStillValid = IsValid(Subject);
		const EOCFCandidateStatus StatusHiddenSubject = Watch->CandidateStatus;
		const bool bStillWatchingHiddenSubject = !CameraAt(Fix, kPlayerPos);
		const int32 EvalsAfterSubjectLeft = TotalEvals() - EvalsBeforeHide;
		TestTrue(Tag + TEXT("hidden subject: the actor object is still IsValid"), bSubjectStillValid);
		TestEqual(Tag + TEXT("hidden subject: the Claim goes on standby"), StatusHiddenSubject, EOCFCandidateStatus::Standby);
		TestFalse(Tag + TEXT("hidden subject: the camera does not keep watching an actor that left the world"), bStillWatchingHiddenSubject);
		TestEqual(Tag + TEXT("hidden subject: a Claim without data is neither drained nor kept warm"), EvalsAfterSubjectLeft, 0);

		// 4) The subject comes back with its level, then gameplay clears the reference while the Claim is the Winner.
		Sub.Show();
		Run(Fix, 5);
		TestEqual(Tag + TEXT("subject back: engaged again"), Watch->CandidateStatus, EOCFCandidateStatus::Candidate);
		Watch->WatchedSubject = nullptr;
		Run(Fix, 60);
		TestEqual(Tag + TEXT("subject cleared: on standby again"), Watch->CandidateStatus, EOCFCandidateStatus::Standby);
		TestTrue(Tag + TEXT("subject cleared: player camera"), CameraAt(Fix, kPlayerPos));
		TestEqual(Tag + TEXT("OCF logged no Error"), Log.Errors, 0);
		TestEqual(Tag + TEXT("OCF logged no Warning in the whole scenario"), Log.Warnings, 0);

		Report(TEXT("K_RegisteredWithoutData"), Model, TEXT("BestWatch"), FString::Printf(
			TEXT("subjectValidAfterLevelHidden=%d statusWithHiddenSubject=%s stillWatchingHiddenSubject=%d evalsAfterSubjectLeft=%d ocfWarningsTotal=%d"),
			bSubjectStillValid, StatusName(StatusHiddenSubject), bStillWatchingHiddenSubject, EvalsAfterSubjectLeft, Log.Warnings));
	}
	return true;
}

// ── L. The only camera stands down and nobody else is engaged; then it engages again ──
OCF_LAB_TEST(FOCFLabNobodyEngagedTest, "L_OnlyCameraStandsDown")
bool FOCFLabNobodyEngagedTest::RunTest(const FString& /*Parameters*/)
{
	using namespace OCFLab;
	for (EOCFLabModel Model : kStandbyModels)
	{
		FLogCounter Log;
		FOCFGameWorldFixture Fix;
		if (!TestTrue(TEXT("fixture ready"), Fix.IsReady())) return false;
		AOCFTestMovingActor* Target = Fix.World->SpawnActor<AOCFTestMovingActor>(FVector(1000, 0, 0), FRotator::ZeroRotator);
		Target->Velocity = FVector(0, 600, 0);
		AOCFLabCameraHost* Follow = SpawnHost(Fix.World, nullptr, Model, 150, FVector::ZeroVector);
		Follow->Pose->Host = Target;
		Follow->Pose->LagSpeed = 4.f;
		const FString Tag = FString::Printf(TEXT("[%s] "), ModelName(Model));

		Follow->SetWanted(true);
		Run(Fix, 60);
		TestEqual(Tag + TEXT("the only camera is engaged"), Follow->Claim->CandidateStatus, EOCFCandidateStatus::Candidate);

		// Stand down with no successor: the picture must hold still.
		Follow->SetWanted(false);
		Run(Fix, 2);
		const FVector HeldAt = Fix.Manager->GetCameraLocation();
		const int32 EvalsBefore = Follow->Pose->EvalCount;
		const int32 ResetsBefore = Follow->Pose->ResetCount;
		Run(Fix, 60);
		const int32 EvalsWhileHeld = Follow->Pose->EvalCount - EvalsBefore;
		TestTrue(Tag + TEXT("nobody engaged: the last picture is held (the target keeps moving, the camera does not)"),
			Fix.Manager->GetCameraLocation().Equals(HeldAt, kTol));
		TestEqual(Tag + TEXT("evaluations while the picture is held (60 frames)"), EvalsWhileHeld, IsCold(Model) ? 0 : 60);

		// Engage again: a transition from the held picture, no undeclared snap; warm continues, cold resets.
		FOCFContinuityMeter Meter(kMaxSpeed);
		Meter.Sample(Fix, kDT);
		Follow->SetWanted(true);
		Run(Fix, 90, &Meter);
		const double LagAfter = FVector::Dist(Fix.Manager->GetCameraLocation(), Follow->Pose->IdealPosition());
		TestTrue(Tag + TEXT("re-engaged camera is following again"), LagAfter < 250.0);
		TestEqual(Tag + TEXT("no undeclared snap on the way back"), Meter.Violations, 0);
		TestEqual(Tag + TEXT("member resets on re-engage"), Follow->Pose->ResetCount - ResetsBefore, IsCold(Model) ? 1 : 0);
		TestEqual(Tag + TEXT("OCF logged no Error"), Log.Errors, 0);

		Report(TEXT("L_OnlyCameraStandsDown"), Model, TEXT("NoSuccessor"), FString::Printf(
			TEXT("evalsWhileHeld=%d declaredCutsOnReturn=%d violationsOnReturn=%d maxSpeedOnReturn=%.0f ocfWarnings=%d"),
			EvalsWhileHeld, Meter.DeclaredCutFrames, Meter.Violations, Meter.MaxObservedSpeed, Log.Warnings));
	}
	return true;
}

#undef OCF_LAB_TEST

#endif // WITH_DEV_AUTOMATION_TESTS
