// Bake of the Well Sanctuary scene into level actors. See Bake/PSBake.h and docs/ue-port/spec.md section 9.
// Geometry / rules are the SAME as the ISM drawing: transforms from PSLayers::ToUETransforms (PSConvert::ToUETransform + the anti z-fighting lift), mesh / material / shadow / collision / colour from
// APSSceneActor::DescribePart, light / beam / ground from the same PSConvert calls as SyncLights / SyncBeams / SyncGround.
#include "Bake/PSBake.h"

#include "Adapter/PSConvert.h"
#include "Adapter/PSFixups.h"
#include "Adapter/PSLayers.h"
#include "Adapter/PSSceneActor.h"
#include "Components/LightComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SpotLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "Engine/CollisionProfile.h"
#include "Engine/PointLight.h"
#include "Engine/Selection.h"
#include "Engine/SpotLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "ScopedTransaction.h"
#include "Scenes/PSWellSanctuary.h"

DEFINE_LOG_CATEGORY_STATIC(LogPSBake, Log, All);

namespace PSBake
{
	const TCHAR* const kRootFolder = TEXT("ParametricScene");
	const TCHAR* const kFxFolder = TEXT("FX");
	const TCHAR* const kBakedTag = TEXT("PS_Baked");
	const TCHAR* const kSourceTagPrefix = TEXT("PS_BakeSrc:");

	namespace
	{
		// Label `<Prefix>_<NNNN>` (number from 1, kLabelDigits digits). Changeable: kLabelDigits.
		FString MakeLabel(const FString& Prefix, int32 Number)
		{
			return FString::Printf(TEXT("%s_%0*d"), *Prefix, kLabelDigits, Number);
		}

		// Outliner folder for a group: <Root>/<Group> (Root = ParametricScene, see RootFolderOf).
		FName GroupFolder(const FString& Root, const FString& Group)
		{
			return FName(*FString::Printf(TEXT("%s/%s"), *Root, *Group));
		}

		// Spawns a deferred actor of class T with the label, the folder, the tags and the same level as the source scene actor. Properties
		// of its components are set by the caller BEFORE FinishSpawning (cheaper: nothing is registered yet). Manually changeable: the tags.
		template <class T>
		T* SpawnDeferred(UWorld* World, ULevel* Level, const FTransform& Xf, const FString& Label, const FName& Folder, const FName& SourceTag)
		{
			FActorSpawnParameters Sp;
			Sp.Name = FName(*Label);
			Sp.NameMode = FActorSpawnParameters::ESpawnActorNameMode::Requested; // object name = label when free, else made unique; the LABEL is always exact
			Sp.OverrideLevel = Level;
			Sp.ObjectFlags = RF_Transactional;
			Sp.bDeferConstruction = true;
			Sp.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			T* A = World->SpawnActor<T>(T::StaticClass(), Xf, Sp);
			if (!A) return nullptr;
			A->Tags.Add(kBakedTag);
			A->Tags.Add(SourceTag);
			return A;
		}

		// Finishes a deferred actor: transform, label (not marked dirty one by one), Outliner folder. bForceTransform: lights (their root has its own rotation).
		void Finish(AActor* A, const FTransform& Xf, const FString& Label, const FName& Folder, bool bForceTransform = false)
		{
			A->FinishSpawning(Xf);
			if (bForceTransform) A->SetActorTransform(Xf, false, nullptr, ETeleportType::TeleportPhysics); // ASpotLight composes its own -90 pitch root rotation with the spawn transform: set it exactly
			A->SetActorLabel(Label, /*bMarkDirty=*/false);
			A->SetFolderPath(Folder);
		}

		// Sets the collision of a baked mesh the way the ISM bucket has it: decor = none, otherwise BlockAll + QueryAndPhysics. Changeable: the profile.
		void ApplyCollision(UStaticMeshComponent* C, bool bCollision)
		{
			if (bCollision)
			{
				C->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
				C->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
			}
			else { C->SetCollisionProfileName(UCollisionProfile::NoCollision_ProfileName); C->SetCollisionEnabled(ECollisionEnabled::NoCollision); }
		}

