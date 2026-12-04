// Tests of the Roblox -> Unreal conversion (Adapter/PSConvert.h), test ParametricScenes.Parity.Convert.
// Scene: Well Sanctuary at default parameters (Constrain, then Build, like dump_expected.ts).
// Checks (seven blocks in RunTest): 1) round trip FromUE(ToUE(x)) == x and det of every UE rotation = +1;
// 2) the 8 box corners of a unit mesh transformed with the UE transform equal M*K * (box corners of the part in Roblox);
// 3) cameras of the 9 views (position, forward, focal length, axes); 4) spot light WarmSpot (direction, radius, cone, position);
// 5) point light TealGlow (position, radius, intensity, colour, sRGB curve); 6) adapter.ts defaults for missing light fields
// and the 0.05 stud size clamp; 7) template mesh vertices (M*K) and reversed triangle winding (normals point outward).
#include "Misc/AutomationTest.h"
#include "Adapter/PSConvert.h"
#include "Scenes/PSWellSanctuary.h"
#include "Core/PSEmitter.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	// Round-trip tolerance (position studs, rotation entries, size studs). Tunable (task: 1e-4).
	constexpr double kRoundTol = 1e-4;
	// Corner tolerance, cm (task: 1e-3). Tunable.
	constexpr double kCornerTolCm = 1e-3;
	// Parts per shape taken from different groups for the corner check. Tunable.
	constexpr int32 kPartsPerShape = 5;
	// Extra rotated (seg/sector-like) parts per shape. Tunable.
	constexpr int32 kRotatedPerShape = 5;

	// True if the rotation has any off-diagonal entry (a turned part, e.g. Seg or sector pieces).
	bool IsRotated(const FPSPrimitive& P)
	{
		const int32 Off[6] = { 1, 2, 3, 5, 6, 7 };
		for (const int32 I : Off) if (FMath::Abs(P.Cf[I]) > 1e-6) return true;
		return false;
	}

	// Box corners (Roblox world) of a part: frame Cf, box of half sizes Half along Roblox local x,y,z.
	void RobloxCorners(const FPSCFrame& Cf, const FVector& Half, FVector (&Out)[8])
	{
		int32 N = 0;
		for (const double Sx : { -1.0, 1.0 })
			for (const double Sy : { -1.0, 1.0 })
				for (const double Sz : { -1.0, 1.0 })
					Out[N++] = Cf.Point(FVector(Sx * Half.X, Sy * Half.Y, Sz * Half.Z));
	}

	// Checks one part: the 8 corners of the unit mesh box under the UE transform vs M*K*Roblox corners (each matched
	// one to one). Returns the maximum corner error in cm; Fail is set if some corner has no partner within tolerance.
	double CheckCorners(const FPSCFrame& Cf, const FVector& Size, EPSShape Shape, bool& bFail)
	{
		const FTransform T = PSConvert::ToUETransform(Cf, Size, Shape);
		// Mesh box of the unit mesh: +-50 cm on every local axis.
		const double H = PSConvert::kUnitMeshCm * 0.5;
		// Roblox box: block/ball = size; cylinder = circumscribed box (length x along the axis, diameter min(y,z)).
		// Size is clamped per axis to PSConvert::MinPartSize like ToUETransform / adapter.ts (the 0.05 stud floor).
		FVector RbxSize(FMath::Max(Size.X, PSConvert::MinPartSize), FMath::Max(Size.Y, PSConvert::MinPartSize), FMath::Max(Size.Z, PSConvert::MinPartSize));
		if (Shape == EPSShape::Cylinder) { const double D = FMath::Min(RbxSize.Y, RbxSize.Z); RbxSize = FVector(RbxSize.X, D, D); }
		FVector Rbx[8];
		RobloxCorners(Cf, RbxSize * 0.5, Rbx);
		bool Used[8] = { false, false, false, false, false, false, false, false };
		double MaxErr = 0.0;
		for (const double Sx : { -1.0, 1.0 })
			for (const double Sy : { -1.0, 1.0 })
				for (const double Sz : { -1.0, 1.0 })
				{
					const FVector Ue = T.TransformPosition(FVector(Sx * H, Sy * H, Sz * H));
					double Best = TNumericLimits<double>::Max();
					int32 BestI = -1;
					for (int32 I = 0; I < 8; I++)
					{
						const double D = FVector::Dist(Ue, PSConvert::ToUE(Rbx[I]));
						if (D < Best) { Best = D; BestI = I; }
					}
					MaxErr = FMath::Max(MaxErr, Best);
					if (Best > kCornerTolCm || Used[BestI]) bFail = true;
					Used[BestI] = true;
				}
		return MaxErr;
	}

	// det of the rotation = scalar triple product X . (Y x Z) of the UE local axes of the transform (+1 for a proper rotation, -1 for a mirror).
	double RotationDet(const FTransform& T)
	{
		const FQuat Q = T.GetRotation();
		return FVector::DotProduct(Q.GetAxisX(), FVector::CrossProduct(Q.GetAxisY(), Q.GetAxisZ()));
	}
}

