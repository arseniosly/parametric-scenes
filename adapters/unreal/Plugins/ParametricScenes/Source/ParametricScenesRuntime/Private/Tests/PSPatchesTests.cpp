// Test ParametricScenes.Patches: the forest-floor patches of Adapter/PSPatches.h (docs/ue-port/spec.md section 14), on 5 parameter sets (defaults, the 2 extremes, 2 mixed).
// Roblox space (studs). For every set:
//   1. counts: every generator patch is removed (none left), rocks and tufts are added, total = generator - removed + added (+ fixups), the extra parts stay within kMaxExtra;
//   2. the generator parts are untouched and in order (the scene with patches minus the patches equals the scene without them), the run is deterministic (twice the same);
//   3. no NaN / zero scale in the final transforms (PSLayers, as ISM and Bake draw them);
//   4. nothing floats: the bottom centre of every rock / tuft is inside a floor slab, and its top is above the floor;
//   5. no cuts: the box of every rock / tuft enters no other part of the scene (floor slabs excepted) and no other rock / tuft by more than kCutTol;
//   6. no mirror puddles on wet rocks: no face of a placed rock (its mesh scaled by the part size) is flatter than the puddle threshold of M_PS_Base (world normal Z < 0.78);
//   7. the meshes fill the unit box (-50..50) and stay inside it, and so do the mesh assets SM_PS_Rock / Rock2 / Tuft;
//   8. independent of Apply (no SAT, no Roblox boxes): in UE space, with the final PSLayers transforms and the rock / tuft mesh vertices, every bottom vertex has a
//      floor slab top straight under it (vertical ray) and no vertex is inside the mesh box of another drawn part (generator templates by their mesh asset bounds);
//   9. the puddle promise over the whole proportion range: both rock meshes at the 4 corners of kRockDepthMin..Max x kRockHeightMin..Max.
// Then the actor: bReplacePatches is on by default, LastPatchesRemoved / LastPatchPartCount match the report, false draws the generator patches (instances = generator + fixups),
// true again restores the rocks and tufts. Everything is logged.
#include "Misc/AutomationTest.h"

