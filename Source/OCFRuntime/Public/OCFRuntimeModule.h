// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleManager.h"

class AHUD;
class UCanvas;
class FDebugDisplayInfo;

DECLARE_LOG_CATEGORY_EXTERN(LogOpenCamera, Log, All);

class FOCFRuntimeModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

#if !UE_BUILD_SHIPPING
private:
	// `showdebug OCF` entry: AHUD::OnShowDebugInfo broadcasts to here regardless of
	// the active camera manager's DisplayDebug path.
	static void OnShowDebugInfo(AHUD* HUD, UCanvas* Canvas, const FDebugDisplayInfo& DisplayInfo, float& YL, float& YPos);
	FDelegateHandle ShowDebugHandle;
#endif
};
