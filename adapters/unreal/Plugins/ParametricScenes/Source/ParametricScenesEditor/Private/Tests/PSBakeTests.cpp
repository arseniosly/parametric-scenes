// Test ParametricScenes.Bake (docs/ue-port/spec.md section 9): Bake of the Well Sanctuary into StaticMeshActors, in a SCRATCH world (never in L_WellSanctuary).
// Checks: number of actors = number of parts (2720 at the defaults; 3778 at D180 H64 W36 after a re-bake), count per group = expected.json, labels <Group>_<NNNN>
// from 0001 in primitive order, folders ParametricScene/<Group>, FX in ParametricScene/FX (2 lights, 1 beam, 1 ground), transform / mesh / material / collision / shadow /
// colour of EVERY part equal to the ISM instance of the same primitive, light / beam / ground equal to the runtime components, the ground ring clear of the structure,
// the tag of the actors, a re-bake replaces (no duplicates), the source actor is hidden and does not rebuild, undo / redo of the transaction, Unbake restores the scene,
// and the materials read the colour from CustomPrimitiveData (M_PS_Base / M_PS_Neon). Times of Bake are reported with AddInfo.
#include "Misc/AutomationTest.h"

#include "Adapter/PSConvert.h"
#include "Adapter/PSFixups.h"
#include "Adapter/PSSceneActor.h"
#include "Adapter/PSSceneActorChecks.h"
#include "Engine/Light.h"
#include "Bake/PSBake.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/LightComponent.h"
#include "Components/SpotLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "FileHelpers.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "EngineUtils.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionPerInstanceCustomData.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Scenes/PSWellSanctuary.h"
#include "Tests/PSTestUtil.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	// Tolerance of a transform component (cm / unit scale) between the baked actor and the ISM instance. Tunable.
	constexpr double kXfTol = 1e-3;
	// Minimum distance (studs) between a gate face and the plane of the ring top (same as ParametricScenes.Actor). Tunable.
	constexpr double kRingFaceGap = 0.1;
	// Colour difference allowed between CustomPrimitiveData and the ISM custom data. Tunable.
	constexpr double kColorTol = 1e-6;
	// Expected counts (the reference cases of expected.json): parts at the defaults / at D180 H64 W36, light + beam + ground FX actors, beam + ground (the FX that are static meshes), groups. Change with the scene.
	constexpr int32 kFxActors = 4, kBeamAndGround = 2, kGroupCount = 12;
	// Transform tolerance with a rotated and uniformly scaled source (float precision of ISM instance matrices at 1e4 cm), and its scale. Tunable.
	constexpr double kRotatedXfTol = 1e-2, kRotatedSourceScale = 1.5;

	// Number of actors with the PS_Baked tag in the world.
	int32 CountBaked(UWorld* World)
	{
		int32 N = 0;
		for (TActorIterator<AActor> It(World); It; ++It) if (It->ActorHasTag(PSBake::kBakedTag)) N++;
		return N;
	}

	// World AABB of a local box under a transform.
	FBox WorldBox(const FBox& Local, const FTransform& T)
	{
		FBox Out(ForceInit);
		for (int32 I = 0; I < 8; I++)
			Out += T.TransformPosition(FVector((I & 1) ? Local.Max.X : Local.Min.X, (I & 2) ? Local.Max.Y : Local.Min.Y, (I & 4) ? Local.Max.Z : Local.Min.Z));
		return Out;
	}

	// True if the colour node of the material reads CustomPrimitiveData: PerInstanceCustomData3Vector whose default input is a vector parameter with bUseCustomPrimitiveData at index APSSceneActor::BakeColorPrimitiveIndex.
	bool ReadsPrimitiveColor(const FString& MatPath)
	{
		UMaterial* M = LoadObject<UMaterial>(nullptr, *MatPath, nullptr, LOAD_Quiet | LOAD_NoWarn);
		if (!M) return false;
		for (const TObjectPtr<UMaterialExpression>& E : M->GetExpressions())
			if (const UMaterialExpressionPerInstanceCustomData3Vector* C = Cast<UMaterialExpressionPerInstanceCustomData3Vector>(E.Get()))
				if (const UMaterialExpressionVectorParameter* V = Cast<UMaterialExpressionVectorParameter>(C->DefaultValue.Expression))
					return V->bUseCustomPrimitiveData && V->PrimitiveDataIndex == APSSceneActor::BakeColorPrimitiveIndex;
		return false;
	}

	// Compares every baked part with the ISM instance of the same primitive: transform, mesh, material, collision, shadow, colour, label, folder, tag.
	// Returns the number of parts compared; errors go to T with Tag.
	int32 CheckParts(FAutomationTestBase& T, const FString& Tag, UWorld* World, APSSceneActor* Scene, const FPSSceneOutput& Out, const PSBake::FResult& R, double XfTol = kXfTol)
	{
		TMap<FString, int32> InBucket, InGroup;
		int32 Compared = 0, XfBad = 0, MeshBad = 0, MatBad = 0, ColBad = 0, ShadowBad = 0, LabelBad = 0, FolderBad = 0, ColorBad = 0, NameExact = 0;
		double MaxXfErr = 0.0;
		if (R.Actors.Num() < Out.Prims.Num()) { T.AddError(Tag + TEXT(": fewer actors than parts")); return 0; }
		for (int32 I = 0; I < Out.Prims.Num(); I++)
		{
			const FPSPrimitive& P = Out.Prims[I];
			const FPSPartSpec Spec = APSSceneActor::DescribePart(P, Scene->ShadowMinSize);
			const int32 Idx = InBucket.FindOrAdd(Spec.BucketName)++;
			const int32 Num = ++InGroup.FindOrAdd(P.Group);
			const TObjectPtr<UInstancedStaticMeshComponent>* B = Scene->GetBuckets().Find(Spec.BucketName);
			const AStaticMeshActor* A = Cast<AStaticMeshActor>(R.Actors[I]);
			if (!B || !*B || !A) { T.AddError(FString::Printf(TEXT("%s: part %d has no bucket %s or actor"), *Tag, I, *Spec.BucketName)); continue; }
			const UInstancedStaticMeshComponent* C = *B;
			const UStaticMeshComponent* SM = A->GetStaticMeshComponent();
			Compared++;

			FTransform Inst;
			C->GetInstanceTransform(Idx, Inst, /*bWorldSpace=*/true);
			const FTransform Got = A->GetActorTransform();
			const double E = FMath::Max3((Got.GetLocation() - Inst.GetLocation()).GetAbsMax(), (Got.GetScale3D() - Inst.GetScale3D()).GetAbsMax(), (Got.GetRotation().GetAxisX() - Inst.GetRotation().GetAxisX()).GetAbsMax() + (Got.GetRotation().GetAxisZ() - Inst.GetRotation().GetAxisZ()).GetAbsMax());
			MaxXfErr = FMath::Max(MaxXfErr, E);
			if (E > XfTol) XfBad++;
			if (SM->GetStaticMesh() != C->GetStaticMesh()) MeshBad++;
			if (SM->GetMaterial(0) != C->GetMaterial(0)) MatBad++;
			if (SM->BodyInstance.GetCollisionEnabled(false) != C->BodyInstance.GetCollisionEnabled(false)) ColBad++; // BodyInstance.GetCollisionEnabled(false): the owner flag (collision of the hidden source actor) is ignored on purpose
			if ((SM->CastShadow != 0) != (C->CastShadow != 0)) ShadowBad++;
			const TArray<float>& Cpd = SM->GetDefaultCustomPrimitiveData().Data;
			for (int32 K = 0; K < 3; K++)
				if (!Cpd.IsValidIndex(APSSceneActor::BakeColorPrimitiveIndex + K) || !C->PerInstanceSMCustomData.IsValidIndex(Idx * 3 + K) || FMath::Abs((double)Cpd[APSSceneActor::BakeColorPrimitiveIndex + K] - C->PerInstanceSMCustomData[Idx * 3 + K]) > kColorTol) { ColorBad++; break; }
			if (A->GetActorLabel() != FString::Printf(TEXT("%s_%04d"), *P.Group, Num)) LabelBad++;
			if (A->GetFolderPath() != FName(*FString::Printf(TEXT("%s/%s"), PSBake::kRootFolder, *P.Group))) FolderBad++;
			if (A->GetName() == A->GetActorLabel()) NameExact++;
			if (!A->ActorHasTag(PSBake::kBakedTag) || !A->ActorHasTag(PSBake::SourceTag(Scene))) LabelBad++;
			if (A->GetClass() != AStaticMeshActor::StaticClass()) LabelBad++;
		}
		T.TestEqual(*(Tag + TEXT(" transform differs from ISM > tol")), XfBad, 0);
		T.TestEqual(*(Tag + TEXT(" mesh differs from ISM")), MeshBad, 0);
		T.TestEqual(*(Tag + TEXT(" material differs from ISM")), MatBad, 0);
		T.TestEqual(*(Tag + TEXT(" collision differs from ISM")), ColBad, 0);
		T.TestEqual(*(Tag + TEXT(" shadow differs from ISM")), ShadowBad, 0);
		T.TestEqual(*(Tag + TEXT(" colour (CustomPrimitiveData) differs from ISM")), ColorBad, 0);
		T.TestEqual(*(Tag + TEXT(" label / tag / class not as <Group>_<NNNN>")), LabelBad, 0);
		T.TestEqual(*(Tag + TEXT(" folder not ParametricScene/<Group>")), FolderBad, 0);
		T.AddInfo(FString::Printf(TEXT("%s: %d parts compared with ISM, max transform error %g; object name equals the label for %d of them (the rest got a numeric suffix from a name still held by an undo-able destroyed actor)"), *Tag, Compared, MaxXfErr, NameExact));
		T.TestEqual(*(Tag + TEXT(" parts compared with ISM = parts")), Compared, Out.Prims.Num());
		return Compared;
	}

	// Light / beam / ground actors against the runtime components; ring clearance against the baked structure. Numbers only.
	void CheckFx(FAutomationTestBase& T, const FString& Tag, UWorld* World, APSSceneActor* Scene, const FPSSceneOutput& Out, const PSBake::FResult& R)
	{
		T.TestEqual(*(Tag + TEXT(" lights baked")), R.Lights, 2);
		T.TestEqual(*(Tag + TEXT(" beams baked")), R.Beams, 1);
		T.TestEqual(*(Tag + TEXT(" ground baked")), R.Grounds, 1);
		const FName FxFolder(*FString::Printf(TEXT("%s/%s"), PSBake::kRootFolder, PSBake::kFxFolder));
		int32 LightIdx = 0;
		AStaticMeshActor* GroundA = nullptr;
		for (int32 I = Out.Prims.Num(); I < R.Actors.Num(); I++)
		{
			AActor* A = R.Actors[I];
			T.TestEqual(*(Tag + TEXT(" FX folder of ") + A->GetActorLabel()), A->GetFolderPath(), FxFolder);
			if (ALight* L = Cast<ALight>(A))
			{
				T.TestTrue(*(Tag + TEXT(" light label ") + L->GetActorLabel()), L->GetActorLabel() == FString::Printf(TEXT("Light_%04d"), LightIdx + 1));
				if (LightIdx < Scene->GetLights().Num() && Scene->GetLights()[LightIdx])
				{
					const ULightComponent* Rt = Scene->GetLights()[LightIdx];
					const ULightComponent* Bk = L->GetLightComponent();
					T.TestTrue(*(Tag + TEXT(" light location = runtime")), Bk->GetComponentLocation().Equals(Rt->GetComponentLocation(), kXfTol));
					T.TestTrue(*(Tag + TEXT(" light direction = runtime")), Bk->GetComponentRotation().Vector().Equals(Rt->GetComponentRotation().Vector(), 1e-5));
					T.TestTrue(*(Tag + TEXT(" light intensity = runtime")), FMath::IsNearlyEqual(Bk->Intensity, Rt->Intensity, 1e-3f));
					T.TestTrue(*(Tag + TEXT(" light colour = runtime")), Bk->GetLightColor().Equals(Rt->GetLightColor(), 1));
					T.TestEqual(*(Tag + TEXT(" light shadows = runtime")), Bk->CastShadows != 0, Rt->CastShadows != 0);
					const ULocalLightComponent* LBk = Cast<ULocalLightComponent>(Bk); const ULocalLightComponent* LRt = Cast<ULocalLightComponent>(Rt);
					if (LBk && LRt) T.TestTrue(*(Tag + TEXT(" light attenuation = runtime")), FMath::IsNearlyEqual(LBk->AttenuationRadius, LRt->AttenuationRadius, 1e-2f));
					const USpotLightComponent* SBk = Cast<USpotLightComponent>(Bk); const USpotLightComponent* SRt = Cast<USpotLightComponent>(Rt);
					T.TestEqual(*(Tag + TEXT(" light kind = runtime")), SBk != nullptr, SRt != nullptr);
					if (SBk && SRt) T.TestTrue(*(Tag + TEXT(" spot cone = runtime")), FMath::IsNearlyEqual(SBk->OuterConeAngle, SRt->OuterConeAngle, 1e-4f));
				}
				LightIdx++;
			}
			else if (AStaticMeshActor* S = Cast<AStaticMeshActor>(A))
			{
				if (A->GetActorLabel().StartsWith(TEXT("Beam_")) && Scene->GetBeams().Num() == 1)
				{
					const FTransform Bt = Scene->GetBeams()[0]->GetComponentTransform();
					T.TestTrue(*(Tag + TEXT(" beam transform = runtime")), S->GetActorTransform().GetLocation().Equals(Bt.GetLocation(), kXfTol) && S->GetActorTransform().GetScale3D().Equals(Bt.GetScale3D(), kXfTol) && S->GetActorTransform().GetRotation().GetAxisX().Equals(Bt.GetRotation().GetAxisX(), 1e-5));
					T.TestTrue(*(Tag + TEXT(" beam has no collision / shadow")), S->GetStaticMeshComponent()->GetCollisionEnabled() == ECollisionEnabled::NoCollision && !S->GetStaticMeshComponent()->CastShadow);
					const UMaterialInstanceDynamic* Mid = Cast<UMaterialInstanceDynamic>(S->GetStaticMeshComponent()->GetMaterial(0));
					const UMaterialInstanceDynamic* MidRt = Cast<UMaterialInstanceDynamic>(Scene->GetBeams()[0]->GetMaterial(0));
					FLinearColor C1, C2;
					T.TestTrue(*(Tag + TEXT(" beam material is a dynamic instance with BeamColor")), Mid && MidRt && Mid->GetVectorParameterValue(TEXT("BeamColor"), C1) && MidRt->GetVectorParameterValue(TEXT("BeamColor"), C2) && C1.Equals(C2, 1e-6f));
				}
				else if (A->GetActorLabel().StartsWith(TEXT("Ground_")) && Scene->GetGround())
				{
					GroundA = S;
					FTransform Gt; Scene->GetGround()->GetInstanceTransform(0, Gt, true);
					Gt = Scene->GetGround()->GetComponentTransform();
					T.TestTrue(*(Tag + TEXT(" ground transform = runtime")), S->GetActorLocation().Equals(Gt.GetLocation(), kXfTol));
					T.TestTrue(*(Tag + TEXT(" ground collides like the ISM ring")), S->GetStaticMeshComponent()->BodyInstance.GetCollisionEnabled(false) == Scene->GetGround()->BodyInstance.GetCollisionEnabled(false));
					const TArray<float>& Cpd = S->GetStaticMeshComponent()->GetDefaultCustomPrimitiveData().Data;
					const TArray<float>& Rt = Scene->GetGround()->PerInstanceSMCustomData;
					bool bSame = Cpd.Num() >= 3 && Rt.Num() >= 3;
					for (int32 K = 0; bSame && K < 3; K++) bSame = FMath::Abs(Cpd[K] - Rt[K]) <= kColorTol;
					T.TestTrue(*(Tag + TEXT(" ground colour = runtime")), bSame);
				}
			}
		}
		T.TestNotNull(*(Tag + TEXT(" ground actor")), GroundA);

		// Z-fighting of the ring (now a separate actor): its top plane must not coincide with any face of a structure part and no structural part may enter its volume.
		if (GroundA && Out.Ground.IsSet())
		{
			const FPSGroundRing& Ring = Out.Ground.GetValue();
			const double Top = GroundA->GetActorLocation().Z;
			const double Bottom = Top - PSWell::GroundRing::Depth * PSConvert::K;
			const double InnerCm = Ring.Inner * PSConvert::K;
			T.TestTrue(*(Tag + TEXT(" ring top = ground.Y * K - kGroundSinkCm")), FMath::Abs(Top - (Ring.Y * PSConvert::K - PSConvert::kGroundSinkCm)) < 1e-3);
			TMap<FString, int32> Inside;
			int32 Coplanar = 0;
			for (int32 I = 0; I < Out.Prims.Num(); I++)
			{
				const FPSPrimitive& P = Out.Prims[I];
				if (P.Shape == EPSShape::Template) continue; // gate blocks, like the ISM test
				const AStaticMeshActor* A = Cast<AStaticMeshActor>(R.Actors[I]);
				// Exact oriented-box corners (not their AABB: a rotated wall block would reach farther than it does).
				const FBox Local = A->GetStaticMeshComponent()->GetStaticMesh()->GetBoundingBox();
				double RMax = 0.0, ZMin = 1e18, ZMax = -1e18;
				for (int32 K = 0; K < 8; K++)
				{
					const FVector W = A->GetActorTransform().TransformPosition(FVector((K & 1) ? Local.Max.X : Local.Min.X, (K & 2) ? Local.Max.Y : Local.Min.Y, (K & 4) ? Local.Max.Z : Local.Min.Z));
					RMax = FMath::Max(RMax, FVector(W.X, W.Y, 0.0).Size()); ZMin = FMath::Min(ZMin, W.Z); ZMax = FMath::Max(ZMax, W.Z);
				}
				const bool bReaches = RMax > InnerCm;
				if (bReaches && ZMax > Bottom && ZMin < Top) Inside.FindOrAdd(P.Group)++;
				if (P.Group == TEXT("Gates") && bReaches && (FMath::Abs(ZMax - Top) < kRingFaceGap * PSConvert::K || FMath::Abs(ZMin - Top) < kRingFaceGap * PSConvert::K)) Coplanar++;
			}
			for (const TCHAR* G : { TEXT("Floor"), TEXT("Walls"), TEXT("Well"), TEXT("Hoist"), TEXT("Walkway") })
				T.TestEqual(*(Tag + TEXT(" baked ") + G + TEXT(" parts inside the ring volume")), Inside.FindRef(G), 0);
			T.TestEqual(*(Tag + TEXT(" gate faces coplanar with the ring top")), Coplanar, 0);
		}
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPSBakeTest, "ParametricScenes.Bake", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Runs the whole Bake scenario in a scratch EditorPreview world (see the file header). Tunable: nothing; the cases are the reference parameter sets.
bool FPSBakeTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false, TEXT("PSBakeTestWorld"));
	if (!World) { AddError(TEXT("cannot create the test world")); return false; }
	FWorldContext& Ctx = GEngine->CreateNewWorldContext(EWorldType::EditorPreview);
	Ctx.SetCurrentWorld(World);
	auto Cleanup = [&]() { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
	// parts at the defaults / at D180 H64 W36 (generator + PSPatches + PSFixups)
	const int32 kDefaultParts = PSTest::DrawnParts(44, 120, 22), kLargeParts = PSTest::DrawnParts(64, 180, 36);

	FActorSpawnParameters SP;
	SP.bDeferConstruction = true;
	APSSceneActor* Scene = World->SpawnActor<APSSceneActor>(APSSceneActor::StaticClass(), FTransform::Identity, SP);
	if (!Scene) { AddError(TEXT("cannot spawn APSSceneActor")); Cleanup(); return false; }
	Scene->Tags.Add(TEXT("PS_WellSanctuary"));
	Scene->FinishSpawning(FTransform::Identity);
	Scene->Rebuild();
	TestEqual(TEXT("ISM parts before Bake"), Scene->GetInstanceCount(), kDefaultParts);

	// Reference groups from expected.json (case 0 = the defaults).
	TMap<FString, int32> Expected;
	{
		TSharedPtr<FJsonObject> Root = PSTest::LoadExpectedJson();
		const TArray<TSharedPtr<FJsonValue>>* Cases = nullptr;
		if (Root.IsValid() && Root->TryGetArrayField(TEXT("cases"), Cases) && Cases->Num() > 0)
		{
			const TSharedPtr<FJsonObject>* Groups = nullptr;
			if ((*Cases)[0]->AsObject()->TryGetObjectField(TEXT("groups"), Groups))
				for (const TPair<FString, TSharedPtr<FJsonValue>>& KV : (*Groups)->Values) Expected.Add(KV.Key, (int32)KV.Value->AsNumber());
		}
		TestTrue(TEXT("expected.json has 12 groups"), Expected.Num() == kGroupCount);
	}

	const FPSSceneDef& Def = PSWell::GetSceneDef();
	auto Generate = [&](double H, double D, double W)
	{
		FPSParams P = PSTest::MakeParams(H, D, W);
		if (Def.Constrain) Def.Constrain(P);
		return PSFixups::BuildScene(Def, P, true, nullptr, true); // as Bake draws it (bAddFixups, bReplacePatches default)
	};
	// per group: the generator patches removed, the rocks / tufts added (PSPatches keeps the group of the patch)
	TMap<FString, int32> PatchDelta;
	{
		FPSParams P = PSTest::MakeParams(44, 120, 22);
		if (Def.Constrain) Def.Constrain(P);
		for (const FPSPrimitive& Pr : Def.Build(P).Prims) if (PSPatches::IsGeneratorPatch(Pr)) PatchDelta.FindOrAdd(Pr.Group)--;
		for (const FPSPrimitive& Pr : PSFixups::BuildScene(Def, P, false, nullptr, true).Prims) if (PSPatches::IsPatchPart(Pr)) PatchDelta.FindOrAdd(Pr.Group)++;
	}

	// ---- 1. Bake at the defaults
	FPSSceneOutput Out = Generate(44, 120, 22);
	const PSBake::FResult R1 = PSBake::Bake(Scene);
	TestTrue(TEXT("Bake ok: ") + R1.Error, R1.bOk);
	TestEqual(TEXT("[D120] part actors = parts"), R1.Parts, kDefaultParts);
	TestEqual(TEXT("[D120] part actors = parts (Out)"), R1.Parts, Out.Prims.Num());
	TestEqual(TEXT("[D120] baked actors with the tag = parts + 4 FX"), CountBaked(World), kDefaultParts + kFxActors);
	TestEqual(TEXT("[D120] first Bake replaced nothing"), R1.Replaced, 0);
	for (const TPair<FString, int32>& KV : Expected) // expected.json is the generator (= Roblox); the support parts of PSFixups are added to Hoist and Walkway
	{
		const int32 Extra = (KV.Key == TEXT("Hoist") ? PSFixups::kHoistCount : (KV.Key == TEXT("Walkway") ? PSFixups::kWalkwayCount : 0)) + PatchDelta.FindRef(KV.Key);
		TestEqual(*FString::Printf(TEXT("[D120] group %s = expected.json + fixups + patch parts - patches"), *KV.Key), R1.PerGroup.FindRef(KV.Key), KV.Value + Extra);
	}
	TestEqual(TEXT("[D120] no group besides the 12 expected"), R1.PerGroup.Num(), Expected.Num());
	CheckParts(*this, TEXT("[D120]"), World, Scene, Out, R1);
	CheckFx(*this, TEXT("[D120]"), World, Scene, Out, R1);
	TestTrue(TEXT("source is hidden in game"), Scene->IsHidden());
	TestTrue(TEXT("source is hidden in the editor"), Scene->IsTemporarilyHiddenInEditor());
	TestFalse(TEXT("source does not auto-rebuild"), Scene->bAutoRebuild);
	TestFalse(TEXT("source has no collision"), Scene->GetActorEnableCollision());
	TestTrue(TEXT("source is marked baked"), Scene->bBaked);
	TestTrue(TEXT("source is kept (not destroyed)"), IsValid(Scene) && Scene->GetInstanceCount() == kDefaultParts);
	AddInfo(FString::Printf(TEXT("Bake of %d parts + %d FX actors: %.1f ms"), R1.Parts, R1.Lights + R1.Beams + R1.Grounds, R1.Ms));

	// ---- 2. re-bake at other parameters: the old actors are replaced, not duplicated
	Scene->H = 64; Scene->D = 180; Scene->W = 36;
	// A baked source refuses Rebuild (the baked actors are the picture), so the ISM reference for the comparison is drawn with the flag lifted for this one call.
	// The flag goes back at once: Bake then keeps the bAutoRebuildBeforeBake / collision values saved by the first Bake.
	Scene->Rebuild();
	TestEqual(TEXT("[D180] a baked source refuses Rebuild: still the D120 drawing"), Scene->GetInstanceCount(), kDefaultParts);
	Scene->bBaked = false;
	Scene->Rebuild();
	Scene->bBaked = true;
	Out = Generate(64, 180, 36);
	const PSBake::FResult R2 = PSBake::Bake(Scene);
	TestTrue(TEXT("re-Bake ok: ") + R2.Error, R2.bOk);
	TestEqual(TEXT("[D180] part actors = parts"), R2.Parts, kLargeParts);
	TestEqual(TEXT("[D180] re-Bake replaced the old actors"), R2.Replaced, kDefaultParts + kFxActors);
	TestEqual(TEXT("[D180] baked actors with the tag = parts + 4 FX (no duplicates)"), CountBaked(World), kLargeParts + kFxActors);
	CheckParts(*this, TEXT("[D180]"), World, Scene, Out, R2);
	CheckFx(*this, TEXT("[D180]"), World, Scene, Out, R2);
	TMap<FString, int32> Labels;
	bool bDup = false;
	for (TActorIterator<AActor> It(World); It; ++It) if (It->ActorHasTag(PSBake::kBakedTag)) { int32& N = Labels.FindOrAdd(It->GetActorLabel()); if (++N > 1) bDup = true; }
	TestFalse(TEXT("[D180] no duplicate labels"), bDup);
	AddInfo(FString::Printf(TEXT("re-Bake of %d parts (replaced %d): %.1f ms"), R2.Parts, R2.Replaced, R2.Ms));

	// ---- 3. same parameters again: still no duplicates and the same counts
	const PSBake::FResult R3 = PSBake::Bake(Scene);
	TestEqual(TEXT("repeat Bake: actors with the tag"), CountBaked(World), kLargeParts + kFxActors);
	TestEqual(TEXT("repeat Bake: replaced"), R3.Replaced, kLargeParts + kFxActors);

	// ---- 4. undo / redo of the last Bake (one transaction)
	if (GEditor && GEditor->Trans)
	{
		const bool bUndone = GEditor->UndoTransaction();
		TestTrue(TEXT("undo of the Bake transaction"), bUndone);
		TestEqual(TEXT("after undo the previous bake (from the 2nd Bake) is back"), CountBaked(World), kLargeParts + kFxActors);
		const bool bRedone = GEditor->RedoTransaction();
		TestTrue(TEXT("redo of the Bake transaction"), bRedone);
		TestEqual(TEXT("after redo: actors with the tag"), CountBaked(World), kLargeParts + kFxActors);
	}
	else AddWarning(TEXT("no undo buffer (GEditor->Trans) in this run: undo not checked"));

	// ---- 5. Unbake
	const PSBake::FResult U = PSBake::Unbake(Scene);
	TestTrue(TEXT("Unbake ok"), U.bOk);
	TestEqual(TEXT("Unbake removed all baked actors"), CountBaked(World), 0);
	TestFalse(TEXT("source visible again"), Scene->IsHidden() || Scene->IsTemporarilyHiddenInEditor());
	TestTrue(TEXT("source auto-rebuilds again"), Scene->bAutoRebuild);
	TestTrue(TEXT("source collision restored"), Scene->GetActorEnableCollision());
	TestFalse(TEXT("source no longer baked"), Scene->bBaked);
	TestEqual(TEXT("source draws 3778 instances"), Scene->GetInstanceCount(), kLargeParts);

	// ---- 6. materials read the colour from CustomPrimitiveData
	TestTrue(TEXT("M_PS_Base reads BakeColor from CustomPrimitiveData when it is not an instance"), ReadsPrimitiveColor(TEXT("/ParametricScenes/Materials/M_PS_Base.M_PS_Base")));
	TestTrue(TEXT("M_PS_Neon reads BakeColor from CustomPrimitiveData when it is not an instance"), ReadsPrimitiveColor(TEXT("/ParametricScenes/Materials/M_PS_Neon.M_PS_Neon")));

	// ---- 6b. Unbake of an actor that is not baked does nothing; the collision flag the source had before Bake comes back (also when it was OFF)
	{
		const PSBake::FResult Again = PSBake::Unbake(Scene);
		TestFalse(TEXT("Unbake without bBaked is refused"), Again.bOk);
		TestTrue(TEXT("Unbake without bBaked changed nothing"), Scene->bAutoRebuild && Scene->GetActorEnableCollision() && !Scene->bBaked);
		Scene->SetActorEnableCollision(false);
		TestTrue(TEXT("Bake with a source that had collision off"), PSBake::Bake(Scene).bOk);
		PSBake::Unbake(Scene);
		TestFalse(TEXT("Unbake restores the previous collision flag (off)"), Scene->GetActorEnableCollision());
		Scene->SetActorEnableCollision(true);

		// Unbake rebuilds UNCONDITIONALLY: with bAutoRebuild off the ISM picture must still come back, from the CURRENT H / D / W (changed while baked), and bAutoRebuild stays off.
		// While baked, Rebuild() is refused (the old picture is kept, the call only warns).
		Scene->bAutoRebuild = false;
		TestTrue(TEXT("Bake with bAutoRebuild off"), PSBake::Bake(Scene).bOk);
		Scene->H = 44.0; Scene->D = 120.0; Scene->W = 22.0;
		Scene->Rebuild();
		TestEqual(TEXT("baked: Rebuild is refused, the instance count did not change"), Scene->GetInstanceCount(), kLargeParts);
		const PSBake::FResult Off = PSBake::Unbake(Scene);
		TestTrue(TEXT("Unbake with bAutoRebuild off ok"), Off.bOk);
		TestFalse(TEXT("bAutoRebuild stays off after Unbake"), Scene->bAutoRebuild);
		TestEqual(TEXT("Unbake rebuilt although bAutoRebuild is off: instances of the CURRENT H/D/W"), Scene->GetInstanceCount(), kDefaultParts);
		Scene->bAutoRebuild = true;
	}

	// ---- 7. a rotated and UNIFORMLY scaled source: baked parts = ISM instances of the same source
	Scene->Destroy();
	{
		const FTransform RotXf(FRotator(10.0, 35.0, -20.0).Quaternion(), FVector(1234.0, -567.0, 89.0), FVector(kRotatedSourceScale));
		FActorSpawnParameters SP2;
		SP2.bDeferConstruction = true;
		APSSceneActor* Rot = World->SpawnActor<APSSceneActor>(APSSceneActor::StaticClass(), RotXf, SP2);
		if (TestNotNull(TEXT("rotated source spawned"), Rot))
		{
			Rot->FinishSpawning(RotXf);
			Rot->Rebuild();
			const FPSSceneOutput OutRot = Generate(44, 120, 22);
			const PSBake::FResult RR = PSBake::Bake(Rot);
			TestTrue(TEXT("Bake of a rotated, scaled source ok: ") + RR.Error, RR.bOk);
			TestEqual(TEXT("[rotated] part actors"), RR.Parts, kDefaultParts);
			CheckParts(*this, TEXT("[rotated x1.5]"), World, Rot, OutRot, RR, kRotatedXfTol);
			Rot->Destroy();
		}
		// Non-uniform scale: Bake still works but warns (an FTransform cannot hold the shear of a rotated part under a non-uniform parent scale). Not compared with the ISM on purpose.
		const FTransform SkewXf(FQuat::Identity, FVector::ZeroVector, FVector(1.0, 1.3, 1.0));
		APSSceneActor* Skew = World->SpawnActor<APSSceneActor>(APSSceneActor::StaticClass(), SkewXf, SP2);
		if (TestNotNull(TEXT("non-uniform source spawned"), Skew))
		{
			Skew->FinishSpawning(SkewXf);
			const PSBake::FResult RS = PSBake::Bake(Skew);
			TestTrue(TEXT("Bake of a non-uniformly scaled source still succeeds (with a warning in the log)"), RS.bOk && RS.Parts == kDefaultParts);
			Skew->Destroy();
		}
	}
	Cleanup();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPSBakeLevelTest, "ParametricScenes.BakeLevel", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Console route in the real level: runs the console commands `ps.Bake` and `ps.Unbake` through GEngine->Exec (the same path as the editor console; an automation
// test is how MCP reaches them), checks the baked actor counts and that Unbake gives the live APSSceneActor back, and NEVER saves the level.
// It never throws the user's work away: if L_WellSanctuary is already the open level it is used as it is (skipped with a warning when it has unsaved changes);
// if another level is open and has unsaved changes the test is skipped and nothing is loaded (an untitled /Temp/Untitled level is disposable and does not count).
// Unbake and the dirty flag are restored on every exit path (scope guard), including a failed check. Nothing to tune.
bool FPSBakeLevelTest::RunTest(const FString& Parameters)
{
	const int32 kDefaultParts = PSTest::DrawnParts(44, 120, 22); // generator + PSPatches + PSFixups at the defaults
	const TCHAR* const kLevelPackage = TEXT("/ParametricScenes/Maps/L_WellSanctuary");
	const FString File = FPackageName::LongPackageNameToFilename(kLevelPackage, FPackageName::GetMapPackageExtension());
	if (!FPaths::FileExists(File)) { AddError(TEXT("level file is missing: ") + File); return false; }

	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	const FString OpenName = World ? World->GetOutermost()->GetName() : FString();
	const bool bIsOurLevel = OpenName == kLevelPackage;
	const bool bDisposable = OpenName.StartsWith(TEXT("/Temp/Untitled"));
	if (World && World->GetOutermost()->IsDirty() && !bDisposable)
	{
		AddWarning(FString::Printf(TEXT("BakeLevel skipped: the open level %s has unsaved changes; save it first (nothing was loaded or changed)"), *OpenName));
		return true;
	}
	if (!bIsOurLevel)
	{
		World = UEditorLoadingAndSavingUtils::LoadMap(File);
		if (!World) { AddError(TEXT("cannot open the level")); return false; }
	}
	const bool bWasDirty = World->GetOutermost()->IsDirty();

	APSSceneActor* Scene = nullptr;
	for (TActorIterator<APSSceneActor> It(World); It; ++It) if (It->Tags.Contains(TEXT("PS_WellSanctuary"))) { Scene = *It; break; }
	if (!Scene) { AddError(TEXT("no actor tagged PS_WellSanctuary in the level")); return false; }

	// Scope guard: whatever happens below, give the live scene actor back and put the dirty flag as it was (the level is never saved by this test).
	ON_SCOPE_EXIT
	{
		if (IsValid(Scene) && Scene->bBaked) GEngine->Exec(World, TEXT("ps.Unbake"));
		if (bWasDirty) World->GetOutermost()->MarkPackageDirty(); else World->GetOutermost()->ClearDirtyFlag();
	};

	TestEqual(TEXT("[level] ISM parts before ps.Bake"), Scene->GetInstanceCount(), kDefaultParts);
	TestEqual(TEXT("[level] no baked actors in the level"), CountBaked(World), 0);

	const double T0 = FPlatformTime::Seconds();
	TestTrue(TEXT("[level] console command ps.Bake is registered"), GEngine->Exec(World, TEXT("ps.Bake")));
	AddInfo(FString::Printf(TEXT("ps.Bake in the level: %.1f ms"), (FPlatformTime::Seconds() - T0) * 1000.0));
	TestEqual(TEXT("[level] ps.Bake: parts + FX actors"), CountBaked(World), kDefaultParts + kFxActors);
	TestTrue(TEXT("[level] the source actor is kept and hidden"), IsValid(Scene) && Scene->IsHidden() && Scene->bBaked && !Scene->bAutoRebuild);
	int32 InFolder = 0;
	for (TActorIterator<AStaticMeshActor> It(World); It; ++It) if (It->ActorHasTag(PSBake::kBakedTag) && It->GetFolderPath().ToString().StartsWith(PSBake::kRootFolder)) InFolder++;
	TestEqual(TEXT("[level] parts + beam + ground are in ParametricScene/..."), InFolder, kDefaultParts + kBeamAndGround);
	GEngine->Exec(World, TEXT("ps.Bake")); // repeat: replaced, not duplicated
	TestEqual(TEXT("[level] second ps.Bake does not duplicate"), CountBaked(World), kDefaultParts + kFxActors);

	GEngine->Exec(World, TEXT("ps.Unbake"));
	TestEqual(TEXT("[level] ps.Unbake removes the baked actors"), CountBaked(World), 0);
	TestTrue(TEXT("[level] the live APSSceneActor is back (visible, auto-rebuild, default instance count)"), IsValid(Scene) && !Scene->IsHidden() && !Scene->bBaked && Scene->bAutoRebuild && Scene->GetInstanceCount() == kDefaultParts);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
