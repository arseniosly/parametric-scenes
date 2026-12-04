using UnrealBuildTool;

// Build rules of the editor-only module: the PSMakeAssets commandlet (meshes + materials), the asset test, later Bake.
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

		// Commandlet / tests only: mesh descriptions, asset registry, the material graph helpers.
		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"MeshDescription", "StaticMeshDescription", "AssetRegistry", "MaterialEditor"
		});
	}
}
