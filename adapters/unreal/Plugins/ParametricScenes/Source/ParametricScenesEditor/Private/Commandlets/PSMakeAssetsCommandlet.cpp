// PSMakeAssets commandlet: builds all meshes and materials of the plugin (docs/ue-port/spec.md sections 3, 4, 6).
//
// Meshes (/ParametricScenes/Meshes), all units cm, pivot at the centre unless noted:
//   SM_PS_Cube        100 x 100 x 100, flat normals, simple BOX collision.
//   SM_PS_Sphere      diameter 100 (UV sphere), simple SPHERE collision.
//   SM_PS_Cylinder    axis along local Y, length 100, diameter 100 (Roblox cylinder axis X -> UE Y, see PSConvert.h).
//   SM_PS_ArchBlock   extrusion of the gate block contour (apps/web/src/main.ts archBlockGeometry), Roblox gate frame -> UE by ToUEMeshVertex.
//   SM_PS_Transom     extrusion of the half disc above the doors (transomGeometry), same conversion.
//   SM_PS_BeamCone    truncated cone along +X from 0 to 100, open ends, UV.x = along the length 0..1.
//   SM_PS_GroundRing  ring in the XY plane, top at z = 0, goes down by the ring depth; top + inner + outer walls.
//   SM_PS_Rock, SM_PS_Rock2  faceted boulders in the unit box (PSPatches::MakeRockMesh variant 0 / 1), flat normals; SM_PS_Tuft  grass tuft (PSPatches::MakeTuftMesh).
//                     Unit meshes scaled by the part size (PSConvert::IsUnitTemplate); they replace the forest-floor patches (T14). Decor only: no collision.
// Collision decision: Cube (box), Sphere (sphere) and Cylinder (one convex hull) get SIMPLE shapes, cheap for thousands of instances.
// ArchBlock (the arch opening is a hole), Transom (half disc) and GroundRing (a ring with a hole) are NOT convex, so they use their own triangles
// ("use complex as simple"); they have few instances (6 gate blocks, 6 transoms, 1 ring). The BeamCone has none. Decor instances switch collision off in APSSceneActor.
//
// Materials (/ParametricScenes/Materials): M_PS_Base (lit, colour from PerInstanceCustomData), MI_PS_<Stone..Plastic>,
// M_PS_Neon (unlit emissive) + MI_PS_Neon, M_PS_Beam (additive translucent, opacity by UV.x).
// Thunderstorm (T13, PSWeatherAssets.cpp): MPC_PS_Weather, the wet look of M_PS_Base, M_PS_StormClouds, M_PS_Rain, M_PS_Splash, M_PS_Bolt and the
// Niagara systems /ParametricScenes/FX/NS_PS_Rain, NS_PS_Splash; the level gets the storm actor PS_Storm (EnsureViewActors).
//
// Winding rule used everywhere: the triangle winding (vertex order) of every mesh here is the same as in /Engine/BasicShapes/Cube.
// This is a measured fact, not a derived formula: the test ParametricScenes.Assets reads the engine cube and measures the sign of
// cross(v1 - v0, v2 - v0) . outward on every run (it is -1, kFrontFaceCrossSign below). The three.js templates keep their
// counter-clockwise vertex order after PSConvert::ToUEMeshVertex (PSConvert::bFlipTriangleWinding = false); shapes built directly
// in UE coordinates are oriented to the same sign.
#include "PSMakeAssetsCommandlet.h"

#include "Adapter/PSConvert.h"
#include "Adapter/PSPatches.h"
#include "Adapter/PSSceneActor.h"
#include "View/PSViewController.h"
#include "View/PSGameMode.h"
#include "UI/PSPanelWidget.h"
#include "Weather/PSStorm.h"
#include "Commandlets/PSWeatherAssets.h"
#include "NiagaraSystem.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/SecureHash.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "WidgetBlueprint.h"
#include "Blueprint/WidgetBlueprintGeneratedClass.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "CineCameraActor.h"
#include "CineCameraComponent.h"
#include "EngineUtils.h"
#include "GameFramework/WorldSettings.h"
#include "InputAction.h"
#include "InputMappingContext.h"
#include "InputCoreTypes.h"
#include "Scenes/PSWellSanctuary.h"

#include "Algo/Reverse.h"
#include "HAL/FileManager.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/SkyLight.h"
#include "Engine/World.h"
#include "Factories/WorldFactory.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/StaticMesh.h"
#include "Factories/MaterialFactoryNew.h"
#include "Factories/MaterialInstanceConstantFactoryNew.h"
#include "MaterialEditingLibrary.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionAbs.h"
#include "Materials/MaterialExpressionAdd.h"
#include "Materials/MaterialExpressionAppendVector.h"
#include "Materials/MaterialExpressionCameraVectorWS.h"
#include "Materials/MaterialExpressionComponentMask.h"
#include "Materials/MaterialExpressionDotProduct.h"
#include "Materials/MaterialExpressionMultiply.h"
#include "Materials/MaterialExpressionPerInstanceCustomData.h"
#include "Materials/MaterialExpressionPixelNormalWS.h"
#include "Materials/MaterialExpressionPower.h"
#include "Materials/MaterialExpressionSaturate.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionSubtract.h"
#include "Materials/MaterialExpressionTextureCoordinate.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialParameterCollection.h"
#include "MeshDescription.h"
#include "Misc/PackageName.h"
#include "PhysicsEngine/BodySetup.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshOperations.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

DEFINE_LOG_CATEGORY_STATIC(LogPSMakeAssets, Log, All);

namespace
{
	// ===================================================== tunable values (change here, run make_assets.ps1 again)

	// Content paths of the plugin (mount point = plugin name).
	const TCHAR* const kMeshDir = TEXT("/ParametricScenes/Meshes");
	const TCHAR* const kMaterialDir = TEXT("/ParametricScenes/Materials");
	// Name of the single material slot of every mesh (instances override the material per ISM component).
	const FName kSlotName(TEXT("PS_Surface"));

	// Unit mesh size, cm (PSConvert::kUnitMeshCm; the scale rules of PSConvert assume 100).
	constexpr double kUnit = PSConvert::kUnitMeshCm;

	// Sign of cross(v1 - v0, v2 - v0) . outward for a front-facing UE triangle (see the winding rule in the file header). Do not change.
	constexpr double kFrontFaceCrossSign = -1.0;

	// Cylinder / sphere / beam tessellation. Segments around the axis: must be a multiple of 4 so the bounds are exactly +-50.
	constexpr int32 kCylinderSegments = 32;
	constexpr int32 kSphereSegments = 32;
	// Sphere rings from pole to pole: must be even so the equator ring exists (exact +-50 on X and Y).
	constexpr int32 kSphereRings = 16;
	constexpr int32 kBeamSegments = 24;

	// Template contour tessellation, as curveSegments in main.ts (three.js subdivides an arc into 2 * curveSegments pieces).
	constexpr int32 kArchBlockCurveSegments = 24;
	constexpr int32 kTransomCurveSegments = 20;

	// Beam cone along +X, length kBeamLength cm. From scene-well beam: w0 = (wr+5)*2*0.3 at the start, w1 = (wr+5)*2*0.92 at the end,
	// so w0/w1 = 0.3/0.92 is constant (packages/scene-well/src/index.ts ~611; if the scene changes, fix kBeamW0 / kBeamW1).
	// The mesh diameter at the end is 100 cm and at the start 100 * 0.3/0.92 cm; the actor scales X = length*K/100, Y = Z = w1*K/100.
	constexpr double kBeamLength = 100.0;
	constexpr double kBeamW0 = 0.3;
	constexpr double kBeamW1 = 0.92;
	constexpr double kBeamRadiusEnd = 50.0;
	constexpr double kBeamRadiusStart = kBeamRadiusEnd * kBeamW0 / kBeamW1;

	// Ground ring size comes from the scene: PSWell::GroundRing::Inner / Outer / Depth (studs, x K = cm). Not tunable here.
	constexpr int32 kRingSegments = 96;
	// UV tiling of the ring top, cm per UV unit.
	constexpr double kRingUvCm = 100.0;

	// Beam opacity along the length (UV.x -> 1 - Roblox Beam transparency): keys (u, opacity). Roblox: 0 -> 0.2 (u .25) -> 0.26 (u .85) -> 0.08 (u 1). The cone is APSSceneActor::kBeamExtendFraction (0.10) longer than the Roblox beam, so the Roblox u is divided by 1.10 (u' = u / 1.10: .25 -> .227, .85 -> .773, 1 -> .909): the part of the cone that is the Roblox beam gets exactly the Roblox opacities, the Roblox end (u' .909) is 0.08, and the extra tail fades from 0.08 to 0 at u' = 1 (it sinks into the floor). Change these keys together with kBeamExtendFraction.
	struct FPSBeamKey { double U; double V; };
	// Roblox keys (u, opacity) squeezed by the stretch of the cone: u' = u / (1 + kBeamExtendFraction).
	constexpr double kBeamStretch = 1.0 + APSSceneActor::kBeamExtendFraction;
	constexpr FPSBeamKey kBeamKeys[5] = { { 0.0, 0.0 }, { 0.25 / kBeamStretch, 0.2 }, { 0.85 / kBeamStretch, 0.26 }, { 1.0 / kBeamStretch, 0.08 }, { 1.0, 0.0 } };
	// Default beam colour (linear) and emissive multiplier of M_PS_Beam; the scene actor overrides the colour per beam.
	const FLinearColor kBeamDefaultColor(1.0f, 0.85f, 0.55f, 1.0f);
	constexpr float kBeamEmissiveStrength = 1.0f;
	// Edge softening of M_PS_Beam (the substitute for Roblox FaceCamera): opacity is multiplied by pow(Facing, kBeamEdgePower), Facing = |normal . view|. 0 = off (hard edge).
	constexpr float kBeamEdgePower = 1.5f;

	// Neon: emissive multiplier over the instance colour (1 = colour as is; Bloom does the rest). Raise for stronger glow.
	constexpr float kNeonEmissiveStrength = 2.0f;
	// Fallback colour when a lit instance has no custom data (linear grey).
	const FLinearColor kDefaultBaseColor(0.5f, 0.5f, 0.5f, 1.0f);

	// Roughness / Metallic of the 8 lit materials of M_PS_Base (Neon has none). Tune by eye; Metal is the only metallic one.
	struct FMaterialLook { const TCHAR* Name; float Roughness; float Metallic; };
	constexpr FMaterialLook kLooks[8] =
	{
		{ TEXT("Stone"),   0.90f, 0.0f },
		{ TEXT("Wood"),    0.80f, 0.0f },
		{ TEXT("Grass"),   1.00f, 0.0f },
		{ TEXT("Leafy"),   0.90f, 0.0f },
		{ TEXT("Ground"),  1.00f, 0.0f },
		{ TEXT("Metal"),   0.40f, 0.9f },
		{ TEXT("Fabric"),  1.00f, 0.0f },
		{ TEXT("Plastic"), 0.50f, 0.0f },
	};
	// Defaults of the base material parameters (used by instances that do not override them).
	constexpr float kBaseRoughness = 0.8f;
	constexpr float kBaseMetallic = 0.0f;