		// Loads a mesh / material asset the adapter draws with (same paths as the actor); null + error if missing.
		template <class T>
		T* LoadPS(const FString& Name, bool bMesh)
		{
			const FString Path = bMesh ? APSSceneActor::MeshPath(Name) : APSSceneActor::MaterialPath(Name);
			T* O = LoadObject<T>(nullptr, *Path, nullptr, LOAD_Quiet | LOAD_NoWarn);
			if (!O) UE_LOG(LogPSBake, Error, TEXT("asset not found: %s (run adapters/unreal/scripts/make_assets.ps1)"), *Path);
			return O;
		}
	}

	// Tag naming the source: PS_BakeSrc:<actor name>.
	FName SourceTag(const APSSceneActor* Scene)
	{
		return FName(*(FString(kSourceTagPrefix) + Scene->GetName()));
	}

	// Actors baked from Scene: tag PS_Baked + SourceTag, searched in the world of the scene actor (not only its level).
	TArray<AActor*> FindBaked(const APSSceneActor* Scene)
	{
		TArray<AActor*> Out;
		if (!Scene || !Scene->GetWorld()) return Out;
		const FName Src = SourceTag(Scene);
		for (TActorIterator<AActor> It(Scene->GetWorld()); It; ++It)
			if (It->ActorHasTag(kBakedTag) && It->ActorHasTag(Src)) Out.Add(*It);
		return Out;
	}

	// The scene actor for a console command: the selected APSSceneActor, else the only one of the editor world.
	APSSceneActor* PickSceneActor(UWorld* World, FString& Error)
	{
		if (!World) { Error = TEXT("no editor world"); return nullptr; }
		if (GEditor)
			for (FSelectionIterator It = GEditor->GetSelectedActorIterator(); It; ++It)
				if (APSSceneActor* A = Cast<APSSceneActor>(*It)) return A;
		TArray<APSSceneActor*> All;
		for (TActorIterator<APSSceneActor> It(World); It; ++It) All.Add(*It);
		if (All.Num() == 1) return All[0];
		Error = All.Num() == 0 ? TEXT("no PS Scene Actor in the level") : TEXT("several PS Scene Actors: select one");
		return nullptr;
	}

	// Removes Actors from the world (undoable; the caller owns the transaction). Returns how many were destroyed.
	static int32 DestroyAll(UWorld* World, const TArray<AActor*>& Actors)
	{
		int32 N = 0;
		for (AActor* A : Actors)
			if (IsValid(A) && World->EditorDestroyActor(A, /*bShouldModifyLevel=*/true)) N++;
		return N;
	}

	// Outliner root folder of one source: `ParametricScene` when the world has a single APSSceneActor, `ParametricScene/<source name>` when it has several
	// (so two sources never share a folder; labels <Group>_<NNNN> are per source and may repeat between sources, the tag PS_BakeSrc:<name> tells them apart).
	static FString RootFolderOf(const APSSceneActor* Scene)
	{
		int32 Sources = 0;
		for (TActorIterator<APSSceneActor> It(Scene->GetWorld()); It; ++It) Sources++;
		return Sources > 1 ? FString::Printf(TEXT("%s/%s"), kRootFolder, *Scene->GetName()) : FString(kRootFolder);
	}

