// Copyright OpenCameraFramework Contributors. All Rights Reserved.

using UnrealBuildTool;

public class OCFRuntime : ModuleRules
{
	public OCFRuntime(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"GameplayTags",
			// UOCFRuntimeSettings (view-bound PostProcess allowlist widening) is a UDeveloperSettings.
			"DeveloperSettings",
		});
	}
}
