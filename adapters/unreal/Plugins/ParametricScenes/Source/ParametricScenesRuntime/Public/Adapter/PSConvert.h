// Roblox -> Unreal coordinate conversion (docs/ue-port/spec.md section 3). The ONLY place that swaps axes:
// every other file works in Roblox axes (studs, Y up, right-handed) and calls these functions on output.
//
//   UE.X = -Rbx.Z * K     UE.Y = Rbx.X * K     UE.Z = Rbx.Y * K       (K = 28 cm per stud)
//
// M = [[0,0,-1],[1,0,0],[0,1,0]] has det = -1: it swaps the right-handed Roblox system for the left-handed UE
// one; the scene is NOT mirrored. See the per-function comments for rotation, scale, light and camera rules.
#pragma once

#include "CoreMinimal.h"
#include "Core/PSCFrame.h"
#include "Core/PSScene.h"

namespace PSConvert
{
	/** Centimetres per Roblox stud. Manually changeable, but every baked asset/test assumes 28 (changing it rescales the whole scene). */
	constexpr double K = 28.0;

	/** Side of the unit meshes SM_PS_Cube / SM_PS_Cylinder / SM_PS_Sphere, cm. Scale = size * K / kUnitMeshCm. */
	constexpr double kUnitMeshCm = 100.0;

	/** Default spot-light intensity per Roblox Brightness unit (candelas). Calibrate against the picture; not parity-critical. */
	constexpr double KLightSpotDefault = 5000.0;
	/** Default point-light intensity per Roblox Brightness unit (candelas). Calibrate against the picture; not parity-critical. */
	constexpr double KLightPointDefault = 2000.0;

	/** CineCamera sensor width, mm (16:9). Manually changeable together with SensorHeightMm. */
	constexpr double SensorWidthMm = 36.0;
	/** CineCamera sensor height, mm (16:9). Focal length is derived from it, so the vertical fov matches Roblox. */
	constexpr double SensorHeightMm = 20.25;

	/**
	 * Triangle order of template meshes after ToUEMeshVertex. FALSE = keep the three.js (counter-clockwise, outward) order.
	 * Reason: UE front faces are the ones whose engine normal (v2-v0)x(v1-v0) points outward; the axis swap M has det = -1,
	 * which changes handedness, so the same vertex order is front-facing in UE (measured on /Engine/BasicShapes/Cube by the
	 * test ParametricScenes.Assets). Reversing the order (the earlier assumption of docs/ue-port/spec.md section 3) turns normals inward.
	 */
	constexpr bool bFlipTriangleWinding = false;

	/**
	 * How far the grass ring SM_PS_GroundRing is sunk below ground.Y, cm. Why: in Roblox the ground is Terrain, which the forest slabs never z-fight with;
	 * in Unreal the ring is a mesh, and the Forest slabs of the scene (top = ground.Y + altTop, altTop = 0 for every second slab) lie EXACTLY in the plane of
	 * its top (diagnosis: ParametricScenes.ZFight, 33 / 36 / 74 visible coincident slabs at D = 90 / 120 / 180) and flicker from a distance. 11.2 cm = 0.4 stud. The faces near the ring plane are the lowest forest slab top (ground.Y - 0.12 stud),
	 * the gate tunnel roof top (ground.Y - 0.25 stud: the scene puts it just under the ground) and the bottom of its earth cap (ground.Y - 0.55 stud); 0.4 stud is 4.2 cm (one floor-layer step, 0.15 stud) from the last two and
	 * 7.8 cm from the first, and the ring is below every slab. The lowest slabs, which used to be hidden under the ring, now show (the ring is only the base colour). Manually changeable
	 * (>= 4.2 keeps the layer step; 0 brings the z-fighting back). Used by APSSceneActor::SyncGround and by Bake only; the Roblox-space output is untouched.
	 */
	constexpr double kGroundSinkCm = 11.2;