#include "Adapter/PSConvert.h"
#include "Adapter/PSFixups.h"
#include "Adapter/PSLayers.h"
#include "Adapter/PSPatches.h"
#include "Adapter/PSSceneActor.h"
#include "Adapter/PSSceneActorChecks.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Scenes/PSWellSanctuary.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	// A rock / tuft may touch another part (box penetration up to this, studs) without counting as a cut. Manually changeable.
	constexpr double kCutTol = 0.002;
	// Most extra instances the replacement may add over the removed patches (budget). Manually changeable.
	constexpr int32 kMaxExtra = 600;
	// Puddle threshold of M_PS_Base (PSWeatherAssets kUpFacingFrom). Change together.
	constexpr double kPuddleNormalZ = 0.78;
	// Floor slab rule of PSPatches (top within Ht +- 0.75, horizontal, both sides >= 2). Same numbers as PSPatches.cpp.
	constexpr double kFloorBand = 0.75, kFloorMinSide = 2.0;

	// Box of a part for the cut test (ball = its bounding box; templates other than the unit rocks / tufts have none). Nothing to tune.
	bool BoxOf(const FPSPrimitive& P, PSFixups::FObb& Out)
	{
		if (P.Shape == EPSShape::Template && !PSConvert::IsUnitTemplate(P.Template)) return false;
		if (P.Shape == EPSShape::Block || P.Shape == EPSShape::Cylinder) { Out = PSFixups::ObbOf(P); return true; }
		const FPSCFrame Cf = FPSCFrame::FromArray(P.Cf);
		Out.C = Cf.P;
		Out.Ax[0] = Cf.RightVector(); Out.Ax[1] = Cf.UpVector(); Out.Ax[2] = Cf.BackVector();
		Out.E = P.Size * 0.5;
		return true;
	}

	// ---- independent check (8): UE space, what the ISM draws. No PSFixups SAT, no Roblox boxes: final PSLayers transforms, the rock / tuft mesh vertices, and the
	// local bounds of the mesh every other part is drawn with (unit shapes -50..50 cm, the generator templates = bounds of their mesh asset, e.g. the gate arches).
	// A vertex deeper than this inside another part's mesh box counts as a cut (cm; PSLayers may lift a top face by up to 4.2 cm). Manually changeable.
	constexpr double kInsideCm = 1.0;
	// A bottom vertex is supported if a floor slab's top is at most this below it (cm) straight under it. Manually changeable.
	constexpr double kSupportCm = 0.5;

	// "arch-block" -> "ArchBlock" (the mesh naming of APSSceneActor: SM_PS_<PascalCase(template id)>). Nothing to tune.
	FString Pascal(const FString& In)
	{
		FString Out;
		bool bUp = true;
		for (const TCHAR C : In)
		{
			if (!FChar::IsAlnum(C)) { bUp = true; continue; }
			Out.AppendChar(bUp ? FChar::ToUpper(C) : C);
			bUp = false;
		}
		return Out;
	}

	// One drawn part: final transform, local box of its mesh (cm, before scale), world bounding sphere for the cull, floor slab or not, mesh index of a rock / tuft.
	struct FDrawn { FTransform X; FBox Local; FVector C; double R = 0.0; bool bFloor = false; int32 Mesh = -1; };

	// How deep (world cm, smallest over the 3 axes) point V is inside the local box of D; <= 0 = outside. Nothing to tune.
	double DepthInside(const FDrawn& D, const FVector& V)
	{
		const FVector L = D.X.InverseTransformPosition(V), S = D.X.GetScale3D().GetAbs();
		double Depth = TNumericLimits<double>::Max();
		for (int32 A = 0; A < 3; A++) Depth = FMath::Min(Depth, FMath::Min(L[A] - D.Local.Min[A], D.Local.Max[A] - L[A]) * S[A]);
		return Depth;
	}

	// Check 8 on one scene: every bottom vertex of every rock / tuft has a floor slab top right under it (vertical ray: inside the slab footprint, top at most
	// kSupportCm below), and no vertex of a rock / tuft is deeper than kInsideCm inside the mesh box of any other drawn part except the floor slabs (other rocks /
	// tufts and the generator templates included). Manually changeable: kInsideCm, kSupportCm.
	void CheckDrawn(FAutomationTestBase& T, const FString& Tag, const FPSSceneOutput& Out, double Ht)
	{
		const TArray<FTransform> Xf = PSLayers::ToUETransforms(Out);
		PSPatches::FLowPolyMesh Meshes[3];
		PSPatches::MakeRockMesh(0, Meshes[0]);
		PSPatches::MakeRockMesh(1, Meshes[1]);
		PSPatches::MakeTuftMesh(Meshes[2]);
		const FBox Unit(FVector(-50.0), FVector(50.0));
		TMap<FString, FBox> TemplateBox;
		TArray<FDrawn> All;
		int32 Unknown = 0;
		const double HtCm = Ht * PSConvert::K, BandCm = kFloorBand * PSConvert::K + 5.0, MinSideCm = kFloorMinSide * PSConvert::K;
		for (int32 I = 0; I < Out.Prims.Num(); I++)
		{
			const FPSPrimitive& Pr = Out.Prims[I];
			FDrawn D;
			D.X = Xf[I];
			D.Local = Unit;
			if (Pr.Shape == EPSShape::Template && !PSConvert::IsUnitTemplate(Pr.Template))
			{
				if (const FBox* B = TemplateBox.Find(Pr.Template)) D.Local = *B;
				else
				{
					const UStaticMesh* M = LoadObject<UStaticMesh>(nullptr, *APSSceneActor::MeshPath(TEXT("SM_PS_") + Pascal(Pr.Template)));
					if (!M) { Unknown++; continue; }
					D.Local = TemplateBox.Add(Pr.Template, M->GetBoundingBox());
				}
			}
			if (Pr.Name.StartsWith(PSPatches::kRockName)) D.Mesh = Pr.Template == PSPatches::kRockTemplates[1] ? 1 : 0;
			else if (Pr.Name.StartsWith(PSPatches::kTuftName)) D.Mesh = 2;
			const FVector S = D.X.GetScale3D().GetAbs();
			D.C = D.X.TransformPosition(D.Local.GetCenter());
			D.R = (D.Local.GetExtent() * S).Size();
			if (Pr.Shape == EPSShape::Block && D.X.GetRotation().GetUpVector().Z > 0.999)
			{
				const double Top = D.C.Z + D.Local.GetExtent().Z * S.Z;
				D.bFloor = FMath::Abs(Top - HtCm) <= BandCm && D.Local.GetSize().X * S.X >= MinSideCm && D.Local.GetSize().Y * S.Y >= MinSideCm;
			}
			All.Add(D);
		}
		T.TestEqual(*(Tag + TEXT(" [UE] generator templates without a mesh asset (run make_assets)")), Unknown, 0);

		int32 Unsupported = 0, Inside = 0, Checked = 0;
		double Deepest = 0.0;
		FString Ex;
		for (int32 I = 0; I < All.Num(); I++)
		{
			const FDrawn& A = All[I];
			if (A.Mesh < 0) continue;
			Checked++;
			TArray<int32> Near;
			for (int32 J = 0; J < All.Num(); J++) if (J != I && FVector::Dist(All[J].C, A.C) <= All[J].R + A.R) Near.Add(J);
			for (const FVector& Lv : Meshes[A.Mesh].V)
			{
				const FVector V = A.X.TransformPosition(Lv);
				if (Lv.Z <= -49.99) // bottom vertex: vertical ray down to a floor slab top
				{
					bool bSup = false;
					for (const int32 J : Near)
					{
						const FDrawn& F = All[J];
						if (!F.bFloor) continue;
						const FVector L = F.X.InverseTransformPosition(V);
						const double Top = F.C.Z + F.Local.GetExtent().Z * F.X.GetScale3D().Z;
						if (L.X >= F.Local.Min.X && L.X <= F.Local.Max.X && L.Y >= F.Local.Min.Y && L.Y <= F.Local.Max.Y && Top >= V.Z - kSupportCm) { bSup = true; break; }
					}
					if (!bSup) { Unsupported++; if (Ex.Len() < 300) Ex += FString::Printf(TEXT(" float(%.0f %.0f %.0f)"), V.X, V.Y, V.Z); }
				}
				for (const int32 J : Near)
				{
					if (All[J].bFloor) continue;
					const double Dp = DepthInside(All[J], V);
					Deepest = FMath::Max(Deepest, Dp);
					if (Dp > kInsideCm) { Inside++; if (Ex.Len() < 300) Ex += FString::Printf(TEXT(" in(%.0f %.0f %.0f by %.1f cm)"), V.X, V.Y, V.Z, Dp); }
				}
			}
		}
		T.TestTrue(*(Tag + TEXT(" [UE] rocks / tufts checked")), Checked > 0);
		T.TestEqual(*(Tag + TEXT(" [UE] bottom vertices with no floor right under them")), Unsupported, 0);
		T.TestEqual(*(Tag + TEXT(" [UE] rock / tuft vertices inside other parts")), Inside, 0);
		T.AddInfo(FString::Printf(TEXT("%s [UE] %d rocks / tufts, %d template meshes; deepest vertex inside another part %.2f cm;%s"), *Tag, Checked, TemplateBox.Num(), Deepest, *Ex));
	}

	// Parameter set, constrained. Nothing to tune.
	FPSParams Params(double H, double D, double W)
	{
		const FPSSceneDef& Def = PSWell::GetSceneDef();
		FPSParams P = PSTest::MakeParams(H, D, W);
		if (Def.Constrain) Def.Constrain(P);
		return P;
	}

	// Checks 1..6 on one parameter set. Manually changeable: the constants above.
	void CheckCase(FAutomationTestBase& T, double H, double D, double W)
	{
		const FString Tag = FString::Printf(TEXT("[H%g D%g W%g]"), H, D, W);
		const FPSSceneDef& Def = PSWell::GetSceneDef();
		const FPSParams P = Params(H, D, W);
		const FPSSceneOutput Plain = PSFixups::BuildScene(Def, P, true);
		PSPatches::FReport Rep, Rep2;
		const FPSSceneOutput Out = PSFixups::BuildScene(Def, P, true, nullptr, true, &Rep);
		const FPSSceneOutput Out2 = PSFixups::BuildScene(Def, P, true, nullptr, true, &Rep2);

		// 1. counts
		int32 GenPatches = 0, Left = 0, Rocks = 0, Tufts = 0;
		for (const FPSPrimitive& Pr : Plain.Prims) GenPatches += PSPatches::IsGeneratorPatch(Pr) ? 1 : 0;
		for (const FPSPrimitive& Pr : Out.Prims)
		{
			Left += PSPatches::IsGeneratorPatch(Pr) ? 1 : 0;
			Rocks += Pr.Name.StartsWith(PSPatches::kRockName) ? 1 : 0;
			Tufts += Pr.Name.StartsWith(PSPatches::kTuftName) ? 1 : 0;
		}
		T.TestTrue(*(Tag + TEXT(" the generator has patches")), GenPatches > 0);
		T.TestEqual(*(Tag + TEXT(" all patches removed")), Rep.Removed, GenPatches);
		T.TestEqual(*(Tag + TEXT(" no patch left")), Left, 0);
		T.TestTrue(*(Tag + TEXT(" rocks and tufts added")), Rocks > 0 && Tufts > 0 && Rocks == Rep.Rocks && Tufts == Rep.Tufts);
		T.TestEqual(*(Tag + TEXT(" total = plain - removed + added")), Out.Prims.Num(), Plain.Prims.Num() - Rep.Removed + Rep.Added);
		T.TestTrue(*FString::Printf(TEXT("%s extra parts %d <= %d"), *Tag, Rep.Added - Rep.Removed, kMaxExtra), Rep.Added - Rep.Removed <= kMaxExtra);

		// 2. generator parts untouched, deterministic
		{
			int32 J = 0, Diff = 0;
			for (const FPSPrimitive& Pr : Plain.Prims)
			{
				if (PSPatches::IsGeneratorPatch(Pr)) continue;
				while (J < Out.Prims.Num() && PSPatches::IsPatchPart(Out.Prims[J])) J++;
				if (J >= Out.Prims.Num() || Out.Prims[J].Cf != Pr.Cf || Out.Prims[J].Size != Pr.Size || Out.Prims[J].Name != Pr.Name) Diff++;
				J++;
			}
			T.TestEqual(*(Tag + TEXT(" other parts unchanged and in order")), Diff, 0);
			bool bSame = Out.Prims.Num() == Out2.Prims.Num();
			for (int32 I = 0; bSame && I < Out.Prims.Num(); I++) bSame = Out.Prims[I].Cf == Out2.Prims[I].Cf && Out.Prims[I].Size == Out2.Prims[I].Size && Out.Prims[I].Color == Out2.Prims[I].Color;
			T.TestTrue(*(Tag + TEXT(" deterministic")), bSame);
		}

		// 3. final transforms
		{
			const TArray<FTransform> Xf = PSLayers::ToUETransforms(Out);
			int32 Bad = 0;
			for (int32 I = 0; I < Out.Prims.Num(); I++)
			{
				if (!PSPatches::IsPatchPart(Out.Prims[I])) continue;
				const FTransform& X = Xf[I];
				if (X.ContainsNaN() || X.GetScale3D().GetMin() <= 0.0 || !X.GetRotation().IsNormalized()) Bad++;
			}
			T.TestEqual(*(Tag + TEXT(" NaN / zero scale in the rock / tuft transforms")), Bad, 0);
		}

		// 4 / 5. floor and cuts
		const double Ht = [&]() { for (const FPSPrimitive& Pr : Plain.Prims) if (PSPatches::IsGeneratorPatch(Pr)) return FPSCFrame::FromArray(Pr.Cf).P.Y + Pr.Size.Y * 0.5 - 0.62; return 0.0; }();
		TArray<PSFixups::FObb> Floor, Others, Parts;
		for (const FPSPrimitive& Pr : Out.Prims)
		{
			PSFixups::FObb B;
			if (!BoxOf(Pr, B)) continue;
			if (PSPatches::IsPatchPart(Pr)) { Parts.Add(B); continue; }
			const bool bFloor = Pr.Shape == EPSShape::Block && B.Ax[1].Y > 0.999 && FMath::Abs(B.C.Y + B.E.Y - Ht) <= kFloorBand && B.E.X * 2.0 >= kFloorMinSide && B.E.Z * 2.0 >= kFloorMinSide;
			(bFloor ? Floor : Others).Add(B);
		}
		int32 Floating = 0, Cuts = 0, SelfCuts = 0;
		FString Examples;
		for (int32 I = 0; I < Parts.Num(); I++)
		{
			const PSFixups::FObb& A = Parts[I];
			const FVector Bottom = A.C - FVector(0.0, A.E.Y, 0.0), Top = A.C + FVector(0.0, A.E.Y, 0.0);
			bool bSeated = false;
			for (const PSFixups::FObb& F : Floor)
				if (PSFixups::PointGap(F, Bottom) <= 0.0 && Top.Y > F.C.Y + F.E.Y) { bSeated = true; break; }
			if (!bSeated) { Floating++; if (Examples.Len() < 300) Examples += FString::Printf(TEXT(" float(%.1f %.1f %.1f)"), A.C.X, A.C.Y, A.C.Z); }
			for (const PSFixups::FObb& O : Others)
			{
				if (FVector::Dist(O.C, A.C) > O.E.Size() + A.E.Size()) continue;
				const double Pen = PSFixups::ObbPenetration(A, O);
				if (Pen > kCutTol) { Cuts++; if (Examples.Len() < 300) Examples += FString::Printf(TEXT(" cut(%.1f %.1f %.1f by %.3f)"), A.C.X, A.C.Y, A.C.Z, Pen); }
			}
			for (int32 J = I + 1; J < Parts.Num(); J++)
				if (FVector::Dist(Parts[J].C, A.C) <= Parts[J].E.Size() + A.E.Size() && PSFixups::ObbPenetration(A, Parts[J]) > kCutTol) SelfCuts++;
		}
		T.TestEqual(*(Tag + TEXT(" floating rocks / tufts")), Floating, 0);
		T.TestEqual(*(Tag + TEXT(" rocks / tufts cutting scene parts")), Cuts, 0);
		T.TestEqual(*(Tag + TEXT(" rocks / tufts cutting each other")), SelfCuts, 0);

		// 6. puddles: face normals of the placed rocks
		int32 Flat = 0;
		double WorstZ = 0.0;
		PSPatches::FLowPolyMesh Meshes[2];
		PSPatches::MakeRockMesh(0, Meshes[0]);
		PSPatches::MakeRockMesh(1, Meshes[1]);
		for (const FPSPrimitive& Pr : Out.Prims)
		{
			if (!Pr.Name.StartsWith(PSPatches::kRockName)) continue;
			const PSPatches::FLowPolyMesh& M = Meshes[Pr.Template == PSPatches::kRockTemplates[1] ? 1 : 0];
			const FVector S(Pr.Size.Z, Pr.Size.X, Pr.Size.Y); // mesh X / Y / Z = Roblox Z / X / Y (PSConvert block scale)
			for (const FIntVector& Tr : M.T)
			{
				const FVector A = M.V[Tr.X] * S, B = M.V[Tr.Y] * S, C = M.V[Tr.Z] * S;
				FVector N = FVector::CrossProduct(B - A, C - A).GetSafeNormal();
				if (FVector::DotProduct(N, (A + B + C) / 3.0) < 0.0) N = -N; // outward (the rock is star-shaped around its centre)
				WorstZ = FMath::Max(WorstZ, N.Z);
				if (N.Z >= kPuddleNormalZ) Flat++;
			}
		}
		T.TestEqual(*FString::Printf(TEXT("%s rock faces flatter than the puddle threshold (worst normal Z %.3f)"), *Tag, WorstZ), Flat, 0);
		T.AddInfo(FString::Printf(TEXT("%s patches %d (earth %d, grass %d) -> rocks %d + tufts %d = %d parts (dropped: no floor %d, overlap %d); worst rock face Z %.3f;%s"),
			*Tag, Rep.Removed, Rep.RemovedEarth, Rep.RemovedGrass, Rep.Rocks, Rep.Tufts, Rep.Added, Rep.DroppedNoFloor, Rep.DroppedOverlap, WorstZ, *Examples));

		// 8. independent check in UE space
		CheckDrawn(T, Tag, Out, Ht);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPSPatchesTest, "ParametricScenes.Patches", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Runs CheckCase on the parameter sets, checks the meshes, then the actor flag. Changeable: the sets below.
bool FPSPatchesTest::RunTest(const FString& Parameters)
{
	for (const FVector& C : { FVector(44, 120, 22), FVector(36, 90, 12), FVector(64, 180, 36), FVector(36, 180, 12), FVector(64, 90, 36) }) CheckCase(*this, C.X, C.Y, C.Z);

	// 7. meshes in the unit box
	{
		PSPatches::FLowPolyMesh M[3];
		PSPatches::MakeRockMesh(0, M[0]);
		PSPatches::MakeRockMesh(1, M[1]);
		PSPatches::MakeTuftMesh(M[2]);
		for (int32 I = 0; I < 3; I++)
		{
			FBox Box(ForceInit);
			for (const FVector& V : M[I].V) Box += V;
			const bool bFill = Box.Max.Equals(FVector(50.0), 0.01) && Box.Min.X >= -50.01 && Box.Min.Y >= -50.01 && Box.Min.Z >= -50.01 && Box.Min.Z <= -49.99;
			TestTrue(*FString::Printf(TEXT("mesh %d fills / stays in the unit box (%s .. %s), %d triangles"), I, *Box.Min.ToString(), *Box.Max.ToString(), M[I].T.Num()), bFill && M[I].T.Num() > 0);
			int32 BadIdx = 0;
			for (const FIntVector& Tr : M[I].T) if (!M[I].V.IsValidIndex(Tr.X) || !M[I].V.IsValidIndex(Tr.Y) || !M[I].V.IsValidIndex(Tr.Z)) BadIdx++;
			TestEqual(*FString::Printf(TEXT("mesh %d indices valid"), I), BadIdx, 0);
		}
		// the mesh assets are what the functions describe (bounds = unit box); a missing asset = make_assets not run
		for (int32 I = 0; I < 3; I++)
		{
			const TCHAR* Name = I < 2 ? PSPatches::kRockMeshes[I] : PSPatches::kTuftMesh;
			const UStaticMesh* Sm = LoadObject<UStaticMesh>(nullptr, *APSSceneActor::MeshPath(Name));
			TestTrue(*FString::Printf(TEXT("asset %s exists and fills the unit box"), Name), Sm && Sm->GetBoundingBox().Min.Equals(FVector(-50.0), 0.01) && Sm->GetBoundingBox().Max.Equals(FVector(50.0), 0.01));
		}
	}

	// 9. puddle threshold over the whole proportion range: both rock meshes at the 4 corners of (depth / width, height / width); the face normal Z is monotonic in
	// each ratio, so the corners are the worst cases
	{
		double Worst = 0.0;
		FString At;
		for (int32 Vr = 0; Vr < 2; Vr++)
		{
			PSPatches::FLowPolyMesh M;
			PSPatches::MakeRockMesh(Vr, M);
			for (const double Dr : { PSPatches::kRockDepthMin, PSPatches::kRockDepthMax })
				for (const double Hr : { PSPatches::kRockHeightMin, PSPatches::kRockHeightMax })
				{
					const FVector S(Dr, 1.0, Hr); // mesh X / Y / Z = depth / width / height
					for (const FIntVector& Tr : M.T)
					{
						const FVector A = M.V[Tr.X] * S, B = M.V[Tr.Y] * S, C = M.V[Tr.Z] * S;
						FVector N = FVector::CrossProduct(B - A, C - A).GetSafeNormal();
						if (FVector::DotProduct(N, (A + B + C) / 3.0) < 0.0) N = -N;
						if (N.Z > Worst) { Worst = N.Z; At = FString::Printf(TEXT("rock %d, D/W %.2f, H/W %.2f"), Vr, Dr, Hr); }
					}
				}
		}
		TestTrue(*FString::Printf(TEXT("rock faces over the proportion range stay steeper than the puddle threshold (worst normal Z %.3f at %s)"), Worst, *At), Worst < kPuddleNormalZ);
	}

	// the actor flag
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false, TEXT("PSPatchesTestWorld"));
	if (!World) { AddError(TEXT("cannot create the test world")); return false; }
	FWorldContext& Ctx = GEngine->CreateNewWorldContext(EWorldType::EditorPreview);
	Ctx.SetCurrentWorld(World);
	FActorSpawnParameters SP;
	SP.bDeferConstruction = true;
	APSSceneActor* Actor = World->SpawnActor<APSSceneActor>(APSSceneActor::StaticClass(), FTransform::Identity, SP);
	if (Actor)
	{
		Actor->bAutoRebuild = false;
		Actor->FinishSpawning(FTransform::Identity);
		TestTrue(TEXT("bReplacePatches is on by default"), Actor->bReplacePatches);
		const FPSSceneDef& Def = PSWell::GetSceneDef();
		const FPSParams P = Params(44, 120, 22);
		PSPatches::FReport Rep;
		const int32 WithPatches = PSFixups::BuildScene(Def, P, true, nullptr, true, &Rep).Prims.Num();
		const int32 Without = PSFixups::BuildScene(Def, P, true).Prims.Num();
		Actor->Rebuild(P);
		TestEqual(TEXT("on: instances"), Actor->GetInstanceCount(), WithPatches);
		TestEqual(TEXT("on: LastPatchesRemoved"), Actor->LastPatchesRemoved, Rep.Removed);
		TestEqual(TEXT("on: LastPatchPartCount"), Actor->LastPatchPartCount, Rep.Added);
		Actor->bReplacePatches = false;
		Actor->Rebuild(P);
		TestEqual(TEXT("off: instances = generator + fixups (the ellipsoids)"), Actor->GetInstanceCount(), Without);
		TestEqual(TEXT("off: no patch parts"), Actor->LastPatchPartCount + Actor->LastPatchesRemoved, 0);
		Actor->bReplacePatches = true;
		Actor->Rebuild(P);
		TestEqual(TEXT("back on: instances"), Actor->GetInstanceCount(), WithPatches);
		AddInfo(FString::Printf(TEXT("actor: %d instances with rocks / tufts, %d with the generator patches"), WithPatches, Without));
	}
	else AddError(TEXT("cannot spawn APSSceneActor"));
	GEngine->DestroyWorldContext(World);
	World->DestroyWorld(false);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
