// Test ParametricScenes.BeamTail: where the end of the beam cone (made APSSceneActor::kBeamExtendFraction longer than the Roblox beam along its axis) ends up relative to the solid scene.
// The tail is the part of the cone beyond the Roblox end `to`. A point of it is HIDDEN when it lies inside a solid (oriented box of a block / cylinder part, or the grass ring volume),
// SUPPORTED when it is in the open but something solid lies straight below it (open air above a floor, the inside of the well above its bottom: a normal place for a light shaft),
// and BAD when it is in the open and NOTHING is below it (it hangs under the floor of the courtyard: visible from underneath and through the gaps of the parts).
// For a grid of parameters the AXIS of the tail must have no bad point (the largest fraction that passes is found by bisection and logged, kBeamExtendFraction must not exceed the
// smallest of them); the wide end ring is only counted and logged (a ring that wide dips under the floor even at the Roblox length, where the floor hides it from above).
// Everything is computed from the scene output (no actor needed); every number is logged.
#include "Misc/AutomationTest.h"

#include "Adapter/PSConvert.h"
#include "Adapter/PSSceneActor.h"
#include "Scenes/PSWellSanctuary.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	// Samples along the tail axis and around each ring (the ring is only logged). Tunable (more = finer).
	constexpr int32 kTailSteps = 16;
	constexpr int32 kRingSamples = 16;
	// Depth of the grass ring volume in studs (SM_PS_GroundRing is 12 deep, see spec section 2).
	constexpr double kGroundDepthStud = 12.0;
	// Width ratio of the cone (w0 / w1 of the scene beam, baked into SM_PS_BeamCone).
	constexpr double kConeStartRatio = 0.3 / 0.92;
	// Bisection of the largest allowed fraction: upper bound and number of halvings. Tunable.
	constexpr double kMaxFractionSearch = 0.5;
	constexpr int32 kBisectSteps = 14;

	// Oriented box of a solid part (block or cylinder, the cylinder is its circumscribed box) for the point and ray tests.
	struct FSolid
	{
		FVector C, Ax[3], E;
		FBox Aabb;
	};

	// Collects the solid boxes of the scene from the plain PSConvert transforms (the layer lift of a few cm does not matter here). No tuning.
	void CollectSolids(const FPSSceneOutput& Out, TArray<FSolid>& Solids)
	{
		for (const FPSPrimitive& Pr : Out.Prims)
		{
			if (Pr.Shape != EPSShape::Block && Pr.Shape != EPSShape::Cylinder) continue;
			const FTransform X = PSConvert::ToUETransform(Pr);
			FSolid S;
			S.C = X.GetLocation();
			S.Ax[0] = X.GetUnitAxis(EAxis::X); S.Ax[1] = X.GetUnitAxis(EAxis::Y); S.Ax[2] = X.GetUnitAxis(EAxis::Z);
			S.E = X.GetScale3D() * (PSConvert::kUnitMeshCm * 0.5);
			FVector H = FVector::ZeroVector;
			for (int32 K = 0; K < 3; K++) H += FVector(FMath::Abs(S.Ax[K].X), FMath::Abs(S.Ax[K].Y), FMath::Abs(S.Ax[K].Z)) * S.E[K];
			S.Aabb = FBox(S.C - H, S.C + H);
			Solids.Add(S);
		}
	}

	// True when the point is inside the oriented box. No tuning.
	bool InsideSolid(const FSolid& S, const FVector& P)
	{
		const FVector D = P - S.C;
		for (int32 K = 0; K < 3; K++) if (FMath::Abs(FVector::DotProduct(D, S.Ax[K])) > S.E[K]) return false;
		return true;
	}

	// True when the vertical ray from P straight down hits the oriented box (slab test in the box frame). No tuning.
	bool RayDownHits(const FSolid& S, const FVector& P)
	{
		const FVector D = P - S.C;
		double TMin = 0.0, TMax = TNumericLimits<double>::Max();
		for (int32 K = 0; K < 3; K++)
		{
			const double O = FVector::DotProduct(D, S.Ax[K]);
			const double Dir = -S.Ax[K].Z;
			if (FMath::Abs(Dir) < 1e-12) { if (FMath::Abs(O) > S.E[K]) return false; continue; }
			double T1 = (-S.E[K] - O) / Dir, T2 = (S.E[K] - O) / Dir;
			if (T1 > T2) Swap(T1, T2);
			TMin = FMath::Max(TMin, T1);
			TMax = FMath::Min(TMax, T2);
			if (TMin > TMax) return false;
		}
		return true;
	}

	// Classifies one point: 0 = hidden (inside a solid or the grass ring), 1 = supported (open, but something solid is below it), 2 = BAD (open and nothing below it).
	int32 Classify(const TArray<FSolid>& Solids, const FPSGroundRing* G, const FVector& P)
	{
		for (const FSolid& S : Solids) if (S.Aabb.IsInside(P) && InsideSolid(S, P)) return 0;
		bool bRing = false;
		if (G)
		{
			const double R = FMath::Sqrt(P.X * P.X + P.Y * P.Y);
			const double Top = G->Y * PSConvert::K - PSConvert::kGroundSinkCm, Bottom = Top - kGroundDepthStud * PSConvert::K;
			if (R >= G->Inner * PSConvert::K && R <= G->Outer * PSConvert::K && P.Z >= Bottom) { if (P.Z <= Top) return 0; bRing = true; }
		}
		if (bRing) return 1;
		for (const FSolid& S : Solids) if (S.Aabb.Min.Z < P.Z && RayDownHits(S, P)) return 1;
		return 2;
	}

	// Number of BAD points on the tail axis for the extension fraction F (axis points from `to` to `to + F * |to - from|`). A, Dir, Len: the beam axis (UE cm).
	int32 AxisBad(const TArray<FSolid>& Solids, const FPSGroundRing* G, const FVector& A, const FVector& Dir, double Len, double F)
	{
		int32 Bad = 0;
		for (int32 S = 0; S <= kTailSteps; S++)
			if (Classify(Solids, G, A + Dir * (Len * (1.0 + F * S / kTailSteps))) == 2) Bad++;
		return Bad;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPSBeamTailTest, "ParametricScenes.BeamTail", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Runs the grid (H 44 / 64, D 90 / 120 / 180, W 18 / 22 / 36): the tail axis of the actual kBeamExtendFraction has no bad point, and the constant does not exceed the largest passing
// fraction of any grid point. Tunable: the grid, kTailSteps, kRingSamples.
bool FPSBeamTailTest::RunTest(const FString& Parameters)
{
	const FPSSceneDef& Def = PSWell::GetSceneDef();
	const double Ext = APSSceneActor::kBeamExtendFraction;
	double SmallestMax = kMaxFractionSearch;
	int32 TotalAxisBad = 0, TotalRingBad = 0;
	for (const double H : { 44.0, 64.0 })
		for (const double D : { 90.0, 120.0, 180.0 })
			for (const double W : { 18.0, 22.0, 36.0 })
			{
				FPSParams P = PSDefaults(Def);
				P.Add(TEXT("H"), H); P.Add(TEXT("D"), D); P.Add(TEXT("W"), W);
				if (Def.Constrain) Def.Constrain(P);
				const FPSSceneOutput Out = Def.Build(P);
				if (Out.Beams.Num() == 0) { AddError(TEXT("no beam in the scene")); return false; }
				TArray<FSolid> Solids;
				CollectSolids(Out, Solids);
				const FPSGroundRing* G = Out.Ground.IsSet() ? &Out.Ground.GetValue() : nullptr;
				const FPSBeam& B = Out.Beams[0];
				const FVector A = PSConvert::ToUE(B.From), E = PSConvert::ToUE(B.To);
				const FVector Dir = (E - A).GetSafeNormal();
				const double Len = (E - A).Size();

				// The largest fraction without a bad point on the axis (bisection; fraction 0 is the Roblox end itself).
				const int32 BadNow = AxisBad(Solids, G, A, Dir, Len, Ext);
				double Lo = 0.0, Hi = kMaxFractionSearch;
				if (AxisBad(Solids, G, A, Dir, Len, Hi) == 0) Lo = Hi;
				else for (int32 I = 0; I < kBisectSteps; I++) { const double Mid = 0.5 * (Lo + Hi); if (AxisBad(Solids, G, A, Dir, Len, Mid) == 0) Lo = Mid; else Hi = Mid; }
				SmallestMax = FMath::Min(SmallestMax, Lo);
				TotalAxisBad += BadNow;

				// The end ring of the actual cone (information): bad samples and the lowest point.
				const FVector Side = FVector::CrossProduct(Dir, FVector::UpVector).GetSafeNormal();
				const FVector Up2 = FVector::CrossProduct(Side, Dir).GetSafeNormal();
				const double R1 = B.W1 * PSConvert::K * 0.5;
				int32 RingBad = 0;
				double LowestZ = TNumericLimits<double>::Max();
				for (int32 K = 0; K < kRingSamples; K++)
				{
					const double Ang = 2.0 * PI * K / kRingSamples;
					const FVector Pt = A + Dir * (Len * (1.0 + Ext)) + (Side * FMath::Cos(Ang) + Up2 * FMath::Sin(Ang)) * R1;
					LowestZ = FMath::Min(LowestZ, Pt.Z);
					if (Classify(Solids, G, Pt) == 2) RingBad++;
				}
				TotalRingBad += RingBad;
				const FVector EndP = A + Dir * Len * (1.0 + Ext);
				AddInfo(FString::Printf(TEXT("[H%g D%g W%g] tail end (%.1f, %.1f, %.1f) studs (to z %.1f); axis bad points at %g: %d; largest fraction without a bad axis point %.3f; end ring radius %.1f studs, lowest %.1f, bad ring samples %d of %d"),
					H, D, W, EndP.X / PSConvert::K, EndP.Y / PSConvert::K, EndP.Z / PSConvert::K, E.Z / PSConvert::K, Ext, BadNow, Lo, R1 / PSConvert::K, LowestZ / PSConvert::K, RingBad, kRingSamples));
			}
	AddInfo(FString::Printf(TEXT("kBeamExtendFraction %g; the smallest of the largest passing fractions over the grid: %.3f; bad axis points %d; bad end ring samples (information) %d"), Ext, SmallestMax, TotalAxisBad, TotalRingBad));
	TestEqual(TEXT("axis points of the extended beam tail with nothing below them (hanging under the floor)"), TotalAxisBad, 0);
	TestTrue(TEXT("kBeamExtendFraction does not exceed the largest passing fraction of the grid"), Ext <= SmallestMax + 1e-9);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
