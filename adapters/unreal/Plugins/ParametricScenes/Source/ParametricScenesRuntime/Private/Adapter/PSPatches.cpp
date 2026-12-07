// Implementation of PSPatches.h: the forest-floor patches of the generator become rocks and grass tufts (docs/ue-port/spec.md section 14).
// Roblox space only (studs, Y up). Every number is explained where it is defined; the "Manually changeable" ones are the look.
#include "Adapter/PSPatches.h"

#include "Adapter/PSConvert.h"
#include "Adapter/PSFixups.h"
#include "Core/PSRng.h"
#include "Scenes/PSWellSanctuary.h"

namespace PSPatches
{
	namespace
	{
		// ---- the generator patch (packages/scene-well: top at Ht + 0.62, size [9..20, 1.4..2.0, 5..11]). Fixed by the generator.
		constexpr double kPatchTopAboveGround = 0.62;

		// ---- rocks (earth patches). All sizes in studs. Manually changeable.
		constexpr int32 kRocksMin = 2, kRocksMax = 4;                 // rocks per earth patch
		constexpr double kRockMainMin = 2.4, kRockMainMax = 4.2;      // width of the biggest rock of a patch
		constexpr double kRockMainShare = 0.22;                       // ... plus this share of the patch's short side (bigger patch = bigger rock), capped at kRockMainCap
		constexpr double kRockMainCap = 5.0;
		constexpr double kRockSmallMin = 0.40, kRockSmallMax = 0.75;  // the other rocks: this share of the main one
		// depth / width and height / width of the rocks: kRockDepthMin/Max, kRockHeightMin/Max in PSPatches.h (the test sweeps exactly those bounds)
		constexpr double kRockSink = 0.33;                            // share of the rock height under the floor (plus the floor step under it)
		constexpr double kRockGapMin = 0.15, kRockGapMax = 1.1;       // gap between the rocks of one group
		// Stone styles of the palette the rocks pick from, and the brightness spread. Manually changeable.
		const TCHAR* const kRockStyles[3] = { TEXT("stone"), TEXT("stoneWarm"), TEXT("stoneDamp") };
		constexpr double kRockStyleWeights[3] = { 0.5, 0.3, 0.2 };
		constexpr double kRockShadeMin = 0.82, kRockShadeMax = 1.04;

		// ---- tufts (grass patches). Manually changeable.
		constexpr int32 kTuftsMin = 3, kTuftsMax = 6;                 // tufts per grass patch (more for bigger patches: area / kTuftAreaPer)
		constexpr double kTuftAreaPer = 22.0;                         // studs^2 of patch per tuft
		constexpr double kTuftWidthMin = 1.3, kTuftWidthMax = 2.2;
		constexpr double kTuftHeightMin = 0.8, kTuftHeightMax = 1.5;
		constexpr double kTuftSink = 0.12;                            // base under the floor
		constexpr double kTuftShadeMin = 0.9, kTuftShadeMax = 1.08;   // colour spread around the patch colour

		// ---- placement. Manually changeable.
		constexpr double kInsideEllipse = 0.78;                       // centres inside this share of the patch semi-axes
		constexpr int32 kTries = 8;                                   // position tries per part before it is dropped
		constexpr double kFootprintSample = 0.45;                     // floor sampled at the centre, at +-this x the size (corners) and under every bottom vertex of the mesh
		constexpr double kFloorBand = 0.75;                           // a floor slab: top within Ht +- this ...
		constexpr double kFloorMinSide = 2.0;                         // ... both horizontal sides at least this, and horizontal
		constexpr double kHorizontalDot = 0.999;
		constexpr double kOverlapTol = 1.0e-3;                        // boxes closer than this (penetration) count as cutting each other
		constexpr double kNeighbourMargin = 1.0;                      // extra radius when looking for obstacles near a patch