	// ===================================================== mesh builder

	// Collects triangles in a FMeshDescription (one polygon group, one UV channel) and checks / fixes their winding.
	class FPSMeshBuilder
	{
	public:
		FMeshDescription Desc;
		// Number of triangles added with a wrong winding in the Check mode (must stay 0).
		int32 WrongWinding = 0;

		// Registers the standard static-mesh attributes (positions, UVs, normals, tangents) on the description and creates its single
		// polygon group with the material slot name kSlotName. Nothing to tune.
		FPSMeshBuilder() : Attrs(Desc)
		{
			Attrs.Register();
			Positions = Attrs.GetVertexPositions();
			UVs = Attrs.GetVertexInstanceUVs();
			Group = Desc.CreatePolygonGroup();
			Attrs.GetPolygonGroupMaterialSlotNames()[Group] = kSlotName;
		}

		// Adds a vertex at P (cm), returns its index (use it in AddTri).
		int32 AddVertex(const FVector& P)
		{
			const FVertexID Id = Desc.CreateVertex();
			Positions[Id] = FVector3f(P);
			Ids.Add(Id);
			Pos.Add(P);
			return Ids.Num() - 1;
		}

		// Triangle (A, B, C) with UVs. Orient = Fix: the order is swapped if the UE normal (v2-v0)x(v1-v0) points against Hint (an outward
		// direction). Orient = Check: the order is kept, a mismatch is counted in WrongWinding.
		enum class EOrient { Fix, Check };
		void AddTri(int32 A, int32 B, int32 C, FVector2f UvA, FVector2f UvB, FVector2f UvC, const FVector& Hint, EOrient Orient)
		{
			const FVector N = FVector::CrossProduct(Pos[B] - Pos[A], Pos[C] - Pos[A]);
			if (N.SizeSquared() < 1e-12) return; // degenerate triangle: skipped
			if (FVector::DotProduct(N, Hint) * kFrontFaceCrossSign < 0.0)
			{
				if (Orient == EOrient::Fix) { Swap(B, C); Swap(UvB, UvC); }
				else WrongWinding++;
			}
			const FVertexInstanceID IA = Desc.CreateVertexInstance(Ids[A]);
			const FVertexInstanceID IB = Desc.CreateVertexInstance(Ids[B]);
			const FVertexInstanceID IC = Desc.CreateVertexInstance(Ids[C]);
			UVs[IA] = UvA; UVs[IB] = UvB; UVs[IC] = UvC;
			TArray<FVertexInstanceID> Corners = { IA, IB, IC };
			Desc.CreateTriangle(Group, Corners);
		}

		// Quad A,B,C,D (UE order, convex) as two triangles, orientation fixed by Hint.
		void AddQuad(int32 A, int32 B, int32 C, int32 D, FVector2f UvA, FVector2f UvB, FVector2f UvC, FVector2f UvD, const FVector& Hint)
		{
			AddTri(A, B, C, UvA, UvB, UvC, Hint, EOrient::Fix);
			AddTri(A, C, D, UvA, UvC, UvD, Hint, EOrient::Fix);
		}

		// Computes triangle and vertex-instance normals / tangents (smooth over shared vertices, flat over separate ones).
		void Finish()
		{
			FStaticMeshOperations::ComputeTriangleTangentsAndNormals(Desc);
			FStaticMeshOperations::ComputeTangentsAndNormals(Desc, EComputeNTBsFlags::Normals | EComputeNTBsFlags::Tangents);
		}

		// Position (cm) of the vertex returned earlier by AddVertex (used to orient triangles and for hints).
		const FVector& P(int32 I) const { return Pos[I]; }

	private:
		FStaticMeshAttributes Attrs;
		TVertexAttributesRef<FVector3f> Positions;
		TVertexInstanceAttributesRef<FVector2f> UVs;
		FPolygonGroupID Group;
		TArray<FVertexID> Ids;
		TArray<FVector> Pos;
	};
	using EOrient = FPSMeshBuilder::EOrient;

	// ---- the mesh shapes (all return the builder filled; units cm)

	// Cube 100 cm: 6 separate faces (flat normals), UV 0..1 per face. Nothing to tune except kUnit.
	void BuildCube(FPSMeshBuilder& B)
	{
		const double H = kUnit * 0.5;
		// (normal, u axis, v axis) with u x v = normal.
		const FVector Faces[6][3] =
		{
			{ FVector(0, 0, 1), FVector(1, 0, 0), FVector(0, 1, 0) }, { FVector(0, 0, -1), FVector(0, 1, 0), FVector(1, 0, 0) },
			{ FVector(1, 0, 0), FVector(0, 1, 0), FVector(0, 0, 1) }, { FVector(-1, 0, 0), FVector(0, 0, 1), FVector(0, 1, 0) },
			{ FVector(0, 1, 0), FVector(0, 0, 1), FVector(1, 0, 0) }, { FVector(0, -1, 0), FVector(1, 0, 0), FVector(0, 0, 1) },
		};
		for (const FVector (&F)[3] : Faces)
		{
			const FVector C = F[0] * H;
			const int32 A = B.AddVertex(C - F[1] * H - F[2] * H), Bv = B.AddVertex(C + F[1] * H - F[2] * H);
			const int32 Cv = B.AddVertex(C + F[1] * H + F[2] * H), D = B.AddVertex(C - F[1] * H + F[2] * H);
			B.AddQuad(A, Bv, Cv, D, FVector2f(0, 1), FVector2f(1, 1), FVector2f(1, 0), FVector2f(0, 0), F[0]);
		}
	}

	// UV sphere, diameter 100, poles on +-Z, smooth normals. Tunable: kSphereSegments (multiple of 4), kSphereRings (even).
	void BuildSphere(FPSMeshBuilder& B)
	{
		const double R = kUnit * 0.5;
		const int32 Ns = kSphereSegments, Nr = kSphereRings;
		const int32 Top = B.AddVertex(FVector(0, 0, R)), Bottom = B.AddVertex(FVector(0, 0, -R));
		TArray<int32> Ring; // [(i - 1) * Ns + j mod Ns], rings 1..Nr-1
		for (int32 I = 1; I < Nr; I++)
		{
			const double Phi = PI * I / Nr;
			for (int32 J = 0; J < Ns; J++)
			{
				const double Th = 2.0 * PI * J / Ns;
				Ring.Add(B.AddVertex(FVector(R * FMath::Sin(Phi) * FMath::Cos(Th), R * FMath::Sin(Phi) * FMath::Sin(Th), R * FMath::Cos(Phi))));
			}
		}
		// Rg: vertex index of ring I (1..Nr-1) at segment J (wraps at Ns); Uv: texture coordinate of that grid point; Out: sum of the 3 corners, used as an outward hint (the shape is centred on the origin).
		auto Rg = [&](int32 I, int32 J) { return Ring[(I - 1) * Ns + (J % Ns)]; };
		auto Uv = [&](int32 I, int32 J) { return FVector2f(float(J) / Ns, float(I) / Nr); };
		auto Out = [&](int32 A, int32 Bv, int32 C) { return (B.P(A) + B.P(Bv) + B.P(C)); };
		for (int32 J = 0; J < Ns; J++)
		{
			const int32 A = Rg(1, J), Bv = Rg(1, J + 1);
			B.AddTri(Top, A, Bv, FVector2f((J + 0.5f) / Ns, 0), Uv(1, J), Uv(1, J + 1), Out(Top, A, Bv), EOrient::Fix);
			const int32 C = Rg(Nr - 1, J), D = Rg(Nr - 1, J + 1);
			B.AddTri(Bottom, C, D, FVector2f((J + 0.5f) / Ns, 1), Uv(Nr - 1, J), Uv(Nr - 1, J + 1), Out(Bottom, C, D), EOrient::Fix);
		}
		for (int32 I = 1; I < Nr - 1; I++)
			for (int32 J = 0; J < Ns; J++)
			{
				const int32 A = Rg(I, J), Bv = Rg(I, J + 1), C = Rg(I + 1, J + 1), D = Rg(I + 1, J);
				B.AddQuad(A, Bv, C, D, Uv(I, J), Uv(I, J + 1), Uv(I + 1, J + 1), Uv(I + 1, J), Out(A, Bv, C));
			}
	}

	// A PSPatches low-poly mesh (cm, Z up) with FLAT normals: three new vertices per triangle, the winding fixed outward by the triangle centre (the shapes are
	// star-shaped around the origin; a tuft blade by its own axis). Nothing to tune (the shapes are in PSPatches.cpp).
	void BuildLowPoly(FPSMeshBuilder& B, const PSPatches::FLowPolyMesh& M, bool bBlades)
	{
		for (int32 I = 0; I < M.T.Num(); I++)
		{
			const FIntVector& T = M.T[I];
			const FVector P0 = M.V[T.X], P1 = M.V[T.Y], P2 = M.V[T.Z];
			const FVector C = (P0 + P1 + P2) / 3.0;
			FVector Hint = C;
			if (bBlades)
			{
				// a blade: outward = away from the blade axis (base centre -> tip) at the height of the triangle centre; the blade is triangle group I / 3
				const int32 First = (I / 3) * 3;
				const FIntVector& T0 = M.T[First];
				const FVector Tip = M.V[T0.Z];
				const FVector BaseC = (M.V[T0.X] + M.V[T0.Y] + M.V[M.T[First + 1].Y]) / 3.0;
				const FVector Axis = (Tip - BaseC).GetSafeNormal();
				const FVector Rel = C - BaseC;
				Hint = Rel - Axis * FVector::DotProduct(Rel, Axis);
			}
			const int32 A = B.AddVertex(P0), Bv = B.AddVertex(P1), Cv = B.AddVertex(P2);
			B.AddTri(A, Bv, Cv, FVector2f(0, 0), FVector2f(1, 0), FVector2f(0, 1), Hint, EOrient::Fix);
		}
	}

