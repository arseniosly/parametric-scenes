// Test ParametricScenes.Assets: checks the assets made by the PSMakeAssets commandlet (run adapters/unreal/scripts/make_assets.ps1 first).
// Checks: bounds of every SM_PS_* in cm (Cube/Sphere/Cylinder exactly +-50, ArchBlock/Transom = PSConvert::ToUEMeshVertex of the
// Roblox gate-frame box, Beam 0..100 x +-50 with start radius 50*0.3/0.92, GroundRing +-Outer*K and 0..-Depth*K (PSWell::GroundRing)), the cylinder axis is Y, 3 control vertices of each
// template against PSConvert, triangle winding / normals point outward (all convex shapes by centroid, templates and ring by
// plane), UV.x of the beam spans 0..1, 9 MI_PS_* exist with the right parent, M_PS_Beam is additive.
#include "Misc/AutomationTest.h"

#include "Adapter/PSConvert.h"
#include "Engine/StaticMesh.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "MeshDescription.h"
#include "PhysicsEngine/BodySetup.h"
#include "Scenes/PSWellSanctuary.h"
#include "StaticMeshAttributes.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	// Positions in cm may differ from the ideal by float rounding of the mesh storage. Tunable.
	constexpr double kTolCm = 1e-2;

	// One triangle of a mesh description: positions, geometric normal (cross of the UE winding), vertex normals, UVs.
	struct FPSTri
	{
		FVector P[3];
		FVector Cross; // (P1 - P0) x (P2 - P0), unnormalised: points outward for a correctly wound UE triangle
		FVector N[3];
		FVector2f Uv[3];
		FVector Centroid() const { return (P[0] + P[1] + P[2]) / 3.0; }
	};

	// Reads all triangles of LOD 0 from the saved mesh description. Returns false if the mesh has none.
	bool ReadTris(const UStaticMesh* SM, TArray<FPSTri>& Out, TArray<FVector>& OutVerts)
	{
		const FMeshDescription* Desc = SM->GetMeshDescription(0);
		if (!Desc) return false;
		FStaticMeshConstAttributes Attr(*Desc);
		TVertexAttributesConstRef<FVector3f> Pos = Attr.GetVertexPositions();
		TVertexInstanceAttributesConstRef<FVector3f> Nrm = Attr.GetVertexInstanceNormals();
		TVertexInstanceAttributesConstRef<FVector2f> Uv = Attr.GetVertexInstanceUVs();
		for (const FVertexID V : Desc->Vertices().GetElementIDs()) OutVerts.Add(FVector(Pos[V]));
		for (const FTriangleID T : Desc->Triangles().GetElementIDs())
		{
			FPSTri Tri;
			TArrayView<const FVertexInstanceID> VI = Desc->GetTriangleVertexInstances(T);
			for (int32 K = 0; K < 3; K++)
			{
				Tri.P[K] = FVector(Pos[Desc->GetVertexInstanceVertex(VI[K])]);
				Tri.N[K] = FVector(Nrm[VI[K]]);
				Tri.Uv[K] = Uv[VI[K]];
			}
			Tri.Cross = FVector::CrossProduct(Tri.P[1] - Tri.P[0], Tri.P[2] - Tri.P[0]);
			Out.Add(Tri);
		}
		return Out.Num() > 0;
	}

	// True if some vertex lies within kTolCm of Want.
	bool HasVertex(const TArray<FVector>& Verts, const FVector& Want)
	{
		for (const FVector& V : Verts) if (V.Equals(Want, kTolCm)) return true;
		return false;
	}
}

