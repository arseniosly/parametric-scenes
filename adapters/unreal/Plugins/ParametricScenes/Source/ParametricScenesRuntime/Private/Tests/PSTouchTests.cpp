// Tests ParametricScenes.Ends and ParametricScenes.Touch: the drawn scene (real ISM instance transforms of APSSceneActor, world UE cm) against the Roblox scene
// (FPSPrimitive frames and sizes, studs), part by part. Cause of the task: two parts of the scene hang in the air in Unreal (the Hoist rods, a Walkway plank);
// these tests tell a conversion error (Roblox touches, Unreal does not) from a generator feature (Roblox hangs too).
//   Ends:  the two ends of the long axis of every cylinder (Roblox local X) and of every tilted beam (block whose longest axis is not along a world axis and
//          is >= kBeamAspect times the next one) equal the Roblox ends * M*K (PSConvert::ToUE) within kEndsTolCm. Parts lifted by PSLayers (vertical ones) are
//          compared by their bottom end only (the top is lifted on purpose). Also lists the ends that touch nothing (free ends) in Roblox and in Unreal.
//   Touch: every pair of blocks / cylinders whose oriented boxes are closer than kTouchGapStud in Roblox is closer than kTouchGapStud * K (+ slack) in Unreal
//          too (a separating-axis lower bound of the distance, the same measure on both sides). Balls and templates are skipped (their box is not their shape).
// Everything is logged; D = 90 / 120 / 180 at H 44 W 22 and two other corner cases.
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
	// Allowed error (cm) of an end of a cylinder / beam: Unreal end against Roblox end * M*K. Manually changeable (task: 1e-2).
	constexpr double kEndsTolCm = 1e-2;
	// Parts closer than this (studs) count as touching (task: 0.01). Manually changeable.
	constexpr double kTouchGapStud = 0.01;
	// Numerical slack (cm) added to the Unreal touch threshold. Manually changeable.
	constexpr double kTouchSlackCm = 1e-3;
	// An end counts as supported when it lies within this distance (studs) of another part's box. Manually changeable.
	constexpr double kSupportStud = 0.05;
	// A local axis with a world component above this is aligned to the world axis (the block is not a tilted beam). Manually changeable.
	constexpr double kAlignedDot = 0.9999;
	// A block is a beam when its longest side is at least this many times the second one. Manually changeable.
	constexpr double kBeamAspect = 2.0;
	// How many lines of one list are written to the log (the counts are always complete). Manually changeable.
	constexpr int32 kMaxListed = 30;
	// Roblox local axis (0 = X, 1 = Y, 2 = Z) -> UE local axis of the mesh (PSConvert.h: X_ue = M(-c2), Y_ue = M c0, Z_ue = M c1).
	constexpr int32 kUEAxisOfRbxAxis[3] = { 1, 2, 0 };

	// Parameter sets (H, D, W) the tests run at. Manually changeable.
	struct FTouchCase { double H, D, W; };
	constexpr FTouchCase kCases[] = { { 44, 90, 22 }, { 44, 120, 22 }, { 44, 180, 22 }, { 36, 90, 12 }, { 64, 180, 36 } };

	// Oriented box with its world bounds. Used for the Roblox side (studs) and for the Unreal side (cm).
	struct FTouchObb
	{
		FVector C = FVector::ZeroVector;
		FVector Ax[3] = { FVector::XAxisVector, FVector::YAxisVector, FVector::ZAxisVector };
		FVector E = FVector::ZeroVector;
		FVector Lo = FVector::ZeroVector, Hi = FVector::ZeroVector;
	};

	// One drawn part: the Roblox and the Unreal box and the plain (not lifted) Unreal transform. Valid for blocks and cylinders only.
	struct FTouchPart
	{
		bool bValid = false;
		bool bLifted = false;
		FTouchObb Rbx, Ue;
		FTransform Drawn;
	};

	// Fills the world bounds of a box from its centre, axes and half sizes. No tuning.
	void FinishObb(FTouchObb& B)
	{
		FVector H = FVector::ZeroVector;
		for (int32 K = 0; K < 3; K++) H += FVector(FMath::Abs(B.Ax[K].X), FMath::Abs(B.Ax[K].Y), FMath::Abs(B.Ax[K].Z)) * B.E[K];
		B.Lo = B.C - H;
		B.Hi = B.C + H;
	}

	// Roblox box of a primitive: axes Right / Up / Back, half sizes from Size (clamped like the adapter); a cylinder is (length, d, d) with d = min(y, z). No tuning.
	FTouchObb RobloxObb(const FPSPrimitive& P)
	{
		const FPSCFrame Cf = FPSCFrame::FromArray(P.Cf);
		FVector S(FMath::Max(P.Size.X, PSConvert::MinPartSize), FMath::Max(P.Size.Y, PSConvert::MinPartSize), FMath::Max(P.Size.Z, PSConvert::MinPartSize));
		if (P.Shape == EPSShape::Cylinder) { const double D = FMath::Min(S.Y, S.Z); S = FVector(S.X, D, D); }
		FTouchObb B;
		B.C = Cf.P;
		B.Ax[0] = Cf.RightVector(); B.Ax[1] = Cf.UpVector(); B.Ax[2] = Cf.BackVector();
		B.E = S * 0.5;
		FinishObb(B);
		return B;
	}

	// Unreal box of an instance transform: the unit mesh is +-50 cm, so the half sizes are scale * 50 (a cylinder is (d, length, d) already). No tuning.
	FTouchObb UnrealObb(const FTransform& T)
	{
		FTouchObb B;
		B.C = T.GetLocation();
		B.Ax[0] = T.GetUnitAxis(EAxis::X); B.Ax[1] = T.GetUnitAxis(EAxis::Y); B.Ax[2] = T.GetUnitAxis(EAxis::Z);
		B.E = T.GetScale3D() * (PSConvert::kUnitMeshCm * 0.5);
		FinishObb(B);
		return B;
	}

	// Lower bound of the distance between two boxes: the largest gap over the 15 separating axes (negative = they overlap). Same measure in both spaces. No tuning.
	double ObbGap(const FTouchObb& A, const FTouchObb& B)
	{
		const FVector D = B.C - A.C;
		double Gap = -TNumericLimits<double>::Max();
		for (int32 K = 0; K < 15; K++)
		{
			FVector L = K < 3 ? A.Ax[K] : (K < 6 ? B.Ax[K - 3] : FVector::CrossProduct(A.Ax[(K - 6) / 3], B.Ax[(K - 6) % 3]));
			if (L.SizeSquared() < 1e-12) continue;
			L.Normalize();
			double Ra = 0.0, Rb = 0.0;
			for (int32 M = 0; M < 3; M++) { Ra += A.E[M] * FMath::Abs(FVector::DotProduct(A.Ax[M], L)); Rb += B.E[M] * FMath::Abs(FVector::DotProduct(B.Ax[M], L)); }
			Gap = FMath::Max(Gap, FMath::Abs(FVector::DotProduct(D, L)) - Ra - Rb);
		}
		return Gap;
	}

	// True if the point lies in the box grown by Tol on every side. No tuning.
	bool ObbContains(const FTouchObb& B, const FVector& P, double Tol)
	{
		const FVector D = P - B.C;
		for (int32 K = 0; K < 3; K++) if (FMath::Abs(FVector::DotProduct(D, B.Ax[K])) > B.E[K] + Tol) return false;
		return true;
	}

	// Boxes of the bounds overlap (cheap pre-filter), the first one grown by Grow. No tuning.
	bool BoundsNear(const FTouchObb& A, const FTouchObb& B, double Grow)
	{
		return A.Lo.X - Grow <= B.Hi.X && B.Lo.X - Grow <= A.Hi.X && A.Lo.Y - Grow <= B.Hi.Y && B.Lo.Y - Grow <= A.Hi.Y && A.Lo.Z - Grow <= B.Hi.Z && B.Lo.Z - Grow <= A.Hi.Z;
	}

	// "Group/shape #index" label for the log. No tuning.
	FString PartLabel(const FPSSceneOutput& Out, int32 I)
	{
		return FString::Printf(TEXT("%s/%s#%d"), *Out.Prims[I].Group, PSShapeToString(Out.Prims[I].Shape), I);
	}

	// An end pair of a long axis: Roblox ends (studs), Unreal ends (cm), what is counted as a part with ends. Beam = cylinder or a tilted block.
	struct FTouchEnds
	{
		bool bHas = false;
		int32 RbxAxis = 0;
		FVector RbxA, RbxB, UeA, UeB;
	};

	// Ends of the long axis of a part, in Roblox studs and in the drawn Unreal cm. bHas = false for balls / templates / aligned blocks / short blocks. No tuning
	// (kBeamAspect and kAlignedDot above decide what a tilted beam is).
	FTouchEnds EndsOf(const FPSPrimitive& P, const FTouchPart& Pt)
	{
		FTouchEnds R;
		if (!Pt.bValid) return R;
		int32 K = 0;
		if (P.Shape == EPSShape::Block)
		{
			for (int32 I = 1; I < 3; I++) if (Pt.Rbx.E[I] > Pt.Rbx.E[K]) K = I;
			double Second = 0.0;
			for (int32 I = 0; I < 3; I++) if (I != K) Second = FMath::Max(Second, Pt.Rbx.E[I]);
			const FVector& A = Pt.Rbx.Ax[K];
			if (Pt.Rbx.E[K] < kBeamAspect * Second || FMath::Max3(FMath::Abs(A.X), FMath::Abs(A.Y), FMath::Abs(A.Z)) > kAlignedDot) return R;
		}
		R.bHas = true;
		R.RbxAxis = K;
		R.RbxA = Pt.Rbx.C - Pt.Rbx.Ax[K] * Pt.Rbx.E[K];
		R.RbxB = Pt.Rbx.C + Pt.Rbx.Ax[K] * Pt.Rbx.E[K];
		const int32 U = kUEAxisOfRbxAxis[K];
		R.UeA = Pt.Ue.C - Pt.Ue.Ax[U] * Pt.Ue.E[U];
		R.UeB = Pt.Ue.C + Pt.Ue.Ax[U] * Pt.Ue.E[U];
		return R;
	}

	// Largest distance (cm) between the Roblox ends * M*K and the Unreal ends, trying both pairings. A lifted part is compared by its lower end only. No tuning.
	double EndsError(const FTouchEnds& E, bool bLifted)
	{
		const FVector Ra = PSConvert::ToUE(E.RbxA), Rb = PSConvert::ToUE(E.RbxB);
		if (bLifted)
		{
			const FVector& R = Ra.Z < Rb.Z ? Ra : Rb;
			const FVector& U = E.UeA.Z < E.UeB.Z ? E.UeA : E.UeB;
			return FVector::Dist(R, U);
		}
		return FMath::Min(FMath::Max(FVector::Dist(Ra, E.UeA), FVector::Dist(Rb, E.UeB)), FMath::Max(FVector::Dist(Ra, E.UeB), FVector::Dist(Rb, E.UeA)));
	}

	// Scratch world + scene actor, rebuilt for one parameter set; fills Out and the per-part data from the real ISM instances (as the ZFight test does).
	struct FTouchScene
	{
		UWorld* World = nullptr;
		APSSceneActor* Actor = nullptr;
		FPSSceneOutput Out;
		TArray<FTouchPart> Parts;
		double GroundTopRbx = 0.0, GroundTopUe = 0.0;
	};

	// Creates the world and the actor. Returns false (with the reason in Err) if the editor cannot do it. No tuning.
	bool OpenTouchScene(FTouchScene& S, FString& Err)
	{
		S.World = UWorld::CreateWorld(EWorldType::EditorPreview, false, TEXT("PSTouchTestWorld"));
		if (!S.World) { Err = TEXT("cannot create the test world"); return false; }
		FWorldContext& Ctx = GEngine->CreateNewWorldContext(EWorldType::EditorPreview);
		Ctx.SetCurrentWorld(S.World);
		FActorSpawnParameters SP;
		SP.bDeferConstruction = true;
		S.Actor = S.World->SpawnActor<APSSceneActor>(APSSceneActor::StaticClass(), FTransform::Identity, SP);
		if (!S.Actor) { Err = TEXT("cannot spawn APSSceneActor"); return false; }
		S.Actor->bAutoRebuild = false;
		S.Actor->FinishSpawning(FTransform::Identity);
		return true;
	}

	// Destroys what OpenTouchScene made. No tuning.
	void CloseTouchScene(FTouchScene& S)
	{
		if (S.Actor) S.Actor->Destroy();
		if (S.World) { GEngine->DestroyWorldContext(S.World); S.World->DestroyWorld(false); }
	}

	// Rebuilds the actor for (H, D, W) and reads the drawn transforms back from the ISM buckets. Returns false if the instance count differs from the part count.
	bool LoadTouchScene(FTouchScene& S, const FTouchCase& C)
	{
		const FPSSceneDef& Def = PSWell::GetSceneDef();
		FPSParams P = PSDefaults(Def);
		P.Add(TEXT("H"), C.H); P.Add(TEXT("D"), C.D); P.Add(TEXT("W"), C.W);
		if (Def.Constrain) Def.Constrain(P);
		S.Out = PSFixups::BuildScene(Def, P, S.Actor->bAddFixups, nullptr, S.Actor->bReplacePatches); // generator + rocks / tufts + the support parts, as the actor draws
		S.Actor->Rebuild(P);
		if (S.Actor->GetInstanceCount() != S.Out.Prims.Num()) return false;
		S.Parts.Reset();
		TMap<FString, int32> Seen;
		for (const FPSPrimitive& Pr : S.Out.Prims)
		{
			FTouchPart Pt;
			const FString Name = APSSceneActor::BucketName(Pr, S.Actor->ShadowMinSize);
			const int32 Index = Seen.FindOrAdd(Name)++;
			FTransform T = FTransform::Identity;
			const TObjectPtr<UInstancedStaticMeshComponent>* Comp = S.Actor->GetBuckets().Find(Name);
			if (Comp && *Comp) (*Comp)->GetInstanceTransform(Index, T, /*bWorldSpace=*/true);
			Pt.Drawn = T;
			if (Pr.Shape == EPSShape::Block || Pr.Shape == EPSShape::Cylinder)
			{
				Pt.bValid = true;
				Pt.Rbx = RobloxObb(Pr);
				Pt.Ue = UnrealObb(T);
				const FTransform Plain = PSConvert::ToUETransform(Pr);
				Pt.bLifted = !T.Equals(Plain, 1e-6);
			}
			S.Parts.Add(Pt);
		}
		S.GroundTopRbx = S.Out.Ground.IsSet() ? S.Out.Ground->Y : 0.0;
		S.GroundTopUe = S.Actor->GetGround() ? S.Actor->GetGround()->GetComponentLocation().Z : 0.0;
		return true;
	}

	// Distance from a point to the solid box (0 inside). No tuning.
	double PointObbDist(const FTouchObb& B, const FVector& P)
	{
		const FVector D = P - B.C;
		double Sq = 0.0;
		for (int32 K = 0; K < 3; K++) Sq += FMath::Square(FMath::Max(0.0, FMath::Abs(FVector::DotProduct(D, B.Ax[K])) - B.E[K]));
		return FMath::Sqrt(Sq);
	}

	// Nearest other part to the point: its index (or INDEX_NONE) and the distance in the space of the point (studs / cm). No tuning.
	int32 NearestPart(const FTouchScene& S, int32 Self, const FVector& P, bool bUe, double& OutDist)
	{
		int32 Best = INDEX_NONE;
		OutDist = TNumericLimits<double>::Max();
		for (int32 J = 0; J < S.Parts.Num(); J++)
		{
			if (J == Self || !S.Parts[J].bValid) continue;
			const double D = PointObbDist(bUe ? S.Parts[J].Ue : S.Parts[J].Rbx, P);
			if (D < OutDist) { OutDist = D; Best = J; }
		}
		return Best;
	}

	// True if the point (Roblox studs when bUe = false, Unreal cm when true) is within Tol of a box of another part or of the ground. Linear in the number of parts. Changeable: Tol.
	bool IsSupported(const FTouchScene& S, int32 Self, const FVector& P, bool bUe, double Tol)
	{
		const double GroundTop = bUe ? S.GroundTopUe : S.GroundTopRbx;
		const double Z = bUe ? P.Z : P.Y;
		if (S.Out.Ground.IsSet() && Z <= GroundTop + Tol) return true;
		for (int32 J = 0; J < S.Parts.Num(); J++)
		{
			if (J == Self || !S.Parts[J].bValid) continue;
			if (ObbContains(bUe ? S.Parts[J].Ue : S.Parts[J].Rbx, P, Tol)) return true;
		}
		return false;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPSEndsTest, "ParametricScenes.Ends", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// For every parameter set: compares the ends of all cylinders and tilted beams (Unreal against Roblox * M*K, kEndsTolCm) and lists the free ends (touching nothing)
// in Roblox and in Unreal; a part free only in Unreal is an error. Changeable: kCases, kEndsTolCm, kSupportStud, kBeamAspect.
bool FPSEndsTest::RunTest(const FString& Parameters)
{
	FTouchScene S;
	FString Err;
	if (!OpenTouchScene(S, Err)) { AddError(Err); CloseTouchScene(S); return false; }
	for (const FTouchCase& C : kCases)
	{
		const FString Tag = FString::Printf(TEXT("[H%g D%g W%g]"), C.H, C.D, C.W);
		if (!TestTrue(*(Tag + TEXT(" instances = parts")), LoadTouchScene(S, C))) continue;
		int32 NEnds = 0, NCyl = 0, NBad = 0, NLifted = 0, NFreeRbx = 0, NFreeUe = 0, NFreeOnlyUe = 0, Listed = 0;
		double MaxErr = 0.0;
		for (int32 I = 0; I < S.Parts.Num(); I++)
		{
			const FPSPrimitive& Pr = S.Out.Prims[I];
			const FTouchEnds E = EndsOf(Pr, S.Parts[I]);
			if (!E.bHas) continue;
			NEnds++;
			if (Pr.Shape == EPSShape::Cylinder) NCyl++;
			if (S.Parts[I].bLifted) NLifted++;
			const double Err2 = EndsError(E, S.Parts[I].bLifted);
			MaxErr = FMath::Max(MaxErr, Err2);
			if (Err2 > kEndsTolCm)
			{
				NBad++;
				if (NBad <= kMaxListed) AddInfo(FString::Printf(TEXT("%s   ENDS DIFFER %s: error %.4f cm"), *Tag, *PartLabel(S.Out, I), Err2));
			}
			// Free ends: the lifted part keeps only its bottom end, so only the Roblox ends are tested for it in Unreal (same list otherwise).
			const FVector Rb[2] = { E.RbxA, E.RbxB };
			const FVector Ue[2] = { E.UeA, E.UeB };
			for (int32 K = 0; K < 2; K++)
			{
				const bool bFreeR = !IsSupported(S, I, Rb[K], false, kSupportStud);
				const bool bFreeU = !IsSupported(S, I, Ue[K], true, kSupportStud * PSConvert::K);
				if (bFreeR) NFreeRbx++;
				if (bFreeU) NFreeUe++;
				if (bFreeU && !bFreeR) NFreeOnlyUe++;
				if ((bFreeR || bFreeU) && Listed++ < kMaxListed)
				{
					const FVector Back = PSConvert::FromUE(Ue[K]);
					AddInfo(FString::Printf(TEXT("%s   free end %s: Roblox (%.3f %.3f %.3f) %s, Unreal back in studs (%.3f %.3f %.3f) %s"), *Tag, *PartLabel(S.Out, I),
						Rb[K].X, Rb[K].Y, Rb[K].Z, bFreeR ? TEXT("FREE") : TEXT("ok"), Back.X, Back.Y, Back.Z, bFreeU ? TEXT("FREE") : TEXT("ok")));
				}
			}
		}
		// Inclined cylinders / beams of the Hoist and Walkway groups: both ends, the nearest other part and the distance to it, in Roblox and in Unreal (in studs).
		for (int32 I = 0; I < S.Parts.Num(); I++)
		{
			const FPSPrimitive& Pr = S.Out.Prims[I];
			if (Pr.Group != TEXT("Hoist") && Pr.Group != TEXT("Walkway")) continue;
			const FTouchEnds E = EndsOf(Pr, S.Parts[I]);
			if (!E.bHas) continue;
			const double AY = FMath::Abs(S.Parts[I].Rbx.Ax[E.RbxAxis].Y);
			if (AY < 0.05 || AY > 0.95) continue; // only inclined ones
			const FVector Rb[2] = { E.RbxA, E.RbxB };
			const FVector Ue[2] = { E.UeA, E.UeB };
			for (int32 K = 0; K < 2; K++)
			{
				double DR = 0.0, DU = 0.0;
				const int32 NR = NearestPart(S, I, Rb[K], false, DR);
				const int32 NU = NearestPart(S, I, Ue[K], true, DU);
				AddInfo(FString::Printf(TEXT("%s   inclined %s end%d Roblox (%.3f %.3f %.3f) nearest %s %.3f stud | Unreal nearest %s %.3f stud"), *Tag, *PartLabel(S.Out, I), K, Rb[K].X, Rb[K].Y, Rb[K].Z,
					NR == INDEX_NONE ? TEXT("-") : *PartLabel(S.Out, NR), DR, NU == INDEX_NONE ? TEXT("-") : *PartLabel(S.Out, NU), DU / PSConvert::K));
			}
		}
		AddInfo(FString::Printf(TEXT("%s %d parts with ends (%d cylinders, %d lifted by PSLayers), max end error %.5f cm; free ends: Roblox %d, Unreal %d, only in Unreal %d"),
			*Tag, NEnds, NCyl, NLifted, MaxErr, NFreeRbx, NFreeUe, NFreeOnlyUe));
		TestEqual(*(Tag + TEXT(" ends differing from Roblox * M*K by more than kEndsTolCm")), NBad, 0);
		TestEqual(*(Tag + TEXT(" ends supported in Roblox and free in Unreal")), NFreeOnlyUe, 0);
	}
	CloseTouchScene(S);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPSTouchTest, "ParametricScenes.Touch", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// For every parameter set: all block / cylinder pairs within kTouchGapStud in Roblox must be within kTouchGapStud * K (+ slack) in Unreal. Lists the pairs that touch
// in Roblox only (errors) and, as information, the pairs that touch in Unreal only. Changeable: kCases, kTouchGapStud, kTouchSlackCm.
bool FPSTouchTest::RunTest(const FString& Parameters)
{
	FTouchScene S;
	FString Err;
	if (!OpenTouchScene(S, Err)) { AddError(Err); CloseTouchScene(S); return false; }
	const double ThrRbx = kTouchGapStud, ThrUe = kTouchGapStud * PSConvert::K + kTouchSlackCm;
	for (const FTouchCase& C : kCases)
	{
		const FString Tag = FString::Printf(TEXT("[H%g D%g W%g]"), C.H, C.D, C.W);
		if (!TestTrue(*(Tag + TEXT(" instances = parts")), LoadTouchScene(S, C))) continue;
		int32 NParts = 0, NTouchRbx = 0, NLost = 0, NGained = 0, ListedLost = 0, ListedGained = 0;
		for (const FTouchPart& P : S.Parts) NParts += P.bValid ? 1 : 0;
		for (int32 I = 0; I < S.Parts.Num(); I++)
		{
			if (!S.Parts[I].bValid) continue;
			for (int32 J = I + 1; J < S.Parts.Num(); J++)
			{
				if (!S.Parts[J].bValid) continue;
				const FTouchPart& A = S.Parts[I]; const FTouchPart& B = S.Parts[J];
				const bool bRbx = BoundsNear(A.Rbx, B.Rbx, ThrRbx) && ObbGap(A.Rbx, B.Rbx) <= ThrRbx;
				const bool bUe = BoundsNear(A.Ue, B.Ue, ThrUe) && ObbGap(A.Ue, B.Ue) <= ThrUe;
				if (bRbx) NTouchRbx++;
				if (bRbx && !bUe)
				{
					NLost++;
					if (ListedLost++ < kMaxListed) AddInfo(FString::Printf(TEXT("%s   TOUCH LOST %s ~ %s: Roblox gap %.4f stud, Unreal gap %.4f cm = %.4f stud"), *Tag, *PartLabel(S.Out, I), *PartLabel(S.Out, J),
						ObbGap(A.Rbx, B.Rbx), ObbGap(A.Ue, B.Ue), ObbGap(A.Ue, B.Ue) / PSConvert::K));
				}
				else if (bUe && !bRbx)
				{
					NGained++;
					if (ListedGained++ < kMaxListed) AddInfo(FString::Printf(TEXT("%s   touch only in Unreal %s ~ %s: Roblox gap %.4f stud, Unreal gap %.4f cm"), *Tag, *PartLabel(S.Out, I), *PartLabel(S.Out, J),
						ObbGap(A.Rbx, B.Rbx), ObbGap(A.Ue, B.Ue)));
				}
			}
		}
		AddInfo(FString::Printf(TEXT("%s %d blocks/cylinders, touching pairs in Roblox %d, touch lost in Unreal %d, touch gained only in Unreal %d"), *Tag, NParts, NTouchRbx, NLost, NGained));
		TestEqual(*(Tag + TEXT(" pairs touching in Roblox and not in Unreal")), NLost, 0);
	}
	CloseTouchScene(S);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
