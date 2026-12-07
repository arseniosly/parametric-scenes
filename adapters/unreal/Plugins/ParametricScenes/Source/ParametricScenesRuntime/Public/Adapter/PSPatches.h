// Forest-floor patches of the Unreal adapter (task T14). NOT part of the generator (packages/scene-well) and NOT in the Roblox adapter: the generator scatters up to 220
// flattened ellipsoids ("Patch", shape ball, decor) on the forest floor: earth + moss (material ground), dark and light grass (leafy). In UE they read as shiny eggs
// (the wet look puts puddles on their flat tops). This layer replaces every Patch by parts that read as a part of the stylised low-poly world:
//   earth patch  -> 2..4 faceted rocks (template "rock" / "rock-2" = SM_PS_Rock / SM_PS_Rock2, stone colours, MI_PS_Stone), sunk into the floor;
//   grass patch  -> 3..6 low grass tufts (template "tuft" = SM_PS_Tuft, a clump of thin blades, the patch colour, MI_PS_Leafy: matte, no puddles).
// The patch transform is the anchor (the generator already keeps the patches out of the gates and paths); positions inside the patch ellipse, sizes and colours come
// from a random stream seeded by the patch's own size, with a fixed number of draws per part (sizes, colours and the candidate positions do not depend on H / D / W;
// only the choice among the candidates can, see Apply). Every part sits on the floor slabs found under it (the bottom below the floor everywhere: nothing floats), and is dropped if its box would cut another part of the scene or another new part.
// Roblox space only (studs, Y up), on the generator output, before PSConvert / PSLayers (ISM and Bake see the same parts). The parity tests compare the generator and never
// see this layer. APSSceneActor::bReplacePatches = false gives the original ellipsoids. The rock / tuft meshes are described here (MakeRockMesh / MakeTuftMesh) so the
// commandlet that builds them and the test that checks their faces use one definition.
#pragma once

#include "CoreMinimal.h"
#include "Core/PSScene.h"

namespace PSPatches
{
	/** Name of the generator patches (packages/scene-well, part name "Patch"). Fixed by the generator. */
	inline const TCHAR* const kPatchName = TEXT("Patch");
	/** Names of the parts this layer adds. Manually changeable (IsPatchPart uses them). */
	inline const TCHAR* const kRockName = TEXT("PatchRock");
	inline const TCHAR* const kTuftName = TEXT("PatchTuft");
	/** Template ids of the meshes (APSSceneActor: template id -> SM_PS_<PascalCase>: SM_PS_Rock, SM_PS_Rock2, SM_PS_Tuft). Unit meshes (100 cm box), see PSConvert::IsUnitTemplate. */
	inline const TCHAR* const kRockTemplates[2] = { TEXT("rock"), TEXT("rock-2") };
	inline const TCHAR* const kTuftTemplate = TEXT("tuft");
	/** Asset names of the same meshes (the one place: PSConvert::IsUnitTemplate, PSMakeAssets, APSSceneActor::AllAssetNames use these). Must stay SM_PS_<PascalCase(template id)>. */
	inline const TCHAR* const kRockMeshes[2] = { TEXT("SM_PS_Rock"), TEXT("SM_PS_Rock2") };
	inline const TCHAR* const kTuftMesh = TEXT("SM_PS_Tuft");
	/**
	 * Rock proportions: depth / width and height / width are drawn in these ranges. Manually changeable, but every upward face must stay steeper than the puddle
	 * threshold of M_PS_Base (world normal Z < 0.78): ParametricScenes.Patches sweeps the four corners of these ranges on both rock meshes (the face normal Z is
	 * monotonic in each ratio, so the corners are the worst cases); a lower height or a deeper rock flattens the top facets.
	 */
	inline constexpr double kRockDepthMin = 0.70, kRockDepthMax = 1.0;
	inline constexpr double kRockHeightMin = 1.00, kRockHeightMax = 1.15;

	/** Result of Apply. */
	struct FReport
	{
		/** Generator patches removed (earth ones / grass ones). */
		int32 Removed = 0, RemovedEarth = 0, RemovedGrass = 0;
		/** Parts added. */
		int32 Rocks = 0, Tufts = 0, Added = 0;
		/** Parts planned but dropped: no floor under them, or their box would cut another part (scene or new). */
		int32 DroppedNoFloor = 0, DroppedOverlap = 0;
	};

	/** A low-poly mesh in UE mesh space (cm, Z up), inside the unit box -50..50 on every axis: vertices and triangles (indices; the winding is fixed by the builder). */
	struct FLowPolyMesh
	{
		TArray<FVector> V;
		TArray<FIntVector> T;
	};

	/** True for the parts this layer added (Name starts with kRockName / kTuftName). */
	PARAMETRICSCENESRUNTIME_API bool IsPatchPart(const FPSPrimitive& Prim);

	/** True for a generator patch (Name == kPatchName). */
	PARAMETRICSCENESRUNTIME_API bool IsGeneratorPatch(const FPSPrimitive& Prim);

	/**
	 * Faceted boulder, variant 0 or 1: a flat bottom, a wide belly a little below the middle, a narrower shoulder and an apex, the ring radii jittered so every rock
	 * has its own facets. Every upward facet is steep (see the test: no face of a placed rock is flatter than the puddle threshold of M_PS_Base, so wet rocks get no mirror
	 * puddles). Manually changeable: the ring tables in PSPatches.cpp.
	 */
	PARAMETRICSCENESRUNTIME_API void MakeRockMesh(int32 Variant, FLowPolyMesh& Out);

	/** Grass tuft: one thin three-sided blade per row of kTuftBladesTable from a small base circle, leaning out, of different heights. Manually changeable: kTuftBladesTable in PSPatches.cpp. */
	PARAMETRICSCENESRUNTIME_API void MakeTuftMesh(FLowPolyMesh& Out);

	/**
	 * Removes the generator patches from Out.Prims and appends the rocks / tufts (group of the patch). Does nothing (0) if Out already holds patch parts.
	 * Returns the number of parts added. Manually changeable: the constants in PSPatches.cpp.
	 */
	PARAMETRICSCENESRUNTIME_API int32 Apply(FPSSceneOutput& Out, FReport* Report = nullptr);
}
