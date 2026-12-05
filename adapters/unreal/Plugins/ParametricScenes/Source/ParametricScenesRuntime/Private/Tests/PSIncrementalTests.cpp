// Test ParametricScenes.Incremental: the in-place update of the ISM buckets (APSSceneActor::Rebuild on an existing scene) gives the SAME picture as a full build from scratch.
// A scene that is rebuilt step by step through a series of parameter sets (shrink, grow, back, the same again, one parameter only) is compared, bucket by bucket and instance by
// instance, with a second actor that built the same parameters once with nothing to reuse: count, transform (translation in cm, rotation as an angle, scale separately), the 3
// custom colour floats and the component bounds (the engine refreshes them by itself, the update does not recreate the render state; the traces against the physics bodies
// of the moved instances are checked in ParametricScenes.ActorLevel, the scratch world here has no physics scene). Also checks that the incremental path really ran: every bucket that exists before and after a step keeps its component (same pointer,
// LastBucketsReused = those buckets), the counters add up (old count + added - removed = new count where no bucket was created / removed), the same parameters again move nothing.
#include "Misc/AutomationTest.h"

#include "Adapter/PSSceneActor.h"
#include "Adapter/PSSceneActorChecks.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "UObject/UnrealType.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	// Allowed differences of an instance between the incremental scene and the fresh one, each in its own unit. The update skips changes below 1e-3 cm / 1e-5 rad / 1e-5 scale
	// (see the actor), float storage adds a little, so the bounds below are a safe limit that still catches any real error. Tunable.
	constexpr double kTranslationTolCm = 1e-2;
	constexpr double kRotationTolRad = 2e-5;
	constexpr double kScaleTol = 2e-5;
	// Allowed difference of a colour float. The colours are copied bit for bit, so 0 would do; a tiny bound keeps the test robust. Tunable.
	constexpr float kColorTol = 1e-6f;
	// Allowed difference of the component bounds (origin, extent) and of a trace hit position between the incremental and the fresh scene, cm. Tunable.
	constexpr double kBoundsTolCm = 0.1;
	constexpr double kTraceTolCm = 0.1;
	// Traces per collision bucket (instances spread evenly over the bucket) and the half length of a trace through the instance centre, cm. Tunable.
	constexpr int32 kTracesPerBucket = 8;
	constexpr double kTraceHalfLengthCm = 3000.0;

	// One step of the series: parameters and a name for the messages.
	struct FStep { const TCHAR* Name; double H, D, W; };

	// The series (H, D, W): the first is the defaults, so the actor starts from its own OnConstruction build. Manually changeable: add steps.
	const FStep kSteps[] =
	{
		{ TEXT("shrink"), 50.0, 100.0, 18.0 },
		{ TEXT("grow to the maximum"), 64.0, 180.0, 36.0 },
		{ TEXT("back to the defaults"), 44.0, 120.0, 22.0 },
		{ TEXT("same again"), 44.0, 120.0, 22.0 },
		{ TEXT("height only"), 47.0, 120.0, 22.0 },
		{ TEXT("well only"), 47.0, 120.0, 26.0 },
		{ TEXT("courtyard only"), 47.0, 134.0, 26.0 },
	};

	// The custom data floats (colours) of a bucket: PerInstanceSMCustomData is private in the engine, so it is read through reflection.
	TArray<float> ReadCustomData(UInstancedStaticMeshComponent* C)
	{
		TArray<float> Out;
		const FArrayProperty* Prop = CastField<FArrayProperty>(UInstancedStaticMeshComponent::StaticClass()->FindPropertyByName(TEXT("PerInstanceSMCustomData")));
		if (!Prop) return Out;
		FScriptArrayHelper Helper(Prop, Prop->ContainerPtrToValuePtr<void>(C));
		for (int32 I = 0; I < Helper.Num(); I++) Out.Add(*reinterpret_cast<const float*>(Helper.GetElementPtr(I)));
		return Out;
	}

	// Line traces through the centres of instances of a collision bucket (every instance N / kTracesPerBucket), straight down through the whole scene, on the component itself: the hit
	// (instance index and position) must be the same in the incremental and in the fresh bucket. Returns the number of traces that hit in the fresh bucket; errors go to T.
	int32 CompareTraces(FAutomationTestBase& T, const FString& Tag, const FString& Name, UInstancedStaticMeshComponent* I, UInstancedStaticMeshComponent* F)
	{
		int32 Hits = 0;
		const int32 N = F->GetInstanceCount();
		for (int32 K = 0; K < kTracesPerBucket && N > 0; K++)
		{
			const int32 Index = (int32)((int64)K * N / kTracesPerBucket);
			FTransform X;
			F->GetInstanceTransform(Index, X, /*bWorldSpace=*/true);
			const FVector Start = X.GetLocation() + FVector(0, 0, kTraceHalfLengthCm), End = X.GetLocation() - FVector(0, 0, kTraceHalfLengthCm);
			FHitResult HF, HI;
			const bool bF = F->LineTraceComponent(HF, Start, End, FCollisionQueryParams(NAME_None, true));
			const bool bI = I->LineTraceComponent(HI, Start, End, FCollisionQueryParams(NAME_None, true));
			if (bF) Hits++;
			if (bF != bI) { T.AddError(FString::Printf(TEXT("%s %s trace through instance %d: fresh %s, incremental %s"), *Tag, *Name, Index, bF ? TEXT("hit") : TEXT("miss"), bI ? TEXT("hit") : TEXT("miss"))); continue; }
			if (bF && (HF.Item != HI.Item || (HF.ImpactPoint - HI.ImpactPoint).GetAbsMax() > kTraceTolCm))
				T.AddError(FString::Printf(TEXT("%s %s trace through instance %d: fresh hit item %d at %s, incremental item %d at %s"), *Tag, *Name, Index, HF.Item, *HF.ImpactPoint.ToString(), HI.Item, *HI.ImpactPoint.ToString()));
		}
		return Hits;
	}

	// Compares every bucket of two actors: same names, same instance counts, translation (cm) / rotation (angle) / scale separately, colours, component bounds and traces. Returns the
	// number of instances compared; OutTraceHits = traces that hit (the proof that the physics bodies exist). Errors go to T.
	int32 CompareActors(FAutomationTestBase& T, const FString& Tag, APSSceneActor* Inc, APSSceneActor* Fresh, int32& OutTraceHits)
	{
		int32 Compared = 0;
		T.TestEqual(*(Tag + TEXT(" bucket count")), Inc->GetBuckets().Num(), Fresh->GetBuckets().Num());
		T.TestEqual(*(Tag + TEXT(" instance count")), Inc->GetInstanceCount(), Fresh->GetInstanceCount());
		for (const TPair<FString, TObjectPtr<UInstancedStaticMeshComponent>>& KV : Fresh->GetBuckets())
		{
			UInstancedStaticMeshComponent* F = KV.Value;
			UInstancedStaticMeshComponent* I = Inc->GetBuckets().FindRef(KV.Key);
			if (!T.TestNotNull(*(Tag + TEXT(" bucket exists: ") + KV.Key), I)) continue;
			if (!T.TestEqual(*(Tag + TEXT(" instances of ") + KV.Key), I->GetInstanceCount(), F->GetInstanceCount())) continue;
			T.TestTrue(*(Tag + TEXT(" same mesh ") + KV.Key), I->GetStaticMesh() == F->GetStaticMesh());
			double MaxTrans = 0.0, MaxRot = 0.0, MaxScale = 0.0;
			for (int32 N = 0; N < F->GetInstanceCount(); N++)
			{
				FTransform A, B;
				I->GetInstanceTransform(N, A, false);
				F->GetInstanceTransform(N, B, false);
				MaxTrans = FMath::Max(MaxTrans, (A.GetLocation() - B.GetLocation()).GetAbsMax());
				MaxRot = FMath::Max(MaxRot, (double)A.GetRotation().AngularDistance(B.GetRotation()));
				MaxScale = FMath::Max(MaxScale, (A.GetScale3D() - B.GetScale3D()).GetAbsMax());
				Compared++;
			}
			if (MaxTrans >= kTranslationTolCm) T.AddError(FString::Printf(TEXT("%s %s: translation differs from the fresh build by %g cm (limit %g)"), *Tag, *KV.Key, MaxTrans, kTranslationTolCm));
			if (MaxRot >= kRotationTolRad) T.AddError(FString::Printf(TEXT("%s %s: rotation differs from the fresh build by %g rad (limit %g)"), *Tag, *KV.Key, MaxRot, kRotationTolRad));
			if (MaxScale >= kScaleTol) T.AddError(FString::Printf(TEXT("%s %s: scale differs from the fresh build by %g (limit %g)"), *Tag, *KV.Key, MaxScale, kScaleTol));
			const TArray<float> CI = ReadCustomData(I), CF = ReadCustomData(F);
			if (CI.Num() != CF.Num()) { T.AddError(FString::Printf(TEXT("%s %s: custom data count %d vs %d"), *Tag, *KV.Key, CI.Num(), CF.Num())); continue; }
			float MaxCol = 0.f;
			for (int32 N = 0; N < CI.Num(); N++) MaxCol = FMath::Max(MaxCol, FMath::Abs(CI[N] - CF[N]));
			if (MaxCol > kColorTol) T.AddError(FString::Printf(TEXT("%s %s: colour differs from the fresh build by %g"), *Tag, *KV.Key, MaxCol));
			// Bounds: the stored bounds of the component (what culling uses) must follow the moved instances without a render-state recreation.
			const FBoxSphereBounds BI = I->Bounds, BF = F->Bounds;
			if ((BI.Origin - BF.Origin).GetAbsMax() > kBoundsTolCm || (BI.BoxExtent - BF.BoxExtent).GetAbsMax() > kBoundsTolCm)
				T.AddError(FString::Printf(TEXT("%s %s: component bounds are stale: incremental origin %s extent %s, fresh origin %s extent %s"), *Tag, *KV.Key, *BI.Origin.ToString(), *BI.BoxExtent.ToString(), *BF.Origin.ToString(), *BF.BoxExtent.ToString()));
			if (F->GetCollisionEnabled() != ECollisionEnabled::NoCollision) OutTraceHits += CompareTraces(T, Tag, KV.Key, I, F);
		}
		return Compared;
	}

	// Spawns a scene actor in the world; bAutoRebuild off = nothing is built until Rebuild is called (a real "from scratch" build for the comparison actor).
	APSSceneActor* SpawnScene(UWorld* World, bool bAutoRebuild)
	{
		FActorSpawnParameters SP;
		SP.bDeferConstruction = true;
		APSSceneActor* A = World->SpawnActor<APSSceneActor>(APSSceneActor::StaticClass(), FTransform::Identity, SP);
		if (!A) return nullptr;
		A->bAutoRebuild = bAutoRebuild;
		A->FinishSpawning(FTransform::Identity);
		return A;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPSIncrementalTest, "ParametricScenes.Incremental", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Runs the series in a scratch EditorPreview world; see the file header. Nothing to tune (the series is kSteps).
bool FPSIncrementalTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false, TEXT("PSIncrementalTestWorld"));
	if (!World) { AddError(TEXT("cannot create the test world")); return false; }
	FWorldContext& Ctx = GEngine->CreateNewWorldContext(EWorldType::EditorPreview);
	Ctx.SetCurrentWorld(World);

	APSSceneActor* Inc = SpawnScene(World, true); // builds the defaults at spawn
	if (!Inc) { AddError(TEXT("cannot spawn APSSceneActor")); GEngine->DestroyWorldContext(World); World->DestroyWorld(false); return false; }
	TestTrue(TEXT("the first build made buckets"), Inc->GetBuckets().Num() > 0);

	int32 TotalCompared = 0, TotalTraceHits = 0, StepIndex = 0;
	bool bSawGrowth = false, bSawShrink = false, bSawKept = false;
	for (const FStep& S : kSteps)
	{
		const FString Tag = FString::Printf(TEXT("[%d %s H%g D%g W%g]"), StepIndex++, S.Name, S.H, S.D, S.W);
		const FPSParams P = PSTest::MakeParams(S.H, S.D, S.W);
		// State before the step: the component of every bucket and the total instance count.
		TMap<FString, UInstancedStaticMeshComponent*> Before;
		for (const TPair<FString, TObjectPtr<UInstancedStaticMeshComponent>>& KV : Inc->GetBuckets()) Before.Add(KV.Key, KV.Value);
		const int32 CountBefore = Inc->GetInstanceCount();

		Inc->Rebuild(P);
		const int32 Parts = Inc->LastPartCount;
		const int32 Moved = Inc->LastInstancesMoved, Added = Inc->LastInstancesAdded, Removed = Inc->LastInstancesRemoved;
		AddInfo(FString::Printf(TEXT("%s parts %d: buckets created %d reused %d removed %d; instances moved %d added %d removed %d; %.1f ms"), *Tag, Parts, Inc->LastBucketsCreated,
			Inc->LastBucketsReused, Inc->LastBucketsRemoved, Moved, Added, Removed, Inc->LastRebuildMs));

		// The in-place path really ran: a bucket that exists before and after keeps its component; LastBucketsReused counts exactly those.
		int32 Survivors = 0;
		for (const TPair<FString, UInstancedStaticMeshComponent*>& KV : Before)
		{
			UInstancedStaticMeshComponent* After = Inc->GetBuckets().FindRef(KV.Key);
			if (!After) continue;
			Survivors++;
			TestTrue(*(Tag + TEXT(" the component of ") + KV.Key + TEXT(" is the same object (updated in place, not recreated)")), After == KV.Value);
		}
		TestTrue(*(Tag + TEXT(" buckets were reused (LastBucketsReused > 0)")), Inc->LastBucketsReused > 0);
		TestEqual(*(Tag + TEXT(" LastBucketsReused = buckets that exist before and after")), Inc->LastBucketsReused, Survivors);
		TestEqual(*(Tag + TEXT(" created + reused = buckets")), Inc->LastBucketsCreated + Inc->LastBucketsReused, Inc->GetBuckets().Num());
		// Counters add up where nothing was created / removed as a whole bucket: old count + added - removed = new count.
		if (Inc->LastBucketsCreated == 0 && Inc->LastBucketsRemoved == 0)
			TestEqual(*(Tag + TEXT(" old count + added - removed = parts")), CountBefore + Added - Removed, Parts);
		// Kept = instances of reused buckets that stayed exactly as they were (neither moved nor recoloured).
		const int32 Kept = Parts - Added - Moved;
		if (Kept > 0) bSawKept = true;
		if (Added > 0) bSawGrowth = true;
		if (Removed > 0) bSawShrink = true;

		APSSceneActor* Fresh = SpawnScene(World, false);
		if (!Fresh) { AddError(TEXT("cannot spawn the comparison actor")); break; }
		Fresh->Rebuild(P);
		TestEqual(*(Tag + TEXT(" the comparison scene has nothing to reuse")), Fresh->LastBucketsReused, 0);
		TestEqual(*(Tag + TEXT(" part count")), Inc->LastPartCount, Fresh->LastPartCount);
		TotalCompared += CompareActors(*this, Tag, Inc, Fresh, TotalTraceHits);
		Fresh->Destroy();

		if (FCString::Strcmp(S.Name, TEXT("same again")) == 0)
		{
			TestEqual(*(Tag + TEXT(" identical parameters: no instance moved")), Moved, 0);
			TestEqual(*(Tag + TEXT(" identical parameters: none added")), Added, 0);
			TestEqual(*(Tag + TEXT(" identical parameters: none removed")), Removed, 0);
			TestEqual(*(Tag + TEXT(" identical parameters: no bucket created")), Inc->LastBucketsCreated, 0);
			TestEqual(*(Tag + TEXT(" identical parameters: no bucket removed")), Inc->LastBucketsRemoved, 0);
			TestEqual(*(Tag + TEXT(" identical parameters: every instance kept")), Kept, Parts);
			TestEqual(*(Tag + TEXT(" identical parameters: every bucket reused")), Inc->LastBucketsReused, Inc->GetBuckets().Num());
		}
	}
	TestTrue(TEXT("some step left instances untouched (kept) while others changed"), bSawKept);
	TestTrue(TEXT("a bucket grew at some step (instances added at the tail)"), bSawGrowth);
	TestTrue(TEXT("a bucket shrank at some step (instances removed from the tail)"), bSawShrink);
	AddInfo(FString::Printf(TEXT("compared %d instances against fresh builds; %d component traces hit (the scratch world of this test has no physics scene, so 0 is normal here: the trace check against real physics bodies is in ParametricScenes.ActorLevel)"), TotalCompared, TotalTraceHits));

	Inc->Destroy();
	GEngine->DestroyWorldContext(World);
	World->DestroyWorld(false);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