	// Bake. Steps: (1) generate from H / D / W (Constrain, Build) like Rebuild; (2) transaction, remove the old baked actors of this source;
	// (3) one AStaticMeshActor per part, in primitive order, label <Group>_<NNNN>, folder <Root>/<Group>; (4) lights, beam, ground in
	// <Root>/FX; (5) hide the source. Any failure in (2)-(4) cancels the whole transaction (nothing half-baked stays) and returns the error.
	// Manually changeable: ShadowMinSize / KSpot / KPoint / bShow* / GroundColor on the scene actor; kFxReserve below.
	FResult Bake(APSSceneActor* Scene)
	{
		// Slots reserved in the actor list for the FX actors (2 lights + beam + ground, a few spare). Tunable.
		constexpr int32 kFxReserve = 8;
		FResult R;
		const double T0 = FPlatformTime::Seconds();
		if (!IsValid(Scene) || !Scene->GetWorld()) { R.Error = TEXT("no scene actor / world"); return R; }
		UWorld* World = Scene->GetWorld();
		ULevel* Level = Scene->GetLevel();
		const FTransform SrcXf = Scene->GetActorTransform();
		const FName Src = SourceTag(Scene);
		const FString Root = RootFolderOf(Scene);
		if (!SrcXf.GetScale3D().Equals(FVector(SrcXf.GetScale3D().X), 1e-4))
			UE_LOG(LogPSBake, Warning, TEXT("Bake %s: the source actor has a NON-uniform scale %s; baked parts compose rotation and scale as one FTransform, which cannot hold the shear the ISM draws, so rotated parts deviate. Use a uniform scale."), *Scene->GetName(), *SrcXf.GetScale3D().ToString());

		// (1) generator, same as APSSceneActor::Rebuild (Constrain first; the property W is left as it is).
		const FPSSceneDef& Def = PSWell::GetSceneDef();
		FPSParams P = PSDefaults(Def);
		P.Add(TEXT("H"), Scene->H); P.Add(TEXT("D"), Scene->D); P.Add(TEXT("W"), Scene->W);
		if (Def.Constrain) Def.Constrain(P);
		const FPSSceneOutput Out = PSFixups::BuildScene(Def, P, Scene->bAddFixups, nullptr, Scene->bReplacePatches); // generator + rocks / tufts (bReplacePatches) + the support parts (bAddFixups), the same function as Rebuild

		// Assets (meshes / materials by name) loaded once; a missing one is an error BEFORE anything is touched. M_PS_Beam only if a beam is drawn.
		TMap<FString, UObject*> Assets;
		for (const FString& Name : APSSceneActor::AllAssetNames())
			Assets.Add(Name, Name.StartsWith(TEXT("SM_")) ? (UObject*)LoadPS<UStaticMesh>(Name, true) : (UObject*)LoadPS<UMaterialInterface>(Name, false));
		if (Scene->bShowBeam && Out.Beams.Num() > 0) Assets.Add(TEXT("M_PS_Beam"), LoadPS<UMaterialInterface>(TEXT("M_PS_Beam"), false));
		for (const TPair<FString, UObject*>& KV : Assets)
			if (!KV.Value) { R.Error = TEXT("missing asset ") + KV.Key; UE_LOG(LogPSBake, Error, TEXT("Bake: %s"), *R.Error); return R; }

		FScopedTransaction Tx(NSLOCTEXT("ParametricScenes", "Bake", "Bake Parametric Scene"));
		// Cancels the transaction (it reverts the spawned actors and the destroyed old ones) and returns the error. Nothing to tune.
		auto Fail = [&](const FString& Msg) -> FResult
		{
			Tx.Cancel();
			FResult F;
			F.Error = Msg;
			UE_LOG(LogPSBake, Error, TEXT("Bake %s failed, transaction cancelled: %s"), *Scene->GetName(), *Msg);
			return F;
		};
		Scene->Modify();
		R.Replaced = DestroyAll(World, FindBaked(Scene));
		if (GEditor) GEditor->SelectNone(false, true, false);

		// (3) parts
		TMap<FString, int32> Counter;
		R.Actors.Reserve(Out.Prims.Num() + kFxReserve);
		const TArray<FTransform> PartXf = PSLayers::ToUETransforms(Out); // the same transforms as the ISM buckets (PSConvert + the anti z-fighting lift)
		for (int32 PrimIdx = 0; PrimIdx < Out.Prims.Num(); PrimIdx++)
		{
			const FPSPrimitive& Prim = Out.Prims[PrimIdx];
			const FPSPartSpec Spec = APSSceneActor::DescribePart(Prim, Scene->ShadowMinSize);
			const int32 Number = ++Counter.FindOrAdd(Prim.Group);
			const FString Label = MakeLabel(Prim.Group, Number);
			const FName Folder = GroupFolder(Root, Prim.Group);
			const FTransform Xf = PartXf[PrimIdx] * SrcXf;
			AStaticMeshActor* A = SpawnDeferred<AStaticMeshActor>(World, Level, Xf, Label, Folder, Src);
			if (!A) return Fail(TEXT("cannot spawn ") + Label);
			UStaticMeshComponent* C = A->GetStaticMeshComponent();
			C->SetMobility(EComponentMobility::Static);
			C->SetStaticMesh(Cast<UStaticMesh>(Assets[Spec.MeshName]));
			C->SetMaterial(0, Cast<UMaterialInterface>(Assets[Spec.MaterialName]));
			C->SetDefaultCustomPrimitiveDataVector4(APSSceneActor::BakeColorPrimitiveIndex, FVector4(Spec.Color.R, Spec.Color.G, Spec.Color.B, 1.0));
			C->SetCastShadow(Spec.bCastShadow);
			C->SetCanEverAffectNavigation(false);
			ApplyCollision(C, Spec.bCollision);
			Finish(A, Xf, Label, Folder);
			R.Actors.Add(A);
			R.Parts++;
			R.PerGroup.FindOrAdd(Prim.Group)++;
		}

		// (4) FX: lights, beam, ground (respecting the bShow* flags of the scene actor)
		const FName Fx = FName(*FString::Printf(TEXT("%s/%s"), *Root, kFxFolder));
		if (Scene->bShowLights)
			for (const FPSLight& L : Out.Lights)
			{
				const PSConvert::FPSUELight U = PSConvert::ToUELight(L, Scene->KSpot, Scene->KPoint);
				const FTransform Xf = FTransform(U.Rotation, U.Location) * SrcXf;
				const FString Label = MakeLabel(TEXT("Light"), ++R.Lights);
				ALight* A = U.bIsSpot ? (ALight*)SpawnDeferred<ASpotLight>(World, Level, Xf, Label, Fx, Src) : (ALight*)SpawnDeferred<APointLight>(World, Level, Xf, Label, Fx, Src);
				if (!A) return Fail(TEXT("cannot spawn ") + Label);
				ULightComponent* LC = A->GetLightComponent();
				LC->SetMobility(EComponentMobility::Movable); // like the runtime lights
				if (ULocalLightComponent* Local = Cast<ULocalLightComponent>(LC))
				{
					Local->IntensityUnits = ELightUnits::Candelas; // before the intensity
					Local->SetAttenuationRadius((float)U.AttenuationRadius);
				}
				LC->SetLightColor(U.Color, /*bSRGB=*/false);
				LC->SetIntensity((float)U.Intensity);
				LC->SetCastShadows(L.Shadows.Get(false));
				if (USpotLightComponent* Spot = Cast<USpotLightComponent>(LC))
				{
					Spot->SetInnerConeAngle(0.0f);
					Spot->SetOuterConeAngle((float)U.OuterConeAngle);
				}
				Finish(A, Xf, Label, Fx, /*bForceTransform=*/true);
				R.Actors.Add(A);
			}
		if (Scene->bShowBeam)
			for (const FPSBeam& B : Out.Beams)
			{
				if ((B.To - B.From).SizeSquared() <= 1e-12 || B.W1 <= 0.0) continue; // degenerate, as in SyncBeams
				const FVector A0 = PSConvert::ToUE(B.From), E = PSConvert::ToUE(B.To);
				const double LenScale = (B.To - B.From).Size() * (1.0 + APSSceneActor::kBeamExtendFraction) * PSConvert::K / PSConvert::kUnitMeshCm;
				const double WScale = B.W1 * PSConvert::K / PSConvert::kUnitMeshCm;
				const FTransform Xf = FTransform(FRotationMatrix::MakeFromX(E - A0).ToQuat(), A0, FVector(LenScale, WScale, WScale)) * SrcXf;
				const FString Label = MakeLabel(TEXT("Beam"), ++R.Beams);
				AStaticMeshActor* A = SpawnDeferred<AStaticMeshActor>(World, Level, Xf, Label, Fx, Src);
				if (!A) return Fail(TEXT("cannot spawn ") + Label);
				UStaticMeshComponent* C = A->GetStaticMeshComponent();
				C->SetMobility(EComponentMobility::Static);
				C->SetStaticMesh(Cast<UStaticMesh>(Assets[TEXT("SM_PS_BeamCone")]));
				ApplyCollision(C, false);
				C->SetCastShadow(false);
				C->SetCanEverAffectNavigation(false);
				// Beam colour is a vector parameter of M_PS_Beam: one dynamic instance per beam (there is one beam). M_PS_Beam was loaded (and checked) above.
				UMaterialInstanceDynamic* Mid = UMaterialInstanceDynamic::Create(Cast<UMaterialInterface>(Assets[TEXT("M_PS_Beam")]), C);
				Mid->SetVectorParameterValue(TEXT("BeamColor"), FLinearColor((float)PSConvert::SRGBToLinear(B.Color.X), (float)PSConvert::SRGBToLinear(B.Color.Y), (float)PSConvert::SRGBToLinear(B.Color.Z)));
				C->SetMaterial(0, Mid);
				Finish(A, Xf, Label, Fx);
				R.Actors.Add(A);
			}
		if (Scene->bShowGround && Out.Ground.IsSet())
		{
			const FTransform Xf = FTransform(PSConvert::ToUEGroundRing(Out.Ground.GetValue().Y)) * SrcXf; // sunk by kGroundSinkCm, like SyncGround
			const FString Label = MakeLabel(TEXT("Ground"), ++R.Grounds);
			AStaticMeshActor* A = SpawnDeferred<AStaticMeshActor>(World, Level, Xf, Label, Fx, Src);
			if (!A) return Fail(TEXT("cannot spawn ") + Label);
			UStaticMeshComponent* C = A->GetStaticMeshComponent();
			C->SetMobility(EComponentMobility::Static);
			C->SetStaticMesh(Cast<UStaticMesh>(Assets[TEXT("SM_PS_GroundRing")]));
			C->SetMaterial(0, Cast<UMaterialInterface>(Assets[TEXT("MI_PS_Grass")]));
			const FColor G = Scene->GroundColor;
			C->SetDefaultCustomPrimitiveDataVector4(APSSceneActor::BakeColorPrimitiveIndex, FVector4(PSConvert::SRGBToLinear(G.R / 255.0), PSConvert::SRGBToLinear(G.G / 255.0), PSConvert::SRGBToLinear(G.B / 255.0), 1.0));
			C->SetCastShadow(false);
			C->SetCanEverAffectNavigation(false);
			ApplyCollision(C, true); // like the ISM ring
			Finish(A, Xf, Label, Fx);
			R.Actors.Add(A);
		}

		// (5) the source: not deleted, only silenced. Unbake reverses all of it (the previous values are kept in the actor).
		if (!Scene->bBaked)
		{
			Scene->bAutoRebuildBeforeBake = Scene->bAutoRebuild;
			Scene->bActorCollisionBeforeBake = Scene->GetActorEnableCollision();
		}
		Scene->bAutoRebuild = false;
		Scene->bBaked = true;
		Scene->SetActorHiddenInGame(true);
		Scene->SetIsTemporarilyHiddenInEditor(true);
		Scene->SetActorEnableCollision(false);

		R.bOk = true;
		R.Ms = (FPlatformTime::Seconds() - T0) * 1000.0;
		UE_LOG(LogPSBake, Display, TEXT("Bake %s: %d parts in %d groups, %d lights, %d beams, %d ground, %d old actors replaced, %.1f ms"),
			*Scene->GetName(), R.Parts, R.PerGroup.Num(), R.Lights, R.Beams, R.Grounds, R.Replaced, R.Ms);
		return R;
	}