		// ---- meshes (unit box -50..50 cm). Manually changeable: the shapes.
		constexpr double kHalf = 50.0;
		// Rock rings: (height, radius share) from the bottom; the last row is the apex. Radii jitter per vertex by the tables below.
		struct FRing { double Z; double R; };
		constexpr FRing kRockRings[3] = { { -50.0, 0.74 }, { -8.0, 1.0 }, { 20.0, 0.52 } };
		constexpr int32 kRockSegments[2] = { 7, 6 };
		constexpr double kRockJitter[2][2][7] =
		{
			{ { 1.00, 0.88, 0.97, 0.85, 0.95, 1.00, 0.90 }, { 1.00, 0.86, 0.95, 0.82, 1.00, 0.90, 0.94 } },
			{ { 0.95, 1.00, 0.84, 0.96, 0.88, 1.00, 1.00 }, { 0.90, 1.00, 0.85, 0.97, 0.88, 0.95, 1.00 } },
		};
		constexpr double kRockTwist[2] = { 0.0, 0.35 };               // rotation of the rings (rad) so the two variants differ
		constexpr double kRockApexShift[2][2] = { { 3.0, -2.0 }, { -2.5, 2.5 } }; // apex off the centre, cm
		// Tuft blades: angle (rad), base radius share, tip radius share, tip height (cm, of -50..50).
		struct FBlade { double A; double Rb; double Rt; double Zt; };
		constexpr FBlade kTuftBladesTable[] =
		{
			{ 0.00, 0.20, 0.80, 50.0 }, { 0.95, 0.30, 0.95, 18.0 }, { 1.80, 0.22, 0.70, 38.0 }, { 2.70, 0.32, 0.92, 8.0 },
			{ 3.55, 0.20, 0.78, 44.0 }, { 4.40, 0.30, 0.95, 14.0 }, { 5.30, 0.24, 0.72, 30.0 }, { 0.50, 0.05, 0.30, 50.0 },
		};
		constexpr double kBladeHalfWidth = 7.0;                       // half width of a blade base, cm (x the tuft width / 100 in studs)

		// Oriented box of a new part (centre, yaw axes, half sizes) as PSFixups::FObb.
		PSFixups::FObb BoxOf(const FVector& C, const FVector& Right, const FVector& Back, const FVector& Size)
		{
			PSFixups::FObb B;
			B.C = C;
			B.Ax[0] = Right; B.Ax[1] = FVector(0.0, 1.0, 0.0); B.Ax[2] = Back;
			B.E = Size * 0.5;
			return B;
		}

		// Box of any scene primitive for the overlap test (a ball by its bounding box: conservative). Templates have no box: false. Nothing to tune.
		bool SceneBox(const FPSPrimitive& P, PSFixups::FObb& Out)
		{
			if (P.Shape == EPSShape::Template) return false;
			if (P.Shape == EPSShape::Ball)
			{
				const FPSCFrame Cf = FPSCFrame::FromArray(P.Cf);
				Out.C = Cf.P;
				Out.Ax[0] = Cf.RightVector(); Out.Ax[1] = Cf.UpVector(); Out.Ax[2] = Cf.BackVector();
				Out.E = FVector(FMath::Max(P.Size.X, PSConvert::MinPartSize), FMath::Max(P.Size.Y, PSConvert::MinPartSize), FMath::Max(P.Size.Z, PSConvert::MinPartSize)) * 0.5;
				return true;
			}
			Out = PSFixups::ObbOf(P);
			return true;
		}

		// Radius of the horizontal circle around a box (for the quick distance cull). Nothing to tune.
		double FlatRadius(const PSFixups::FObb& B)
		{
			FVector R = FVector::ZeroVector;
			for (int32 K = 0; K < 3; K++) R += (B.Ax[K] * B.E[K]).GetAbs();
			return FMath::Sqrt(R.X * R.X + R.Z * R.Z);
		}

		// Horizontal distance. Nothing to tune.
		double Flat(const FVector& A, const FVector& B) { return FMath::Sqrt(FMath::Square(A.X - B.X) + FMath::Square(A.Z - B.Z)); }

		// A floor slab: centre, horizontal axes (Right, Back) and half sizes, top height. Nothing to tune.
		struct FSlab { FVector C; FVector R; FVector B; double Ex; double Ez; double Top; double Rad; };

