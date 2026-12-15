// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "OCFRuntimeModule.h"

#if !UE_BUILD_SHIPPING
#include "GameFramework/HUD.h"
#include "GameFramework/PlayerController.h"
#include "DisplayDebugHelpers.h"
#include "Manager/OCFManager.h"
#endif

DEFINE_LOG_CATEGORY(LogOpenCamera);

#define LOCTEXT_NAMESPACE "FOCFRuntimeModule"

void FOCFRuntimeModule::StartupModule()
{
	UE_LOG(LogOpenCamera, Log, TEXT("OCFRuntime module started."));
#if !UE_BUILD_SHIPPING
	ShowDebugHandle = AHUD::OnShowDebugInfo.AddStatic(&FOCFRuntimeModule::OnShowDebugInfo);
#endif
}

void FOCFRuntimeModule::ShutdownModule()
{
#if !UE_BUILD_SHIPPING
	if (ShowDebugHandle.IsValid())
	{
		AHUD::OnShowDebugInfo.Remove(ShowDebugHandle);
		ShowDebugHandle.Reset();
	}
#endif
	UE_LOG(LogOpenCamera, Log, TEXT("OCFRuntime module shutdown."));
}

#if !UE_BUILD_SHIPPING
void FOCFRuntimeModule::OnShowDebugInfo(AHUD* HUD, UCanvas* Canvas, const FDebugDisplayInfo& DisplayInfo, float& YL, float& YPos)
{
	// `showdebug OCF` adds the FName "OCF" to the HUD's DebugDisplay array — no keyword pre-registration needed.
	if (!DisplayInfo.IsDisplayOn(FName(TEXT("OCF")))) return;
	if (!HUD || !HUD->PlayerOwner) return;

	if (AOCFManager* Mgr = Cast<AOCFManager>(HUD->PlayerOwner->PlayerCameraManager))
	{
		Mgr->DrawOCFDebug(Canvas, DisplayInfo, YL, YPos);
	}
}
#endif

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FOCFRuntimeModule, OCFRuntime)