	// Cylinder with the AXIS ALONG Y (length 100, diameter 100): side (smooth) + 2 flat caps. Tunable: kCylinderSegments (multiple of 4).
	void BuildCylinder(FPSMeshBuilder& B)
	{
		const double R = kUnit * 0.5, H = kUnit * 0.5;
		const int32 N = kCylinderSegments;
		// Pt: point on the rim (radius R, axis Y) at segment J and height Y.
		auto Pt = [&](int32 J, double Y) { const double Th = 2.0 * PI * J / N; return FVector(R * FMath::Cos(Th), Y, R * FMath::Sin(Th)); };
		TArray<int32> Lo, Hi; // side rings at y = -H and y = +H (index j mod N: the seam shares vertices)
		for (int32 J = 0; J < N; J++) { Lo.Add(B.AddVertex(Pt(J, -H))); Hi.Add(B.AddVertex(Pt(J, H))); }
		for (int32 J = 0; J < N; J++)
		{
			const FVector Radial = (Pt(J, 0) + Pt(J + 1, 0));
			const float U0 = float(J) / N, U1 = float(J + 1) / N;
			B.AddQuad(Lo[J], Lo[(J + 1) % N], Hi[(J + 1) % N], Hi[J], FVector2f(U0, 0), FVector2f(U1, 0), FVector2f(U1, 1), FVector2f(U0, 1), Radial);
		}
		for (const double Sy : { -1.0, 1.0 }) // caps: own vertices (flat), fan around the centre
		{
			const int32 Centre = B.AddVertex(FVector(0, Sy * H, 0));
			TArray<int32> Rim;
			for (int32 J = 0; J < N; J++) Rim.Add(B.AddVertex(Pt(J, Sy * H)));
			for (int32 J = 0; J < N; J++)
			{
				// Uv: planar cap coordinate of rim point K (0..1 over the diameter).
				auto Uv = [&](int32 K) { const FVector P = Pt(K, 0); return FVector2f(0.5f + P.X / float(kUnit), 0.5f + P.Z / float(kUnit)); };
				B.AddTri(Centre, Rim[J], Rim[(J + 1) % N], FVector2f(0.5f, 0.5f), Uv(J), Uv(J + 1), FVector(0, Sy, 0), EOrient::Fix);
			}
		}
	}

	// Truncated cone along +X (0..kBeamLength): start diameter 100 * kBeamW0 / kBeamW1 cm, end diameter 100 cm, open ends, smooth, UV.x along the length 0..1, UV.y around 0..1. Tunable: kBeamW0 / kBeamW1, kBeamSegments.
	void BuildBeamCone(FPSMeshBuilder& B)
	{
		const int32 N = kBeamSegments;
		// Pt: point of the start (bEnd = false) or end ring at segment J; the radius differs per ring (cone).
		auto Pt = [&](int32 J, bool bEnd)
		{
			const double Th = 2.0 * PI * J / N, Rad = bEnd ? kBeamRadiusEnd : kBeamRadiusStart;
			return FVector(bEnd ? kBeamLength : 0.0, Rad * FMath::Cos(Th), Rad * FMath::Sin(Th));
		};
		TArray<int32> S, E;
		for (int32 J = 0; J < N; J++) { S.Add(B.AddVertex(Pt(J, false))); E.Add(B.AddVertex(Pt(J, true))); }
		for (int32 J = 0; J < N; J++)
		{
			const FVector Radial = Pt(J, false) + Pt(J + 1, false) - FVector(0, 0, 0);
			const float V0 = float(J) / N, V1 = float(J + 1) / N;
			B.AddQuad(S[J], S[(J + 1) % N], E[(J + 1) % N], E[J], FVector2f(0, V0), FVector2f(0, V1), FVector2f(1, V1), FVector2f(1, V0), FVector(0, Radial.Y, Radial.Z));
		}
	}

	// Ring in the XY plane: top at z = 0, walls down to z = -depth. Walls and top use separate vertices. Tunable: ring constants.
	void BuildGroundRing(FPSMeshBuilder& B)
	{
		const double Ri = PSWell::GroundRing::Inner * PSConvert::K, Ro = PSWell::GroundRing::Outer * PSConvert::K, D = PSWell::GroundRing::Depth * PSConvert::K;
		const int32 N = kRingSegments;
		// Pt: point of a ring of radius Rad at height Z, segment J; Uv: planar texture coordinate, kRingUvCm cm per UV unit.
		auto Pt = [&](int32 J, double Rad, double Z) { const double Th = 2.0 * PI * J / N; return FVector(Rad * FMath::Cos(Th), Rad * FMath::Sin(Th), Z); };
		auto Uv = [&](const FVector& P) { return FVector2f(float(P.X / kRingUvCm), float(P.Y / kRingUvCm)); };
		// Top face.
		TArray<int32> TI, TO;
		for (int32 J = 0; J < N; J++) { TI.Add(B.AddVertex(Pt(J, Ri, 0))); TO.Add(B.AddVertex(Pt(J, Ro, 0))); }
		for (int32 J = 0; J < N; J++)
		{
			const int32 K1 = (J + 1) % N;
			B.AddQuad(TI[J], TO[J], TO[K1], TI[K1], Uv(Pt(J, Ri, 0)), Uv(Pt(J, Ro, 0)), Uv(Pt(K1, Ro, 0)), Uv(Pt(K1, Ri, 0)), FVector(0, 0, 1));
		}
		// Walls: inner faces the axis (-radial), outer faces away (+radial).
		for (const double Sign : { -1.0, 1.0 })
		{
			const double Rad = Sign < 0 ? Ri : Ro;
			TArray<int32> Up, Dn;
			for (int32 J = 0; J < N; J++) { Up.Add(B.AddVertex(Pt(J, Rad, 0))); Dn.Add(B.AddVertex(Pt(J, Rad, -D))); }
			for (int32 J = 0; J < N; J++)
			{
				const int32 K1 = (J + 1) % N;
				const FVector Mid = Pt(J, Rad, 0) + Pt(J + 1, Rad, 0);
				const FVector Hint(Sign * Mid.X, Sign * Mid.Y, 0.0);
				const float U0 = float(J) / N * 8.0f, U1 = float(J + 1) / N * 8.0f;
				B.AddQuad(Up[J], Up[K1], Dn[K1], Dn[J], FVector2f(U0, 0), FVector2f(U1, 0), FVector2f(U1, 1), FVector2f(U0, 1), Hint);
			}
		}
	}

	// ---- template meshes: contour in the Roblox gate frame (studs), extruded along +Z by Depth starting at Z0.

	// Twice the signed area of the polygon (shoelace sum): positive for counter-clockwise order, negative for clockwise, in the units of the points squared.
	double SignedArea2(const TArray<FVector2D>& Poly)
	{
		double A = 0.0;
		for (int32 I = 0; I < Poly.Num(); I++) { const FVector2D& P = Poly[I]; const FVector2D& Q = Poly[(I + 1) % Poly.Num()]; A += P.X * Q.Y - Q.X * P.Y; }
		return A;
	}

	// Ear clipping of a simple CCW polygon; returns triangles as index triples. Collinear vertices are dropped without a triangle.
	void EarClip(const TArray<FVector2D>& P, TArray<FIntVector>& OutTris)
	{
		auto Cross = [&](int32 A, int32 B, int32 C) { return (P[B].X - P[A].X) * (P[C].Y - P[A].Y) - (P[B].Y - P[A].Y) * (P[C].X - P[A].X); };
		TArray<int32> Idx;
		for (int32 I = 0; I < P.Num(); I++) Idx.Add(I);
		constexpr double Eps = 1e-9;
		while (Idx.Num() > 3)
		{
			bool bClipped = false;
			const int32 N = Idx.Num();
			for (int32 K = 0; K < N && !bClipped; K++)
			{
				const int32 A = Idx[(K + N - 1) % N], B = Idx[K], C = Idx[(K + 1) % N];
				if (Cross(A, B, C) <= Eps) continue; // reflex or collinear: not an ear
				bool bInside = false;
				for (int32 M = 0; M < N && !bInside; M++)
				{
					const int32 Q = Idx[M];
					if (Q == A || Q == B || Q == C) continue;
					const double D1 = (P[B].X - P[A].X) * (P[Q].Y - P[A].Y) - (P[B].Y - P[A].Y) * (P[Q].X - P[A].X);
					const double D2 = (P[C].X - P[B].X) * (P[Q].Y - P[B].Y) - (P[C].Y - P[B].Y) * (P[Q].X - P[B].X);
					const double D3 = (P[A].X - P[C].X) * (P[Q].Y - P[C].Y) - (P[A].Y - P[C].Y) * (P[Q].X - P[C].X);
					bInside = D1 > Eps && D2 > Eps && D3 > Eps;
				}
				if (bInside) continue;
				OutTris.Add(FIntVector(A, B, C));
				Idx.RemoveAt(K);
				bClipped = true;
			}
			if (bClipped) continue;
			// No ear: drop a collinear vertex, otherwise give up (reported by the area check of the caller).
			bool bDropped = false;
			for (int32 K = 0; K < N && !bDropped; K++)
				if (FMath::Abs(Cross(Idx[(K + N - 1) % N], Idx[K], Idx[(K + 1) % N])) <= Eps) { Idx.RemoveAt(K); bDropped = true; }
			if (!bDropped) break;
		}
		if (Idx.Num() == 3) OutTris.Add(FIntVector(Idx[0], Idx[1], Idx[2]));
	}