// ParametricScenes.Parity.Convert: runs all seven checks listed in the file header (round trip + det, 8 corners per shape,
// 9 cameras, WarmSpot, TealGlow, light defaults + size clamp, template vertices and winding).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPSParityConvertTest, "ParametricScenes.Parity.Convert",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPSParityConvertTest::RunTest(const FString& Parameters)
{
	const FPSSceneDef& Def = PSWell::GetSceneDef();
	FPSParams Params = PSDefaults(Def);
	PSWell::Constrain(Params);
	const FPSSceneOutput Out = PSWell::Build(Params);
	if (!TestTrue(TEXT("scene has primitives"), Out.Prims.Num() > 0)) return false;

	// ---- 1. Round trip + det over every primitive
	double MaxPos = 0.0, MaxRot = 0.0, MaxSize = 0.0, MinDet = 2.0, MaxDet = 0.0;
	int32 BadRound = 0;
	for (int32 I = 0; I < Out.Prims.Num(); I++)
	{
		const FPSPrimitive& P = Out.Prims[I];
		const FPSCFrame Cf = FPSCFrame::FromArray(P.Cf);
		const FTransform T = PSConvert::ToUETransform(P);
		FPSCFrame Back;
		FVector BackSize;
		PSConvert::FromUETransform(T, P.Shape, Back, BackSize);

		const double Ep = FVector::Dist(Back.P, Cf.P);
		double Er = 0.0;
		for (int32 J = 0; J < 9; J++) Er = FMath::Max(Er, FMath::Abs(Back.R[J] - Cf.R[J]));
		double Es = 0.0;
		if (P.Shape == EPSShape::Cylinder) Es = FMath::Max(FMath::Abs(BackSize.X - FMath::Max(P.Size.X, PSConvert::MinPartSize)), FMath::Abs(BackSize.Y - FMath::Max(FMath::Min(P.Size.Y, P.Size.Z), PSConvert::MinPartSize)));
		else if (P.Shape != EPSShape::Template) Es = FVector::Dist(BackSize, FVector(FMath::Max(P.Size.X, PSConvert::MinPartSize), FMath::Max(P.Size.Y, PSConvert::MinPartSize), FMath::Max(P.Size.Z, PSConvert::MinPartSize)));
		MaxPos = FMath::Max(MaxPos, Ep); MaxRot = FMath::Max(MaxRot, Er); MaxSize = FMath::Max(MaxSize, Es);

		const double Det = RotationDet(T);
		MinDet = FMath::Min(MinDet, Det); MaxDet = FMath::Max(MaxDet, Det);

		// Also: the point conversion itself round-trips.
		const double Ep2 = FVector::Dist(PSConvert::FromUE(PSConvert::ToUE(Cf.P)), Cf.P);
		MaxPos = FMath::Max(MaxPos, Ep2);

		if ((Ep > kRoundTol || Er > kRoundTol || Es > kRoundTol) && BadRound++ < 5)
			AddError(FString::Printf(TEXT("round trip prim %d (%s): pos %.3g rot %.3g size %.3g"), I, *P.Group, Ep, Er, Es));
	}
	TestEqual(TEXT("round trip: bad primitives"), BadRound, 0);
	TestTrue(TEXT("det of every UE rotation is +1 (1e-9)"), FMath::Abs(MinDet - 1.0) < 1e-9 && FMath::Abs(MaxDet - 1.0) < 1e-9);
	AddInfo(FString::Printf(TEXT("Convert: %d prims, max round-trip error pos %.3g, rot %.3g, size %.3g; det in [%.12f, %.12f]"),
		Out.Prims.Num(), MaxPos, MaxRot, MaxSize, MinDet, MaxDet));

	// ---- 2. Box corners: 5 parts per shape from different groups + 5 rotated ones + synthetic skewed parts
	// One part chosen for the corner check: Roblox frame, size, shape and a label (group, '(rot)' or 'synthetic') for messages.
	struct FPick { FPSCFrame Cf; FVector Size; EPSShape Shape; FString Tag; };
	TArray<FPick> Picks;
	for (const EPSShape Shape : { EPSShape::Block, EPSShape::Cylinder, EPSShape::Ball })
	{
		TSet<FString> Groups;
		int32 NGroup = 0, NRot = 0;
		for (const FPSPrimitive& P : Out.Prims)
		{
			if (P.Shape != Shape) continue;
			const bool bRot = IsRotated(P);
			if (!Groups.Contains(P.Group) && NGroup < kPartsPerShape)
			{
				Groups.Add(P.Group); NGroup++;
				Picks.Add({ FPSCFrame::FromArray(P.Cf), P.Size, Shape, P.Group });
			}
			else if (bRot && NRot < kRotatedPerShape)
			{
				NRot++;
				Picks.Add({ FPSCFrame::FromArray(P.Cf), P.Size, Shape, P.Group + TEXT("(rot)") });
			}
		}
		// Synthetic part: arbitrary angles and unequal sizes, so a swapped axis cannot hide.
		Picks.Add({ FPSCFrame::At(12.5, -3.25, 40.0).Mul(FPSCFrame::Angles(0.3, -1.1, 2.2)), FVector(7.0, 2.0, 3.5), Shape, TEXT("synthetic") });
		TestTrue(*FString::Printf(TEXT("scene has parts of shape %s"), PSShapeToString(Shape)), NGroup > 0);
	}
	double MaxCorner = 0.0;
	for (const FPick& Pk : Picks)
	{
		bool bFail = false;
		const double E = CheckCorners(Pk.Cf, Pk.Size, Pk.Shape, bFail);
		MaxCorner = FMath::Max(MaxCorner, E);
		if (bFail) AddError(FString::Printf(TEXT("corners %s %s: max error %.4g cm (or two corners matched one)"), PSShapeToString(Pk.Shape), *Pk.Tag, E));
	}
	AddInfo(FString::Printf(TEXT("Convert: %d parts, max corner error %.3g cm"), Picks.Num(), MaxCorner));

	// ---- 3. Cameras of the 9 views
	TestEqual(TEXT("view count"), Def.Views.Num(), 9);
	double MaxCamPos = 0.0, MinForward = 2.0, MaxAxis = 0.0;
	for (const FPSViewDef& V : Def.Views)
	{
		if (!V.Get) { AddError(FString::Printf(TEXT("view %s has no Get"), *V.Id)); continue; }
		const FPSViewPose Pose = V.Get(Params);
		const FVector Up = PSConvert::PickCameraUp(Pose.Eye, Pose.Target);
		const PSConvert::FPSUECamera Cam = PSConvert::ToUECamera(Pose.Eye, Pose.Target, Up, Pose.Fov);
		if (V.Id == TEXT("top")) TestEqual(TEXT("top view uses up (0,0,-1)"), Up, FVector(0.0, 0.0, -1.0));

		TestFalse(*FString::Printf(TEXT("view %s: no NaN"), *V.Id), Cam.Transform.ContainsNaN() || !FMath::IsFinite(Cam.FocalLength));
		const double Ep = FVector::Dist(Cam.Transform.GetLocation(), PSConvert::ToUE(Pose.Eye));
		const FVector Want = (PSConvert::ToUE(Pose.Target) - PSConvert::ToUE(Pose.Eye)).GetSafeNormal();
		const double Fwd = FVector::DotProduct(Cam.Transform.GetRotation().GetAxisX(), Want);
		MaxCamPos = FMath::Max(MaxCamPos, Ep); MinForward = FMath::Min(MinForward, Fwd);
		TestTrue(*FString::Printf(TEXT("view %s: position = ToUE(eye) (err %.3g)"), *V.Id, Ep), Ep < 1e-6);
		TestTrue(*FString::Printf(TEXT("view %s: forward . dir = %.12f"), *V.Id, Fwd), FMath::Abs(Fwd - 1.0) < 1e-9);
		TestTrue(*FString::Printf(TEXT("view %s: focal length"), *V.Id), FMath::Abs(Cam.FocalLength - 20.25 / (2.0 * FMath::Tan(FMath::DegreesToRadians(Pose.Fov) * 0.5))) < 1e-9);

		// Same axes as a part with the Roblox lookAt frame (CF.lookAt: right = look x up): the handedness of the swap is right.
		const FQuat Q = PSConvert::ToUERotation(FPSCFrame::LookAt(Pose.Eye, Pose.Target, Up));
		const FQuat C = Cam.Transform.GetRotation();
		const double Ax = FMath::Max3((Q.GetAxisX() - C.GetAxisX()).Size(), (Q.GetAxisY() - C.GetAxisY()).Size(), (Q.GetAxisZ() - C.GetAxisZ()).Size());
		MaxAxis = FMath::Max(MaxAxis, Ax);
		TestTrue(*FString::Printf(TEXT("view %s: axes equal ToUERotation(LookAt) (err %.3g)"), *V.Id, Ax), Ax < 1e-9);
	}
	AddInfo(FString::Printf(TEXT("Convert: 9 cameras, max position error %.3g cm, min forward dot %.12f, max axis error %.3g"), MaxCamPos, MinForward, MaxAxis));

	// ---- 4. Spot light
	// Predicate: light with the given name (the scene has WarmSpot and TealGlow).
	const FPSLight* Warm = Out.Lights.FindByPredicate([](const FPSLight& L) { return L.Name == TEXT("WarmSpot"); });
	if (TestNotNull(TEXT("WarmSpot light exists"), Warm) && TestTrue(TEXT("WarmSpot has Dir"), Warm->Dir.IsSet()))
	{
		const PSConvert::FPSUELight L = PSConvert::ToUELight(*Warm);
		const double Ed = FVector::Dist(L.Rotation.Vector(), PSConvert::ToUEDir(Warm->Dir.GetValue()));
		TestTrue(*FString::Printf(TEXT("WarmSpot direction = ToUEDir(dir) (err %.3g)"), Ed), Ed < 1e-9);
		TestTrue(TEXT("WarmSpot attenuation = range * K"), FMath::IsNearlyEqual(L.AttenuationRadius, Warm->Range * PSConvert::K));
		TestTrue(TEXT("WarmSpot outer cone = angle / 2"), Warm->Angle.IsSet() && FMath::IsNearlyEqual(L.OuterConeAngle, Warm->Angle.GetValue() * 0.5));
		TestTrue(TEXT("WarmSpot location = ToUE(pos)"), L.Location.Equals(PSConvert::ToUE(Warm->Pos), 1e-9));
		AddInfo(FString::Printf(TEXT("Convert: WarmSpot direction error %.3g"), Ed));
	}

	// ---- 5. Point light TealGlow
	// Same lookup for the point light.
	const FPSLight* Teal = Out.Lights.FindByPredicate([](const FPSLight& L) { return L.Name == TEXT("TealGlow"); });
	if (TestNotNull(TEXT("TealGlow light exists"), Teal))
	{
		const PSConvert::FPSUELight L = PSConvert::ToUELight(*Teal);
		TestFalse(TEXT("TealGlow is a point light"), L.bIsSpot);
		const double Ep = FVector::Dist(L.Location, PSConvert::ToUE(Teal->Pos));
		const double Er = FMath::Abs(L.AttenuationRadius - Teal->Range * PSConvert::K);
		const double Ei = FMath::Abs(L.Intensity - Teal->Brightness * PSConvert::KLightPointDefault);
		const FLinearColor Want(PSConvert::SRGBToLinear(Teal->Color.X), PSConvert::SRGBToLinear(Teal->Color.Y), PSConvert::SRGBToLinear(Teal->Color.Z));
		const double Ec = FMath::Max3(FMath::Abs(L.Color.R - Want.R), FMath::Abs(L.Color.G - Want.G), FMath::Abs(L.Color.B - Want.B));
		TestTrue(*FString::Printf(TEXT("TealGlow position err %.3g, radius err %.3g, intensity err %.3g, color err %.3g"), Ep, Er, Ei, Ec),
			Ep < 1e-9 && Er < 1e-9 && Ei < 1e-9 && Ec < 1e-6);
		// sRGB 0.5 must give the known linear value 0.2140 (guards the curve itself).
		TestTrue(TEXT("sRGB 0.5 -> linear 0.21404"), FMath::Abs(PSConvert::SRGBToLinear(0.5) - 0.21404114) < 1e-6);
		AddInfo(FString::Printf(TEXT("Convert: TealGlow pos err %.3g, radius err %.3g, intensity err %.3g, color err %.3g (range %.1f, brightness %.2f)"), Ep, Er, Ei, Ec, Teal->Range, Teal->Brightness));
	}

	// ---- 6. adapter.ts defaults for missing light fields and the 0.05 size clamp
	{
		FPSLight Spot; Spot.Kind = EPSLightKind::Spot; Spot.Brightness = 2.0; // no Range, no Angle
		const PSConvert::FPSUELight S = PSConvert::ToUELight(Spot);
		TestTrue(TEXT("default spot angle 45 -> outer 22.5"), FMath::IsNearlyEqual(S.OuterConeAngle, 22.5));
		TestTrue(TEXT("default spot range 60 -> 1680 cm"), FMath::IsNearlyEqual(S.AttenuationRadius, 60.0 * PSConvert::K));
		FPSLight Point; Point.Kind = EPSLightKind::Point; Point.Brightness = 2.0; // no Range
		const PSConvert::FPSUELight Pt = PSConvert::ToUELight(Point);
		TestTrue(TEXT("default point range 30 -> 840 cm"), FMath::IsNearlyEqual(Pt.AttenuationRadius, 30.0 * PSConvert::K));
		TestTrue(TEXT("point light outer cone 0"), Pt.OuterConeAngle == 0.0);
		const FTransform Thin = PSConvert::ToUETransform(FPSCFrame(), FVector(0.0, 0.01, 10.0), EPSShape::Block);
		TestTrue(*FString::Printf(TEXT("size clamp: scale %s"), *Thin.GetScale3D().ToString()), Thin.GetScale3D().Equals(FVector(10.0, 0.05, 0.05) * 0.28, 1e-12));
	}

	// ---- 7. Template mesh vertices and triangle winding
	{
		// Template parts of the scene (arch-block / transom, group Gates); at least one of each id.
		TArray<const FPSPrimitive*> Tpls;
		TSet<FString> Ids;
		TMap<FString, int32> PerId; // at most 3 parts per template id
		for (const FPSPrimitive& P : Out.Prims)
			if (P.Shape == EPSShape::Template && PerId.FindOrAdd(P.Template)++ < 3) { Tpls.Add(&P); Ids.Add(P.Template); }
		TestTrue(TEXT("scene has template parts"), Tpls.Num() > 0);
		TestTrue(TEXT("both arch-block and transom present"), Ids.Contains(TEXT("arch-block")) && Ids.Contains(TEXT("transom")));
		// Template-local test points: corners of the GateW x GateH rectangle in the planes z = 0 and z = GD (PSWell::Gate constants).
		TArray<FVector> Pts;
		for (const double X : { -PSWell::Gate::GateW * 0.5, PSWell::Gate::GateW * 0.5 })
			for (const double Y : { 0.0, PSWell::Gate::GateH })
				for (const double Z : { 0.0, PSWell::Gate::GD })
					Pts.Add(FVector(X, Y, Z));
		double MaxV = 0.0, MaxN = 0.0, MinUnflippedDot = 2.0;
		int32 NBadNormals = 0;
		for (const FPSPrimitive* P : Tpls)
		{
			const FPSCFrame Cf = FPSCFrame::FromArray(P->Cf);
			const FTransform T = PSConvert::ToUETransform(*P);
			for (const FVector& V : Pts)
			{
				const FVector Direct = PSConvert::ToUE(Cf.Point(V));
				const FVector ViaMesh = T.TransformPosition(PSConvert::ToUEMeshVertex(V));
				MaxV = FMath::Max(MaxV, FVector::Dist(Direct, ViaMesh));
			}
			// Triangles from the point cloud (indices into Pts), several orientations.
			const int32 Tri[][3] = { {0,1,2}, {0,1,4}, {0,2,4}, {3,5,6}, {1,5,7}, {2,4,7}, {0,3,6} };
			for (const auto& Ix : Tri)
			{
				const FVector A = Pts[Ix[0]], B = Pts[Ix[1]], C = Pts[Ix[2]];
				const FVector NRbx = FVector::CrossProduct(B - A, C - A).GetSafeNormal();
				if (NRbx.IsNearlyZero()) continue;
				// UE face normal of the KEPT order (a, b, c) is the engine formula (c-a)x(b-a); it must equal ToUEDir(Roblox normal) (bFlipTriangleWinding = false).
				const FVector Ua = PSConvert::ToUEMeshVertex(A), Ub = PSConvert::ToUEMeshVertex(B), Uc = PSConvert::ToUEMeshVertex(C);
				const FVector NKeptUe = FVector::CrossProduct(Uc - Ua, Ub - Ua).GetSafeNormal();
				const FVector NGeom = FVector::CrossProduct(Ub - Ua, Uc - Ua).GetSafeNormal();
				const FVector Want = PSConvert::ToUEDir(NRbx);
				const double E = FVector::Dist(NKeptUe, Want);
				MaxN = FMath::Max(MaxN, E);
				MinUnflippedDot = FMath::Min(MinUnflippedDot, FVector::DotProduct(NGeom, Want));
				if (E > 1e-9 || FVector::DotProduct(NGeom, Want) > -1.0 + 1e-9) NBadNormals++;
				// In the world: rotate the mesh-local normal with the part rotation vs ToUEDir(Cf.Vec(normal)).
				const FVector World = T.GetRotation().RotateVector(NKeptUe);
				MaxN = FMath::Max(MaxN, FVector::Dist(World, PSConvert::ToUEDir(Cf.Vec(NRbx))));
			}
		}
		TestEqual(TEXT("template triangles: UE normals wrong (kept order must give ToUEDir(normal); the plain cross product must be the opposite)"), NBadNormals, 0);
		TestTrue(*FString::Printf(TEXT("template vertices via mesh transform = ToUE(Cf.Point) (max err %.3g cm)"), MaxV), MaxV < kCornerTolCm);
		TestTrue(*FString::Printf(TEXT("template world normals (max err %.3g)"), MaxN), MaxN < 1e-9);
		AddInfo(FString::Printf(TEXT("Convert: %d template parts x %d points, max vertex error %.3g cm, max normal error %.3g, plain cross dot with expected min %.6f"),
			Tpls.Num(), Pts.Num(), MaxV, MaxN, MinUnflippedDot));
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
