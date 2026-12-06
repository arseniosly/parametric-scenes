using UnrealBuildTool;

// Build rules of the editor-only module: the PSMakeAssets commandlet (meshes, materials, the Enhanced Input assets IA_PS_* / IMC_PS, the level L_WellSanctuary
// and AugmentLevel, which adds the actors PS_Camera / PS_ViewController and the GameMode override to an existing level without touching manual edits),
// the asset / level tests and Bake (Bake/PSBake.*, console ps.Bake). CinematicCamera is needed for ACineCameraActor, EnhancedInput for the input assets.
public class ParametricScenesEditor : ModuleRules
{
	// Sets up dependencies. Manually changeable: the module list below.
	public ParametricScenesEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core", "CoreUObject", "Engine", "InputCore", "EnhancedInput", "UMG", "Slate", "SlateCore",
			"UnrealEd", "UMGEditor", "ParametricScenesRuntime", "CinematicCamera"
		});

		// Commandlet / tests only: mesh descriptions, asset registry, the material graph helpers.
		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"MeshDescription", "StaticMeshDescription", "AssetRegistry", "MaterialEditor", "Projects", "Json",
			"Niagara", "NiagaraCore", "NiagaraEditor" // T13: NS_PS_Rain / NS_PS_Splash are made from the engine template and configured by reflection
		});
	}
}
