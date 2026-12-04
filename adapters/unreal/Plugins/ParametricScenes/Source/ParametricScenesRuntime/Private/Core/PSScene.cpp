// Port of packages/core/src/scene.ts - keep in sync.
#include "Core/PSScene.h"

namespace
{
	// Material names in enum order. Keep identical to the Material union in scene.ts.
	const TCHAR* const GMaterialNames[] = {
		TEXT("stone"), TEXT("wood"), TEXT("grass"), TEXT("leafy"), TEXT("ground"),
		TEXT("metal"), TEXT("fabric"), TEXT("plastic"), TEXT("neon")
	};
	// Shape names in enum order. Keep identical to the Shape union in scene.ts.
	const TCHAR* const GShapeNames[] = { TEXT("block"), TEXT("cylinder"), TEXT("ball"), TEXT("template") };
}

// Material -> TS string. Nothing to tune.
const TCHAR* PSMaterialToString(EPSMaterial M)
{
	return GMaterialNames[static_cast<int32>(M)];
}

// TS string -> material; false if unknown. Nothing to tune.
bool PSMaterialFromString(const FString& S, EPSMaterial& Out)
{
	for (int32 I = 0; I < UE_ARRAY_COUNT(GMaterialNames); I++)
	{
		if (S.Equals(GMaterialNames[I], ESearchCase::CaseSensitive)) { Out = static_cast<EPSMaterial>(I); return true; }
	}
	return false;
}

// Shape -> TS string. Nothing to tune.
const TCHAR* PSShapeToString(EPSShape S)
{
	return GShapeNames[static_cast<int32>(S)];
}

// TS string -> shape; false if unknown. Nothing to tune.
bool PSShapeFromString(const FString& S, EPSShape& Out)
{
	for (int32 I = 0; I < UE_ARRAY_COUNT(GShapeNames); I++)
	{
		if (S.Equals(GShapeNames[I], ESearchCase::CaseSensitive)) { Out = static_cast<EPSShape>(I); return true; }
	}
	return false;
}

// Collects each ParamDef's default into a map (initial slider values). Nothing to tune.
FPSParams PSDefaults(const FPSSceneDef& Scene)
{
	FPSParams P;
	for (const FPSParamDef& D : Scene.Params) P.Add(D.Key, D.Default);
	return P;
}