	/** Location (cm) of the grass ring (instance / baked actor) for the scene ground height in studs: ToUE(0, GroundY, 0) lowered by kGroundSinkCm. */
	PARAMETRICSCENESRUNTIME_API FVector ToUEGroundRing(double GroundY);

	/** Roblox point/position (studs) -> UE position (cm): (-z, x, y) * K. */
	PARAMETRICSCENESRUNTIME_API FVector ToUE(const FVector& RbxPoint);

	/** Roblox direction -> UE direction: M * v, no K, length unchanged (a unit vector stays unit). */
	PARAMETRICSCENESRUNTIME_API FVector ToUEDir(const FVector& RbxDir);

	/** Inverse of ToUE: UE position (cm) -> Roblox studs. Used by the round-trip tests. */
	PARAMETRICSCENESRUNTIME_API FVector FromUE(const FVector& UePoint);

	/** Inverse of ToUEDir: UE direction -> Roblox direction (v.Y, v.Z, -v.X). */
	PARAMETRICSCENESRUNTIME_API FVector FromUEDir(const FVector& UeDir);

	/**
	 * Rotation of a Roblox frame as a UE quaternion. Local UE axes are taken like world ones:
	 * X_ue = M*(-c2) (Roblox look), Y_ue = M*c0 (Roblox right), Z_ue = M*c1 (Roblox up); a proper rotation (det +1).
	 */
	PARAMETRICSCENESRUNTIME_API FQuat ToUERotation(const FPSCFrame& Cf);

	/**
	 * Roblox primitive -> world transform of a UNIT mesh (100 cm cube / cylinder / sphere, pivot in the centre).
	 * Location = ToUE(position), rotation = ToUERotation, scale (size.z, size.x, size.y) * K / 100.
	 * Cylinder: SM_PS_Cylinder (built in T6) MUST have its axis along the LOCAL Y of UE (Roblox local X), length 100 cm
	 * along Y and diameter 100 cm along X and Z. Then the scale is (d, length, d) * K / 100 with length = size.x and
	 * d = min(size.y, size.z). Ball: like block (sphere of diameter 100, unequal scale = ellipsoid).
	 * Size is clamped per axis to at least MinPartSize (0.05 stud) like adapter.ts. Template: scale 1 (the mesh vertices are already in cm, see ToUEMeshVertex); only rotation and position.
	 */
	PARAMETRICSCENESRUNTIME_API FTransform ToUETransform(const FPSPrimitive& Prim);

	/**
	 * Template ids whose mesh is a UNIT mesh (100 cm box, pivot in the centre) scaled like a block by the part size, not a mesh in cm at scale 1: the rocks and grass
	 * tufts of PSPatches (ids in PSPatches::kRockTemplates / kTuftTemplate). The generator templates (arch-block, transom) are not. Nothing to tune here.
	 */
	PARAMETRICSCENESRUNTIME_API bool IsUnitTemplate(const FString& TemplateId);

	/** Same as ToUETransform(const FPSPrimitive&) from the raw frame, size and shape (used by tests and synthetic parts). */
	PARAMETRICSCENESRUNTIME_API FTransform ToUETransform(const FPSCFrame& Cf, const FVector& Size, EPSShape Shape);

	/**
	 * Inverse of ToUETransform: recovers the Roblox frame and size from a UE transform and the shape.
	 * Block/Ball: size = (S.Y, S.Z, S.X) * 100 / K. Cylinder: size = (length, d, d). Template: size = (1,1,1) (unrecoverable).
	 */
	PARAMETRICSCENESRUNTIME_API void FromUETransform(const FTransform& T, EPSShape Shape, FPSCFrame& OutCf, FVector& OutSize);

	/**
	 * Vertex of a template mesh: Roblox part-local vertex (studs) -> UE mesh-local vertex (cm), M * v * K.
	 * The triangle order is kept (bFlipTriangleWinding = false): with det(M) = -1 the three.js order stays front-facing in UE.
	 */
	PARAMETRICSCENESRUNTIME_API FVector ToUEMeshVertex(const FVector& RbxLocal);

