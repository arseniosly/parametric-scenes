// Test ParametricScenes.Fixups: the support parts of Adapter/PSFixups.h (docs/ue-port/spec.md section 11), on 27 grid sets (D 90/120/180 x H 36/44/64 x W 12/22/36, the 8 corners are
// among them) and 2 off-grid sets; Roblox space (studs), generator output + Apply, plus the actor in a scratch world. For every set:
//   1. the detector sees itself: hanging ends found in Hoist and Walkway > 0; the number of added parts is PSFixups::kTotalCount (2 bars + 2 plates + 2 ties) and nothing is left unsupported;
//   2. the generator parts are untouched (the first N primitives equal the plain Build, so the parity tests still compare the Roblox scene);
//   3. every added part touches (distance of boxes <= kTouchStud, the Touch-test measure): the free end point of its beam, the beam, and a part it rests on (checked against ALL parts, not only
//      the one the detector recorded), and the detector run again on the result finds no hanging end;
//   4. no new z-fighting: no face of an added block lies in the plane (within 1 cm) of a same-facing face of another block with overlapping area;
//   5. no deep overlaps: an added part enters its owner / support at most kMaxEmbedStud, any other part at most kStrayStud;
//   6. the courtyard centre (the well and its rim) and the three gate lanes stay free, and the Walkway ties are at least kHeadroomStud above every walkway plank.
// Then the actor: the instance count is the generator count + kTotalCount, the drawn transforms of the added parts equal PSLayers (Bake == ISM uses the same function), bAddFixups = false draws
// exactly the generator output (the Roblox scene), and switching it back on restores the parts. Everything is logged.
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
	// Roblox-space touch distance (studs) of the task (box distance <= 0.01). Manually changeable.
	constexpr double kTouchStud = PSFixups::kSeatTol;
	// An added part may enter its owner / its support (and, for the tie, the wall blocks) by this much (studs); every other part by kStrayStud. Manually changeable.
	constexpr double kMaxEmbedStud = 1.0;
	constexpr double kStrayStud = 0.15;
	// Two faces closer than this (studs) in their plane offset count as one plane: 1 cm, the z-fighting threshold of PSLayers. Manually changeable.
	constexpr double kCoplanarStud = PSLayers::kMinGapCm / PSConvert::K;
	// A local axis with |dot| above this is parallel to another one. Fixed.
	constexpr double kParallelDot = 0.9999;
	// Free height (studs) above a walkway plank that a player needs. Manually changeable.
	constexpr double kHeadroomStud = 5.0;
	// Only parts that reach below this height (studs) can be walked into: the centre / lane check looks at their corners below it (the Hoist rods and the well rim are overhead above it). Manually changeable.
	constexpr double kWalkLevelStud = 8.0;
	// Half width of a path to a gate (OnPath of the generator: 5.2) and the rim width of the well (2.4): the centre and the lanes that must stay free. Same numbers as the generator.
	constexpr double kLaneHalfWidth = 5.2, kRimWidth = 2.4;

	// One parameter set.
	struct FCase { double H, D, W; };

	// The grid (3 x 3 x 3) and two off-grid sets. Manually changeable.
	TArray<FCase> MakeCases()
	{
		TArray<FCase> Cases;
		for (const double D : { 90.0, 120.0, 180.0 })
			for (const double H : { 36.0, 44.0, 64.0 })
				for (const double W : { 12.0, 22.0, 36.0 })
					Cases.Add({ H, D, W });
		Cases.Add({ 50.0, 105.0, 18.0 });
		Cases.Add({ 58.0, 160.0, 28.0 });
		return Cases;
	}

	// Constrained parameters of a case. No tuning.
	FPSParams MakeCaseParams(const FCase& C)
	{
		const FPSSceneDef& Def = PSWell::GetSceneDef();
		FPSParams P = PSDefaults(Def);
		P.Add(TEXT("H"), C.H); P.Add(TEXT("D"), C.D); P.Add(TEXT("W"), C.W);
		if (Def.Constrain) Def.Constrain(P);
		return P;
	}

	// "Group/shape#index" for the log. No tuning.
	FString Label(const FPSSceneOutput& Out, int32 I)
	{
		return FString::Printf(TEXT("%s/%s#%d"), *Out.Prims[I].Group, PSShapeToString(Out.Prims[I].Shape), I);
	}

	// Kind name for the log. No tuning.
	const TCHAR* KindName(PSFixups::EKind K)
	{
		return K == PSFixups::EKind::HoistBar ? TEXT("HoistBar") : (K == PSFixups::EKind::HoistCleat ? TEXT("HoistCleat") : (K == PSFixups::EKind::WalkwayFoot ? TEXT("WalkwayFoot") : TEXT("WalkwayTie")));
	}

	// Number of faces of block F that lie in one plane (within kCoplanarStud) with a same-facing face of another block and overlap it in area. Cylinders have no planar face
	// that could match (their cap is not parallel to a beam face here). Example receives the first pair. Manually changeable: kCoplanarStud.
	int32 CountCoplanar(const FPSSceneOutput& Out, const TArray<PSFixups::FObb>& Boxes, int32 F, FString& Example)
	{
		int32 N = 0;
		const PSFixups::FObb& A = Boxes[F];
		for (int32 J = 0; J < Out.Prims.Num(); J++)
		{
			if (J == F || Out.Prims[J].Shape != EPSShape::Block) continue;
			const PSFixups::FObb& B = Boxes[J];
			if (FVector::Dist(A.C, B.C) > A.E.Size() + B.E.Size()) continue;
			for (int32 Ka = 0; Ka < 3; Ka++)
				for (int32 Kb = 0; Kb < 3; Kb++)
				{
					if (FMath::Abs(FVector::DotProduct(A.Ax[Ka], B.Ax[Kb])) < kParallelDot) continue;
					for (const double Sa : { -1.0, 1.0 })
					{
						const FVector Nrm = A.Ax[Ka] * Sa; // outward normal of the face of A
						const double Sb = FVector::DotProduct(Nrm, B.Ax[Kb]) > 0.0 ? 1.0 : -1.0; // the face of B that looks the same way
						const double DA = FVector::DotProduct(Nrm, A.C) + A.E[Ka];
						const double DB = FVector::DotProduct(Nrm, B.C) + Sb * FVector::DotProduct(Nrm, B.Ax[Kb]) * B.E[Kb];
						if (FMath::Abs(DA - DB) > kCoplanarStud) continue;
						bool bOverlap = true; // the two rectangles overlap along both in-plane axes of A
						for (int32 U = 0; U < 3 && bOverlap; U++)
						{
							if (U == Ka) continue;
							const double CA = FVector::DotProduct(A.Ax[U], A.C), HA = A.E[U];
							double HB = 0.0;
							for (int32 K = 0; K < 3; K++) if (K != Kb) HB += B.E[K] * FMath::Abs(FVector::DotProduct(B.Ax[K], A.Ax[U]));
							const double CB = FVector::DotProduct(A.Ax[U], B.C);
							if (FMath::Abs(CA - CB) >= HA + HB - 1e-4) bOverlap = false;
						}
						if (!bOverlap) continue;
						N++;
						if (Example.IsEmpty()) Example = FString::Printf(TEXT("%s ~ %s plane offset %.4f vs %.4f"), *Label(Out, F), *Label(Out, J), DA, DB);
					}
				}
		}
		return N;
	}

	// Eight corners of a box. No tuning.
	void Corners(const PSFixups::FObb& B, FVector (&Out)[8])
	{
		for (int32 I = 0; I < 8; I++)
			Out[I] = B.C + B.Ax[0] * ((I & 1) ? B.E[0] : -B.E[0]) + B.Ax[1] * ((I & 2) ? B.E[1] : -B.E[1]) + B.Ax[2] * ((I & 4) ? B.E[2] : -B.E[2]);
	}

	// The checks 1-6 of the file header for one case; returns the number of added parts. Manually changeable: the constants at the top.
	int32 CheckCase(FAutomationTestBase& T, const FString& Tag, const FCase& C, bool bVerbose, bool bGrid)
	{
		const FPSSceneDef& Def = PSWell::GetSceneDef();
		const FPSParams P = MakeCaseParams(C);
		const FPSSceneOutput Plain = Def.Build(P);
		FPSSceneOutput Out = Plain;
		TArray<PSFixups::FHangingEnd> Before;
		PSFixups::FindHangingEnds(Out, Before);
		PSFixups::FReport Rep;
		const int32 Added = PSFixups::Apply(Out, &Rep);
		const int32 N0 = Plain.Prims.Num();

		// 1. the detector sees itself
		T.TestTrue(*FString::Printf(TEXT("%s hanging Hoist ends found > 0 (%d)"), *Tag, Rep.FoundHoist), Rep.FoundHoist > 0);
		T.TestTrue(*FString::Printf(TEXT("%s hanging Walkway ends found > 0 (%d)"), *Tag, Rep.FoundWalkway), Rep.FoundWalkway > 0);
		// A plank foot that happens to rest within 0.01 of a joist needs no plate: the grid sets give exactly kTotalCount, the off-grid ones at least the Hoist parts and the 2 ties.
		if (bGrid) T.TestEqual(*(Tag + TEXT(" parts added = PSFixups::kTotalCount")), Added, PSFixups::kTotalCount);
		else T.TestTrue(*FString::Printf(TEXT("%s parts added %d >= Hoist + ties"), *Tag, Added), Added >= PSFixups::kHoistCount + PSFixups::kTieCount && Added <= PSFixups::kTotalCount);
		T.TestEqual(*(Tag + TEXT(" unsupported hanging ends")), Rep.Unsupported, 0);
		T.TestEqual(*(Tag + TEXT(" primitives = generator + added")), Out.Prims.Num(), N0 + Added);
		int32 NBar = 0, NCleat = 0, NTie = 0, NFoot = 0;
		for (const PSFixups::FItem& It : Rep.Items) { NBar += It.Kind == PSFixups::EKind::HoistBar; NCleat += It.Kind == PSFixups::EKind::HoistCleat; NTie += It.Kind == PSFixups::EKind::WalkwayTie; NFoot += It.Kind == PSFixups::EKind::WalkwayFoot; }
		T.TestEqual(*(Tag + TEXT(" Hoist parts (bars + plates)")), NBar + NCleat, PSFixups::kHoistCount);
		if (bGrid) T.TestEqual(*(Tag + TEXT(" Walkway ties + foot plates")), NTie + NFoot, PSFixups::kWalkwayCount);
		T.TestEqual(*(Tag + TEXT(" Walkway ties")), NTie, PSFixups::kTieCount);
		if (bVerbose)
		{
			for (const PSFixups::FHangingEnd& E : Before)
				T.AddInfo(FString::Printf(TEXT("%s   hanging end of %s %s at (%.3f %.3f %.3f), nearest part %s %.3f stud"), *Tag, *Label(Plain, E.Prim), E.bUpper ? TEXT("top") : TEXT("foot"), E.Point.X, E.Point.Y, E.Point.Z, E.Nearest == INDEX_NONE ? TEXT("-") : *Label(Plain, E.Nearest), E.Gap));
			for (const PSFixups::FItem& It : Rep.Items)
			{
				const FPSPrimitive& F = Out.Prims[It.Fixup];
				const FPSCFrame Cf = FPSCFrame::FromArray(F.Cf);
				T.AddInfo(FString::Printf(TEXT("%s   %s #%d: size (%.3f %.3f %.3f) at (%.3f %.3f %.3f), supports the end of %s, rests on %s, gap before %.3f"), *Tag, KindName(It.Kind), It.Fixup,
					F.Size.X, F.Size.Y, F.Size.Z, Cf.P.X, Cf.P.Y, Cf.P.Z, *Label(Out, It.Owner), *Label(Out, It.Support), It.GapBefore));
			}
		}

		// 2. the generator parts are untouched
		int32 Changed = 0;
		for (int32 I = 0; I < N0; I++)
			if (Out.Prims[I].Cf != Plain.Prims[I].Cf || Out.Prims[I].Size != Plain.Prims[I].Size || Out.Prims[I].Group != Plain.Prims[I].Group) Changed++;
		T.TestEqual(*(Tag + TEXT(" generator primitives changed by Apply")), Changed, 0);
		T.TestTrue(*(Tag + TEXT(" Apply twice adds nothing")), PSFixups::Apply(Out) == 0);

		// boxes of everything
		TArray<PSFixups::FObb> Boxes;
		Boxes.SetNum(Out.Prims.Num());
		for (int32 I = 0; I < Out.Prims.Num(); I++)
			if (Out.Prims[I].Shape == EPSShape::Block || Out.Prims[I].Shape == EPSShape::Cylinder) Boxes[I] = PSFixups::ObbOf(Out.Prims[I]);
		auto IsBox = [&](int32 I) { return Out.Prims[I].Shape == EPSShape::Block || Out.Prims[I].Shape == EPSShape::Cylinder; };

		// 3. touch: the end point, the beam, a part it rests on (all parts are searched, not only the recorded support)
		int32 BadEnd = 0, BadOwner = 0, BadRest = 0, BadSupport = 0;
		for (const PSFixups::FItem& It : Rep.Items)
		{
			const PSFixups::FObb& F = Boxes[It.Fixup];
			if (PSFixups::PointGap(F, It.End) > kTouchStud) BadEnd++;
			if (PSFixups::ObbGap(F, Boxes[It.Owner]) > kTouchStud) BadOwner++;
			if (!IsBox(It.Support) || PSFixups::IsFixup(Out.Prims[It.Support]) || PSFixups::ObbGap(F, Boxes[It.Support]) > kTouchStud) BadSupport++;
			const FString& SupportGroup = Out.Prims[It.Support].Group;
			if (It.Kind == PSFixups::EKind::WalkwayTie ? SupportGroup != TEXT("Walls") : (It.Kind != PSFixups::EKind::WalkwayFoot && SupportGroup != Out.Prims[It.Owner].Group)) BadSupport++;
			bool bRests = false;
			for (int32 J = 0; J < N0 && !bRests; J++)
				if (J != It.Owner && IsBox(J) && PSFixups::ObbGap(F, Boxes[J]) <= kTouchStud) bRests = true;
			if (!bRests) BadRest++;
		}
		T.TestEqual(*(Tag + TEXT(" added parts whose end point is farther than 0.01 stud")), BadEnd, 0);
		T.TestEqual(*(Tag + TEXT(" added parts not touching their beam")), BadOwner, 0);
		T.TestEqual(*(Tag + TEXT(" added parts whose recorded support is not touched / not a wall or post")), BadSupport, 0);
		T.TestEqual(*(Tag + TEXT(" added parts touching nothing but their beam")), BadRest, 0);
		TArray<PSFixups::FHangingEnd> After;
		PSFixups::FindHangingEnds(Out, After);
		T.TestEqual(*(Tag + TEXT(" hanging ends left after Apply")), After.Num(), 0);

		// 4. z-fighting, 5. overlaps
		int32 Coplanar = 0, Deep = 0;
		double MaxEmbed = 0.0;
		FString CoExample, DeepExample;
		for (const PSFixups::FItem& It : Rep.Items)
		{
			if (Out.Prims[It.Fixup].Shape == EPSShape::Block) Coplanar += CountCoplanar(Out, Boxes, It.Fixup, CoExample);
			for (int32 J = 0; J < Out.Prims.Num(); J++)
			{
				if (J == It.Fixup || !IsBox(J)) continue;
				const double Pen = PSFixups::ObbPenetration(Boxes[It.Fixup], Boxes[J]);
				if (Pen <= 0.0) continue;
				const bool bRelated = J == It.Owner || J == It.Support || PSFixups::IsFixup(Out.Prims[J]) || (It.Kind != PSFixups::EKind::HoistBar && It.Kind != PSFixups::EKind::HoistCleat && Out.Prims[J].Group == TEXT("Walls"));
				if (bRelated) MaxEmbed = FMath::Max(MaxEmbed, Pen);
				if (Pen > (bRelated ? kMaxEmbedStud : kStrayStud))
				{
					Deep++;
					if (DeepExample.IsEmpty()) DeepExample = FString::Printf(TEXT("%s ~ %s penetration %.3f"), *Label(Out, It.Fixup), *Label(Out, J), Pen);
				}
			}
		}
		T.TestEqual(*FString::Printf(TEXT("%s coplanar faces of added parts (%s)"), *Tag, *CoExample), Coplanar, 0);
		T.TestEqual(*FString::Printf(TEXT("%s too deep overlaps of added parts (%s)"), *Tag, *DeepExample), Deep, 0);

		// 6. the centre and the gate lanes are free; headroom above the walkway
		const double Rwo = P.FindRef(TEXT("W")) * 0.5 + kRimWidth;
		int32 InCentre = 0, InLane = 0, Low = 0;
		for (const PSFixups::FItem& It : Rep.Items)
		{
			FVector Cn[8];
			Corners(Boxes[It.Fixup], Cn);
			for (const FVector& V : Cn)
			{
				if (V.Y >= kWalkLevelStud) continue;
				const double R = FMath::Sqrt(V.X * V.X + V.Z * V.Z), Ang = FMath::Atan2(V.Z, V.X);
				if (R < Rwo) InCentre++;
				for (const double Gd : PSWell::GateDeg)
				{
					const double Dg = FMath::UnwindRadians(Ang - FMath::DegreesToRadians(Gd));
					if (FMath::Cos(Dg) > 0.0 && FMath::Abs(R * FMath::Sin(Dg)) < kLaneHalfWidth && R > Rwo) InLane++;
				}
			}
			if (It.Kind != PSFixups::EKind::WalkwayTie) continue;
			for (int32 J = 0; J < N0; J++)
			{
				const FPSPrimitive& Pl = Out.Prims[J];
				if (Pl.Group != TEXT("Walkway") || Pl.Shape != EPSShape::Block) continue;
				PSFixups::FObb Passage = Boxes[J]; // the plank and kHeadroomStud above it (a plank is level: its local Y is up)
				if (Passage.Ax[1].Y < kParallelDot || Passage.E[1] > 0.5 || Passage.E[0] < 2.0) continue;
				Passage.C += Passage.Ax[1] * (kHeadroomStud * 0.5);
				Passage.E[1] += kHeadroomStud * 0.5;
				if (PSFixups::ObbGap(Boxes[It.Fixup], Passage) <= 0.0) { Low++; break; }
			}
		}
		T.TestEqual(*(Tag + TEXT(" corners of added parts inside the well rim")), InCentre, 0);
		T.TestEqual(*(Tag + TEXT(" corners of added parts inside a gate lane")), InLane, 0);
		T.TestEqual(*(Tag + TEXT(" ties lower than 5 studs over a walkway plank")), Low, 0);

		// layers: PSLayers must not move the added parts (their faces are far from other tops)
		const TArray<FTransform> Final = PSLayers::ToUETransforms(Out);
		int32 Moved = 0;
		for (const PSFixups::FItem& It : Rep.Items)
			if (!Final[It.Fixup].Equals(PSConvert::ToUETransform(Out.Prims[It.Fixup]), 1e-3)) Moved++;
		T.TestEqual(*(Tag + TEXT(" added parts moved by the PSLayers lift")), Moved, 0);

		T.AddInfo(FString::Printf(TEXT("%s generator %d parts + %d added (%d bars, %d plates, %d ties); found: Hoist %d, Walkway %d ends; max embed into owner/support %.3f stud; coplanar %d, deep %d, centre %d, lane %d, low %d"),
			*Tag, N0, Added, NBar, NCleat, NTie, Rep.FoundHoist, Rep.FoundWalkway, MaxEmbed, Coplanar, Deep, InCentre, InLane, Low));
		return Added;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPSFixupsTest, "ParametricScenes.Fixups", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Runs CheckCase on every parameter set, then the actor part (instance counts, drawn transforms, bAddFixups on / off / on). Changeable: MakeCases, the constants at the top.
bool FPSFixupsTest::RunTest(const FString& Parameters)
{
	const TArray<FCase> Cases = MakeCases();
	int32 NCase = 0;
	for (const FCase& C : Cases)
		CheckCase(*this, FString::Printf(TEXT("[H%g D%g W%g]"), C.H, C.D, C.W), C, /*bVerbose=*/NCase == 13, /*bGrid=*/NCase < 27), NCase++; // the 14th set of the grid is D120 H44 W22 (the defaults)

	// ---- the actor
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false, TEXT("PSFixupsTestWorld"));
	if (!World) { AddError(TEXT("cannot create the test world")); return false; }
	FWorldContext& Ctx = GEngine->CreateNewWorldContext(EWorldType::EditorPreview);
	Ctx.SetCurrentWorld(World);
	FActorSpawnParameters SP;
	SP.bDeferConstruction = true;
	APSSceneActor* Actor = World->SpawnActor<APSSceneActor>(APSSceneActor::StaticClass(), FTransform::Identity, SP);
	if (!Actor) { AddError(TEXT("cannot spawn APSSceneActor")); GEngine->DestroyWorldContext(World); World->DestroyWorld(false); return false; }
	Actor->bAutoRebuild = false;
	Actor->FinishSpawning(FTransform::Identity);
	TestTrue(TEXT("bAddFixups is on by default"), Actor->bAddFixups);
	Actor->bReplacePatches = false; // this test counts the generator + fixups only (the patches have their own test, ParametricScenes.Patches)

	const FPSSceneDef& Def = PSWell::GetSceneDef();
	for (const FCase& C : { FCase{ 44.0, 120.0, 22.0 }, FCase{ 64.0, 180.0, 36.0 } })
	{
		const FString Tag = FString::Printf(TEXT("[actor H%g D%g W%g]"), C.H, C.D, C.W);
		const FPSParams P = MakeCaseParams(C);
		const FPSSceneOutput Plain = Def.Build(P);
		PSFixups::FReport Rep;
		const FPSSceneOutput Full = PSFixups::BuildScene(Def, P, true, &Rep);
		const int32 N0 = Plain.Prims.Num();

		Actor->bAddFixups = true;
		Actor->Rebuild(P);
		TestEqual(*(Tag + TEXT(" instances = generator + fixups")), Actor->GetInstanceCount(), N0 + PSFixups::kTotalCount);
		TestEqual(*(Tag + TEXT(" LastPartCount")), Actor->LastPartCount, N0 + PSFixups::kTotalCount);
		TestEqual(*(Tag + TEXT(" LastFixupCount")), Actor->LastFixupCount, PSFixups::kTotalCount);

		// the drawn transform of every added part = PSLayers (the function Bake uses too)
		const TArray<FTransform> Final = PSLayers::ToUETransforms(Full);
		TMap<FString, int32> Seen;
		int32 Compared = 0, Differ = 0;
		for (int32 I = 0; I < Full.Prims.Num(); I++)
		{
			const FString Name = APSSceneActor::BucketName(Full.Prims[I], Actor->ShadowMinSize);
			const int32 Index = Seen.FindOrAdd(Name)++;
			if (I < N0) continue;
			FTransform Got = FTransform::Identity;
			const TObjectPtr<UInstancedStaticMeshComponent>* B = Actor->GetBuckets().Find(Name);
			if (!B || !*B || !(*B)->GetInstanceTransform(Index, Got, /*bWorldSpace=*/true)) { Differ++; continue; }
			Compared++;
			if (!Got.Equals(Final[I], 1e-3)) Differ++;
		}
		TestEqual(*(Tag + TEXT(" added parts compared with the ISM instances")), Compared, PSFixups::kTotalCount);
		TestEqual(*(Tag + TEXT(" added parts drawn differently from PSLayers")), Differ, 0);

		// off = the Roblox scene exactly
		Actor->bAddFixups = false;
		Actor->Rebuild(P);
		TestEqual(*(Tag + TEXT(" bAddFixups off: instances = generator parts")), Actor->GetInstanceCount(), N0);
		TestEqual(*(Tag + TEXT(" bAddFixups off: LastFixupCount")), Actor->LastFixupCount, 0);
		TMap<FString, int32> Want;
		for (const FPSPrimitive& Pr : Plain.Prims) Want.FindOrAdd(APSSceneActor::BucketName(Pr, Actor->ShadowMinSize))++;
		int32 BucketBad = 0;
		for (const TPair<FString, int32>& KV : Want)
		{
			const TObjectPtr<UInstancedStaticMeshComponent>* B = Actor->GetBuckets().Find(KV.Key);
			if (!B || !*B || (*B)->GetInstanceCount() != KV.Value) BucketBad++;
		}
		TestEqual(*(Tag + TEXT(" bAddFixups off: buckets differing from the Roblox scene")), BucketBad, 0);
		TestEqual(*(Tag + TEXT(" bAddFixups off: bucket count")), Actor->GetBuckets().Num(), Want.Num());

		// on again (in-place update path)
		Actor->bAddFixups = true;
		Actor->Rebuild(P);
		TestEqual(*(Tag + TEXT(" bAddFixups back on: instances")), Actor->GetInstanceCount(), N0 + PSFixups::kTotalCount);
		TestEqual(*(Tag + TEXT(" bAddFixups back on: LastFixupCount")), Actor->LastFixupCount, PSFixups::kTotalCount);
		AddInfo(FString::Printf(TEXT("%s generator %d + %d fixups = %d instances in %d buckets; Rebuild %.2f ms"), *Tag, N0, Actor->LastFixupCount, Actor->GetInstanceCount(), Actor->GetBuckets().Num(), Actor->LastRebuildMs));
	}

	Actor->Destroy();
	GEngine->DestroyWorldContext(World);
	World->DestroyWorld(false);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
