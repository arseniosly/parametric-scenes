// Bake: turns the CURRENT scene of an APSSceneActor into ordinary level actors (docs/ue-port/spec.md section 9).
// One part = one AStaticMeshActor `<Group>_<NNNN>` in the Outliner folder `ParametricScene/<Group>`; the light, the beam and the grass ring become
// ASpotLight / APointLight / AStaticMeshActor `Light_NNNN`, `Beam_NNNN`, `Ground_NNNN` in `ParametricScene/FX`. Editor only (ParametricScenesEditor module).
#pragma once

#include "CoreMinimal.h"

class AActor;
class APSSceneActor;
class UWorld;

namespace PSBake
{
	/** Outliner folder of the whole bake; groups go to <Root>/<Group>, light / beam / ground to <Root>/<FxFolder>. Changeable (also change the test). */
	extern const TCHAR* const kRootFolder;
	extern const TCHAR* const kFxFolder;
	/** Tag on every baked actor (any scene) and the prefix of the tag that names the source: "PS_BakeSrc:<source actor name>". */
	extern const TCHAR* const kBakedTag;
	extern const TCHAR* const kSourceTagPrefix;
	/** Digits of the running number in the label (`Floor_0001`). */
	constexpr int32 kLabelDigits = 4;

	/** What a Bake / Unbake did. */
	struct FResult
	{
		bool bOk = false;
		FString Error;
		/** Part actors by group, and the light / beam / ground actors. */
		TMap<FString, int32> PerGroup;
		int32 Parts = 0, Lights = 0, Beams = 0, Grounds = 0;
		/** Old baked actors of the same source that were removed (re-bake) / removed by Unbake. */
		int32 Replaced = 0;
		/** Wall time of the call, ms. */
		double Ms = 0.0;
		/** All baked actors created, in creation order (parts first, then FX). */
		TArray<AActor*> Actors;
	};

	/**
	 * Bakes Scene in one undo transaction: removes the actors baked from it earlier, spawns the new ones (the scene is regenerated from H / D / W of the actor,
	 * Constrain first, so it equals what Rebuild draws), then hides the source (bAutoRebuild off, collision off, hidden in game and in the editor) and sets bBaked.
	 * Manually changeable: ShadowMinSize, KSpot, KPoint, bShow* and GroundColor of the scene actor (same as for the ISM drawing).
	 */
	FResult Bake(APSSceneActor* Scene);

	/** Removes the actors baked from Scene (one transaction) and restores the source actor. Returns the number removed in Replaced. */
	FResult Unbake(APSSceneActor* Scene);

	/** All actors baked from Scene (tag kSourceTagPrefix + name), any folder. */
	TArray<AActor*> FindBaked(const APSSceneActor* Scene);

	/** The scene actor a console command works on: the selected one, else the only one in the editor world; null + Error otherwise. */
	APSSceneActor* PickSceneActor(UWorld* World, FString& Error);

	/** Source tag text of a scene actor: "PS_BakeSrc:<actor name>". */
	FName SourceTag(const APSSceneActor* Scene);
}