	/** sRGB channel 0..1 -> linear 0..1 (standard piecewise sRGB curve). Used for colours of lights and instances. */
	PARAMETRICSCENESRUNTIME_API double SRGBToLinear(double C);

	/** Fallback spot angle (full cone, degrees) when the Roblox light has none (adapter.ts: l.angle ?? 45). */
	constexpr double DefaultSpotAngleDeg = 45.0;
	/** Fallback spot range, studs, when the light has none (range <= 0; adapter.ts: l.range ?? 60). */
	constexpr double DefaultSpotRange = 60.0;
	/** Fallback point-light range, studs, when the light has none (range <= 0; adapter.ts: l.range ?? 30). */
	constexpr double DefaultPointRange = 30.0;
	/** Minimum size per axis, studs: parts thinner than this are clamped like adapter.ts (math.max(size, 0.05)). */
	constexpr double MinPartSize = 0.05;

	/** Light parameters in UE terms. */
	struct FPSUELight
	{
		/** Light position, cm. */
		FVector Location = FVector::ZeroVector;
		/** Orientation: X axis = spot direction (zero rotation for a point light). */
		FRotator Rotation = FRotator::ZeroRotator;
		/** Linear colour. */
		FLinearColor Color = FLinearColor::White;
		/** Roblox Brightness * KLightSpot / KLightPoint. */
		double Intensity = 0.0;
		/** Roblox Range * K, cm. */
		double AttenuationRadius = 0.0;
		/** Spot only: Roblox full angle / 2, degrees (0 for point lights). */
		double OuterConeAngle = 0.0;
		bool bIsSpot = false;
	};

	/**
	 * Roblox light -> UE light. Position = ToUE(pos); spot rotation = MakeFromX(ToUEDir(dir)); AttenuationRadius = range * K;
	 * OuterConeAngle = angle / 2. Missing fields get the adapter.ts defaults: spot angle 45, spot range 60, point range 30
	 * (range <= 0 counts as missing). A spot without Dir keeps zero rotation, i.e. it looks along Roblox -Z = UE +X
	 * (ToUEDir(0,0,-1) = (1,0,0)). Changeable: KSpot / KPoint (intensity per Brightness unit, calibrated by eye).
	 */
	PARAMETRICSCENESRUNTIME_API FPSUELight ToUELight(const FPSLight& L, double KSpot = KLightSpotDefault, double KPoint = KLightPointDefault);

	/** Camera in UE terms: transform (looks along +X, up +Z) and focal length for the 36 x 20.25 mm sensor. */
	struct FPSUECamera
	{
		/** World transform of the camera: location = ToUE(eye), X = view direction, Z = up, scale 1. */
		FTransform Transform;
		/** mm, from the VERTICAL fov: 20.25 / (2 tan(fov/2)). */
		double FocalLength = 35.0;
	};

	/**
	 * Camera from Roblox eye/target/up and vertical fov (degrees). Location = ToUE(eye), X = ToUEDir(target - eye),
	 * Z = ToUEDir(up) orthogonalised (MakeFromXZ). Up defaults to Roblox world +Y; the 'top' view passes (0,0,-1) as
	 * main.client.ts shotOf does (see PickCameraUp). Up must not be parallel to the view direction.
	 */
	PARAMETRICSCENESRUNTIME_API FPSUECamera ToUECamera(const FVector& Eye, const FVector& Target, const FVector& Up = FVector(0.0, 1.0, 0.0), double FovDeg = 70.0);

	/** Focal length (mm) for a vertical fov in degrees on the SensorHeightMm sensor. */
	PARAMETRICSCENESRUNTIME_API double FocalLengthFromFov(double FovDeg);

	/**
	 * Up vector chosen like shotOf in adapters/roblox main.client.ts: (0,0,-1) when the view is almost vertical
	 * (|dir.Unit.Y| > 0.99, the 'top' view), otherwise (0,1,0). Changeable: the 0.99 threshold.
	 */
	PARAMETRICSCENESRUNTIME_API FVector PickCameraUp(const FVector& Eye, const FVector& Target);
}
