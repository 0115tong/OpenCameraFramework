// Copyright OpenCameraFramework Contributors. All Rights Reserved.

#include "OCFEditorModule.h"
#include "OCFClaimDetailsCustomization.h"
#include "OCFShotDetailsCustomization.h"
#include "Validation/OCFExtensionValidationRegistry.h"
#include "Core/OCFCameraClaim.h"
#include "Core/OCFShot.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"

#define LOCTEXT_NAMESPACE "FOCFEditorModule"

void FOCFEditorModule::StartupModule()
{
	FPropertyEditorModule& PEM = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
	PEM.RegisterCustomClassLayout(
		UOCFShot::StaticClass()->GetFName(),
		FOnGetDetailCustomizationInstance::CreateStatic(&FOCFShotDetailsCustomization::MakeInstance));
	PEM.RegisterCustomClassLayout(
		UOCFCameraClaim::StaticClass()->GetFName(),
		FOnGetDetailCustomizationInstance::CreateStatic(&FOCFClaimDetailsCustomization::MakeInstance));
	PEM.NotifyCustomizationModuleChanged();

	// Register framework-provided per-class Extension validation rules (L3 save-time validation).
	// Downstream modules may register rules for their own Extension subclasses.
	FOCFExtensionValidationRegistry::Get().RegisterBuiltins();
}

void FOCFEditorModule::ShutdownModule()
{
	if (FModuleManager::Get().IsModuleLoaded("PropertyEditor"))
	{
		FPropertyEditorModule& PEM = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");
		PEM.UnregisterCustomClassLayout(UOCFCameraClaim::StaticClass()->GetFName());
		PEM.UnregisterCustomClassLayout(UOCFShot::StaticClass()->GetFName());
		PEM.NotifyCustomizationModuleChanged();
	}
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FOCFEditorModule, OCFEditor)
