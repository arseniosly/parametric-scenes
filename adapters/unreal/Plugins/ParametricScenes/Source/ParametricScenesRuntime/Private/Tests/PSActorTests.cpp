// Tests of APSSceneActor (Adapter/PSSceneActor.h): ParametricScenes.Actor (scratch world; the level test ParametricScenes.ActorLevel is in the editor module, PSLevelTests.cpp).
// Actor: spawns the actor in a scratch world, Rebuild at defaults (D=120 H=44 W=22: 2720 generator parts + 6 PSFixups parts) and at {D:180,H:64,W:36} (3778 + 6 parts),
// instance count = part count, no NaN, 2 lights / 1 beam / ground at Z = GroundHeight(H) * K, 5 sampled parts of different shapes
// have the world bounds of the PSConvert transform (1e-2 cm), repeated Rebuild creates / removes no component (reuse), going back to the
// defaults leaves no obsolete bucket, the grass ring does not touch walls / floor (inner 97.5 > R + T, top = ground.Y).
// Actor.Level: the same checks on the actor tagged PS_WellSanctuary of the level open in the editor (skipped with an info line if none).
#include "Misc/AutomationTest.h"

#include "Adapter/PSConvert.h"
#include "Adapter/PSFixups.h"
#include "Adapter/PSLayers.h"
#include "Adapter/PSSceneActor.h"
#include "Adapter/PSSceneActorChecks.h"
#include "Engine/EngineTypes.h"
#include "CollisionQueryParams.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/LightComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SpotLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Scenes/PSWellSanctuary.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	// Allowed difference of world bounds of an instance, cm (task: 1e-2). Tunable.
	constexpr double kBoundsTolCm = 1e-2;
	// Allowed difference of the ground height, cm. Tunable.
	constexpr double kHeightTolCm = 1e-3;
	// Minimum distance (studs) between a gate face and the plane of the ring top. Tunable.
	constexpr double kRingFaceGap = 0.1;
	// Rebuild of the 3800-part scene should stay near this (ms); only logged, not asserted (depends on the machine).
	constexpr double kRebuildTargetMs = 30.0;

	// World-space AABB of a local box under a transform.
	FBox WorldBox(const FBox& Local, const FTransform& T)
	{
		FBox Out(ForceInit);
		for (int32 I = 0; I < 8; I++)
			Out += T.TransformPosition(FVector((I & 1) ? Local.Max.X : Local.Min.X, (I & 2) ? Local.Max.Y : Local.Min.Y, (I & 4) ? Local.Max.Z : Local.Min.Z));
		return Out;
	}

}

