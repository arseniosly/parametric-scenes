// Test ParametricScenes.ZFight: z-fighting of horizontal faces of the drawn scene (the real ISM instance transforms of APSSceneActor, world UE coordinates).
// Cause and decision: docs/ue-port/spec.md section 9, docs/ue-port/parity.md; code: PSConvert::kGroundSinkCm (grass ring sunk) and Adapter/PSLayers.h (lift of the
// higher face of a close pair). What it checks at D = 90 / 120 / 180 (H 44, W 22); every number is also logged:
//   1. VISIBLE horizontal top faces (blocks and vertical cylinders; "visible" = the centre of the overlap is not under a higher face) of two different parts,
//      or of a part and the grass ring, that overlap in plan and are closer than PSLayers::kMinGapCm in height: must be 0. The same count for the state before
//      the fix (ring at ground.Y, no lifts) must be > 0: it proves the detector sees the bug it guards.
//   2. Volume overlaps of block pairs (oriented boxes, penetration > kOverlapTolCm) in the drawn scene minus the same count for the plain PSConvert transforms
//      (before the fix): must be 0 new overlaps.
//   3. Information: pairs at other thresholds, pairs with opposite normals (bottom of one on top of another: back faces are culled, cannot flicker in the
//      one-sided materials), the flattened-ellipsoid patches (ball against ball) and the near clip.
#include "Misc/AutomationTest.h"

