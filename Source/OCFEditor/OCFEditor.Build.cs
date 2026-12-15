// Copyright OpenCameraFramework Contributors. All Rights Reserved.

using UnrealBuildTool;

public class OCFEditor : ModuleRules
{
	public OCFEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			// UEditorValidatorBase appears as a base class in our public validator
			// headers, so DataValidation must be a public dependency.
			"DataValidation",
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"UnrealEd",
			"OCFRuntime",
			"PropertyEditor",
			"ClassViewer",
			"Slate",
			"SlateCore",
			"InputCore",
		});
	}
}
