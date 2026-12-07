// Weather assets of the thunderstorm (task T13, docs/ue-port/spec.md section 13), made by the PSMakeAssets commandlet with built-in engine content only:
//   /ParametricScenes/Materials/MPC_PS_Weather   parameter collection (StormAmount, Wetness, Flash, cloud / well / courtyard layout) written by APSStormActor;
//   /ParametricScenes/Materials/M_PS_StormClouds volumetric cloud material (engine VT_PerlinWorley_Balanced noise, radial disc over the courtyard);
//   /ParametricScenes/Materials/M_PS_Rain, M_PS_Splash  translucent unlit Niagara sprite materials (a per-particle key against StormAmount = the density);
//   /ParametricScenes/Materials/M_PS_Bolt        additive unlit lightning material for the instanced bolt cylinders;
//   /ParametricScenes/FX/NS_PS_Rain, NS_PS_Splash  lightweight (stateless) Niagara systems duplicated from the engine template MinimalLightweight;
//   and the wet-surface part of M_PS_Base (AddWetness) with the per-material wet look of the MI_PS_* instances (SetWetLook).
#pragma once

#include "CoreMinimal.h"

class UMaterial;
class UMaterialExpression;
class UMaterialInstanceConstant;
class UMaterialParameterCollection;

namespace PSWeatherAssets
{
	/** Creates or updates MPC_PS_Weather (existing parameters keep their ids, so materials stay valid) and saves it. Errors are added to OutErrors. */
	UMaterialParameterCollection* MakeCollection(int32& OutErrors);

	/**
	 * Adds the wet look to a lit material graph: InOutColor / InOutRoughness are replaced by the wet versions (darker albedo, lower roughness, puddles on faces that look
	 * up). Wetness = 0 gives exactly the input values (lerp with alpha 0, multiply by 1). The material gets the parameters WetDarken, WetRoughness, PuddleAmount,
	 * PuddleCoverage, PuddleDarken, PuddleRoughness (instances override them).
	 */
	void AddWetness(UMaterial* M, UMaterialParameterCollection* MPC, UMaterialExpression*& InOutColor, UMaterialExpression*& InOutRoughness);

	/** Writes the wet look of one MI_PS_<Look> instance (table kWetLooks in the cpp; unknown looks keep the material defaults). */
	void SetWetLook(UMaterialInstanceConstant* MI, const TCHAR* LookName);

	/** Makes M_PS_StormClouds, M_PS_Rain, M_PS_Splash, M_PS_Bolt, NS_PS_Rain and NS_PS_Splash. Returns the number of errors. */
	int32 MakeStormAssets(UMaterialParameterCollection* MPC);

	/** Long package names of every weather asset (the commandlet regenerates when a file is missing). */
	TArray<FString> AssetPackages();
}