	// Builds the extrusion: front cap at Z1 (normal +Z), back cap at Z0 (normal -Z), one flat quad per contour edge.
	// Roblox-frame triangles (cross outward) -> ToUEMeshVertex -> same order, checked against ToUEDir(normal).
	// Returns the cap area error (polygon area minus triangulation area), expected 0.
	double BuildExtrusion(FPSMeshBuilder& B, TArray<FVector2D> Contour, double Z0, double Z1)
	{
		if (SignedArea2(Contour) < 0.0) Algo::Reverse(Contour); // three.js does the same: contour made CCW
		TArray<FIntVector> Tris;
		EarClip(Contour, Tris);
		double TriArea2 = 0.0;
		for (const FIntVector& T : Tris)
			TriArea2 += (Contour[T.Y].X - Contour[T.X].X) * (Contour[T.Z].Y - Contour[T.X].Y) - (Contour[T.Y].Y - Contour[T.X].Y) * (Contour[T.Z].X - Contour[T.X].X);

		// Adds one Roblox triangle (A, B, C counter-clockwise from outside) to the mesh.
		auto AddRbxTri = [&](int32 VA, int32 VB, int32 VC, const FVector& A, const FVector& Bp, const FVector& C, FVector2f Ua, FVector2f Ub, FVector2f Uc)
		{
			const FVector NRbx = FVector::CrossProduct(Bp - A, C - A).GetSafeNormal();
			B.AddTri(VA, VB, VC, Ua, Ub, Uc, PSConvert::ToUEDir(NRbx), EOrient::Check); // same order as in the Roblox frame
		};
		auto Uv = [](const FVector2D& P) { return FVector2f(float(P.X / 10.0), float(P.Y / 10.0)); };

		// Caps (shared vertices inside a cap, separate from the sides).
		TArray<int32> Front, Back;
		for (const FVector2D& P : Contour)
		{
			Front.Add(B.AddVertex(PSConvert::ToUEMeshVertex(FVector(P.X, P.Y, Z1))));
			Back.Add(B.AddVertex(PSConvert::ToUEMeshVertex(FVector(P.X, P.Y, Z0))));
		}
		for (const FIntVector& T : Tris)
		{
			auto F = [&](int32 I) { return FVector(Contour[I].X, Contour[I].Y, Z1); };
			auto K = [&](int32 I) { return FVector(Contour[I].X, Contour[I].Y, Z0); };
			AddRbxTri(Front[T.X], Front[T.Y], Front[T.Z], F(T.X), F(T.Y), F(T.Z), Uv(Contour[T.X]), Uv(Contour[T.Y]), Uv(Contour[T.Z]));
			AddRbxTri(Back[T.X], Back[T.Z], Back[T.Y], K(T.X), K(T.Z), K(T.Y), Uv(Contour[T.X]), Uv(Contour[T.Z]), Uv(Contour[T.Y])); // back cap faces -Z: its own order is the opposite of the front cap
		}
		// Sides.
		double Along = 0.0;
		for (int32 I = 0; I < Contour.Num(); I++)
		{
			const FVector2D& P0 = Contour[I]; const FVector2D& P1 = Contour[(I + 1) % Contour.Num()];
			const FVector A(P0.X, P0.Y, Z0), Bp(P1.X, P1.Y, Z0), C(P1.X, P1.Y, Z1), D(P0.X, P0.Y, Z1);
			const double Len = FVector2D::Distance(P0, P1);
			const float U0 = float(Along / 10.0), U1 = float((Along + Len) / 10.0);
			const float V0 = float(Z0 / 10.0), V1 = float(Z1 / 10.0);
			const int32 VA = B.AddVertex(PSConvert::ToUEMeshVertex(A)), VB = B.AddVertex(PSConvert::ToUEMeshVertex(Bp));
			const int32 VC = B.AddVertex(PSConvert::ToUEMeshVertex(C)), VD = B.AddVertex(PSConvert::ToUEMeshVertex(D));
			AddRbxTri(VA, VB, VC, A, Bp, C, FVector2f(U0, V0), FVector2f(U1, V0), FVector2f(U1, V1));
			AddRbxTri(VA, VC, VD, A, C, D, FVector2f(U0, V0), FVector2f(U1, V1), FVector2f(U0, V1));
			Along += Len;
		}
		return (SignedArea2(Contour) - TriArea2) * 0.5;
	}

	// Gate block contour (main.ts archBlockGeometry): bottom edge at SPRING with the arch bump, up to GATE_H. Constants from PSWell::Gate.
	TArray<FVector2D> ArchBlockContour()
	{
		using namespace PSWell::Gate;
		const double Hw = GateW * 0.5;
		TArray<FVector2D> P;
		P.Add(FVector2D(-Hw, Spring));
		const int32 Steps = kArchBlockCurveSegments * 2;
		for (int32 I = 0; I <= Steps; I++) // arc from angle PI to 0 over the top; the first point equals (-ArchR, Spring)
		{
			const double A = PI - PI * I / Steps;
			P.Add(FVector2D(ArchR * FMath::Cos(A), Spring + (I == 0 || I == Steps ? 0.0 : ArchR * FMath::Sin(A))));
		}
		P.Add(FVector2D(Hw, Spring));
		P.Add(FVector2D(Hw, GateH));
		P.Add(FVector2D(-Hw, GateH));
		return P;
	}

	// Transom contour (main.ts transomGeometry): half disc of radius ArchR - TransomInset on y = SPRING.
	TArray<FVector2D> TransomContour()
	{
		using namespace PSWell::Gate;
		const double R = ArchR - TransomInset;
		TArray<FVector2D> P;
		const int32 Steps = kTransomCurveSegments * 2;
		for (int32 I = 0; I <= Steps; I++)
		{
			const double A = PI - PI * I / Steps;
			P.Add(FVector2D(R * FMath::Cos(A), Spring + (I == 0 || I == Steps ? 0.0 : R * FMath::Sin(A))));
		}
		return P;
	}

	// ===================================================== asset helpers

	// Saves the package of an asset to its .uasset file. Returns false (and logs) on failure.
	bool SaveAsset(UObject* Asset)
	{
		UPackage* Pkg = Asset->GetOutermost();
		const FString File = FPackageName::LongPackageNameToFilename(Pkg->GetName(), FPackageName::GetAssetPackageExtension());
		FSavePackageArgs Args;
		Args.TopLevelFlags = RF_Public | RF_Standalone;
		Args.SaveFlags = SAVE_NoError;
		Pkg->FullyLoad();
		const bool bSaved = UPackage::SavePackage(Pkg, Asset, *File, Args);
		if (!bSaved) { UE_LOG(LogPSMakeAssets, Error, TEXT("Failed to save %s"), *File); return false; }
		return true;
	}

	// Finds the asset or creates a new one with Create(Package, Name, Flags). bCreated tells which happened (the update path keeps the object, so no duplicates).
	template <class T>
	T* FindOrCreate(const FString& Dir, const FString& Name, bool& bCreated, TFunctionRef<T*(UPackage*, FName, EObjectFlags)> Create)
	{
		const FString PackageName = Dir / Name;
		T* Existing = LoadObject<T>(nullptr, *(PackageName + TEXT(".") + Name), nullptr, LOAD_Quiet | LOAD_NoWarn);
		bCreated = (Existing == nullptr);
		if (Existing) return Existing;
		UPackage* Pkg = CreatePackage(*PackageName);
		T* NewAsset = Create(Pkg, FName(*Name), RF_Public | RF_Standalone | RF_Transactional);
		if (NewAsset) FAssetRegistryModule::AssetCreated(NewAsset);
		return NewAsset;
	}

	// ===================================================== input assets (Enhanced Input)

	// Folder of the input assets and the key map. Manually changeable: the keys (second column); the action names are used by APSViewController.
	const TCHAR* const kInputDir = TEXT("/ParametricScenes/Input");
	struct FPSKeyMap { const TCHAR* Action; FKey Key; };
	constexpr int32 kNumActions = 9;
	const FPSKeyMap kKeyMaps[kNumActions] = {
		{ TEXT("IA_PS_View1"), EKeys::One }, { TEXT("IA_PS_View2"), EKeys::Two }, { TEXT("IA_PS_View3"), EKeys::Three },
		{ TEXT("IA_PS_Top"), EKeys::T }, { TEXT("IA_PS_Player"), EKeys::P }, { TEXT("IA_PS_Preview"), EKeys::V }, { TEXT("IA_PS_Reset"), EKeys::R },
		{ TEXT("IA_PS_Storm"), EKeys::N }, { TEXT("IA_PS_Strike"), EKeys::L } }; // T13: storm on / off, one lightning strike

	// Created / updated input assets (filled by MakeInputAssets; used when the level actors are linked).
	UInputMappingContext* GContext = nullptr;
	UInputAction* GActions[kNumActions] = {};

	// Creates (or updates in place) the 9 boolean actions IA_PS_* and IMC_PS with the 9 key mappings of kKeyMaps; saves them.
	// Returns the number of errors. Manually changeable: kKeyMaps.
	int32 MakeInputAssets()
	{
		int32 Errors = 0;
		bool bCreated = false;
		for (int32 I = 0; I < kNumActions; I++)
		{
			const FString Name = kKeyMaps[I].Action;
			UInputAction* IA = FindOrCreate<UInputAction>(kInputDir, Name, bCreated, [](UPackage* Pkg, FName N, EObjectFlags F) { return NewObject<UInputAction>(Pkg, N, F); });
			if (!IA) { UE_LOG(LogPSMakeAssets, Error, TEXT("cannot create %s"), *Name); Errors++; continue; }
			IA->ValueType = EInputActionValueType::Boolean;
			IA->MarkPackageDirty();
			if (!SaveAsset(IA)) Errors++;
			GActions[I] = IA;
		}
		UInputMappingContext* IMC = FindOrCreate<UInputMappingContext>(kInputDir, TEXT("IMC_PS"), bCreated, [](UPackage* Pkg, FName N, EObjectFlags F) { return NewObject<UInputMappingContext>(Pkg, N, F); });
		if (!IMC) { UE_LOG(LogPSMakeAssets, Error, TEXT("cannot create IMC_PS")); return Errors + 1; }
		IMC->UnmapAll();
		for (int32 I = 0; I < kNumActions; I++) if (GActions[I]) IMC->MapKey(GActions[I], kKeyMaps[I].Key);
		IMC->MarkPackageDirty();
		if (!SaveAsset(IMC)) Errors++;
		GContext = IMC;
		UE_LOG(LogPSMakeAssets, Display, TEXT("input: %d actions + IMC_PS (%d mappings) %s"), kNumActions, IMC->GetMappings().Num(), bCreated ? TEXT("created") : TEXT("updated"));
		return Errors;
	}

	// ===================================================== panel widget blueprint

	// Folder and name of the panel Widget Blueprint. Change together with APSPlayerController::PanelClass.
	const TCHAR* const kUIDir = TEXT("/ParametricScenes/UI");
	const TCHAR* const kPanelAssetName = TEXT("WBP_PS_Panel");

	// Creates WBP_PS_Panel (Widget Blueprint, parent UPSPanelWidget) when missing and compiles + saves it. The UI tree is built in C++ (UPSPanelWidget::BuildUI),
	// so the Blueprint is an empty child: it can be opened in the UMG designer and given another RebuildInterval / colours / width (class defaults).
	// An existing asset is only recompiled (manual edits stay). Returns the number of errors.
	int32 MakeWidgetAsset()
	{
		bool bCreated = false;
		UWidgetBlueprint* BP = FindOrCreate<UWidgetBlueprint>(kUIDir, kPanelAssetName, bCreated, [](UPackage* Pkg, FName N, EObjectFlags F)
		{
			return Cast<UWidgetBlueprint>(FKismetEditorUtilities::CreateBlueprint(UPSPanelWidget::StaticClass(), Pkg, N, BPTYPE_Normal, UWidgetBlueprint::StaticClass(), UWidgetBlueprintGeneratedClass::StaticClass()));
		});
		if (!BP) { UE_LOG(LogPSMakeAssets, Error, TEXT("cannot create %s"), kPanelAssetName); return 1; }
		BP->bCanCallInitializedWithoutPlayerContext = true;
		FKismetEditorUtilities::CompileBlueprint(BP);
		int32 Errors = 0;
		if (BP->Status == BS_Error) { UE_LOG(LogPSMakeAssets, Error, TEXT("%s: compile failed (BS_Error)"), kPanelAssetName); Errors++; }
		BP->MarkPackageDirty();
		if (!SaveAsset(BP)) Errors++;
		const bool bOkClass = BP->GeneratedClass && BP->GeneratedClass->IsChildOf(UPSPanelWidget::StaticClass());
		if (!bOkClass) { UE_LOG(LogPSMakeAssets, Error, TEXT("%s: generated class is not a UPSPanelWidget"), kPanelAssetName); Errors++; }
		UE_LOG(LogPSMakeAssets, Display, TEXT("widget: %s %s (parent %s)"), kPanelAssetName, bCreated ? TEXT("created") : TEXT("updated"), BP->ParentClass ? *BP->ParentClass->GetName() : TEXT("none"));
		return Errors;
	}

