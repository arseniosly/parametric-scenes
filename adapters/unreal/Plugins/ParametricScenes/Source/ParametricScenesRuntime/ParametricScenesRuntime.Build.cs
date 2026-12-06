using UnrealBuildTool;

// Build rules of the runtime module. Edit the module lists to add engine modules.
public class ParametricScenesRuntime : ModuleRules
{
	// Sets up dependencies. Manually changeable: the module lists below.
	public ParametricScenesRuntime(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core", "CoreUObject", "Engine", "InputCore", "EnhancedInput", "UMG", "Slate", "SlateCore", "CinematicCamera",
			"Niagara" // T13: the rain / splash components of APSStormActor (Public/Weather/PSStorm.h)
		});

		// Json + Projects are used only by the tests (PSTestUtil.cpp finds and parses test/expected.json through the plugin manager); no public header of the
		// runtime needs them except Public/Tests/PSTestUtil.h, whose users (the editor module) list Json themselves.
		// RenderCore + RHI: only the perf run of the preview (ps.Preview perf, PSViewController.cpp) reads the engine thread times GRenderThreadTime / RHIGetGPUFrameCycles.
		PrivateDependencyModuleNames.AddRange(new string[] { "Json", "Projects", "RenderCore", "RHI" });
	}
}
