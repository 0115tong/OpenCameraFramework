// Copyright OpenCameraFramework Contributors. All Rights Reserved.

using UnrealBuildTool;

// Editor-only automation test module: covers the OCFEditor validation chain
// (GatherShotIssues, the L3 asset validators). Kept separate from
// OCFRuntimeTests so the runtime test module stays loadable in -game without
// OCFEditor/DataValidation.
public class OCFEditorTests : ModuleRules
{
	public OCFEditorTests(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		// Same reason as OCFRuntimeTests: per-file anonymous-namespace fixtures must not share a unity TU.
		bUseUnity = false;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"OCFRuntime",
			"OCFEditor",
			// Shared test utilities (OCFSyntheticTags.h).
			"OCFRuntimeTests",
			"DataValidation",
			"GameplayTags",
		});
	}
}