		// Top of the floor at (x, z): the highest slab whose footprint holds the point; false if none. Nothing to tune.
		bool FloorAt(const TArray<const FSlab*>& Slabs, double X, double Z, double& OutTop)
		{
			bool bAny = false;
			OutTop = -TNumericLimits<double>::Max();
			for (const FSlab* S : Slabs)
			{
				const FVector D(X - S->C.X, 0.0, Z - S->C.Z);
				if (FMath::Abs(FVector::DotProduct(D, S->R)) > S->Ex || FMath::Abs(FVector::DotProduct(D, S->B)) > S->Ez) continue;
				OutTop = FMath::Max(OutTop, S->Top);
				bAny = true;
			}
			return bAny;
		}

		// Floor sample points of a mesh, as fractions of (width, depth): the centre, the 4 corners at kFootprintSample, and every bottom vertex of the mesh (z = -50)
		// mirrored to all 4 sign combinations (so the samples hold whatever the axis signs of the final transform are): the floor is then known under every vertex the
		// mesh actually stands on, not only at the corners (two slabs with a gap between them). Mesh X = depth (Roblox Z), mesh Y = width (Roblox X). Nothing to tune.
		TArray<FVector2D> FootprintOf(const FLowPolyMesh& M)
		{
			TArray<FVector2D> Out = { FVector2D(0.0, 0.0) };
			for (const double Su : { 1.0, -1.0 }) for (const double Sv : { 1.0, -1.0 }) Out.Add(FVector2D(Su * kFootprintSample, Sv * kFootprintSample));
			for (const FVector& V : M.V)
				if (V.Z <= -kHalf + 0.01)
					for (const double Su : { 1.0, -1.0 }) for (const double Sv : { 1.0, -1.0 })
						Out.AddUnique(FVector2D(Su * FMath::Abs(V.Y) / (2.0 * kHalf), Sv * FMath::Abs(V.X) / (2.0 * kHalf)));
			return Out;
		}

		// Lowest / highest floor top over the footprint samples of a part (FootprintOf: fractions of W along Right, of D along Back); false if a sample has no floor.
		// Nothing to tune.
		bool FloorRange(const TArray<const FSlab*>& Slabs, const TArray<FVector2D>& Samples, const FVector& C, const FVector& Right, const FVector& Back, double W, double D, double& OutMin, double& OutMax)
		{
			OutMin = TNumericLimits<double>::Max();
			OutMax = -TNumericLimits<double>::Max();
			for (const FVector2D& S : Samples)
			{
				const FVector P = C + Right * (S.X * W) + Back * (S.Y * D);
				double Top;
				if (!FloorAt(Slabs, P.X, P.Z, Top)) return false;
				OutMin = FMath::Min(OutMin, Top);
				OutMax = FMath::Max(OutMax, Top);
			}
			return true;
		}

		// Weighted pick of a rock style. Nothing to tune (the weights are above).
		const TCHAR* PickRockStyle(double Roll)
		{
			double Acc = 0.0;
			for (int32 I = 0; I < 3; I++) { Acc += kRockStyleWeights[I]; if (Roll <= Acc) return kRockStyles[I]; }
			return kRockStyles[0];
		}

		// Adds triangle (A, B, C) of a mesh. Nothing to tune.
		void Tri(FLowPolyMesh& M, int32 A, int32 B, int32 C) { M.T.Add(FIntVector(A, B, C)); }
	}

	// Name test. Nothing to tune.
	bool IsPatchPart(const FPSPrimitive& Prim)
	{
		return Prim.Name.StartsWith(kRockName) || Prim.Name.StartsWith(kTuftName);
	}

	// Name test. Nothing to tune.
	bool IsGeneratorPatch(const FPSPrimitive& Prim)
	{
		return Prim.Name == kPatchName;
	}

