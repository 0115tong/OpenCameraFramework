// Copyright OpenCameraFramework Contributors. All Rights Reserved.

using UnrealBuildTool;

// Runtime automation test module: white-box logic tests plus real game-world
// fixtures. Type "Runtime" so it loads in -game (uncooked and Development
// cooked) — real-workload coverage must not require the editor. Two exclusion
// layers, because one cannot cover everything: the TEST BODIES are gated by
// WITH_DEV_AUTOMATION_TESTS (0 in Test/Shipping), while the FIXTURE UCLASSes
// (reflected types cannot sit behind that macro) compile unconditionally and
// are kept out of Test/Shipping by the .uplugin TargetConfigurationDenyList.
// Editor-dependent validation tests live in OCFEditorTests; this module must
// never depend on editor modules.
public class OCFRuntimeTests : ModuleRules
{
	public OCFRuntimeTests(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		// Each test file keeps its fixtures (kDT, kTol, spawn helpers) in its own anonymous namespace.
		// Unity builds would merge files into one translation unit and make those names collide, and the
		// grouping differs per host project — compile every test file on its own.
		bUseUnity = false;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			// Public: OCFSyntheticTags.h (shared with OCFEditorTests) uses FGameplayTag.
			"GameplayTags",
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"OCFRuntime",
		});
	}
}
