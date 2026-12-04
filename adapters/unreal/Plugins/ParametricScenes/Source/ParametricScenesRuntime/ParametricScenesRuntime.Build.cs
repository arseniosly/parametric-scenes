using UnrealBuildTool;

// Build rules of the runtime module. Edit PublicDependencyModuleNames to add engine modules.
public class ParametricScenesRuntime : ModuleRules
{
	// Sets up dependencies. Manually changeable: the module list below.
	public ParametricScenesRuntime(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core", "CoreUObject", "Engine", "InputCore", "EnhancedInput", "UMG", "Slate", "SlateCore", "Json", "Projects", "CinematicCamera"
		});
	}
}
