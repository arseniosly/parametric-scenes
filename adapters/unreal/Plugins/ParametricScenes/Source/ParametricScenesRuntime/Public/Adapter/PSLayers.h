// Anti z-fighting for horizontal faces of the drawn scene (docs/ue-port/spec.md section 9). Adapter only: the scene (packages/scene-well) and the Roblox-space
// output are not touched, the parity checksum is computed before any of this.
//
// Roblox draws coplanar parts with its own tie-breaking and the scene's ground as Terrain; Unreal draws all of them as meshes and two faces in one plane
// flicker from a distance. Two measures:
//   1. the grass ring is sunk by PSConvert::kGroundSinkCm (the forest slabs lie exactly in the plane of its top);
//   2. the visible top faces of two parts that differ in height by less than kMinGapCm are separated: the higher one grows UP (its bottom stays, so nothing
//      floats and nothing new is hidden) until the gap is kLayerStepCm. The scene has one such pair at the defaults (two wall tops 0.035 cm apart).
// ToUETransforms is THE place that gives the transforms to the ISM buckets and to Bake, so both get the same numbers.
#pragma once

#include "CoreMinimal.h"
#include "Core/PSScene.h"

namespace PSLayers
{
	/** Two visible horizontal faces closer than this (cm) in height count as z-fighting. The generator's own layer gaps are 1.68 cm (0.06 stud) and 3.36 cm (0.12 stud), so 1.0 leaves them alone. Manually changeable. */
	constexpr double kMinGapCm = 1.0;

	/** Gap (cm) the higher face of a fighting pair is lifted to: the floor-layer step of the Roblox maps, 0.15 stud = 4.2 cm. Manually changeable (>= kMinGapCm). */
	constexpr double kLayerStepCm = 4.2;

	/** Two faces must overlap in plan by at least this area (cm^2) to count as a pair (a touching corner is not). Manually changeable. */
	constexpr double kMinOverlapAreaCm2 = 1.0;

	/** A local axis of a part with |axis.Z| above this is vertical. Manually changeable. */
	constexpr double kVerticalDot = 0.9999;

	/** Sides of the polygon standing for the plan of a vertical cylinder. Manually changeable. */
	constexpr int32 kCylinderSides = 16;

	/** Horizontal top face of a block / vertical cylinder in world UE coordinates. */
	struct FFlatFace
	{
		/** Index of the primitive in FPSSceneOutput::Prims. */
		int32 Idx = -1;
		/** "Group/shape" label (decor marked with '*'), for reports. */
		FString Kind;
		/** Plan outline, convex, counter-clockwise, cm. */
		TArray<FVector2D> Poly;
		/** Heights of the top and the bottom, cm. */
		double Top = 0.0, Bottom = 0.0;
		/** Bounds of Poly. */
		FBox2D Box;
	};

	/** Signed area of a polygon (positive = counter-clockwise), cm^2. */
	PARAMETRICSCENESRUNTIME_API double PolyArea(const TArray<FVector2D>& P);

	/** Intersection of two convex counter-clockwise polygons (Sutherland-Hodgman); empty or < 3 points when they do not overlap. */
	PARAMETRICSCENESRUNTIME_API TArray<FVector2D> ClipConvex(const TArray<FVector2D>& Subject, const TArray<FVector2D>& ClipP);

	/** Point inside a convex counter-clockwise polygon. */
	PARAMETRICSCENESRUNTIME_API bool PointInPoly(const TArray<FVector2D>& P, const FVector2D& X);

	/** Collects the horizontal top faces (blocks with a vertical local axis, vertical cylinders) of the primitives with the given world transforms (one per primitive). Ellipsoids and templates are skipped. */
	PARAMETRICSCENESRUNTIME_API void CollectFlatFaces(const FPSSceneOutput& Out, const TArray<FTransform>& Xf, TArray<FFlatFace>& OutFaces);

	/** True if the point is under a higher face of another part (so the faces under it are not seen from above). Above = height the covering face must exceed; Skip1 / Skip2 = parts to ignore. */
	PARAMETRICSCENESRUNTIME_API bool IsCovered(const TArray<FFlatFace>& Faces, const FVector2D& Pt, int32 Skip1, int32 Skip2, double Above);

	/**
	 * Per primitive: how many cm its top face must grow up so that no VISIBLE pair of horizontal top faces is closer than kMinGapCm (0 for almost all parts).
	 * Xf = the plain PSConvert::ToUETransform of every primitive. Pairs are found among faces with near-equal tops (sorted by height), the higher one of a pair is
	 * lifted to lower + kLayerStepCm, a few passes settle chains. Manually changeable: kMinGapCm, kLayerStepCm, kMinOverlapAreaCm2.
	 */
	PARAMETRICSCENESRUNTIME_API TArray<double> ComputeTopRaise(const FPSSceneOutput& Out, const TArray<FTransform>& Xf);

	/** Grows the top of a block / vertical cylinder transform by RaiseCm: the size along the vertical axis + RaiseCm and the centre + RaiseCm / 2 up (the bottom stays). Other shapes and 0 are returned unchanged. */
	PARAMETRICSCENESRUNTIME_API FTransform ApplyTopRaise(const FTransform& T, EPSShape Shape, double RaiseCm);

	/** Final UE transforms of all primitives (PSConvert::ToUETransform + ComputeTopRaise). Used by APSSceneActor::Rebuild and by Bake. If OutRaised is given it receives the number of lifted parts. */
	PARAMETRICSCENESRUNTIME_API TArray<FTransform> ToUETransforms(const FPSSceneOutput& Out, int32* OutRaised = nullptr);
}