	// Unbake: does nothing (and says so) if the actor is not baked. Otherwise removes the baked actors and restores the source (visible, the collision flag
	// and bAutoRebuild as they were before Bake) and rebuilds its ISM drawing.
	FResult Unbake(APSSceneActor* Scene)
	{
		FResult R;
		const double T0 = FPlatformTime::Seconds();
		if (!IsValid(Scene) || !Scene->GetWorld()) { R.Error = TEXT("no scene actor / world"); return R; }
		if (!Scene->bBaked) { R.Error = TEXT("the scene actor is not baked, nothing to do"); UE_LOG(LogPSBake, Warning, TEXT("Unbake %s: %s"), *Scene->GetName(), *R.Error); return R; }
		FScopedTransaction Tx(NSLOCTEXT("ParametricScenes", "Unbake", "Unbake Parametric Scene"));
		Scene->Modify();
		R.Replaced = DestroyAll(Scene->GetWorld(), FindBaked(Scene));
		Scene->bAutoRebuild = Scene->bAutoRebuildBeforeBake;
		Scene->bBaked = false;
		Scene->SetActorHiddenInGame(false);
		Scene->SetIsTemporarilyHiddenInEditor(false);
		Scene->SetActorEnableCollision(Scene->bActorCollisionBeforeBake);
		Scene->Rebuild(); // unconditional (also with bAutoRebuild off): the ISM picture must come back, bBaked is already false
		R.bOk = true;
		R.Ms = (FPlatformTime::Seconds() - T0) * 1000.0;
		UE_LOG(LogPSBake, Display, TEXT("Unbake %s: %d actors removed, %.1f ms"), *Scene->GetName(), R.Replaced, R.Ms);
		return R;
	}
}