	// Tag / label of the camera and the view controller in the level.
	const TCHAR* const kCameraActorName = TEXT("PS_Camera");
	const TCHAR* const kViewActorName = TEXT("PS_ViewController");
	const TCHAR* const kStormActorName = TEXT("PS_Storm");

	// Adds the view actors a level needs (camera, view controller, game mode) to a level world, only what is missing (manual edits stay): the CineCamera PS_Camera (configured by
	// APSViewController::ConfigureCineCamera: 36 x 20.25 sensor, constrained aspect, no DOF), the APSViewController PS_ViewController (linked to the scene,
	// the camera and the input assets), the APSStormActor PS_Storm (T13: linked to the scene, sun, sky light, atmosphere and the weather assets) and the World Settings
	// GameMode override APSGameMode. Returns false and logs on failure.
	// bOutChanged (optional) is set when anything was added or linked (the caller saves only then). Manually changeable: the camera start position (spawn line), which game mode is used.
	bool EnsureViewActors(UWorld* World, bool* bOutChanged = nullptr)
	{
		FActorSpawnParameters SP;
		SP.ObjectFlags |= RF_Transactional;
		APSSceneActor* Scene = nullptr;
		ACineCameraActor* Cam = nullptr;
		APSViewController* Ctrl = nullptr;
		APSStormActor* Storm = nullptr;
		for (TActorIterator<APSSceneActor> It(World); It; ++It) { Scene = *It; break; }
		for (TActorIterator<APSStormActor> It(World); It; ++It) { Storm = *It; break; }
		for (TActorIterator<ACineCameraActor> It(World); It; ++It) if (It->Tags.Contains(kCameraActorName) || It->GetFName() == kCameraActorName) { Cam = *It; break; }
		for (TActorIterator<APSViewController> It(World); It; ++It) { Ctrl = *It; break; }
		bool bSpawnedCam = false, bSpawnedCtrl = false;
		if (!Cam)
		{
			FActorSpawnParameters CP = SP; CP.Name = kCameraActorName;
			Cam = World->SpawnActor<ACineCameraActor>(FVector::ZeroVector, FRotator::ZeroRotator, CP);
			if (!Cam) { UE_LOG(LogPSMakeAssets, Error, TEXT("cannot spawn PS_Camera")); return false; }
			Cam->Tags.AddUnique(kCameraActorName);
			bSpawnedCam = true;
			Cam->Tags.AddUnique(kCameraActorName);
		}
		if (bSpawnedCam) APSViewController::ConfigureCineCamera(Cam);
		if (!Ctrl)
		{
			FActorSpawnParameters VP = SP; VP.Name = kViewActorName;
			Ctrl = World->SpawnActor<APSViewController>(FVector::ZeroVector, FRotator::ZeroRotator, VP);
			if (!Ctrl) { UE_LOG(LogPSMakeAssets, Error, TEXT("cannot spawn APSViewController")); return false; }
			Ctrl->SetActorLabel(kViewActorName);
			Ctrl->Tags.AddUnique(kViewActorName);
			bSpawnedCtrl = true;
		}
		bool bSpawnedStorm = false;
		if (!Storm)
		{
			FActorSpawnParameters StP = SP; StP.Name = kStormActorName;
			Storm = World->SpawnActor<APSStormActor>(FVector::ZeroVector, FRotator::ZeroRotator, StP);
			if (!Storm) { UE_LOG(LogPSMakeAssets, Error, TEXT("cannot spawn APSStormActor")); return false; }
			Storm->SetActorLabel(kStormActorName);
			Storm->Tags.AddUnique(kStormActorName);
			bSpawnedStorm = true;
		}
		// Links are written only when the field is empty, so manual edits survive a second run (StartView, a re-linked camera, ...).
		bool bChanged = bSpawnedCam || bSpawnedCtrl || bSpawnedStorm;
		const auto Fill = [&bChanged](auto& Field, auto* Value) { if (!Field && Value) { Field = Value; bChanged = true; } };
		Fill(Ctrl->Scene, Scene);
		Fill(Ctrl->Camera, Cam);
		Fill(Ctrl->MappingContext, GContext);
		Fill(Ctrl->ActionView1, GActions[0]); Fill(Ctrl->ActionView2, GActions[1]); Fill(Ctrl->ActionView3, GActions[2]); Fill(Ctrl->ActionTop, GActions[3]);
		Fill(Ctrl->ActionPlayer, GActions[4]); Fill(Ctrl->ActionPreview, GActions[5]); Fill(Ctrl->ActionReset, GActions[6]);
		Fill(Ctrl->ActionStorm, GActions[7]); Fill(Ctrl->ActionStrike, GActions[8]);
		// T13: the storm actor: links to the level (only empty ones) and hard references to the weather assets (the cooker follows them from the level)
		Fill(Ctrl->Storm, Storm);
		{
			ADirectionalLight* Sun = nullptr; ASkyLight* SkyL = nullptr; ASkyAtmosphere* Atmo = nullptr;
			for (TActorIterator<ADirectionalLight> It(World); It; ++It) { Sun = *It; break; }
			for (TActorIterator<ASkyLight> It(World); It; ++It) { SkyL = *It; break; }
			for (TActorIterator<ASkyAtmosphere> It(World); It; ++It) { Atmo = *It; break; }
			Fill(Storm->Scene, Scene); Fill(Storm->Sun, Sun); Fill(Storm->SkyLight, SkyL); Fill(Storm->Atmosphere, Atmo);
			Fill(Storm->WeatherCollection, LoadObject<UMaterialParameterCollection>(nullptr, APSStormActor::WeatherCollectionPath));
			Fill(Storm->RainSystem, LoadObject<UNiagaraSystem>(nullptr, APSStormActor::RainSystemPath));
			Fill(Storm->SplashSystem, LoadObject<UNiagaraSystem>(nullptr, APSStormActor::SplashSystemPath));
			Fill(Storm->CloudMaterial, LoadObject<UMaterialInterface>(nullptr, APSStormActor::CloudMaterialPath));
			Fill(Storm->BoltMaterial, LoadObject<UMaterialInterface>(nullptr, APSStormActor::BoltMaterialPath));
			Fill(Storm->BoltMesh, LoadObject<UStaticMesh>(nullptr, APSStormActor::BoltMeshPath));
		}
		// Hard reference to the panel Blueprint class (the cooker follows it from the level, a soft path would leave WBP_PS_Panel out of a package). Only an empty field is filled.
		if (!Ctrl->PanelWidgetClass)
		{
			const FString PanelClassPath = FString::Printf(TEXT("%s/%s.%s_C"), kUIDir, kPanelAssetName, kPanelAssetName);
			if (UClass* PanelCls = LoadClass<UPSPanelWidget>(nullptr, *PanelClassPath)) { Ctrl->PanelWidgetClass = PanelCls; bChanged = true; }
			else UE_LOG(LogPSMakeAssets, Warning, TEXT("%s does not load, PanelWidgetClass of the view controller left empty"), *PanelClassPath);
		}
		AWorldSettings* WS = World->GetWorldSettings();
		if (!WS) { UE_LOG(LogPSMakeAssets, Error, TEXT("no World Settings")); return false; }
		if (!WS->DefaultGameMode) { WS->DefaultGameMode = APSGameMode::StaticClass(); bChanged = true; }
		if (bOutChanged) *bOutChanged = bChanged;
		UE_LOG(LogPSMakeAssets, Display, TEXT("view actors: spawned camera=%d controller=%d storm=%d (0 = already in the level, kept)"), bSpawnedCam ? 1 : 0, bSpawnedCtrl ? 1 : 0, bSpawnedStorm ? 1 : 0);
		return true;
	}

	// ===================================================== the level

	// Content path of the level (plugin Content/Maps) and the tag / label of the scene actor. Change together with the docs.
	const TCHAR* const kLevelPackage = TEXT("/ParametricScenes/Maps/L_WellSanctuary");
	const TCHAR* const kSceneActorName = TEXT("PS_WellSanctuary");

	// ===================================================== the maker
	bool BuildLevelFile(const FString& File);
	bool AugmentLevel(const FString& File);

