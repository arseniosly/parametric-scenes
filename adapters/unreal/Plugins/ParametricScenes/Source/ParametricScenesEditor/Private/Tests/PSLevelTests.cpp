// Test ParametricScenes.ActorLevel: the real level /ParametricScenes/Maps/L_WellSanctuary opened in the editor (it never passes vacuously:
// a missing level file, a failed load or a missing actor tagged PS_WellSanctuary is an error).
// Checks: PSTest::CheckActor on the loaded actor (defaults: 2720 parts, 35 buckets + the ground ring = 36 ISM components, no duplicates, no NaN);
// a series of property edits (H, D, KSpot there and back through PostEditChangeProperty and RerunConstructionScripts) does not grow the
// number of ISM components; after saving the level and opening it again the counts are the same; the level package depends on every
// SM_PS_* mesh and MI_PS_* material (hard references saved with the actor, so a packaged game contains them). T8: PS_ViewController (linked, 7 input actions), PS_Camera (constrained 36 x 20.25), IMC_PS with 7 mappings, GameMode override APSGameMode.
#include "Misc/AutomationTest.h"

#include "Adapter/PSFixups.h"
#include "Adapter/PSSceneActor.h"
#include "View/PSViewController.h"
#include "View/PSGameMode.h"
#include "CineCameraActor.h"
#include "CineCameraComponent.h"
#include "InputMappingContext.h"
#include "InputAction.h"
#include "InputCoreTypes.h"
#include "GameFramework/WorldSettings.h"
#include "Adapter/PSSceneActorChecks.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Editor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "FileHelpers.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "UObject/UnrealType.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	// Level under test and the tag of the scene actor. Tunable together with PSMakeAssets.
	const TCHAR* const kLevelPackage = TEXT("/ParametricScenes/Maps/L_WellSanctuary");
	const TCHAR* const kActorTag = TEXT("PS_WellSanctuary");
	// ISM buckets of the default scene (2720 parts + 8 PSFixups parts: one more bucket than the generator alone, 35); changes only with the scene.
	constexpr int32 kDefaultBuckets = 36;

	// The scene actor of the world (null if none).
	APSSceneActor* FindSceneActor(UWorld* World)
	{
		if (!World) return nullptr;
		for (TActorIterator<APSSceneActor> It(World); It; ++It)
			if (It->Tags.Contains(kActorTag)) return *It;
		return nullptr;
	}

	// Counts all ISM components of the actor (buckets + ground ring) and checks that bucket names are unique and equal the registered buckets.
	int32 CheckIsmCount(FAutomationTestBase& T, const FString& Tag, APSSceneActor* A, int32 ExpectBuckets)
	{
		TInlineComponentArray<UInstancedStaticMeshComponent*> Comps;
		A->GetComponents(Comps);
		TSet<FString> Names;
		for (const UInstancedStaticMeshComponent* C : Comps) Names.Add(C->GetName());
		T.TestEqual(*(Tag + TEXT(" ISM component names are unique (no duplicates)")), Names.Num(), Comps.Num());
		T.TestEqual(*(Tag + TEXT(" ISM components = buckets + ground ring")), Comps.Num(), A->GetBuckets().Num() + (A->GetGround() ? 1 : 0));
		if (ExpectBuckets >= 0) T.TestEqual(*(Tag + TEXT(" buckets")), A->GetBuckets().Num(), ExpectBuckets);
		return Comps.Num();
	}

	// Sets a property of the actor by name and runs the editor notifications (PostEditChangeProperty -> RerunConstructionScripts).
	void EditProperty(FAutomationTestBase& T, APSSceneActor* A, const TCHAR* Name, double Value)
	{
		FProperty* Prop = FindFProperty<FProperty>(APSSceneActor::StaticClass(), Name);
		FDoubleProperty* DP = CastField<FDoubleProperty>(Prop);
		if (!DP) { T.AddError(FString::Printf(TEXT("property %s not found"), Name)); return; }
		DP->SetPropertyValue_InContainer(A, Value);
		FPropertyChangedEvent Ev(Prop);
		A->PostEditChangeProperty(Ev);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPSActorLevelTest, "ParametricScenes.ActorLevel", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Opens the level, runs the checks listed in the file header. Nothing to tune except the constants above.
bool FPSActorLevelTest::RunTest(const FString& Parameters)
{
	const FString File = FPackageName::LongPackageNameToFilename(kLevelPackage, FPackageName::GetMapPackageExtension());
	if (!FPaths::FileExists(File)) { AddError(FString::Printf(TEXT("level file is missing: %s (run make_assets.ps1)"), *File)); return false; }

	UWorld* World = UEditorLoadingAndSavingUtils::LoadMap(File);
	if (!World) { AddError(TEXT("cannot open the level ") + File); return false; }
	TestEqual(TEXT("opened level"), World->GetOutermost()->GetName(), FString(kLevelPackage));
	APSSceneActor* A = FindSceneActor(World);
	if (!A) { AddError(TEXT("no actor tagged PS_WellSanctuary in the level")); return false; }

	// 1. As loaded.
	TestEqual(TEXT("[level] H"), A->H, 44.0); TestEqual(TEXT("[level] D"), A->D, 120.0); TestEqual(TEXT("[level] W"), A->W, 22.0);
	TestEqual(TEXT("[level] actor location"), A->GetActorLocation(), FVector::ZeroVector);
	PSTest::CheckActor(*this, TEXT("[level]"), A, PSTest::MakeParams(A->H, A->D, A->W), 2720 + PSFixups::kTotalCount);
	PSTest::CheckTraces(*this, TEXT("[level]"), A, PSTest::MakeParams(A->H, A->D, A->W));
	const int32 DefaultIsm = CheckIsmCount(*this, TEXT("[level]"), A, kDefaultBuckets);

	// 2. Property edits there and back: the component count must not grow.
	const TArray<TPair<const TCHAR*, double>> Edits = { {TEXT("H"), 50.0}, {TEXT("D"), 150.0}, {TEXT("KSpot"), 3000.0}, {TEXT("H"), 44.0}, {TEXT("D"), 120.0}, {TEXT("KSpot"), PSConvert::KLightSpotDefault} };
	int32 MaxIsm = DefaultIsm;
	for (const TPair<const TCHAR*, double>& E : Edits)
	{
		EditProperty(*this, A, E.Key, E.Value);
		MaxIsm = FMath::Max(MaxIsm, CheckIsmCount(*this, FString::Printf(TEXT("[edit %s=%g]"), E.Key, E.Value), A, -1));
		A->RerunConstructionScripts();
		CheckIsmCount(*this, TEXT("[rerun]"), A, -1);
	}
	TestTrue(*FString::Printf(TEXT("ISM component count never exceeded the default + 2 (max %d, default %d)"), MaxIsm, DefaultIsm), MaxIsm <= DefaultIsm + 2);
	TestEqual(TEXT("[after edits] instances"), A->GetInstanceCount(), 2720 + PSFixups::kTotalCount);
	CheckIsmCount(*this, TEXT("[after edits]"), A, kDefaultBuckets);

	// 2b. In-place update with real physics (the loaded level has a physics scene): after Rebuild(P) with other parameters the existing ISM components (same objects) must be hit by line
	// traces at the NEW positions (bodies of the moved instances follow without a render-state recreation), then the same after the way back to the defaults.
	{
		for (const FPSParams& P : { PSTest::MakeParams(52.0, 140.0, 26.0), PSTest::MakeParams(40.0, 100.0, 18.0), PSTest::MakeParams(44.0, 120.0, 22.0) })
		{
			const FString Tag = FString::Printf(TEXT("[in place H%g D%g W%g]"), P.FindRef(TEXT("H")), P.FindRef(TEXT("D")), P.FindRef(TEXT("W")));
			TMap<FString, UInstancedStaticMeshComponent*> Before;
			for (const TPair<FString, TObjectPtr<UInstancedStaticMeshComponent>>& KV : A->GetBuckets()) Before.Add(KV.Key, KV.Value);
			A->Rebuild(P);
			TestTrue(*(Tag + TEXT(" buckets were updated in place (LastBucketsReused > 0)")), A->LastBucketsReused > 0);
			for (const TPair<FString, UInstancedStaticMeshComponent*>& KV : Before)
				if (UInstancedStaticMeshComponent* Now = A->GetBuckets().FindRef(KV.Key)) TestTrue(*(Tag + TEXT(" same component object ") + KV.Key), Now == KV.Value);
			PSTest::CheckTraces(*this, Tag, A, P);
		}
	}

	// 3. Save and open again.
	if (!UEditorLoadingAndSavingUtils::SaveMap(World, kLevelPackage)) { AddError(TEXT("cannot save the level")); return false; }
	World = UEditorLoadingAndSavingUtils::LoadMap(File);
	if (!World) { AddError(TEXT("cannot re-open the level")); return false; }
	A = FindSceneActor(World);
	if (!A) { AddError(TEXT("no scene actor after re-opening the level")); return false; }
	PSTest::CheckActor(*this, TEXT("[reopened]"), A, PSTest::MakeParams(A->H, A->D, A->W), 2720 + PSFixups::kTotalCount);
	CheckIsmCount(*this, TEXT("[reopened]"), A, kDefaultBuckets);

	// 4. T8: the view controller, the camera, the input mapping context and the game mode of the level.
	{
		APSViewController* Ctrl = nullptr; ACineCameraActor* Cam = nullptr;
		for (TActorIterator<APSViewController> It(World); It; ++It) { Ctrl = *It; break; }
		for (TActorIterator<ACineCameraActor> It(World); It; ++It) if (It->GetActorLabel() == TEXT("PS_Camera")) { Cam = *It; break; }
		if (TestNotNull(TEXT("[T8] PS_ViewController in the level"), Ctrl))
		{
			TestEqual(TEXT("[T8] controller label"), Ctrl->GetActorLabel(), FString(TEXT("PS_ViewController")));
			TestTrue(TEXT("[T8] controller is linked to the scene actor"), Ctrl->Scene == A);
			TestTrue(TEXT("[T8] controller is linked to PS_Camera"), Ctrl->Camera == Cam);
			TestTrue(TEXT("[T8] all 7 input actions + IMC are set"), Ctrl->ActionView1 && Ctrl->ActionView2 && Ctrl->ActionView3 && Ctrl->ActionTop && Ctrl->ActionPlayer && Ctrl->ActionPreview && Ctrl->ActionReset && Ctrl->MappingContext);
			TestEqual(TEXT("[T8] start view"), Ctrl->StartView, FName(TEXT("overview")));
		}
		if (TestNotNull(TEXT("[T8] PS_Camera in the level"), Cam))
		{
			UCineCameraComponent* C = Cam->GetCineCameraComponent();
			TestTrue(TEXT("[T8] camera: bConstrainAspectRatio"), C->bConstrainAspectRatio);
			TestEqual(TEXT("[T8] camera: sensor width"), static_cast<double>(C->Filmback.SensorWidth), 36.0);
			TestEqual(TEXT("[T8] camera: sensor height"), static_cast<double>(C->Filmback.SensorHeight), 20.25);
		}
		UInputMappingContext* IMC = LoadObject<UInputMappingContext>(nullptr, TEXT("/ParametricScenes/Input/IMC_PS.IMC_PS"));
		if (TestNotNull(TEXT("[T8] IMC_PS exists"), IMC))
		{
			TestEqual(TEXT("[T8] IMC_PS has 7 mappings"), IMC->GetMappings().Num(), 7);
			FString Keys;
			for (const FEnhancedActionKeyMapping& M : IMC->GetMappings()) Keys += M.Key.ToString() + TEXT(" ");
			AddInfo(TEXT("IMC_PS keys: ") + Keys);
			// Every controller action is the right asset and its key in IMC_PS is the right one (One -> View1 ... R -> Reset).
			struct FExpect { const TCHAR* Name; const UInputAction* UInputAction_ = nullptr; FKey Key; };
			APSViewController* C0 = Ctrl;
			const FExpect Expect[7] = {
				{ TEXT("IA_PS_View1"), C0 ? C0->ActionView1.Get() : nullptr, EKeys::One }, { TEXT("IA_PS_View2"), C0 ? C0->ActionView2.Get() : nullptr, EKeys::Two },
				{ TEXT("IA_PS_View3"), C0 ? C0->ActionView3.Get() : nullptr, EKeys::Three }, { TEXT("IA_PS_Top"), C0 ? C0->ActionTop.Get() : nullptr, EKeys::T },
				{ TEXT("IA_PS_Player"), C0 ? C0->ActionPlayer.Get() : nullptr, EKeys::P }, { TEXT("IA_PS_Preview"), C0 ? C0->ActionPreview.Get() : nullptr, EKeys::V },
				{ TEXT("IA_PS_Reset"), C0 ? C0->ActionReset.Get() : nullptr, EKeys::R } };
			for (const FExpect& E : Expect)
			{
				TestTrue(FString::Printf(TEXT("[T8] controller action %s is the asset %s"), E.Name, E.Name), E.UInputAction_ && E.UInputAction_->GetName() == E.Name);
				const FEnhancedActionKeyMapping* M = IMC->GetMappings().FindByPredicate([&](const FEnhancedActionKeyMapping& X) { return X.Action && X.Action->GetName() == E.Name; });
				TestTrue(FString::Printf(TEXT("[T8] IMC_PS maps %s to %s"), E.Name, *E.Key.ToString()), M && M->Key == E.Key);
				TestTrue(FString::Printf(TEXT("[T8] the controller action %s is the one the IMC maps"), E.Name), M && E.UInputAction_ == M->Action.Get());
			}
		}
		TestTrue(TEXT("[T8] World Settings: GameMode override = APSGameMode"), World->GetWorldSettings() && World->GetWorldSettings()->DefaultGameMode == APSGameMode::StaticClass());
	}

	// 5. Dependencies of the saved level package on all meshes and materials.
	IAssetRegistry& Registry = FAssetRegistryModule::GetRegistry();
	Registry.ScanFilesSynchronous({ File }, true);
	TArray<FName> Deps;
	Registry.GetDependencies(FName(kLevelPackage), Deps, UE::AssetRegistry::EDependencyCategory::Package);
	int32 Missing = 0;
	for (const FString& Name : APSSceneActor::AllAssetNames())
	{
		const FString Pkg = FString(Name.StartsWith(TEXT("SM_")) ? TEXT("/ParametricScenes/Meshes/") : TEXT("/ParametricScenes/Materials/")) + Name;
		if (!Deps.Contains(FName(*Pkg))) { Missing++; AddError(TEXT("the level does not depend on ") + Pkg); }
	}
	AddInfo(FString::Printf(TEXT("level dependencies: %d packages, missing adapter assets: %d"), Deps.Num(), Missing));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