	// Remaps every axis of the mesh linearly so its bounds are exactly -50..50 (the unit box): the placed part then fills its Size box, which the placement and the
	// overlap test of Apply assume. Nothing to tune (kHalf is the half size of the unit box).
	static void FitUnitBox(FLowPolyMesh& Out)
	{
		if (Out.V.Num() == 0) return;
		const FBox B(Out.V);
		for (FVector& P : Out.V)
		{
			for (int32 Ax = 0; Ax < 3; ++Ax)
			{
				const double Lo = B.Min[Ax], Hi = B.Max[Ax];
				P[Ax] = Hi - Lo > UE_KINDA_SMALL_NUMBER ? -kHalf + (P[Ax] - Lo) * (2.0 * kHalf / (Hi - Lo)) : 0.0;
			}
		}
	}

	// Boulder: bottom cap, ring 0 -> 1 -> 2 (ring 2 turned by half a segment, so the shoulder facets are triangles), apex. Then every axis is remapped to fill -50..50
	// exactly (FitUnitBox: the instance scale then equals the rock size). Manually changeable: kRockRings, kRockSegments, kRockJitter, kRockTwist, kRockApexShift.
	void MakeRockMesh(int32 Variant, FLowPolyMesh& Out)
	{
		Out = FLowPolyMesh();
		const int32 V = FMath::Clamp(Variant, 0, 1);
		const int32 N = kRockSegments[V];
		auto RingVertex = [&](int32 Ring, int32 J)
		{
			const double Step = 2.0 * PI / N;
			const double A = kRockTwist[V] + Step * J + (Ring == 2 ? Step * 0.5 : 0.0);
			const double Jit = Ring == 0 ? 1.0 : kRockJitter[V][Ring - 1][J % 7];
			const double R = kHalf * kRockRings[Ring].R * Jit;
			return FVector(R * FMath::Cos(A), R * FMath::Sin(A), kRockRings[Ring].Z);
		};
		const int32 Bottom = Out.V.Add(FVector(0.0, 0.0, -kHalf));
		int32 First[3];
		for (int32 Ring = 0; Ring < 3; Ring++)
		{
			First[Ring] = Out.V.Num();
			for (int32 J = 0; J < N; J++) Out.V.Add(RingVertex(Ring, J));
		}
		const int32 Apex = Out.V.Add(FVector(kRockApexShift[V][0], kRockApexShift[V][1], kHalf));
		auto Rv = [&](int32 Ring, int32 J) { return First[Ring] + ((J % N) + N) % N; };
		for (int32 J = 0; J < N; J++)
		{
			Tri(Out, Bottom, Rv(0, J), Rv(0, J + 1));                                   // bottom cap
			Tri(Out, Rv(0, J), Rv(0, J + 1), Rv(1, J + 1)); Tri(Out, Rv(0, J), Rv(1, J + 1), Rv(1, J)); // lower side
			Tri(Out, Rv(1, J), Rv(1, J + 1), Rv(2, J));                                 // shoulder (ring 2 sits between J and J + 1)
			Tri(Out, Rv(2, J), Rv(2, J + 1), Rv(1, J + 1));
			Tri(Out, Rv(2, J), Rv(2, J + 1), Apex);                                     // top
		}
		FitUnitBox(Out);
	}

	// Tuft: one three-sided blade per row of kTuftBladesTable: a thin triangle base on the base circle at -50, the tip leaning out to the tip radius. Every axis remapped to
	// -50..50 like the rock. Manually changeable: kTuftBladesTable, kBladeHalfWidth.
	void MakeTuftMesh(FLowPolyMesh& Out)
	{
		Out = FLowPolyMesh();
		for (const FBlade& B : kTuftBladesTable)
		{
			const FVector Dir(FMath::Cos(B.A), FMath::Sin(B.A), 0.0), Side(-Dir.Y, Dir.X, 0.0);
			const FVector Base = Dir * (kHalf * B.Rb) + FVector(0.0, 0.0, -kHalf);
			const int32 A = Out.V.Add(Base - Side * kBladeHalfWidth - Dir * kBladeHalfWidth * 0.5);
			const int32 Bv = Out.V.Add(Base + Side * kBladeHalfWidth - Dir * kBladeHalfWidth * 0.5);
			const int32 C = Out.V.Add(Base + Dir * kBladeHalfWidth);
			const int32 Tip = Out.V.Add(Dir * (kHalf * B.Rt) + FVector(0.0, 0.0, B.Zt));
			Tri(Out, A, Bv, Tip); Tri(Out, Bv, C, Tip); Tri(Out, C, A, Tip);
		}
		FitUnitBox(Out);
	}