	// Opens the existing level file, adds the missing view actors (EnsureViewActors) and saves it. Everything else in the level is kept.
	// A copy File.bak is written before the save and removed after a successful one.
	bool AugmentLevel(const FString& File)
	{
		UPackage* Pkg = LoadPackage(nullptr, *File, LOAD_None);
		UWorld* World = Pkg ? UWorld::FindWorldInPackage(Pkg) : nullptr;
		if (!World) { UE_LOG(LogPSMakeAssets, Error, TEXT("cannot load the level %s"), *File); return false; }
		World->AddToRoot();
		UWorld::InitializationValues IVS;
		IVS.InitializeScenes(false).AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).EnableTraceCollision(false).SetTransactional(false).CreateFXSystem(false);
		World->InitWorld(IVS);
		bool bChanged = false;
		const bool bOk = EnsureViewActors(World, &bChanged);
		bool bSaved = false;
		if (bOk && !bChanged) { UE_LOG(LogPSMakeAssets, Display, TEXT("level: nothing to add, not saved")); bSaved = true; }
		else if (bOk)
		{
			const FString Backup = File + TEXT(".bak");
			IFileManager::Get().Copy(*Backup, *File);
			FSavePackageArgs Args;
			Args.TopLevelFlags = RF_Public | RF_Standalone;
			Args.SaveFlags = SAVE_NoError;
			bSaved = UPackage::SavePackage(Pkg, World, *File, Args);
			if (bSaved) IFileManager::Get().Delete(*Backup, false, true, true);
			else UE_LOG(LogPSMakeAssets, Error, TEXT("Failed to save %s (backup kept as .bak)"), *File);
		}
		World->DestroyWorld(false);
		World->RemoveFromRoot();
		return bOk && bSaved;
	}

	// Creates /ParametricScenes/Maps/L_WellSanctuary: an empty (non World Partition) level with minimal sky / light and one APSSceneActor
	// (label and tag PS_WellSanctuary, at 0,0,0, parameters at the defaults; it builds the scene in OnConstruction). An existing level is
	// kept untouched unless bForce (-ForceLevel), so manual edits are never lost. Returns false and logs on failure.
	// Manually changeable: sun direction (SunRotation), SkyLight real-time capture, which sky actors exist (delete/add the spawn lines).
	bool MakeLevel(bool bForce)
	{
		const FString File = FPackageName::LongPackageNameToFilename(kLevelPackage, FPackageName::GetMapPackageExtension());
		// -ForceLevel: the old file is moved to .bak first; the .bak is deleted only after the new level is saved, and put back if anything fails.
		const FString Backup = File + TEXT(".bak");
		bool bHaveBackup = false;
		if (IFileManager::Get().FileExists(*File))
		{
			if (!bForce) { UE_LOG(LogPSMakeAssets, Display, TEXT("level exists, kept: %s (use -ForceLevel to recreate); adding the view actors if missing"), *File); return AugmentLevel(File); }
			IFileManager::Get().Delete(*Backup, false, true, true);
			if (IFileManager::Get().Move(*Backup, *File) == false) { UE_LOG(LogPSMakeAssets, Error, TEXT("cannot move %s to .bak"), *File); return false; }
			bHaveBackup = true;
		}
		const bool bBuilt = BuildLevelFile(File);
		if (bBuilt)
		{
			if (bHaveBackup) IFileManager::Get().Delete(*Backup, false, true, true);
			return true;
		}
		// Failure: remove a partial new file and restore the old level.
		IFileManager::Get().Delete(*File, false, true, true);
		if (bHaveBackup && IFileManager::Get().Move(*File, *Backup)) UE_LOG(LogPSMakeAssets, Warning, TEXT("level build failed: the old level was restored from .bak"));
		return false;
	}

	// Builds and saves the level into File (the actual work of MakeLevel). Returns false and logs on failure.
	bool BuildLevelFile(const FString& File)
	{
		UPackage* Pkg = CreatePackage(kLevelPackage);
		UWorldFactory* Factory = NewObject<UWorldFactory>();
		Factory->WorldType = EWorldType::Inactive;
		Factory->bInformEngineOfWorld = false;
		Factory->bCreateWorldPartition = false;
		Factory->bEnableWorldPartitionStreaming = false;
		UWorld* World = Cast<UWorld>(Factory->FactoryCreateNew(UWorld::StaticClass(), Pkg, FName(TEXT("L_WellSanctuary")), RF_Public | RF_Standalone | RF_Transactional, nullptr, GWarn));
		if (!World) { UE_LOG(LogPSMakeAssets, Error, TEXT("cannot create the world")); return false; }

		// Sun (movable, atmosphere sun light), SkyLight with real-time capture, SkyAtmosphere. Nothing else: the scene brings its own lights.
		const FRotator SunRotation(-45.0, 35.0, 0.0);
		FActorSpawnParameters SP;
		SP.ObjectFlags |= RF_Transactional;
		ADirectionalLight* Sun = World->SpawnActor<ADirectionalLight>(FVector::ZeroVector, SunRotation, SP);
		ASkyLight* Sky = World->SpawnActor<ASkyLight>(FVector(0, 0, 500), FRotator::ZeroRotator, SP);
		ASkyAtmosphere* Atmo = World->SpawnActor<ASkyAtmosphere>(FVector::ZeroVector, FRotator::ZeroRotator, SP);
		if (!Sun || !Sky || !Atmo) { UE_LOG(LogPSMakeAssets, Error, TEXT("cannot spawn sky / sun")); return false; }
		Sun->GetLightComponent()->SetMobility(EComponentMobility::Movable);
		Sun->SetActorLabel(TEXT("Sun"));
		Sky->GetLightComponent()->SetMobility(EComponentMobility::Movable);
		Sky->GetLightComponent()->bRealTimeCapture = true;
		Sky->SetActorLabel(TEXT("SkyLight"));
		Atmo->SetActorLabel(TEXT("SkyAtmosphere"));

		FActorSpawnParameters SceneSP = SP;
		SceneSP.Name = kSceneActorName;
		APSSceneActor* Scene = World->SpawnActor<APSSceneActor>(FVector::ZeroVector, FRotator::ZeroRotator, SceneSP);
		if (!Scene) { UE_LOG(LogPSMakeAssets, Error, TEXT("cannot spawn APSSceneActor")); return false; }
		Scene->SetActorLabel(kSceneActorName);
		Scene->Tags.AddUnique(kSceneActorName);
		Scene->Rebuild(); // already built in OnConstruction; explicit so the log shows the numbers
		UE_LOG(LogPSMakeAssets, Display, TEXT("level: %d parts, %d buckets, %d lights, %d beams, ground %d, Rebuild %.2f ms"),
			Scene->LastPartCount, Scene->LastBucketCount, Scene->LastLightCount, Scene->LastBeamCount, Scene->LastGroundCount, Scene->LastRebuildMs);

		if (!EnsureViewActors(World)) return false;

		FSavePackageArgs Args;
		Args.TopLevelFlags = RF_Public | RF_Standalone;
		Args.SaveFlags = SAVE_NoError;
		const bool bSaved = UPackage::SavePackage(Pkg, World, *File, Args);
		if (!bSaved) { UE_LOG(LogPSMakeAssets, Error, TEXT("Failed to save %s"), *File); return false; }
		UE_LOG(LogPSMakeAssets, Display, TEXT("level saved: %s"), *File);
		return true;
	}


	class FPSAssetMaker
	{
	public:
		int32 Errors = 0;

		// Materials first (meshes reference them), then meshes, then the storm assets (T13; the collection is needed by M_PS_Base, so it comes first).
		void Run()
		{
			WeatherCollection = PSWeatherAssets::MakeCollection(Errors);
			MakeBaseAndInstances();
			MakeNeon();
			MakeBeam();
			MakeMeshes();
			Errors += PSWeatherAssets::MakeStormAssets(WeatherCollection);
		}

	private:
		UMaterial* BaseMaterial = nullptr;
		UMaterial* NeonMaterial = nullptr;
		UMaterial* BeamMaterial = nullptr;
		UMaterialInterface* PlasticInstance = nullptr;
		UMaterialParameterCollection* WeatherCollection = nullptr;

		// Logs an error and counts it; a non-zero Errors makes the commandlet (and make_assets.ps1) return 1.
		void Fail(const FString& Msg) { Errors++; UE_LOG(LogPSMakeAssets, Error, TEXT("%s"), *Msg); }

		// Usage flag of the material for instanced static meshes (there is no separate flag for plain static meshes: they always work).
		// Instances inherit it from the parent; CheckMaterialUsage on a MaterialInstance flags the parent if needed.
		void SetUsage(UMaterialInterface* M) { M->CheckMaterialUsage(MATUSAGE_InstancedStaticMeshes); }

		// Saves the asset package; a failed write is counted as an error (Fail), so the commandlet returns 1.
		void Save(UObject* Asset) { if (!SaveAsset(Asset)) Fail(FString::Printf(TEXT("save failed: %s"), *Asset->GetPathName())); }

		// Finds or creates an empty UMaterial (expressions removed on update) for the given name.
		UMaterial* PrepareMaterial(const FString& Name)
		{
			bool bCreated = false;
			UMaterial* M = FindOrCreate<UMaterial>(kMaterialDir, Name, bCreated, [](UPackage* Pkg, FName N, EObjectFlags F)
			{
				UMaterialFactoryNew* Factory = NewObject<UMaterialFactoryNew>();
				return Cast<UMaterial>(Factory->FactoryCreateNew(UMaterial::StaticClass(), Pkg, N, F, nullptr, GWarn));
			});
			if (!M) { Fail(FString::Printf(TEXT("cannot create material %s"), *Name)); return nullptr; }
			if (!bCreated) UMaterialEditingLibrary::DeleteAllMaterialExpressions(M);
			UE_LOG(LogPSMakeAssets, Display, TEXT("%s material %s"), bCreated ? TEXT("created") : TEXT("updating"), *Name);
			return M;
		}

		// Creates a material expression of class T in material M at graph position (X, Y); the position only affects the editor layout.
		template <class T> T* Node(UMaterial* M, int32 X, int32 Y)
		{
			return Cast<T>(UMaterialEditingLibrary::CreateMaterialExpression(M, T::StaticClass(), X, Y));
		}

		// Scalar parameter node.
		UMaterialExpressionScalarParameter* Scalar(UMaterial* M, const TCHAR* Name, float Default, int32 X, int32 Y)
		{
			UMaterialExpressionScalarParameter* S = Node<UMaterialExpressionScalarParameter>(M, X, Y);
			S->ParameterName = Name; S->DefaultValue = Default;
			return S;
		}

		// Instance colour node: PerInstanceCustomData[0..2] (RGB, linear). Without instance data (a StaticMeshActor made by Bake) the node returns its default input = vector parameter BakeColor read from CustomPrimitiveData[0..3] (SetDefaultCustomPrimitiveDataVector4), so one material serves the ISM buckets and the baked actors. Changeable: kDefaultBaseColor, APSSceneActor::BakeColorPrimitiveIndex.
		UMaterialExpressionPerInstanceCustomData3Vector* InstanceColor(UMaterial* M, int32 X, int32 Y)
		{
			UMaterialExpressionVectorParameter* Bake = Node<UMaterialExpressionVectorParameter>(M, X - 250, Y + 120);
			Bake->ParameterName = TEXT("BakeColor");
			Bake->DefaultValue = kDefaultBaseColor;
			Bake->bUseCustomPrimitiveData = true;
			Bake->PrimitiveDataIndex = (uint8)APSSceneActor::BakeColorPrimitiveIndex;
			UMaterialExpressionPerInstanceCustomData3Vector* C = Node<UMaterialExpressionPerInstanceCustomData3Vector>(M, X, Y);
			C->DataIndex = 0;
			C->ConstDefaultValue = kDefaultBaseColor;
			C->DefaultValue.Connect(0, Bake);
			return C;
		}

		// Recompiles and logs shader compile errors; counts them.
		void Compile(UMaterial* M)
		{
			UMaterialEditingLibrary::LayoutMaterialExpressions(M);
			const TArray<FString> Errs = UMaterialEditingLibrary::RecompileMaterial(M);
			for (const FString& E : Errs) Fail(FString::Printf(TEXT("%s compile error: %s"), *M->GetName(), *E));
			Save(M);
		}

		// M_PS_Base: BaseColor = PerInstanceCustomData[0..2], Roughness / Metallic scalar parameters; T13: both pass through the wet look of MPC_PS_Weather
		// (PSWeatherAssets::AddWetness: Wetness 0 = exactly the dry values), the MI_PS_* get their wet look (kWetLooks). Changeable: kBaseRoughness / kBaseMetallic (defaults only).
		void MakeBaseAndInstances()
		{
			BaseMaterial = PrepareMaterial(TEXT("M_PS_Base"));
			if (!BaseMaterial) return;
			SetUsage(BaseMaterial);
			UMaterialExpression* Color = InstanceColor(BaseMaterial, -400, 0);
			UMaterialExpression* Rough = Scalar(BaseMaterial, TEXT("Roughness"), kBaseRoughness, -400, 200);
			UMaterialExpression* Metal = Scalar(BaseMaterial, TEXT("Metallic"), kBaseMetallic, -400, 300);
			PSWeatherAssets::AddWetness(BaseMaterial, WeatherCollection, Color, Rough);
			UMaterialEditingLibrary::ConnectMaterialProperty(Color, TEXT(""), MP_BaseColor);
			UMaterialEditingLibrary::ConnectMaterialProperty(Rough, TEXT(""), MP_Roughness);
			UMaterialEditingLibrary::ConnectMaterialProperty(Metal, TEXT(""), MP_Metallic);
			Compile(BaseMaterial);

			for (const FMaterialLook& L : kLooks)
			{
				UMaterialInstanceConstant* MI = MakeInstance(FString(TEXT("MI_PS_")) + L.Name, BaseMaterial);
				if (!MI) continue;
				UMaterialEditingLibrary::SetMaterialInstanceScalarParameterValue(MI, TEXT("Roughness"), L.Roughness);
				UMaterialEditingLibrary::SetMaterialInstanceScalarParameterValue(MI, TEXT("Metallic"), L.Metallic);
				PSWeatherAssets::SetWetLook(MI, L.Name);
				SetUsage(MI);
				UMaterialEditingLibrary::UpdateMaterialInstance(MI);
				Save(MI);
				if (FString(L.Name) == TEXT("Plastic")) PlasticInstance = MI;
			}
		}

		// Finds or creates a MaterialInstanceConstant with the given parent (parent re-set on update).
		UMaterialInstanceConstant* MakeInstance(const FString& Name, UMaterial* Parent)
		{
			bool bCreated = false;
			UMaterialInstanceConstant* MI = FindOrCreate<UMaterialInstanceConstant>(kMaterialDir, Name, bCreated, [Parent](UPackage* Pkg, FName N, EObjectFlags F)
			{
				UMaterialInstanceConstantFactoryNew* Factory = NewObject<UMaterialInstanceConstantFactoryNew>();
				Factory->InitialParent = Parent;
				return Cast<UMaterialInstanceConstant>(Factory->FactoryCreateNew(UMaterialInstanceConstant::StaticClass(), Pkg, N, F, nullptr, GWarn));
			});
			if (!MI) { Fail(FString::Printf(TEXT("cannot create instance %s"), *Name)); return nullptr; }
			UMaterialEditingLibrary::SetMaterialInstanceParent(MI, Parent);
			UE_LOG(LogPSMakeAssets, Display, TEXT("%s instance %s"), bCreated ? TEXT("created") : TEXT("updating"), *Name);
			return MI;
		}

		// M_PS_Neon (unlit): Emissive = instance colour * EmissiveStrength; MI_PS_Neon on it. Changeable: kNeonEmissiveStrength.
		void MakeNeon()
		{
			NeonMaterial = PrepareMaterial(TEXT("M_PS_Neon"));
			if (!NeonMaterial) return;
			SetUsage(NeonMaterial);
			NeonMaterial->SetShadingModel(MSM_Unlit);
			UMaterialExpression* Color = InstanceColor(NeonMaterial, -600, 0);
			UMaterialExpression* Strength = Scalar(NeonMaterial, TEXT("EmissiveStrength"), kNeonEmissiveStrength, -600, 200);
			UMaterialExpressionMultiply* Mul = Node<UMaterialExpressionMultiply>(NeonMaterial, -300, 0);
			Mul->A.Connect(0, Color);
			Mul->B.Connect(0, Strength);
			UMaterialEditingLibrary::ConnectMaterialProperty(Mul, TEXT(""), MP_EmissiveColor);
			Compile(NeonMaterial);

			if (UMaterialInstanceConstant* MI = MakeInstance(TEXT("MI_PS_Neon"), NeonMaterial))
			{
				UMaterialEditingLibrary::SetMaterialInstanceScalarParameterValue(MI, TEXT("EmissiveStrength"), kNeonEmissiveStrength);
				SetUsage(MI);
				UMaterialEditingLibrary::UpdateMaterialInstance(MI);
				Save(MI);
			}
		}

		// One ramp term of the piecewise-linear opacity: Saturate((u - U0) / (U1 - U0)) * Delta.
		UMaterialExpression* RampTerm(UMaterial* M, UMaterialExpression* U, double U0, double U1, double Delta, int32 Y)
		{
			UMaterialExpressionSubtract* Sub = Node<UMaterialExpressionSubtract>(M, -800, Y);
			Sub->A.Connect(0, U);
			Sub->ConstB = float(U0);
			UMaterialExpressionMultiply* Scale = Node<UMaterialExpressionMultiply>(M, -650, Y);
			Scale->A.Connect(0, Sub);
			Scale->ConstB = float(1.0 / (U1 - U0));
			UMaterialExpressionSaturate* Sat = Node<UMaterialExpressionSaturate>(M, -500, Y);
			Sat->Input.Connect(0, Scale);
			UMaterialExpressionMultiply* Out = Node<UMaterialExpressionMultiply>(M, -350, Y);
			Out->A.Connect(0, Sat);
			Out->ConstB = float(Delta);
			return Out;
		}

		// M_PS_Beam: translucent, additive, unlit, two-sided. Opacity = piecewise-linear curve of UV.x through kBeamKeys
		// (sum of saturated ramps; Roblox end = 0.08, tail to 0), Emissive = BeamColor * EmissiveStrength. Changeable: kBeamKeys, kBeamDefaultColor.
		void MakeBeam()
		{
			BeamMaterial = PrepareMaterial(TEXT("M_PS_Beam"));
			if (!BeamMaterial) return;
			UMaterial* M = BeamMaterial;
			SetUsage(M);
			M->BlendMode = BLEND_Additive;
			M->SetShadingModel(MSM_Unlit);
			M->TwoSided = true;

			UMaterialExpressionTextureCoordinate* Tc = Node<UMaterialExpressionTextureCoordinate>(M, -1100, 0);
			Tc->CoordinateIndex = 0;
			UMaterialExpressionComponentMask* U = Node<UMaterialExpressionComponentMask>(M, -950, 0);
			U->Input.Connect(0, Tc);
			U->R = true; U->G = false; U->B = false; U->A = false;

			UMaterialExpression* Sum = nullptr;
			for (int32 I = 1; I < 5; I++)
			{
				UMaterialExpression* Term = RampTerm(M, U, kBeamKeys[I - 1].U, kBeamKeys[I].U, kBeamKeys[I].V - kBeamKeys[I - 1].V, 150 * I);
				if (!Sum) { Sum = Term; continue; }
				UMaterialExpressionAdd* Add = Node<UMaterialExpressionAdd>(M, -200, 150 * I);
				Add->A.Connect(0, Sum);
				Add->B.Connect(0, Term);
				Sum = Add;
			}
			// Soft edge: the Roblox beam is a flat ribbon that always faces the camera (FaceCamera); this cone has no such thing, so its silhouette would be a hard line.
			// Facing = |dot(surface normal, direction to the camera)|: 1 where the cone faces the viewer (centre of the shaft), 0 at the silhouette. Opacity = ramp * pow(Facing, EdgeFadePower)
			// (EdgeFadePower is a parameter of M_PS_Beam: 0 = no softening / the old hard edge, bigger = softer, narrower looking shaft). Changeable: kBeamEdgePower.
			UMaterialExpressionPixelNormalWS* Normal = Node<UMaterialExpressionPixelNormalWS>(M, -1100, 450);
			UMaterialExpressionCameraVectorWS* View = Node<UMaterialExpressionCameraVectorWS>(M, -1100, 580);
			UMaterialExpressionDotProduct* Dot = Node<UMaterialExpressionDotProduct>(M, -900, 500);
			Dot->A.Connect(0, Normal);
			Dot->B.Connect(0, View);
			UMaterialExpressionAbs* AbsDot = Node<UMaterialExpressionAbs>(M, -750, 500);
			AbsDot->Input.Connect(0, Dot);
			UMaterialExpressionSaturate* Facing = Node<UMaterialExpressionSaturate>(M, -600, 500);
			Facing->Input.Connect(0, AbsDot);
			UMaterialExpression* EdgePower = Scalar(M, TEXT("EdgeFadePower"), kBeamEdgePower, -600, 580);
			UMaterialExpressionPower* Soft = Node<UMaterialExpressionPower>(M, -450, 500);
			Soft->Base.Connect(0, Facing);
			Soft->Exponent.Connect(0, EdgePower);
			UMaterialExpressionMultiply* Opacity = Node<UMaterialExpressionMultiply>(M, -250, 400);
			Opacity->A.Connect(0, Sum);
			Opacity->B.Connect(0, Soft);
			UMaterialEditingLibrary::ConnectMaterialProperty(Opacity, TEXT(""), MP_Opacity);

			UMaterialExpressionVectorParameter* Color = Node<UMaterialExpressionVectorParameter>(M, -600, 700);
			Color->ParameterName = TEXT("BeamColor");
			Color->DefaultValue = kBeamDefaultColor;
			UMaterialExpression* Strength = Scalar(M, TEXT("EmissiveStrength"), kBeamEmissiveStrength, -600, 850);
			UMaterialExpressionMultiply* Mul = Node<UMaterialExpressionMultiply>(M, -300, 700);
			Mul->A.Connect(0, Color);
			Mul->B.Connect(0, Strength);
			UMaterialEditingLibrary::ConnectMaterialProperty(Mul, TEXT(""), MP_EmissiveColor);
			Compile(M);
		}

		// ---- meshes

		// Builds one mesh from the builder and saves it. Collision: Box / Sphere / None (simple shapes only, see the file header).
		enum class ECollision { None, Box, Sphere, Convex, Complex };
		void MakeMesh(const FString& Name, FPSMeshBuilder& B, ECollision Collision, UMaterialInterface* Material, double ExtraCheck = 0.0)
		{
			B.Finish();
			if (B.WrongWinding > 0) Fail(FString::Printf(TEXT("%s: %d triangles with wrong winding"), *Name, B.WrongWinding));
			if (FMath::Abs(ExtraCheck) > 1e-6) Fail(FString::Printf(TEXT("%s: triangulation area error %g"), *Name, ExtraCheck));

			bool bCreated = false;
			UStaticMesh* SM = FindOrCreate<UStaticMesh>(kMeshDir, Name, bCreated, [](UPackage* Pkg, FName N, EObjectFlags F) { return NewObject<UStaticMesh>(Pkg, N, F); });
			if (!SM) { Fail(FString::Printf(TEXT("cannot create mesh %s"), *Name)); return; }
			SM->GetStaticMaterials().Reset();
			SM->GetStaticMaterials().Add(FStaticMaterial(Material, kSlotName));
			UStaticMesh::FBuildMeshDescriptionsParams Params;
			Params.bBuildSimpleCollision = false;
			Params.bFastBuild = false; // regular editor build (derived data), same path as an imported mesh
			if (!SM->BuildFromMeshDescriptions({ &B.Desc }, Params)) { Fail(FString::Printf(TEXT("%s: BuildFromMeshDescriptions failed"), *Name)); return; }

			SM->CreateBodySetup();
			UBodySetup* Body = SM->GetBodySetup();
			Body->RemoveSimpleCollision();
			if (Collision == ECollision::Box) Body->AggGeom.BoxElems.Add(FKBoxElem(float(kUnit), float(kUnit), float(kUnit)));
			if (Collision == ECollision::Sphere) Body->AggGeom.SphereElems.Add(FKSphereElem(float(kUnit * 0.5)));
			// Cylinder: ONE simple convex hull (2 x kCylinderSegments vertices, axis along Y), cheap for the thousands of instances.
			if (Collision == ECollision::Convex)
			{
				FKConvexElem Hull;
				for (int32 J = 0; J < kCylinderSegments; J++)
				{
					const double Th = 2.0 * PI * J / kCylinderSegments;
					for (const double Sy : { -0.5, 0.5 }) Hull.VertexData.Add(FVector(kUnit * 0.5 * FMath::Cos(Th), Sy * kUnit, kUnit * 0.5 * FMath::Sin(Th)));
				}
				Hull.UpdateElemBox();
				Body->AggGeom.ConvexElems.Add(Hull);
			}
			if (Collision == ECollision::Complex) Body->CollisionTraceFlag = CTF_UseComplexAsSimple;
			Body->InvalidatePhysicsData();
			Body->CreatePhysicsMeshes();

			const FBox Box = SM->GetBoundingBox();
			UE_LOG(LogPSMakeAssets, Display, TEXT("%s mesh %s: %d triangles, bounds min %s max %s"), bCreated ? TEXT("created") : TEXT("updated"), *Name,
				B.Desc.Triangles().Num(), *Box.Min.ToString(), *Box.Max.ToString());
			Save(SM);
		}

		// Builds and saves the 10 meshes (7 + the PSPatches rocks / tuft). Every mesh gets MI_PS_Plastic in its slot (the beam gets M_PS_Beam); collision: Cube box, Sphere sphere,
		// the rest none (see the file header). The transom / arch constants come from PSWell::Gate, the ring from PSWell::GroundRing.
		void MakeMeshes()
		{
			UMaterialInterface* Mat = PlasticInstance ? PlasticInstance : Cast<UMaterialInterface>(BaseMaterial);
			{ FPSMeshBuilder B; BuildCube(B); MakeMesh(TEXT("SM_PS_Cube"), B, ECollision::Box, Mat); }
			{ FPSMeshBuilder B; BuildSphere(B); MakeMesh(TEXT("SM_PS_Sphere"), B, ECollision::Sphere, Mat); }
			{ FPSMeshBuilder B; BuildCylinder(B); MakeMesh(TEXT("SM_PS_Cylinder"), B, ECollision::Convex, Mat); }
			{
				using namespace PSWell::Gate;
				FPSMeshBuilder B;
				const double AreaErr = BuildExtrusion(B, ArchBlockContour(), 0.0, GD);
				MakeMesh(TEXT("SM_PS_ArchBlock"), B, ECollision::Complex, Mat, AreaErr);
			}
			{
				using namespace PSWell::Gate;
				FPSMeshBuilder B;
				const double AreaErr = BuildExtrusion(B, TransomContour(), ZC - TransomBack, ZC - TransomBack + TransomDepth);
				MakeMesh(TEXT("SM_PS_Transom"), B, ECollision::Complex, Mat, AreaErr);
			}
			{ FPSMeshBuilder B; BuildBeamCone(B); MakeMesh(TEXT("SM_PS_BeamCone"), B, ECollision::None, BeamMaterial); }
			{ FPSMeshBuilder B; BuildGroundRing(B); MakeMesh(TEXT("SM_PS_GroundRing"), B, ECollision::Complex, Mat); }
			// T14: rocks and the grass tuft of PSPatches (decor: the actor gives them no collision, so none is built)
			for (int32 V = 0; V < 2; V++)
			{
				PSPatches::FLowPolyMesh M;
				PSPatches::MakeRockMesh(V, M);
				FPSMeshBuilder B;
				BuildLowPoly(B, M, false);
				MakeMesh(PSPatches::kRockMeshes[V], B, ECollision::None, Mat);
			}
			{
				PSPatches::FLowPolyMesh M;
				PSPatches::MakeTuftMesh(M);
				FPSMeshBuilder B;
				BuildLowPoly(B, M, true);
				MakeMesh(PSPatches::kTuftMesh, B, ECollision::None, Mat);
			}
		}
	};
}

