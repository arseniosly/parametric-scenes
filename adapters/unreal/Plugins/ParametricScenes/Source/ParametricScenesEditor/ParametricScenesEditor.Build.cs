using UnrealBuildTool;

// Build rules of the editor-only module (Bake command will live here).
public class ParametricScenesEditor : ModuleRules
{
	// Sets up dependencies. Manually changeable: the module list below.
	public ParametricScenesEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core", "CoreUObject", "Engine", "InputCore", "EnhancedInput", "UMG", "Slate", "SlateCore",
			"UnrealEd", "ParametricScenesRuntime"
		});
	}
}