// ParametricScenes.Assets: see the file header for the list of checks.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPSAssetsTest, "ParametricScenes.Assets", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPSAssetsTest::RunTest(const FString& Parameters)
{
	const double K = PSConvert::K;
	// Winding convention anchor: the engine's own cube (/Engine/BasicShapes/Cube, 100 cm, centred) tells which sign of
	// cross(v1 - v0, v2 - v0) . outward a front-facing UE triangle has. S = that sign (expected -1: the engine normal is
	// (v2-v0)x(v1-v0)). Every "wound outward" check below multiplies the cross product by S.
	double S = 0.0;
	{
		TArray<FPSTri> Tris; TArray<FVector> Verts;
		UStaticMesh* Ref = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"), nullptr, LOAD_Quiet | LOAD_NoWarn);
		if (!Ref || !ReadTris(Ref, Tris, Verts)) { AddError(TEXT("/Engine/BasicShapes/Cube is not readable (winding anchor)")); return false; }
		int32 Neg = 0, Pos = 0, NormalsAgree = 0;
		for (const FPSTri& T : Tris)
		{
			(FVector::DotProduct(T.Cross, T.Centroid()) < 0.0 ? Neg : Pos)++;
			if (FVector::DotProduct(T.N[0], T.Centroid().GetSafeNormal()) > 0.0) NormalsAgree++;
		}
		S = Neg > Pos ? -1.0 : 1.0;
		TestTrue(*FString::Printf(TEXT("engine cube winding is uniform (cross inward %d, outward %d)"), Neg, Pos), Neg == 0 || Pos == 0);
		TestEqual(TEXT("engine cube vertex normals point outward"), NormalsAgree, Tris.Num());
		TestEqual(TEXT("front-face cross sign is -1 (kFrontFaceCrossSign of the commandlet)"), S, -1.0);
		AddInfo(FString::Printf(TEXT("Winding anchor: engine cube has %d triangles, cross.outward sign S = %+.0f"), Tris.Num(), S));
	}

	const FString MeshDir = TEXT("/ParametricScenes/Meshes/");
	const FString MatDir = TEXT("/ParametricScenes/Materials/");

	// Loads a mesh and its triangles; adds an error and returns null if the asset is missing.
	auto Load = [&](const TCHAR* Name, TArray<FPSTri>& Tris, TArray<FVector>& Verts) -> UStaticMesh*
	{
		UStaticMesh* SM = LoadObject<UStaticMesh>(nullptr, *(MeshDir + Name + TEXT(".") + Name), nullptr, LOAD_Quiet | LOAD_NoWarn);
		if (!SM) { AddError(FString::Printf(TEXT("%s is missing: run adapters/unreal/scripts/make_assets.ps1"), Name)); return nullptr; }
		if (!ReadTris(SM, Tris, Verts)) { AddError(FString::Printf(TEXT("%s: no mesh description"), Name)); return nullptr; }
		return SM;
	};
	// Compares the mesh bounds with Min/Max (cm), reports numbers, counts triangles.
	auto CheckBounds = [&](const TCHAR* Name, UStaticMesh* SM, const TArray<FPSTri>& Tris, const FVector& Min, const FVector& Max, int32 ExpectedTris)
	{
		const FBox B = SM->GetBoundingBox();
		TestTrue(*FString::Printf(TEXT("%s bounds min %s (want %s)"), Name, *B.Min.ToString(), *Min.ToString()), B.Min.Equals(Min, kTolCm));
		TestTrue(*FString::Printf(TEXT("%s bounds max %s (want %s)"), Name, *B.Max.ToString(), *Max.ToString()), B.Max.Equals(Max, kTolCm));
		if (ExpectedTris >= 0) TestEqual(*FString::Printf(TEXT("%s triangle count"), Name), Tris.Num(), ExpectedTris);
		AddInfo(FString::Printf(TEXT("%s: %d triangles, bounds %s .. %s"), Name, Tris.Num(), *B.Min.ToString(), *B.Max.ToString()));
	};
	// Every triangle of a convex shape around the origin must wind outward (cross . centroid > 0) and its vertex normals must agree with the winding.
	auto CheckConvexOutward = [&](const TCHAR* Name, const TArray<FPSTri>& Tris)
	{
		int32 BadWind = 0, BadNormal = 0;
		for (const FPSTri& T : Tris)
		{
			if (FVector::DotProduct(T.Cross, T.Centroid()) * S <= 0.0) BadWind++;
			for (int32 K2 = 0; K2 < 3; K2++) if (FVector::DotProduct(T.N[K2], T.Centroid().GetSafeNormal()) <= 0.0) BadNormal++;
		}
		TestEqual(*FString::Printf(TEXT("%s triangles wound inward"), Name), BadWind, 0);
		TestEqual(*FString::Printf(TEXT("%s vertex normals pointing inward"), Name), BadNormal, 0);
	};
	// Triangles lying on the plane through PlanePoint with Roblox-frame normal NRbx (converted with ToUEDir): they must exist and
	// wind outward and carry the expected normals.
	auto CheckPlane = [&](const TCHAR* Name, const TCHAR* Face, const TArray<FPSTri>& Tris, const FVector& PlanePointRbx, const FVector& NRbx)
	{
		const FVector Want = PSConvert::ToUEDir(NRbx);
		const FVector Origin = PSConvert::ToUEMeshVertex(PlanePointRbx);
		int32 Count = 0, BadWind = 0, BadNormal = 0;
		for (const FPSTri& T : Tris)
		{
			bool bOn = true;
			for (int32 K2 = 0; K2 < 3; K2++) bOn &= FMath::Abs(FVector::DotProduct(T.P[K2] - Origin, Want)) < kTolCm;
			if (!bOn) continue;
			Count++;
			if (FVector::DotProduct(T.Cross.GetSafeNormal(), Want) * S < 0.999) BadWind++;
			for (int32 K2 = 0; K2 < 3; K2++) if (FVector::DotProduct(T.N[K2], Want) < 0.999) BadNormal++;
		}
		TestTrue(*FString::Printf(TEXT("%s face %s has triangles (%d)"), Name, Face, Count), Count > 0);
		TestEqual(*FString::Printf(TEXT("%s face %s: triangles wound against normal %s"), Name, Face, *Want.ToString()), BadWind, 0);
		TestEqual(*FString::Printf(TEXT("%s face %s: vertex normals not %s"), Name, Face, *Want.ToString()), BadNormal, 0);
	};
	// Bounds of the Roblox box (Min..Max, studs) converted with ToUEMeshVertex.
	auto TemplateBounds = [](const FVector& RbxMin, const FVector& RbxMax, FVector& OutMin, FVector& OutMax)
	{
		OutMin = FVector(DBL_MAX); OutMax = FVector(-DBL_MAX);
		for (const double X : { RbxMin.X, RbxMax.X }) for (const double Y : { RbxMin.Y, RbxMax.Y }) for (const double Z : { RbxMin.Z, RbxMax.Z })
		{
			const FVector P = PSConvert::ToUEMeshVertex(FVector(X, Y, Z));
			OutMin = OutMin.ComponentMin(P); OutMax = OutMax.ComponentMax(P);
		}
	};

	const double H = PSConvert::kUnitMeshCm * 0.5;

	// ---- Cube, Sphere, Cylinder
	{
		TArray<FPSTri> Tris; TArray<FVector> Verts;
		if (UStaticMesh* SM = Load(TEXT("SM_PS_Cube"), Tris, Verts))
		{
			CheckBounds(TEXT("SM_PS_Cube"), SM, Tris, FVector(-H), FVector(H), 12);
			CheckConvexOutward(TEXT("SM_PS_Cube"), Tris);
			const UBodySetup* Body = SM->GetBodySetup();
			const bool bBox = Body && Body->AggGeom.BoxElems.Num() == 1;
			TestTrue(TEXT("Cube has one box collider"), bBox);
			if (bBox)
			{
				const FKBoxElem& Bx = Body->AggGeom.BoxElems[0];
				TestTrue(*FString::Printf(TEXT("Cube box collider is 100 cm (%.3f x %.3f x %.3f)"), Bx.X, Bx.Y, Bx.Z), FMath::IsNearlyEqual(Bx.X, 100.0f, 1e-3f) && FMath::IsNearlyEqual(Bx.Y, 100.0f, 1e-3f) && FMath::IsNearlyEqual(Bx.Z, 100.0f, 1e-3f) && Bx.Center.IsNearlyZero(1e-3));
			}
		}
	}
	{
		TArray<FPSTri> Tris; TArray<FVector> Verts;
		if (UStaticMesh* SM = Load(TEXT("SM_PS_Sphere"), Tris, Verts))
		{
			CheckBounds(TEXT("SM_PS_Sphere"), SM, Tris, FVector(-H), FVector(H), -1);
			CheckConvexOutward(TEXT("SM_PS_Sphere"), Tris);
			double MaxR = 0.0, MinR = DBL_MAX;
			for (const FVector& V : Verts) { MaxR = FMath::Max(MaxR, V.Size()); MinR = FMath::Min(MinR, V.Size()); }
			TestTrue(*FString::Printf(TEXT("Sphere radius %.4f..%.4f = 50"), MinR, MaxR), MinR > H - kTolCm && MaxR < H + kTolCm);
		}
	}
	{
		TArray<FPSTri> Tris; TArray<FVector> Verts;
		if (UStaticMesh* SM = Load(TEXT("SM_PS_Cylinder"), Tris, Verts))
		{
			CheckBounds(TEXT("SM_PS_Cylinder"), SM, Tris, FVector(-H), FVector(H), -1);
			CheckConvexOutward(TEXT("SM_PS_Cylinder"), Tris);
			// Axis = Y: every vertex is on an end plane y = +-50 and on the circle of radius 50 around Y (or on the axis: cap centre).
			int32 Bad = 0;
			for (const FVector& V : Verts)
			{
				const double R = FMath::Sqrt(V.X * V.X + V.Z * V.Z);
				if (!(FMath::Abs(FMath::Abs(V.Y) - H) < kTolCm && (FMath::Abs(R - H) < kTolCm || R < kTolCm))) Bad++;
			}
			TestEqual(TEXT("Cylinder axis is local Y (vertices off the Y-axis cylinder)"), Bad, 0);
			TestTrue(TEXT("Cylinder has >= 20 segments"), Tris.Num() >= 4 * 20);
		}
	}

	// ---- Templates (vertices converted by ToUEMeshVertex, winding kept (not reversed))
	{
		using namespace PSWell::Gate;
		TArray<FPSTri> Tris; TArray<FVector> Verts;
		if (UStaticMesh* SM = Load(TEXT("SM_PS_ArchBlock"), Tris, Verts))
		{
			FVector Min, Max;
			TemplateBounds(FVector(-GateW * 0.5, Spring, 0.0), FVector(GateW * 0.5, GateH, GD), Min, Max);
			CheckBounds(TEXT("SM_PS_ArchBlock"), SM, Tris, Min, Max, -1);
			// 3 control vertices: left foot of the contour at the back, right top corner at the front, arch apex at the front.
			const FVector Ctrl[3] = { FVector(-GateW * 0.5, Spring, 0.0), FVector(GateW * 0.5, GateH, GD), FVector(0.0, Spring + ArchR, GD) };
			for (const FVector& C : Ctrl) TestTrue(*FString::Printf(TEXT("ArchBlock vertex %s present"), *PSConvert::ToUEMeshVertex(C).ToString()), HasVertex(Verts, PSConvert::ToUEMeshVertex(C)));
			CheckPlane(TEXT("SM_PS_ArchBlock"), TEXT("front (+z)"), Tris, FVector(0, Spring, GD), FVector(0, 0, 1));
			CheckPlane(TEXT("SM_PS_ArchBlock"), TEXT("back (-z)"), Tris, FVector(0, Spring, 0), FVector(0, 0, -1));
			CheckPlane(TEXT("SM_PS_ArchBlock"), TEXT("top (+y)"), Tris, FVector(0, GateH, 0), FVector(0, 1, 0));
			CheckPlane(TEXT("SM_PS_ArchBlock"), TEXT("left (-x)"), Tris, FVector(-GateW * 0.5, 0, 0), FVector(-1, 0, 0));
		}
	}
	{
		using namespace PSWell::Gate;
		const double R = ArchR - TransomInset, Z0 = ZC - TransomBack, Z1 = Z0 + TransomDepth;
		TArray<FPSTri> Tris; TArray<FVector> Verts;
		if (UStaticMesh* SM = Load(TEXT("SM_PS_Transom"), Tris, Verts))
		{
			FVector Min, Max;
			TemplateBounds(FVector(-R, Spring, Z0), FVector(R, Spring + R, Z1), Min, Max);
			CheckBounds(TEXT("SM_PS_Transom"), SM, Tris, Min, Max, -1);
			const FVector Ctrl[3] = { FVector(-R, Spring, Z0), FVector(0.0, Spring + R, Z1), FVector(R, Spring, Z1) };
			for (const FVector& C : Ctrl) TestTrue(*FString::Printf(TEXT("Transom vertex %s present"), *PSConvert::ToUEMeshVertex(C).ToString()), HasVertex(Verts, PSConvert::ToUEMeshVertex(C)));
			CheckPlane(TEXT("SM_PS_Transom"), TEXT("front (+z)"), Tris, FVector(0, Spring, Z1), FVector(0, 0, 1));
			CheckPlane(TEXT("SM_PS_Transom"), TEXT("back (-z)"), Tris, FVector(0, Spring, Z0), FVector(0, 0, -1));
			CheckPlane(TEXT("SM_PS_Transom"), TEXT("bottom (-y)"), Tris, FVector(0, Spring, 0), FVector(0, -1, 0));
		}
	}

	// ---- Beam cone
	{
		TArray<FPSTri> Tris; TArray<FVector> Verts;
		if (UStaticMesh* SM = Load(TEXT("SM_PS_BeamCone"), Tris, Verts))
		{
			CheckBounds(TEXT("SM_PS_BeamCone"), SM, Tris, FVector(0.0, -H, -H), FVector(100.0, H, H), -1);
			// Start ring (x = 0) has radius 50 * 0.3 / 0.92 (scene-well beam w0 / w1), the end ring (x = 100) radius 50.
			const double R0 = H * 0.3 / 0.92;
			int32 BadStart = 0, BadEnd = 0;
			for (const FVector& V : Verts)
			{
				const double Rv = FMath::Sqrt(V.Y * V.Y + V.Z * V.Z);
				if (FMath::Abs(V.X) < 1e-3 && FMath::Abs(Rv - R0) > 1e-3) BadStart++;
				if (FMath::Abs(V.X - 100.0) < 1e-3 && FMath::Abs(Rv - H) > 1e-3) BadEnd++;
			}
			TestEqual(TEXT("Beam start radius = 50*0.3/0.92 (bad vertices)"), BadStart, 0);
			TestEqual(TEXT("Beam end radius = 50 (bad vertices)"), BadEnd, 0);
			float UMin = 1e9f, UMax = -1e9f;
			int32 BadWind = 0, EndCaps = 0;
			for (const FPSTri& T : Tris)
			{
				for (int32 K2 = 0; K2 < 3; K2++) { UMin = FMath::Min(UMin, T.Uv[K2].X); UMax = FMath::Max(UMax, T.Uv[K2].X); }
				// Outward = away from the X axis; open ends = no triangle facing +-X.
				const FVector Radial(0.0, T.Centroid().Y, T.Centroid().Z);
				if (FVector::DotProduct(T.Cross, Radial) * S <= 0.0) BadWind++;
				if (FMath::Abs(T.Cross.GetSafeNormal().X) > 0.5) EndCaps++;
			}
			TestTrue(*FString::Printf(TEXT("Beam UV.x spans %.3f..%.3f"), UMin, UMax), FMath::IsNearlyEqual(UMin, 0.0f, 1e-5f) && FMath::IsNearlyEqual(UMax, 1.0f, 1e-5f));
			TestEqual(TEXT("Beam triangles wound inward"), BadWind, 0);
			TestEqual(TEXT("Beam has open ends (no end-cap triangles)"), EndCaps, 0);
		}
	}

	// ---- Ground ring
	{
		TArray<FPSTri> Tris; TArray<FVector> Verts;
		if (UStaticMesh* SM = Load(TEXT("SM_PS_GroundRing"), Tris, Verts))
		{
			// The ring constants must match what the scene itself returns (Build at default parameters).
			{
				FPSParams P = PSDefaults(PSWell::GetSceneDef()); PSWell::Constrain(P);
				const FPSSceneOutput Scene = PSWell::Build(P);
				TestTrue(TEXT("Build Ground.Inner/Outer equal PSWell::GroundRing"), Scene.Ground.IsSet() && FMath::IsNearlyEqual(Scene.Ground->Inner, PSWell::GroundRing::Inner) && FMath::IsNearlyEqual(Scene.Ground->Outer, PSWell::GroundRing::Outer));
			}
			const double Ro = PSWell::GroundRing::Outer * K, Ri = PSWell::GroundRing::Inner * K, D = PSWell::GroundRing::Depth * K;
			CheckBounds(TEXT("SM_PS_GroundRing"), SM, Tris, FVector(-Ro, -Ro, -D), FVector(Ro, Ro, 0.0), -1);
			int32 Top = 0, Inner = 0, Outer = 0, Bad = 0;
			for (const FPSTri& T : Tris)
			{
				const FVector N = T.Cross.GetSafeNormal() * S;
				const FVector C = T.Centroid();
				const FVector Radial = FVector(C.X, C.Y, 0.0).GetSafeNormal();
				if (N.Z > 0.99) { Top++; if (T.N[0].Z < 0.99) Bad++; }
				else if (FMath::Abs(N.Z) < 0.01)
				{
					const double Rc = FVector(C.X, C.Y, 0.0).Size();
					if (Rc < 0.5 * (Ri + Ro)) { Inner++; if (FVector::DotProduct(N, Radial) > -0.99) Bad++; }
					else { Outer++; if (FVector::DotProduct(N, Radial) < 0.99) Bad++; }
				}
				else Bad++; // nothing may face down or be slanted (no bottom face)
			}
			TestTrue(*FString::Printf(TEXT("GroundRing faces: top %d inner wall %d outer wall %d, wrong %d"), Top, Inner, Outer, Bad), Top >= 192 && Inner >= 192 && Outer >= 192 && Bad == 0);
		}
	}

	// ---- Materials
	{
		UMaterial* Base = LoadObject<UMaterial>(nullptr, *(MatDir + TEXT("M_PS_Base.M_PS_Base")), nullptr, LOAD_Quiet | LOAD_NoWarn);
		UMaterial* Neon = LoadObject<UMaterial>(nullptr, *(MatDir + TEXT("M_PS_Neon.M_PS_Neon")), nullptr, LOAD_Quiet | LOAD_NoWarn);
		UMaterial* Beam = LoadObject<UMaterial>(nullptr, *(MatDir + TEXT("M_PS_Beam.M_PS_Beam")), nullptr, LOAD_Quiet | LOAD_NoWarn);
		TestNotNull(TEXT("M_PS_Base exists"), Base);
		TestNotNull(TEXT("M_PS_Neon exists"), Neon);
		if (TestNotNull(TEXT("M_PS_Beam exists"), Beam))
		{
			TestTrue(TEXT("M_PS_Beam is additive"), Beam->BlendMode == BLEND_Additive);
			TestTrue(TEXT("M_PS_Beam is unlit"), Beam->GetShadingModels().HasOnlyShadingModel(MSM_Unlit));
		}
		if (Neon) TestTrue(TEXT("M_PS_Neon is unlit"), Neon->GetShadingModels().HasOnlyShadingModel(MSM_Unlit));
		const TCHAR* Names[9] = { TEXT("Stone"), TEXT("Wood"), TEXT("Grass"), TEXT("Leafy"), TEXT("Ground"), TEXT("Metal"), TEXT("Fabric"), TEXT("Plastic"), TEXT("Neon") };
		for (const TCHAR* N : Names)
		{
			const FString Name = FString(TEXT("MI_PS_")) + N;
			UMaterialInstanceConstant* MI = LoadObject<UMaterialInstanceConstant>(nullptr, *(MatDir + Name + TEXT(".") + Name), nullptr, LOAD_Quiet | LOAD_NoWarn);
			if (!TestNotNull(*(Name + TEXT(" exists")), MI)) continue;
			UMaterial* WantParent = FString(N) == TEXT("Neon") ? Neon : Base;
			TestTrue(*(Name + TEXT(" parent is ") + (WantParent ? WantParent->GetName() : FString(TEXT("?")))), WantParent && MI->Parent == WantParent);
		}
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