// Signature of everything the meshes and materials are generated from: MD5 over the commandlet source, PSConvert and PSWellSanctuary (headers + cpp)
// of the plugin. Empty when a file cannot be read. Manually changeable: the list of files below (add every file whose edit changes the assets).
static FString ComputeAssetSignature()
{
	TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("ParametricScenes"));
	if (!Plugin.IsValid()) return FString();
	const FString Src = Plugin->GetBaseDir() / TEXT("Source");
	const TCHAR* const Files[] = {
		TEXT("ParametricScenesEditor/Private/Commandlets/PSMakeAssetsCommandlet.cpp"),
		TEXT("ParametricScenesEditor/Private/Commandlets/PSWeatherAssets.cpp"), TEXT("ParametricScenesEditor/Private/Commandlets/PSWeatherAssets.h"),
		TEXT("ParametricScenesRuntime/Public/Adapter/PSConvert.h"), TEXT("ParametricScenesRuntime/Private/Adapter/PSConvert.cpp"),
		TEXT("ParametricScenesRuntime/Public/Scenes/PSWellSanctuary.h"), TEXT("ParametricScenesRuntime/Private/Scenes/PSWellSanctuary.cpp"),
		TEXT("ParametricScenesRuntime/Public/Weather/PSStorm.h"), TEXT("ParametricScenesRuntime/Private/Weather/PSStorm.cpp"),
		TEXT("ParametricScenesRuntime/Public/Adapter/PSPatches.h"), TEXT("ParametricScenesRuntime/Private/Adapter/PSPatches.cpp") };
	FMD5 Md5;
	for (const TCHAR* F : Files)
	{
		TArray<uint8> Bytes;
		if (!FFileHelper::LoadFileToArray(Bytes, *(Src / F))) return FString();
		Md5.Update(Bytes.GetData(), Bytes.Num());
	}
	uint8 Digest[16];
	Md5.Final(Digest);
	return BytesToHex(Digest, 16);
}