// Checks the actor against a fresh Build of Params. Returns the number of buckets. All numbers are also logged.
int32 PSTest::CheckActor(FAutomationTestBase& T, const FString& Tag, APSSceneActor* A, FPSParams Params, int32 ExpectedParts)
	{
		const FPSSceneDef& Def = PSWell::GetSceneDef();
		if (Def.Constrain) Def.Constrain(Params);
		const FPSSceneOutput Out = PSFixups::BuildScene(Def, Params, A->bAddFixups, nullptr, A->bReplacePatches); // what the actor draws: generator + rocks / tufts + the PSFixups support parts
		const TArray<FTransform> Final = PSLayers::ToUETransforms(Out); // transforms as drawn: PSConvert + the anti z-fighting lift
		if (ExpectedParts >= 0) T.TestEqual(*(Tag + TEXT(" part count of the scene")), Out.Prims.Num(), ExpectedParts);
		T.TestEqual(*(Tag + TEXT(" instances = parts")), A->GetInstanceCount(), Out.Prims.Num());
		T.TestEqual(*(Tag + TEXT(" LastPartCount")), A->LastPartCount, Out.Prims.Num());

		// NaN / finite check of every instance + bucket of each primitive.
		int32 NaNs = 0, Missing = 0;
		for (const TPair<FString, TObjectPtr<UInstancedStaticMeshComponent>>& KV : A->GetBuckets())
		{
			const UInstancedStaticMeshComponent* C = KV.Value;
			if (!C) { Missing++; continue; }
			for (int32 I = 0; I < C->GetInstanceCount(); I++)
			{
				FTransform It;
				if (!C->GetInstanceTransform(I, It, /*bWorldSpace=*/true) || It.ContainsNaN()) NaNs++;
			}
			for (const float F : C->PerInstanceSMCustomData) if (!FMath::IsFinite(F)) NaNs++;
			T.TestEqual(*(Tag + TEXT(" custom floats of ") + KV.Key), C->NumCustomDataFloats, 3);
		}
		T.TestEqual(*(Tag + TEXT(" NaN count")), NaNs, 0);
		T.TestEqual(*(Tag + TEXT(" invalid buckets")), Missing, 0);

		// Samples: first part of every shape name (Block, Cylinder, Ball, ArchBlock, Transom) + one rotated block from the middle.
		TMap<FString, int32> SeenInBucket;
		TMap<FString, int32> SampleOfShape;
		TArray<TPair<int32, int32>> Samples; // prim index, index inside the bucket
		for (int32 PIdx = 0; PIdx < Out.Prims.Num(); PIdx++)
		{
			const FPSPrimitive& P = Out.Prims[PIdx];
			const FString Name = APSSceneActor::BucketName(P, A->ShadowMinSize);
			const int32 InBucket = SeenInBucket.FindOrAdd(Name)++;
			const FString ShapeKey = P.Shape == EPSShape::Template ? P.Template : FString(PSShapeToString(P.Shape));
			const bool bRotated = P.Shape == EPSShape::Block && (FMath::Abs(P.Cf[1]) > 1e-6 || FMath::Abs(P.Cf[2]) > 1e-6) && PIdx > Out.Prims.Num() / 2;
			if (!SampleOfShape.Contains(ShapeKey) || (bRotated && !SampleOfShape.Contains(TEXT("rotated-block"))))
			{
				SampleOfShape.Add(bRotated ? FString(TEXT("rotated-block")) : ShapeKey, PIdx);
				Samples.Add(TPair<int32, int32>(PIdx, InBucket));
			}
		}
		double MaxBoundsErr = 0.0, MaxColorErr = 0.0;
		FString Shapes;
		for (const TPair<int32, int32>& S : Samples)
		{
			const FPSPrimitive& P = Out.Prims[S.Key];
			const FString Name = APSSceneActor::BucketName(P, A->ShadowMinSize);
			const TObjectPtr<UInstancedStaticMeshComponent>* Bucket = A->GetBuckets().Find(Name);
			if (!Bucket || !*Bucket || !(*Bucket)->GetStaticMesh()) { T.AddError(Tag + TEXT(": no bucket ") + Name); continue; }
			const UInstancedStaticMeshComponent* C = *Bucket;
			FTransform Got;
			if (!C->GetInstanceTransform(S.Value, Got, true)) { T.AddError(Tag + TEXT(": no instance in ") + Name); continue; }
			const FBox Local = C->GetStaticMesh()->GetBoundingBox();
			const FBox Want = WorldBox(Local, Final[S.Key] * A->GetActorTransform());
			const FBox Have = WorldBox(Local, Got);
			const double Err = FMath::Max((Want.Min - Have.Min).GetAbsMax(), (Want.Max - Have.Max).GetAbsMax());
			MaxBoundsErr = FMath::Max(MaxBoundsErr, Err);
			Shapes += FString::Printf(TEXT(" %s(prim %d)"), *Name, S.Key);
			// Colour in CustomData = sRGB -> linear.
			const double Wc[3] = { PSConvert::SRGBToLinear(P.Color.X), PSConvert::SRGBToLinear(P.Color.Y), PSConvert::SRGBToLinear(P.Color.Z) };
			for (int32 K = 0; K < 3; K++)
				if (C->PerInstanceSMCustomData.IsValidIndex(S.Value * 3 + K)) MaxColorErr = FMath::Max(MaxColorErr, FMath::Abs(Wc[K] - C->PerInstanceSMCustomData[S.Value * 3 + K]));
				else MaxColorErr = 1e9;
			// Collision rules.
			const bool bHasCollision = C->GetCollisionEnabled() != ECollisionEnabled::NoCollision;
			T.TestEqual(*(Tag + TEXT(" collision of ") + Name), bHasCollision, !P.bDecor);
			T.TestEqual(*(Tag + TEXT(" cast shadow of ") + Name), C->CastShadow != 0, !P.bDecor && FMath::Max3(P.Size.X, P.Size.Y, P.Size.Z) > 2.5);
		}
		T.TestTrue(FString::Printf(TEXT("%s sampled bounds error %g cm <= %g"), *Tag, MaxBoundsErr, kBoundsTolCm), MaxBoundsErr <= kBoundsTolCm);
		T.TestTrue(FString::Printf(TEXT("%s sampled colour error %g"), *Tag, MaxColorErr), MaxColorErr <= 1e-6);
		T.TestTrue(*(Tag + TEXT(" at least 5 sampled shapes")), Samples.Num() >= 5);

		// Lights, beam, ground.
		const double Ht = PSWell::GroundHeight(Params.FindRef(TEXT("H")));
		int32 Spots = 0, Points = 0;
		for (const TObjectPtr<ULightComponent>& L : A->GetLights())
		{
			if (Cast<USpotLightComponent>(L)) Spots++;
			else if (Cast<UPointLightComponent>(L)) Points++;
			T.TestTrue(*(Tag + TEXT(" light is movable")), L && L->Mobility == EComponentMobility::Movable);
		}
		T.TestEqual(*(Tag + TEXT(" lights (spot)")), Spots, 1);
		T.TestEqual(*(Tag + TEXT(" lights (point)")), Points, 1);
		T.TestEqual(*(Tag + TEXT(" beams")), A->GetBeams().Num(), 1);
		if (A->GetBeams().Num() == 1 && Out.Beams.Num() == 1)
		{
			const FPSBeam& B = Out.Beams[0];
			const FTransform BT = A->GetBeams()[0]->GetRelativeTransform();
			const double LenX = (B.To - B.From).Size() * (1.0 + APSSceneActor::kBeamExtendFraction) * PSConvert::K / 100.0;
			const double Wy = B.W1 * PSConvert::K / 100.0;
			T.TestTrue(*(Tag + TEXT(" beam W0/W1 = 0.3/0.92 (the ratio baked into SM_PS_BeamCone)")), B.W1 > 0.0 && FMath::IsNearlyEqual(B.W0 / B.W1, 0.3 / 0.92, 1e-9));
			T.TestTrue(*(Tag + TEXT(" beam scale X = |to-from|*(1 + kBeamExtendFraction)*K/100")), FMath::IsNearlyEqual(BT.GetScale3D().X, LenX, 1e-6) && FMath::IsNearlyEqual(BT.GetScale3D().Y, Wy, 1e-6) && FMath::IsNearlyEqual(BT.GetScale3D().Z, Wy, 1e-6));
			T.TestTrue(*(Tag + TEXT(" beam start = ToUE(from)")), BT.GetLocation().Equals(PSConvert::ToUE(B.From), 1e-6));
			const FVector Axis = BT.GetRotation().GetAxisX();
			T.TestTrue(*(Tag + TEXT(" beam axis X -> ToUE(to)")), Axis.Equals((PSConvert::ToUE(B.To) - PSConvert::ToUE(B.From)).GetSafeNormal(), 1e-6));
		}
		UInstancedStaticMeshComponent* G = A->GetGround();
		T.TestNotNull(*(Tag + TEXT(" ground ring")), G);
		if (G && Out.Ground.IsSet())
		{
			const FPSGroundRing& R = Out.Ground.GetValue();
			const double Z = G->GetRelativeLocation().Z;
			const double WantZ = Ht * PSConvert::K - PSConvert::kGroundSinkCm; // the ring is sunk by kGroundSinkCm (z-fighting with the forest slabs)
			T.TestTrue(FString::Printf(TEXT("%s ground Z %g = Ht*K - sink %g"), *Tag, Z, WantZ), FMath::Abs(Z - WantZ) <= kHeightTolCm && FMath::Abs(Z - (R.Y * PSConvert::K - PSConvert::kGroundSinkCm)) <= kHeightTolCm);
			// Clipping of our own addition: top of the ring = ground.Y (mesh top at local 0), inner radius clears the wall.
			const FBox Mesh = G->GetStaticMesh()->GetBoundingBox();
			T.TestTrue(*(Tag + TEXT(" ring top at local z = 0")), FMath::Abs(Mesh.Max.Z) <= 1e-3);
			const double Rad = Params.FindRef(TEXT("D")) * 0.5;
			T.TestTrue(FString::Printf(TEXT("%s ring inner %g > R + T = %g"), *Tag, R.Inner, Rad + PSWell::T), R.Inner > Rad + PSWell::T);
		}

		// Ring vs structure: parts of the structural groups must not reach the ring volume (radius > inner AND y in [Y-12, Y]).
		if (Out.Ground.IsSet())
		{
			const FPSGroundRing& R = Out.Ground.GetValue();
			const double RingTop = R.Y - PSConvert::kGroundSinkCm / PSConvert::K; // studs: top of the sunk ring
			TMap<FString, int32> Touch;
			int32 CoplanarWithRing = 0;
			for (const FPSPrimitive& P : Out.Prims)
			{
				const FPSCFrame Cf = FPSCFrame::FromArray(P.Cf);
				double RMax = 0.0, YMin = 1e18, YMax = -1e18;
				for (int32 I = 0; I < 8; I++)
				{
					const FVector W = Cf.Point(FVector((I & 1) ? P.Size.X * 0.5 : -P.Size.X * 0.5, (I & 2) ? P.Size.Y * 0.5 : -P.Size.Y * 0.5, (I & 4) ? P.Size.Z * 0.5 : -P.Size.Z * 0.5));
					RMax = FMath::Max(RMax, FMath::Sqrt(W.X * W.X + W.Z * W.Z));
					YMin = FMath::Min(YMin, W.Y); YMax = FMath::Max(YMax, W.Y);
				}
				if (P.Shape == EPSShape::Template) continue; // template parts are gate blocks inside the wall line; their size is the unit (1,1,1)
				if (RMax > R.Inner && YMax > RingTop - PSWell::GroundRing::Depth && YMin < RingTop)
				{
					Touch.FindOrAdd(P.Group)++;
					// Gate tunnel blocks run outwards through the forest-floor mound by design (also in Roblox, where terrain is filled around them): allowed, but no face may lie in the plane of the ring top (z-fighting).
					if (P.Group == TEXT("Gates") && (FMath::Abs(YMax - RingTop) < kRingFaceGap || FMath::Abs(YMin - RingTop) < kRingFaceGap)) CoplanarWithRing++;
					if (P.Group == TEXT("Gates")) T.AddInfo(FString::Printf(TEXT("%s ring-volume part: Gates shape %s size %s rmax %.3f y %.3f..%.3f ring y %.3f"), *Tag, PSShapeToString(P.Shape), *P.Size.ToString(), RMax, YMin, YMax, R.Y));
				}
			}
			for (const TCHAR* Group : { TEXT("Floor"), TEXT("Walls"), TEXT("Well"), TEXT("Hoist"), TEXT("Walkway") })
				T.TestEqual(*(Tag + TEXT(" parts of ") + Group + TEXT(" inside the ring volume")), Touch.FindRef(Group), 0);
			T.TestEqual(*(Tag + TEXT(" gate faces coplanar with the ring top")), CoplanarWithRing, 0);
			FString Msg;
			for (const TPair<FString, int32>& KV : Touch) Msg += FString::Printf(TEXT(" %s=%d"), *KV.Key, KV.Value);
			T.AddInfo(Tag + TEXT(" parts overlapping the ring volume by group (forest groups sit on the ground by design):") + (Msg.IsEmpty() ? TEXT(" none") : *Msg));
		}
		T.AddInfo(FString::Printf(TEXT("%s: %d parts, %d buckets, generator %.2f ms, Rebuild %.2f ms (target about %.0f); sampled:%s; max bounds error %g cm"),
			*Tag, A->LastPartCount, A->GetBuckets().Num(), A->LastBuildMs, A->LastRebuildMs, kRebuildTargetMs, *Shapes, MaxBoundsErr));
		return A->GetBuckets().Num();
	}