	// The replacement (see the header). Steps: collect the patches and the floor slabs / obstacles around them, remove the patches, then per patch (in the generator
	// order) plan the parts from its own random stream, put each on the floor, drop the ones that cut something. Manually changeable: the constants at the top.
	// Stability with the sliders: the number, sizes, colours, variants and the kTries candidate positions of every part come from the patch's stream only (fixed
	// number of draws per part), so they never change with H / D / W. What CAN change: which candidate is taken (the first that has floor and cuts nothing, and the
	// floor / neighbours depend on the scene), hence a part may move to another of its candidates, appear or disappear; small rocks follow the main rock.
	int32 Apply(FPSSceneOutput& Out, FReport* Report)
	{
		FReport Local;
		FReport& R = Report ? *Report : Local;
		R = FReport();
		for (const FPSPrimitive& P : Out.Prims) if (IsPatchPart(P)) return 0;

		TArray<FPSPrimitive> Patches;
		for (const FPSPrimitive& P : Out.Prims) if (IsGeneratorPatch(P)) Patches.Add(P);
		if (Patches.Num() == 0) return 0;
		const double Ht = FPSCFrame::FromArray(Patches[0].Cf).P.Y + Patches[0].Size.Y * 0.5 - kPatchTopAboveGround;

		// floor slabs and obstacles (everything else with a box), each with a horizontal radius for the quick cull
		TArray<FSlab> Slabs;
		TArray<PSFixups::FObb> Obstacles;
		TArray<double> ObstacleRad;
		for (const FPSPrimitive& P : Out.Prims)
		{
			if (IsGeneratorPatch(P)) continue;
			PSFixups::FObb B;
			if (!SceneBox(P, B)) continue;
			const bool bFlat = P.Shape == EPSShape::Block && B.Ax[1].Y > kHorizontalDot;
			const double Top = B.C.Y + B.E.Y;
			if (bFlat && FMath::Abs(Top - Ht) <= kFloorBand && B.E.X * 2.0 >= kFloorMinSide && B.E.Z * 2.0 >= kFloorMinSide)
			{
				FSlab S{ B.C, B.Ax[0], B.Ax[2], B.E.X, B.E.Z, Top, FMath::Sqrt(B.E.X * B.E.X + B.E.Z * B.E.Z) };
				Slabs.Add(S);
				continue;
			}
			Obstacles.Add(B);
			ObstacleRad.Add(FlatRadius(B));
		}
		R.Removed = Out.Prims.RemoveAll([](const FPSPrimitive& P) { return IsGeneratorPatch(P); });

		// floor sample points of the three meshes (rock 0, rock 1, tuft), see FootprintOf
		TArray<FVector2D> Feet[3];
		{ FLowPolyMesh M; MakeRockMesh(0, M); Feet[0] = FootprintOf(M); MakeRockMesh(1, M); Feet[1] = FootprintOf(M); MakeTuftMesh(M); Feet[2] = FootprintOf(M); }
		TArray<PSFixups::FObb> Placed; // the new parts so far (rocks and tufts of all patches)
		TArray<FPSPrimitive> Added;
		const TMap<FString, FPSStyle>& Palette = PSWell::GetPalette();
		for (const FPSPrimitive& Patch : Patches)
		{
			const FPSCFrame Pf = FPSCFrame::FromArray(Patch.Cf);
			const FVector Pc = Pf.P, Pr = Pf.RightVector(), Pb = Pf.BackVector();
			const double Ax = Patch.Size.X * 0.5, Az = Patch.Size.Z * 0.5;
			const bool bEarth = Patch.Material == EPSMaterial::Ground;
			(bEarth ? R.RemovedEarth : R.RemovedGrass)++;
			// the patch's own stream: its size does not depend on H / D / W (generator: rr after reseed("Patch", i))
			FPSRng Rng = FPSRng::Of({ TEXT("PatchUE"), FMath::RoundToInt(Patch.Size.X * 1000.0), FMath::RoundToInt(Patch.Size.Y * 1000.0), FMath::RoundToInt(Patch.Size.Z * 1000.0) });

			// what is near this patch
			const double Reach = FMath::Max(Ax, Az) + kRockMainCap + kNeighbourMargin;
			TArray<const FSlab*> NearSlabs;
			for (const FSlab& S : Slabs) if (Flat(S.C, Pc) <= Reach + S.Rad) NearSlabs.Add(&S);
			TArray<const PSFixups::FObb*> Near;
			for (int32 I = 0; I < Obstacles.Num(); I++) if (Flat(Obstacles[I].C, Pc) <= Reach + ObstacleRad[I]) Near.Add(&Obstacles[I]);

			// plan: sizes first (fixed number of draws per part, so a dropped part does not shift the others' sizes)
			struct FPlan { FVector Size; int32 Variant; FVector Color; };
			TArray<FPlan> Plan;
			if (bEarth)
			{
				const int32 N = kRocksMin + FMath::Min(kRocksMax - kRocksMin, (int32)(Rng.Next() * (kRocksMax - kRocksMin + 1)));
				const double Main = FMath::Min(kRockMainCap, Rng.Range(kRockMainMin, kRockMainMax) + kRockMainShare * FMath::Min(Patch.Size.X, Patch.Size.Z) * 0.5);
				for (int32 K = 0; K < N; K++)
				{
					const double W = K == 0 ? Main : Main * Rng.Range(kRockSmallMin, kRockSmallMax);
					const double D = W * Rng.Range(kRockDepthMin, kRockDepthMax), H = W * Rng.Range(kRockHeightMin, kRockHeightMax);
					const FPSStyle* St = Palette.Find(PickRockStyle(Rng.Next()));
					const double Shade = Rng.Range(kRockShadeMin, kRockShadeMax);
					const FVector Base = St ? St->C : FVector(0.66, 0.70, 0.65);
					Plan.Add({ FVector(W, H, D), Rng.Next() < 0.5 ? 0 : 1, (Base * Shade).BoundToBox(FVector::ZeroVector, FVector::OneVector) });
				}
			}
			else
			{
				const int32 N = FMath::Clamp(FMath::RoundToInt(PI * Ax * Az / kTuftAreaPer), kTuftsMin, kTuftsMax);
				for (int32 K = 0; K < N; K++)
				{
					const double W = Rng.Range(kTuftWidthMin, kTuftWidthMax), H = Rng.Range(kTuftHeightMin, kTuftHeightMax);
					const double Shade = Rng.Range(kTuftShadeMin, kTuftShadeMax);
					Plan.Add({ FVector(W, H, W), 0, (Patch.Color * Shade).BoundToBox(FVector::ZeroVector, FVector::OneVector) });
				}
			}

			// place: rocks cluster around the first (main) rock, tufts spread over the patch
			FVector MainAt = FVector::ZeroVector;
			bool bHaveMain = false;
			for (int32 K = 0; K < Plan.Num(); K++)
			{
				const FPlan& Pl = Plan[K];
				// all kTries position draws of this part are taken up front (kTries x 3, whatever happens below): the stream of the next part never depends on how
				// many tries this one needed, so the scene (H / D / W) can only decide WHICH of the fixed candidates is used, not shift the others
				double Draws[kTries][3];
				for (int32 Try = 0; Try < kTries; Try++) for (int32 J = 0; J < 3; J++) Draws[Try][J] = Rng.Next();
				bool bDone = false, bFloorFail = false; // bFloorFail = reason of the LAST failed try (no floor) vs a cut
				for (int32 Try = 0; Try < kTries && !bDone; Try++)
				{
					// position in the patch frame (u along the patch X, v along its Z)
					const double Ru = Draws[Try][0], Rv = Draws[Try][1], Ryaw = Draws[Try][2];
					bFloorFail = false;
					double U, Vv;
					if (bEarth && bHaveMain)
					{
						const double Ang = 2.0 * PI * Ru;
						const double Dist = (Plan[0].Size.X + Pl.Size.X) * 0.5 + FMath::Lerp(kRockGapMin, kRockGapMax, Rv);
						U = MainAt.X + Dist * FMath::Cos(Ang);
						Vv = MainAt.Z + Dist * FMath::Sin(Ang);
					}
					else
					{
						const double Ang = 2.0 * PI * Ru, Rad = FMath::Sqrt(Rv) * (bEarth ? 0.3 : kInsideEllipse);
						U = Ax * Rad * FMath::Cos(Ang);
						Vv = Az * Rad * FMath::Sin(Ang);
					}
					if (FMath::Square(U / Ax) + FMath::Square(Vv / Az) > 1.0) continue; // outside the patch: the generator's gate / path clearance holds only inside
					const double Yaw = 2.0 * PI * Ryaw;
					const FVector Right = (Pr * FMath::Cos(Yaw) + Pb * FMath::Sin(Yaw)).GetSafeNormal(), Back = FVector::CrossProduct(Right, FVector(0.0, 1.0, 0.0)).GetSafeNormal();
					FVector C = Pc + Pr * U + Pb * Vv;
					double Lo, Hi;
					if (!FloorRange(NearSlabs, Feet[bEarth ? Pl.Variant : 2], C, Right, Back, Pl.Size.X, Pl.Size.Z, Lo, Hi)) { bFloorFail = true; continue; }
					const double Sink = (bEarth ? kRockSink * Pl.Size.Y : kTuftSink) + (Hi - Lo);
					C.Y = Lo - Sink + Pl.Size.Y * 0.5;
					const PSFixups::FObb Box = BoxOf(C, Right, Back, Pl.Size);
					const double Rad = FlatRadius(Box);
					bool bHit = false;
					for (const PSFixups::FObb* O : Near)
						if (Flat(O->C, C) <= Rad + FlatRadius(*O) && PSFixups::ObbPenetration(Box, *O) > kOverlapTol) { bHit = true; break; }
					for (int32 I = 0; I < Placed.Num() && !bHit; I++)
						if (Flat(Placed[I].C, C) <= Rad + FlatRadius(Placed[I]) && PSFixups::ObbPenetration(Box, Placed[I]) > kOverlapTol) bHit = true;
					if (bHit) continue;

					FPSPrimitive P;
					P.Shape = EPSShape::Template;
					P.Template = bEarth ? kRockTemplates[Pl.Variant] : kTuftTemplate;
					P.Cf = FPSCFrame::FromMatrix(C, Right, FVector(0.0, 1.0, 0.0), Back).ToArray();
					P.Size = Pl.Size;
					P.Color = Pl.Color;
					P.Material = bEarth ? EPSMaterial::Stone : EPSMaterial::Leafy;
					P.Group = Patch.Group;
					P.Name = bEarth ? kRockName : kTuftName;
					P.bDecor = true; // like the patch: no collision, no shadow (cheap; the rocks are sunk, the tufts thin)
					Added.Add(MoveTemp(P));
					Placed.Add(Box);
					(bEarth ? R.Rocks : R.Tufts)++;
					if (bEarth && !bHaveMain) { bHaveMain = true; MainAt = FVector(U, 0.0, Vv); }
					bDone = true;
				}
				if (!bDone) { if (bFloorFail) R.DroppedNoFloor++; else R.DroppedOverlap++; }
				if (!bDone && bEarth && K == 0) break; // no main rock: the patch stays empty rather than a cluster around nothing
			}
		}
		R.Added = Added.Num();
		Out.Prims.Append(MoveTemp(Added));
		return R.Added;
	}
}