// Stamp file next to the assets: the signature of the generator the meshes / materials were made with.
static FString AssetStampPath()
{
	return FPaths::ConvertRelativePathToFull(FPackageName::LongPackageNameToFilename(TEXT("/ParametricScenes/ps_assets.stamp"), TEXT("")));
}

// Constructor: the commandlet runs in the editor context (editor modules loaded, no client / server) and logs to the console. Nothing to tune.
UPSMakeAssetsCommandlet::UPSMakeAssetsCommandlet()
{
	IsClient = false;
	IsEditor = true;
	IsServer = false;
	LogToConsole = true;
}

// Runs the maker. Meshes and materials are regenerated only when the generator changed (signature of ComputeAssetSignature differs from the stamp
// Content/ps_assets.stamp, or an asset file is missing): re-saving them every run changes the binaries without any meaning. Switches:
// -ForceAssets regenerates always, -WriteStamp only records the current signature (use after an edit that does not change the assets, e.g. comments),
// -ForceLevel recreates the level. Returns 1 if any error was logged.
int32 UPSMakeAssetsCommandlet::Main(const FString& Params)
{
	UE_LOG(LogPSMakeAssets, Display, TEXT("PSMakeAssets: start"));
	FPSAssetMaker Maker;
	const FString Sig = ComputeAssetSignature();
	const FString Stamp = AssetStampPath();
	FString Old;
	FFileHelper::LoadFileToString(Old, *Stamp);
	bool bAllThere = true;
	for (const TCHAR* N : { TEXT("SM_PS_Cube"), TEXT("SM_PS_Sphere"), TEXT("SM_PS_Cylinder"), TEXT("SM_PS_ArchBlock"), TEXT("SM_PS_Transom"), TEXT("SM_PS_BeamCone"), TEXT("SM_PS_GroundRing"),
		PSPatches::kRockMeshes[0], PSPatches::kRockMeshes[1], PSPatches::kTuftMesh })
		bAllThere &= IFileManager::Get().FileExists(*FPackageName::LongPackageNameToFilename(FString(TEXT("/ParametricScenes/Meshes/")) + N, FPackageName::GetAssetPackageExtension()));
	for (const FString& P : PSWeatherAssets::AssetPackages()) // T13 weather assets
		bAllThere &= IFileManager::Get().FileExists(*FPackageName::LongPackageNameToFilename(P, FPackageName::GetAssetPackageExtension()));
	const bool bForce = FParse::Param(*Params, TEXT("ForceAssets"));
	const bool bUpToDate = !bForce && bAllThere && !Sig.IsEmpty() && Old.TrimStartAndEnd() == Sig;
	if (FParse::Param(*Params, TEXT("WriteStamp"))) { FFileHelper::SaveStringToFile(Sig, *Stamp); UE_LOG(LogPSMakeAssets, Display, TEXT("stamp written: %s"), *Sig); }
	else if (bUpToDate) { UE_LOG(LogPSMakeAssets, Display, TEXT("meshes / materials are up to date (stamp matches), not regenerated (-ForceAssets to force)")); }
	else
	{
		Maker.Run();
		if (Maker.Errors == 0 && !Sig.IsEmpty()) FFileHelper::SaveStringToFile(Sig, *Stamp);
	}
	Maker.Errors += MakeInputAssets();
	Maker.Errors += MakeWidgetAsset();
	if (!MakeLevel(FParse::Param(*Params, TEXT("ForceLevel")))) Maker.Errors++;
	UE_LOG(LogPSMakeAssets, Display, TEXT("PSMakeAssets: done, errors = %d"), Maker.Errors);
	return Maker.Errors == 0 ? 0 : 1;
}
