// Port of packages/core/src/scene.ts - keep in sync.
//
// The engine-agnostic contract: a scene is a pure function (parameters in, flat list of primitives
// out). Plain C++ structs, no UPROPERTY. Colours are sRGB 0..1; sizes are studs; frames are Roblox-style
// (see PSCFrame.h). Conversion to Unreal space is done only in PSConvert.
#pragma once

#include "CoreMinimal.h"
#include "Core/PSCFrame.h"

/** Logical surface type; adapters map it to their own materials. */
enum class EPSMaterial : uint8
{
	Stone, Wood, Grass, Leafy, Ground, Metal, Fabric, Plastic, Neon
};

/** Primitive shape. Cylinders follow Roblox: axis is local X, diameter = min(Y, Z). */
enum class EPSShape : uint8
{
	Block, Cylinder, Ball, Template
};

/** Light kind. */
enum class EPSLightKind : uint8
{
	Spot, Point
};

/** TS string ("stone", "wood"...) for a material. */
PARAMETRICSCENESRUNTIME_API const TCHAR* PSMaterialToString(EPSMaterial M);
/** Parses a material string; returns false (and leaves Out) if unknown. */
PARAMETRICSCENESRUNTIME_API bool PSMaterialFromString(const FString& S, EPSMaterial& Out);
/** TS string ("block", "cylinder", "ball", "template") for a shape. */
PARAMETRICSCENESRUNTIME_API const TCHAR* PSShapeToString(EPSShape S);
/** Parses a shape string; returns false if unknown. */
PARAMETRICSCENESRUNTIME_API bool PSShapeFromString(const FString& S, EPSShape& Out);

/** Named parameter set (TS: Record<string, number>). */
using FPSParams = TMap<FString, double>;

/** One drawable primitive. Mirrors `Primitive`. */
struct PARAMETRICSCENESRUNTIME_API FPSPrimitive
{
	EPSShape Shape = EPSShape::Block;
	/** 12 numbers: position + row-major 3x3 rotation (Roblox CFrame order). */
	TArray<double> Cf;
	/** Size in studs. */
	FVector Size = FVector(1.0, 1.0, 1.0);
	/** sRGB colour, 0..1. */
	FVector Color = FVector(1.0, 1.0, 1.0);
	EPSMaterial Material = EPSMaterial::Plastic;
	/** Folder / layer the part belongs to (Walls, Floor, Trees...). */
	FString Group;
	/** Optional name (empty = none). */
	FString Name;
	/** Decor: no collision, no shadow. */
	bool bDecor = false;
	/** For Shape = Template: id of the mesh the adapter provides (e.g. "arch-block"). */
	FString Template;
	/** Optional transparency 0..1. */
	TOptional<double> Transparency;
};

/** Light. Mirrors `Light`. */
struct PARAMETRICSCENESRUNTIME_API FPSLight
{
	EPSLightKind Kind = EPSLightKind::Point;
	FVector Pos = FVector::ZeroVector;
	/** Spot direction (unset for point lights). */
	TOptional<FVector> Dir;
	FVector Color = FVector(1.0, 1.0, 1.0);
	double Brightness = 1.0;
	double Range = 0.0;
	/** Full cone angle, degrees (spot only). */
	TOptional<double> Angle;
	TOptional<bool> Shadows;
	FString Group;
	FString Name;
};

/** Visible light shaft from `From` to `To`, widening from W0 to W1. Mirrors `Beam`. */
struct PARAMETRICSCENESRUNTIME_API FPSBeam
{
	FVector From = FVector::ZeroVector;
	FVector To = FVector::ZeroVector;
	double W0 = 0.0;
	double W1 = 0.0;
	FVector Color = FVector(1.0, 1.0, 1.0);
	FString Name;
};

/** Ring of grass terrain around the scene. Mirrors `GroundRing`. */
struct PARAMETRICSCENESRUNTIME_API FPSGroundRing
{
	/** Height of the ground surface. */
	double Y = 0.0;
	/** Grass starts here. */
	double Inner = 0.0;
	double Outer = 0.0;
};

/** Everything a scene returns. Mirrors `SceneOutput`. */
struct PARAMETRICSCENESRUNTIME_API FPSSceneOutput
{
	TArray<FPSPrimitive> Prims;
	TArray<FPSLight> Lights;
	TArray<FPSBeam> Beams;
	TOptional<FPSGroundRing> Ground;
	/** Facts for the UI summary (part count, derived sizes...). */
	TMap<FString, double> Info;
};

/** Slider definition. Mirrors `ParamDef`. */
struct PARAMETRICSCENESRUNTIME_API FPSParamDef
{
	FString Key;
	FString Label;
	double Min = 0.0;
	double Max = 1.0;
	double Step = 1.0;
	double Default = 0.0;
	/** Optional unit label (empty = none). */
	FString Unit;
};

/** Kind of auto-preview step (TS discriminated union on `do`). */
enum class EPSPreviewStepKind : uint8
{
	View, Param, Toggle, Strike, Wait
};

/** One step of the auto preview script. Only the fields of the active Kind are used. */
struct PARAMETRICSCENESRUNTIME_API FPSPreviewStep
{
	EPSPreviewStepKind Kind = EPSPreviewStepKind::Wait;
	/** View: view id. */
	FString View;
	/** Param/Toggle: parameter key. */
	FString Key;
	/** Param: target value. */
	double To = 0.0;
	/** Toggle: new state. */
	bool bOn = false;
	/** View/Param/Wait: duration, seconds. */
	double Dur = 0.0;
	/** View: optional spin (unset = none). */
	TOptional<double> Spin;
};

/** Result of a view's `get`: camera eye, target and (vertical) field of view in degrees. */
struct PARAMETRICSCENESRUNTIME_API FPSViewPose
{
	FVector Eye = FVector::ZeroVector;
	FVector Target = FVector::ZeroVector;
	double Fov = 70.0;
};

/** Camera view. Mirrors `ViewDef`. */
struct PARAMETRICSCENESRUNTIME_API FPSViewDef
{
	FString Id;
	FString Label;
	/** Camera eye and target from current params. */
	TFunction<FPSViewPose(const FPSParams&)> Get;
};

/** A scene: parameters, constraint fixer, builder, views and preview script. Mirrors `Scene`. */
struct PARAMETRICSCENESRUNTIME_API FPSSceneDef
{
	FString Id;
	FString Title;
	TArray<FPSParamDef> Params;
	/** Fixes params that break each other (optional; may be unbound). */
	TFunction<void(FPSParams&)> Constrain;
	TFunction<FPSSceneOutput(const FPSParams&)> Build;
	TArray<FPSViewDef> Views;
	TArray<FPSPreviewStep> Preview;
};

/** Default parameter values of a scene (TS: defaults(scene)). */
PARAMETRICSCENESRUNTIME_API FPSParams PSDefaults(const FPSSceneDef& Scene);