#include "Adapter/PSConvert.h"
#include "Adapter/PSFixups.h"
#include "Adapter/PSLayers.h"
#include "Adapter/PSSceneActor.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Scenes/PSWellSanctuary.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	// Faces closer than this (cm) in height count as z-fighting. Defined in PSLayers.h together with the lift that removes them.
	constexpr double kMinGapCm = PSLayers::kMinGapCm;
	// Penetration depth (cm) from which two oriented boxes count as a volume overlap. Tunable.
	constexpr double kOverlapTolCm = 0.5;
	// Sample step (cm) of the ball-against-ball area estimate. Tunable.
	constexpr double kBallStepCm = 20.0;

	// The ring must sit below the floor layer step (0.15 stud = 4.2 cm); a smaller sink would not be a layer. Fixed by the design note in PSConvert.h.
	static_assert(PSConvert::kGroundSinkCm >= PSLayers::kLayerStepCm, "kGroundSinkCm must be at least one floor layer step (0.15 stud = 4.2 cm)");

	// Flattened ellipsoid (patch): centre, world axes of the three semi-axes and their lengths (cm), plan bounds.
	struct FBall
	{
		int32 Idx = -1;
		FVector C = FVector::ZeroVector;
		FVector Ax[3];
		double Ea[3] = { 0, 0, 0 };
		FBox2D Box;
	};

	// Counts of one pair analysis.
	struct FPairReport
	{
		int32 Total = 0, Visible = 0, Ground = 0, GroundVisible = 0;
		TMap<FString, int32> VisibleByKind;
		TMap<FString, FString> Example;
	};

	// Ellipsoids (patches) of the scene from their world transforms. No tuning.
	void CollectBalls(const FPSSceneOutput& Out, const TArray<FTransform>& Xf, TArray<FBall>& Balls)
	{
		for (int32 I = 0; I < Out.Prims.Num(); I++)
		{
			if (Out.Prims[I].Shape != EPSShape::Ball) continue;
			const FTransform& T = Xf[I];
			FBall B;
			B.Idx = I;
			B.C = T.GetLocation();
			B.Ax[0] = T.GetUnitAxis(EAxis::X); B.Ax[1] = T.GetUnitAxis(EAxis::Y); B.Ax[2] = T.GetUnitAxis(EAxis::Z);
			const FVector E = T.GetScale3D() * (PSConvert::kUnitMeshCm * 0.5);
			for (int32 K = 0; K < 3; K++) B.Ea[K] = E[K];
			const double Hx = FMath::Sqrt(FMath::Square(B.Ea[0] * B.Ax[0].X) + FMath::Square(B.Ea[1] * B.Ax[1].X) + FMath::Square(B.Ea[2] * B.Ax[2].X));
			const double Hy = FMath::Sqrt(FMath::Square(B.Ea[0] * B.Ax[0].Y) + FMath::Square(B.Ea[1] * B.Ax[1].Y) + FMath::Square(B.Ea[2] * B.Ax[2].Y));
			B.Box = FBox2D(FVector2D(B.C.X - Hx, B.C.Y - Hy), FVector2D(B.C.X + Hx, B.C.Y + Hy));
			Balls.Add(B);
		}
	}

	// Top height of an ellipsoid at plan point (x, y); false if the point is outside. Pure geometry, no tuning.
	bool BallTop(const FBall& B, double X, double Y, double& OutZ)
	{
		double A = 0.0, Bq = 0.0, Cq = -1.0;
		for (int32 K = 0; K < 3; K++)
		{
			const double k = B.Ax[K].Z / B.Ea[K], m = (B.Ax[K].X * (X - B.C.X) + B.Ax[K].Y * (Y - B.C.Y)) / B.Ea[K];
			A += k * k; Bq += 2.0 * k * m; Cq += m * m;
		}
		const double Disc = Bq * Bq - 4.0 * A * Cq;
		if (Disc < 0.0 || A < 1e-12) return false;
		OutZ = B.C.Z + (-Bq + FMath::Sqrt(Disc)) / (2.0 * A);
		return true;
	}

	// Area (cm^2) where two ellipsoids are both present and their top surfaces are closer than Thr. Changeable: kBallStepCm.
	double BallFightArea(const FBall& A, const FBall& B, double Thr)
	{
		const FBox2D Cut(FVector2D(FMath::Max(A.Box.Min.X, B.Box.Min.X), FMath::Max(A.Box.Min.Y, B.Box.Min.Y)), FVector2D(FMath::Min(A.Box.Max.X, B.Box.Max.X), FMath::Min(A.Box.Max.Y, B.Box.Max.Y)));
		if (Cut.Max.X <= Cut.Min.X || Cut.Max.Y <= Cut.Min.Y) return 0.0;
		double Area = 0.0;
		for (double X = Cut.Min.X; X < Cut.Max.X; X += kBallStepCm)
			for (double Y = Cut.Min.Y; Y < Cut.Max.Y; Y += kBallStepCm)
			{
				double Za, Zb;
				if (BallTop(A, X, Y, Za) && BallTop(B, X, Y, Zb) && FMath::Abs(Za - Zb) < Thr) Area += kBallStepCm * kBallStepCm;
			}
		return Area;
	}

	// Counts pairs of horizontal top faces (and top faces against the ring annulus at GroundTop) closer than Thr in height. "Visible" = the centre of the overlap is
	// not under a higher face of another part. Independent of ComputeTopRaise (it checks every pair, not a sorted window). Changeable: Thr.
	FPairReport FindPairs(const TArray<PSLayers::FFlatFace>& Flats, double GroundTop, double GroundIn, double GroundOut, double Thr)
	{
		FPairReport R;
		for (int32 I = 0; I < Flats.Num(); I++)
			for (int32 J = I + 1; J < Flats.Num(); J++)
			{
				const PSLayers::FFlatFace& A = Flats[I]; const PSLayers::FFlatFace& B = Flats[J];
				if (FMath::Abs(A.Top - B.Top) >= Thr || !A.Box.Intersect(B.Box)) continue;
				const TArray<FVector2D> X = PSLayers::ClipConvex(A.Poly, B.Poly);
				if (X.Num() < 3 || PSLayers::PolyArea(X) < PSLayers::kMinOverlapAreaCm2) continue;
				FVector2D Cn(0, 0);
				for (const FVector2D& V : X) Cn += V;
				Cn /= X.Num();
				R.Total++;
				if (PSLayers::IsCovered(Flats, Cn, A.Idx, B.Idx, FMath::Max(A.Top, B.Top))) continue;
				R.Visible++;
				FString K1 = A.Kind, K2 = B.Kind;
				if (K1 > K2) Swap(K1, K2);
				const FString Key = K1 + TEXT(" ~ ") + K2;
				R.VisibleByKind.FindOrAdd(Key)++;
				if (!R.Example.Contains(Key)) R.Example.Add(Key, FString::Printf(TEXT("#%d/#%d top %.3f/%.3f overlap %.1f cm2"), A.Idx, B.Idx, A.Top, B.Top, PSLayers::PolyArea(X)));
			}
		for (const PSLayers::FFlatFace& A : Flats)
		{
			if (FMath::Abs(A.Top - GroundTop) >= Thr) continue;
			int32 In = 0;
			for (int32 U = 0; U <= 6; U++)
				for (int32 V = 0; V <= 6; V++)
				{
					const FVector2D Q = A.Box.Min + (A.Box.Max - A.Box.Min) * FVector2D(U / 6.0, V / 6.0);
					if (!PSLayers::PointInPoly(A.Poly, Q)) continue;
					const double Rad = Q.Size();
					if (Rad >= GroundIn && Rad <= GroundOut) In++;
				}
			if (In == 0) continue;
			R.Total++; R.Ground++;
			const FVector2D Cn((A.Box.Min.X + A.Box.Max.X) * 0.5, (A.Box.Min.Y + A.Box.Max.Y) * 0.5);
			if (PSLayers::IsCovered(Flats, Cn, A.Idx, -1, A.Top)) continue;
			R.Visible++; R.GroundVisible++;
			const FString Key = A.Kind + TEXT(" ~ GroundRing");
			R.VisibleByKind.FindOrAdd(Key)++;
			if (!R.Example.Contains(Key)) R.Example.Add(Key, FString::Printf(TEXT("#%d top %.3f vs ring %.3f"), A.Idx, A.Top, GroundTop));
		}
		return R;
	}

	// Pairs with opposite normals: the bottom of one part within Thr of the top of another, overlapping in plan. Informational (back faces are culled). No tuning.
	int32 CountOpposite(const TArray<PSLayers::FFlatFace>& Flats, double Thr)
	{
		int32 N = 0;
		for (const PSLayers::FFlatFace& A : Flats)
			for (const PSLayers::FFlatFace& B : Flats)
			{
				if (A.Idx == B.Idx || FMath::Abs(A.Bottom - B.Top) >= Thr || !A.Box.Intersect(B.Box)) continue;
				const TArray<FVector2D> X = PSLayers::ClipConvex(A.Poly, B.Poly);
				if (X.Num() >= 3 && PSLayers::PolyArea(X) >= PSLayers::kMinOverlapAreaCm2) N++;
			}
		return N;
	}

	// Oriented box (blocks only) for the volume-overlap count.
	struct FObb
	{
		FVector C, Ax[3], E;
		FBox Aabb;
	};

	// Boxes of all Block parts from the world transforms. No tuning.
	void CollectBoxes(const FPSSceneOutput& Out, const TArray<FTransform>& Xf, TArray<FObb>& Boxes)
	{
		for (int32 I = 0; I < Out.Prims.Num(); I++)
		{
			if (Out.Prims[I].Shape != EPSShape::Block) continue;
			FObb B;
			B.C = Xf[I].GetLocation();
			B.Ax[0] = Xf[I].GetUnitAxis(EAxis::X); B.Ax[1] = Xf[I].GetUnitAxis(EAxis::Y); B.Ax[2] = Xf[I].GetUnitAxis(EAxis::Z);
			B.E = Xf[I].GetScale3D() * (PSConvert::kUnitMeshCm * 0.5);
			FVector H = FVector::ZeroVector;
			for (int32 K = 0; K < 3; K++) H += FVector(FMath::Abs(B.Ax[K].X), FMath::Abs(B.Ax[K].Y), FMath::Abs(B.Ax[K].Z)) * B.E[K];
			B.Aabb = FBox(B.C - H, B.C + H);
			Boxes.Add(B);
		}
	}

	// Number of box pairs whose volumes interpenetrate by more than kOverlapTolCm (separating-axis test, 15 axes). Changeable: kOverlapTolCm.
	int32 CountVolumeOverlaps(const TArray<FObb>& Boxes)
	{
		int32 N = 0;
		for (int32 I = 0; I < Boxes.Num(); I++)
			for (int32 J = I + 1; J < Boxes.Num(); J++)
			{
				const FObb& A = Boxes[I]; const FObb& B = Boxes[J];
				if (!A.Aabb.Intersect(B.Aabb)) continue;
				const FVector D = B.C - A.C;
				double MinPen = TNumericLimits<double>::Max();
				bool bSeparated = false;
				for (int32 K = 0; K < 15 && !bSeparated; K++)
				{
					FVector L = K < 3 ? A.Ax[K] : (K < 6 ? B.Ax[K - 3] : FVector::CrossProduct(A.Ax[(K - 6) / 3], B.Ax[(K - 6) % 3]));
					if (L.SizeSquared() < 1e-8) continue;
					L.Normalize();
					double Ra = 0.0, Rb = 0.0;
					for (int32 M = 0; M < 3; M++) { Ra += A.E[M] * FMath::Abs(FVector::DotProduct(A.Ax[M], L)); Rb += B.E[M] * FMath::Abs(FVector::DotProduct(B.Ax[M], L)); }
					const double Pen = Ra + Rb - FMath::Abs(FVector::DotProduct(D, L));
					if (Pen <= 0.0) bSeparated = true; else MinPen = FMath::Min(MinPen, Pen);
				}
				if (!bSeparated && MinPen > kOverlapTolCm) N++;
			}
		return N;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPSZFightTest, "ParametricScenes.ZFight", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Spawns the scene actor in a scratch world, rebuilds it at D = 90 / 120 / 180 and runs the checks listed in the file header. Changeable: the D list, kOverlapTolCm, the thresholds in PSLayers.h.
bool FPSZFightTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false, TEXT("PSZFightTestWorld"));
	if (!World) { AddError(TEXT("cannot create the test world")); return false; }
	FWorldContext& Ctx = GEngine->CreateNewWorldContext(EWorldType::EditorPreview);
	Ctx.SetCurrentWorld(World);
	FActorSpawnParameters SP;
	SP.bDeferConstruction = true;
	APSSceneActor* Actor = World->SpawnActor<APSSceneActor>(APSSceneActor::StaticClass(), FTransform::Identity, SP);
	if (!Actor) { AddError(TEXT("cannot spawn APSSceneActor")); GEngine->DestroyWorldContext(World); World->DestroyWorld(false); return false; }
	Actor->bAutoRebuild = false;
	Actor->FinishSpawning(FTransform::Identity);

	AddInfo(FString::Printf(TEXT("near clip plane (GNearClippingPlane, shared by PS_Camera and the free camera unless a camera overrides it) = %g cm; engine default 10"), GNearClippingPlane));

	const FPSSceneDef& Def = PSWell::GetSceneDef();
	for (const double D : { 90.0, 120.0, 180.0 })
	{
		const FString Tag = FString::Printf(TEXT("[D%g]"), D);
		FPSParams P = PSDefaults(Def);
		P.Add(TEXT("D"), D);
		if (Def.Constrain) Def.Constrain(P);
		const FPSSceneOutput Out = PSFixups::BuildScene(Def, P, Actor->bAddFixups, nullptr, Actor->bReplacePatches); // generator + rocks / tufts + the support parts, as the actor draws
		Actor->Rebuild(P);
		if (!TestEqual(*(Tag + TEXT(" instances = parts")), Actor->GetInstanceCount(), Out.Prims.Num()) || !Out.Ground.IsSet() || !Actor->GetGround()) continue;

		// Transforms as drawn (ISM instances; inside a bucket the instances keep the order of the parts) and as PSConvert alone gives them (the state before the fix).
		TArray<FTransform> Drawn, Plain;
		TMap<FString, int32> Seen;
		for (const FPSPrimitive& Pr : Out.Prims)
		{
			const FString Name = APSSceneActor::BucketName(Pr, Actor->ShadowMinSize);
			const int32 Index = Seen.FindOrAdd(Name)++;
			FTransform T = FTransform::Identity;
			const TObjectPtr<UInstancedStaticMeshComponent>* C = Actor->GetBuckets().Find(Name);
			if (C && *C) (*C)->GetInstanceTransform(Index, T, /*bWorldSpace=*/true);
			Drawn.Add(T);
			Plain.Add(PSConvert::ToUETransform(Pr));
		}
		const FPSGroundRing& G = Out.Ground.GetValue();
		const double RingDrawn = Actor->GetGround()->GetComponentLocation().Z;
		const double RingBefore = G.Y * PSConvert::K; // ring left at ground.Y: the state before the fix
		const double GIn = G.Inner * PSConvert::K, GOut = G.Outer * PSConvert::K;
		TestTrue(FString::Printf(TEXT("%s ring is %g cm below ground.Y (kGroundSinkCm %g)"), *Tag, RingBefore - RingDrawn, PSConvert::kGroundSinkCm), FMath::Abs((RingBefore - RingDrawn) - PSConvert::kGroundSinkCm) < 1e-3);
		AddInfo(FString::Printf(TEXT("%s parts lifted by PSLayers: %d (pass %.2f ms of Rebuild %.1f ms)"), *Tag, Actor->LastRaisedParts, Actor->LastLayersMs, Actor->LastRebuildMs));

		TArray<PSLayers::FFlatFace> Flats, FlatsPlain;
		PSLayers::CollectFlatFaces(Out, Drawn, Flats);
		PSLayers::CollectFlatFaces(Out, Plain, FlatsPlain);

		// 1. Pairs: before (ring at ground.Y, no lifts) and after (as drawn), several thresholds.
		for (const double Thr : { 1e-3, kMinGapCm, 2.0, 4.2 })
		{
			const FPairReport Before = FindPairs(FlatsPlain, RingBefore, GIn, GOut, Thr);
			const FPairReport After = FindPairs(Flats, RingDrawn, GIn, GOut, Thr);
			AddInfo(FString::Printf(TEXT("%s gap < %.3f cm: pairs before the fix %d (visible %d, of them with the ring %d), after %d (visible %d, with the ring %d)"),
				*Tag, Thr, Before.Total, Before.Visible, Before.GroundVisible, After.Total, After.Visible, After.GroundVisible));
			if (Thr == kMinGapCm)
			{
				TestEqual(*(Tag + TEXT(" visible top faces closer than kMinGapCm after the fix")), After.Visible, 0);
				TestTrue(*FString::Printf(TEXT("%s the detector sees the old z-fighting (visible pairs before the fix %d > 0)"), *Tag, Before.Visible), Before.Visible > 0);
				for (const TPair<FString, int32>& KV : Before.VisibleByKind)
					AddInfo(FString::Printf(TEXT("%s   before: %s  n=%d  e.g. %s"), *Tag, *KV.Key, KV.Value, *Before.Example[KV.Key]));
				for (const TPair<FString, int32>& KV : After.VisibleByKind)
					AddInfo(FString::Printf(TEXT("%s   AFTER: %s  n=%d  e.g. %s"), *Tag, *KV.Key, KV.Value, *After.Example[KV.Key]));
			}
			else if (Thr > kMinGapCm)
				for (const TPair<FString, int32>& KV : After.VisibleByKind)
					AddInfo(FString::Printf(TEXT("%s   after, gap < %.1f: %s n=%d (intended layer gaps of the generator: 1.68 / 3.36 cm)"), *Tag, Thr, *KV.Key, KV.Value));
		}
		AddInfo(FString::Printf(TEXT("%s pairs with opposite normals (bottom on top, gap < %.1f cm): %d (never fight: back faces are culled)"), *Tag, kMinGapCm, CountOpposite(Flats, kMinGapCm)));

		// 2. Volume overlaps: the drawn scene against the plain PSConvert transforms.
		TArray<FObb> BoxesDrawn, BoxesPlain;
		CollectBoxes(Out, Drawn, BoxesDrawn);
		CollectBoxes(Out, Plain, BoxesPlain);
		const int32 OverlapsBefore = CountVolumeOverlaps(BoxesPlain), OverlapsAfter = CountVolumeOverlaps(BoxesDrawn);
		AddInfo(FString::Printf(TEXT("%s volume overlaps of %d blocks (penetration > %.1f cm): before %d, after %d"), *Tag, BoxesDrawn.Num(), kOverlapTolCm, OverlapsBefore, OverlapsAfter));
		TestEqual(*(Tag + TEXT(" new volume overlaps")), OverlapsAfter - OverlapsBefore, 0);

		// 3. Patches (ellipsoids), information: ball against ball.
		TArray<FBall> Balls;
		CollectBalls(Out, Drawn, Balls);
		double FightArea = 0.0; int32 FightPairs = 0;
		for (int32 I = 0; I < Balls.Num(); I++)
			for (int32 J = I + 1; J < Balls.Num(); J++)
			{
				if (!Balls[I].Box.Intersect(Balls[J].Box)) continue;
				const double A = BallFightArea(Balls[I], Balls[J], kMinGapCm);
				if (A > 0.0) { FightArea += A; FightPairs++; }
			}
		AddInfo(FString::Printf(TEXT("%s %d patches: ball-ball area closer than %.1f cm (crossing curves of different ellipsoids, not avoidable): %.0f cm2 in %d pairs"), *Tag, Balls.Num(), kMinGapCm, FightArea, FightPairs));
	}

	Actor->Destroy();
	GEngine->DestroyWorldContext(World);
	World->DestroyWorld(false);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