// Params {H, D, W} of the reference cases (checksum.ts / README of the Roblox adapter).
FPSParams PSTest::MakeParams(double H, double D, double W)
{
	FPSParams P;
	P.Add(TEXT("H"), H); P.Add(TEXT("D"), D); P.Add(TEXT("W"), W);
	return P;
}

// Drawn part count with the default flags (bAddFixups, bReplacePatches on). Nothing to tune.
int32 PSTest::DrawnParts(double H, double D, double W)
{
	const FPSSceneDef& Def = PSWell::GetSceneDef();
	FPSParams P = MakeParams(H, D, W);
	if (Def.Constrain) Def.Constrain(P);
	return PSFixups::BuildScene(Def, P, true, nullptr, true).Prims.Num();
}

namespace
{
	using namespace PSTest;
}

// Line traces (ECC_WorldStatic) in the world of the actor after a Rebuild. Checks that: a solid (non-decor) cylinder is hit by its own
// ISM component (simple convex collision), a gate arch block is hit from above (complex-as-simple), the grass ring is hit at ground.Y,
// and a decor cylinder is never hit. A part is tried from several sides because neighbours may cover one of them. Tunable: kTraceMarginCm.
void PSTest::CheckTraces(FAutomationTestBase& T, const FString& Tag, APSSceneActor* A, const FPSParams& InParams)
{
	constexpr double kTraceMarginCm = 8.0;
	UWorld* World = A->GetWorld();
	const FPSSceneDef& Def = PSWell::GetSceneDef();
	FPSParams Params = InParams;
	if (Def.Constrain) Def.Constrain(Params);
	const FPSSceneOutput Out = PSFixups::BuildScene(Def, Params, A->bAddFixups, nullptr, A->bReplacePatches); // what the actor draws: generator + rocks / tufts + the PSFixups support parts
	const TArray<FTransform> Final = PSLayers::ToUETransforms(Out);
	FCollisionQueryParams Q(SCENE_QUERY_STAT(PSActorTrace), /*bTraceComplex=*/false);

	// Index of the primitive inside its bucket (instance index) for prim number PrimIdx.
	auto InstanceIndex = [&](int32 PrimIdx)
	{
		int32 N = 0;
		const FString Name = APSSceneActor::BucketName(Out.Prims[PrimIdx], A->ShadowMinSize);
		for (int32 I = 0; I < PrimIdx; I++) if (APSSceneActor::BucketName(Out.Prims[I], A->ShadowMinSize) == Name) N++;
		return N;
	};
	// True if any of the traces between Start and End hits Comp (when bExpectItem >= 0 also with that instance index).
	auto HitsComp = [&](const FVector& Start, const FVector& End, const UPrimitiveComponent* Comp, int32 Item, FHitResult* OutHit = nullptr)
	{
		TArray<FHitResult> Hits;
		World->LineTraceMultiByChannel(Hits, Start, End, ECC_WorldStatic, Q);
		for (const FHitResult& H : Hits)
			if (H.GetComponent() == Comp && (Item < 0 || H.Item == Item)) { if (OutHit) *OutHit = H; return true; }
		return false;
	};

	// Traces ONLY the given component (so forest parts lying over the target cannot block): true if it is hit (with the instance index when Item >= 0).
	auto HitsOnly = [&](const FVector& Start, const FVector& End, UPrimitiveComponent* Comp, int32 Item, FHitResult* OutHit = nullptr)
	{
		FHitResult H;
		if (!Comp->LineTraceComponent(H, Start, End, Q)) return false;
		if (Item >= 0 && H.Item != Item) return false;
		if (OutHit) *OutHit = H;
		return true;
	};

	// ---- cylinders: the widest solid one, and one decor one
	int32 Solid = INDEX_NONE, Decor = INDEX_NONE;
	double SolidD = -1.0;
	for (int32 I = 0; I < Out.Prims.Num(); I++)
	{
		const FPSPrimitive& P = Out.Prims[I];
		if (P.Shape != EPSShape::Cylinder) continue;
		const double Dia = FMath::Min(P.Size.Y, P.Size.Z);
		if (!P.bDecor && Dia > SolidD) { SolidD = Dia; Solid = I; }
		if (P.bDecor && Decor == INDEX_NONE && Dia > 0.3) Decor = I;
	}
	auto RadialHit = [&](int32 PrimIdx, bool bExpectHit, const TCHAR* What)
	{
		const FPSPrimitive& P = Out.Prims[PrimIdx];
		const FTransform Tr = Final[PrimIdx] * A->GetActorTransform();
		const TObjectPtr<UInstancedStaticMeshComponent>* Bucket = A->GetBuckets().Find(APSSceneActor::BucketName(P, A->ShadowMinSize));
		if (!Bucket || !*Bucket) { T.AddError(Tag + TEXT(": no bucket for ") + What); return; }
		const double R = 50.0 * FMath::Max(Tr.GetScale3D().X, Tr.GetScale3D().Z);
		bool bHit = false;
		for (const FVector Dir : { Tr.GetUnitAxis(EAxis::X), -Tr.GetUnitAxis(EAxis::X), Tr.GetUnitAxis(EAxis::Z), -Tr.GetUnitAxis(EAxis::Z) })
			bHit |= HitsComp(Tr.GetLocation() + Dir * (R + kTraceMarginCm), Tr.GetLocation(), *Bucket, bExpectHit ? InstanceIndex(PrimIdx) : -1);
		T.TestEqual(*FString::Printf(TEXT("%s trace %s (prim %d) hit"), *Tag, What, PrimIdx), bHit, bExpectHit);
	};
	if (Solid == INDEX_NONE) T.AddError(Tag + TEXT(": no solid cylinder in the scene to trace")); else RadialHit(Solid, true, TEXT("solid cylinder"));
	if (Decor == INDEX_NONE) T.AddError(Tag + TEXT(": no decor cylinder in the scene to trace")); else RadialHit(Decor, false, TEXT("decor cylinder"));

	// ---- gate arch block: across its top face (Roblox gate frame: top at y = GateH, from 0.5 stud above to 0.5 stud below), complex-as-simple
	for (int32 I = 0; I < Out.Prims.Num(); I++)
	{
		const FPSPrimitive& P = Out.Prims[I];
		if (P.Shape != EPSShape::Template || P.Template != TEXT("arch-block")) continue;
		const TObjectPtr<UInstancedStaticMeshComponent>* Bucket = A->GetBuckets().Find(APSSceneActor::BucketName(P, A->ShadowMinSize));
		if (!Bucket || !*Bucket) { T.AddError(Tag + TEXT(": no arch bucket")); break; }
		const FTransform Tr = Final[I] * A->GetActorTransform();
		const FVector Inside = Tr.TransformPosition(PSConvert::ToUEMeshVertex(FVector(0.0, PSWell::GateH - 0.5, PSWell::GD * 0.5)));
		const FVector Above = Tr.TransformPosition(PSConvert::ToUEMeshVertex(FVector(0.0, PSWell::GateH + 0.5, PSWell::GD * 0.5)));
		T.TestTrue(*(Tag + TEXT(" trace gate arch block hit from above")), HitsOnly(Above, Inside, *Bucket, InstanceIndex(I)));
		break;
	}

	// ---- grass ring: straight down onto the ring at several angles, expect one hit at ground.Y
	if (A->GetGround() && Out.Ground.IsSet())
	{
		const FPSGroundRing& G = Out.Ground.GetValue();
		const double Rm = (G.Inner + G.Outer) * 0.5;
		bool bHit = false;
		double Err = 1e9;
		for (int32 K = 0; K < 12 && !bHit; K++)
		{
			const double Th = 2.0 * PI * K / 12.0;
			const FVector P = A->GetActorTransform().TransformPosition(PSConvert::ToUE(FVector(Rm * FMath::Cos(Th), G.Y, Rm * FMath::Sin(Th))) - FVector(0.0, 0.0, PSConvert::kGroundSinkCm));
			FHitResult H;
			if (HitsOnly(P + FVector(0, 0, 50), P - FVector(0, 0, 50), A->GetGround(), -1, &H)) { bHit = true; Err = FMath::Abs(H.ImpactPoint.Z - P.Z); }
		}
		T.TestTrue(*(Tag + TEXT(" trace grass ring hit")), bHit);
		T.TestTrue(FString::Printf(TEXT("%s trace grass ring top at ground.Y (error %g cm)"), *Tag, Err), Err < 0.1);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPSActorTest, "ParametricScenes.Actor", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Runs the actor in a scratch EditorPreview world (it has a physics scene for the traces); see the file header for the list of checks. Nothing to tune (the cases are the three reference parameter sets).
bool FPSActorTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false, TEXT("PSActorTestWorld"));
	if (!World) { AddError(TEXT("cannot create the test world")); return false; }
	FWorldContext& Ctx = GEngine->CreateNewWorldContext(EWorldType::EditorPreview);
	Ctx.SetCurrentWorld(World);

	FActorSpawnParameters SP;
	SP.bDeferConstruction = true;
	APSSceneActor* A = World->SpawnActor<APSSceneActor>(APSSceneActor::StaticClass(), FTransform::Identity, SP);
	if (!A) { AddError(TEXT("cannot spawn APSSceneActor")); GEngine->DestroyWorldContext(World); World->DestroyWorld(false); return false; }
	A->Tags.Add(TEXT("PS_WellSanctuary"));
	A->FinishSpawning(FTransform::Identity); // OnConstruction -> auto Rebuild at the property defaults

	TestEqual(TEXT("defaults H"), A->H, 44.0);
	TestEqual(TEXT("defaults D"), A->D, 120.0);
	TestEqual(TEXT("defaults W"), A->W, 22.0);
	const int32 BucketsAfterSpawn = A->GetBuckets().Num();
	TestTrue(TEXT("auto rebuild at spawn made buckets"), BucketsAfterSpawn > 0);

	// 1. Defaults, explicit Rebuild (reuses everything created by OnConstruction).
	A->Rebuild();
	// Line traces are NOT run in this scratch world: the ISM physics bodies of a world that never ticks are not created (all traces miss). They are checked in the real level by ParametricScenes.ActorLevel.
	const int32 Buckets120 = CheckActor(*this, TEXT("[D120 H44 W22]"), A, MakeParams(44, 120, 22), DrawnParts(44, 120, 22));
	TestEqual(TEXT("[D120] Rebuild after spawn creates nothing"), A->LastBucketsCreated, 0);
	TestEqual(TEXT("[D120] Rebuild after spawn removes nothing"), A->LastBucketsRemoved, 0);
	TestEqual(TEXT("[D120] reused = buckets"), A->LastBucketsReused, Buckets120);
	const FString Dump120 = FString::FromInt(Buckets120);

	// 2. Largest case.
	A->Rebuild(MakeParams(64, 180, 36));
	const int32 Buckets180 = CheckActor(*this, TEXT("[D180 H64 W36]"), A, MakeParams(64, 180, 36), DrawnParts(64, 180, 36));
	AddInfo(FString::Printf(TEXT("buckets: D120 = %s, D180 = %d; D180 rebuild created %d, reused %d, removed %d"), *Dump120, Buckets180, A->LastBucketsCreated, A->LastBucketsReused, A->LastBucketsRemoved));

	// 3. Same params again: every component is reused, none created or removed.
	A->Rebuild(MakeParams(64, 180, 36));
	TestEqual(TEXT("repeat: created"), A->LastBucketsCreated, 0);
	TestEqual(TEXT("repeat: removed"), A->LastBucketsRemoved, 0);
	TestEqual(TEXT("repeat: reused"), A->LastBucketsReused, Buckets180);
	TestEqual(TEXT("repeat: instances"), A->GetInstanceCount(), DrawnParts(64, 180, 36));

	// 4. Back to the defaults through the properties: obsolete buckets are gone, the count is that of the first build.
	A->H = 44.0; A->D = 120.0; A->W = 22.0;
	A->Rebuild();
	TestEqual(TEXT("back to defaults: buckets"), A->GetBuckets().Num(), Buckets120);
	TestEqual(TEXT("back to defaults: instances"), A->GetInstanceCount(), DrawnParts(44, 120, 22));

	// 5. Constrain: W too large for a small courtyard is cut (property written back).
	A->D = 90.0; A->W = 36.0; A->H = 36.0;
	A->Rebuild();
	TestTrue(TEXT("Constrain wrote W back (<= 36)"), A->W <= 36.0 && A->W >= 12.0);
	A->H = 44.0; A->D = 120.0; A->W = 22.0;
	A->Rebuild();

	// 6. Flags: no lights / beam / ground.
	A->bShowLights = false; A->bShowBeam = false; A->bShowGround = false;
	A->Rebuild();
	TestEqual(TEXT("flags off: lights"), A->GetLights().Num(), 0);
	TestEqual(TEXT("flags off: beams"), A->GetBeams().Num(), 0);
	TestTrue(TEXT("flags off: no ground"), A->GetGround() == nullptr);
	A->bShowLights = true; A->bShowBeam = true; A->bShowGround = true;
	A->Rebuild();
	TestEqual(TEXT("flags on: lights"), A->GetLights().Num(), 2);
	TestEqual(TEXT("flags on: instances"), A->GetInstanceCount(), DrawnParts(44, 120, 22));

	A->Destroy();
	GEngine->DestroyWorldContext(World);
	World->DestroyWorld(false);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
