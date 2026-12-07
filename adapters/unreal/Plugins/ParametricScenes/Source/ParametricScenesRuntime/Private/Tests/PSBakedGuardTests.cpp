// Test ParametricScenes.BakedGuard: a scene with bBaked set (the state Bake leaves; here set by hand, the editor module is not needed) must not be redrawn behind the baked actors,
// and a standalone game must build the scene in BeginPlay. Outside PIE (scratch world, the widget and the controller are driven through their API).
// 1) bBaked: Rebuild() and Rebuild(Params) are refused (instances, part count and H/D/W unchanged), also OnConstruction-style auto rebuild does nothing;
// 2) panel: buttons and slider edits are ignored, TickRebuild never rebuilds, the statistics say BAKED, sliders and buttons are disabled; after bBaked = false everything works again;
// 3) controller: ResetParams (key R) and StartPreview (key V / ps.Preview) do nothing for a baked scene and work again after it;
// 4) BeginPlay safety net: an actor without buckets and with bAutoRebuild builds the scene in BeginPlay; a baked one and one with bAutoRebuild off do not.
#include "Misc/AutomationTest.h"

#include "Adapter/PSFixups.h"
#include "Adapter/PSSceneActorChecks.h"
#include "Adapter/PSSceneActor.h"
#include "Scenes/PSWellSanctuary.h"
#include "UI/PSPanelWidget.h"
#include "View/PSViewController.h"

#include "Blueprint/UserWidget.h"
#include "Engine/Engine.h"
#include "Engine/World.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	// Parts of the default scene (H 44, D 120, W 22) and of the large one (H 64, D 180, W 36); the same numbers as ParametricScenes.Actor. Change only with the scene.
	// generator parts with the default flags: PSPatches rocks / tufts instead of the floor patches, PSFixups support parts (PSTest::DrawnParts)
	int32 DefaultParts() { return PSTest::DrawnParts(44, 120, 22); }
	int32 LargeParts() { return PSTest::DrawnParts(64, 180, 36); }

	// Spawns a scene actor without running OnConstruction first (deferred), then finishes it; bAutoRebuild decides whether it draws at once.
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPSBakedGuardTest, "ParametricScenes.BakedGuard", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Runs the checks of the file header. Nothing to tune (the cases are the two reference parameter sets of the scene).
bool FPSBakedGuardTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false, TEXT("PSBakedGuardTestWorld"));
	if (!TestNotNull(TEXT("scratch world"), World)) return false;
	FWorldContext& Ctx = GEngine->CreateNewWorldContext(EWorldType::EditorPreview);
	Ctx.SetCurrentWorld(World);

	APSSceneActor* Scene = SpawnScene(World, true);
	APSViewController* Ctrl = World->SpawnActor<APSViewController>();
	UPSPanelWidget* Panel = CreateWidget<UPSPanelWidget>(World, UPSPanelWidget::StaticClass());
	if (TestNotNull(TEXT("scene"), Scene) && TestNotNull(TEXT("controller"), Ctrl) && TestNotNull(TEXT("widget"), Panel))
	{
		Ctrl->Scene = Scene;
		Panel->BuildUI();
		Panel->SetLinks(Scene, Ctrl);
		TestEqual(TEXT("drawn at spawn"), Scene->LastPartCount, DefaultParts());

		// ---- 1. the scene is baked: Rebuild is refused
		Scene->bBaked = true;
		const int32 Instances = Scene->GetInstanceCount();
		Scene->H = 64.0; Scene->D = 180.0; Scene->W = 36.0; // what a rebuild would draw
		Scene->Rebuild();
		TestEqual(TEXT("baked: Rebuild() keeps the drawing"), Scene->GetInstanceCount(), Instances);
		TestEqual(TEXT("baked: Rebuild() keeps the part count"), Scene->LastPartCount, DefaultParts());
		FPSParams P;
		P.Add(TEXT("H"), 60.0); P.Add(TEXT("D"), 100.0); P.Add(TEXT("W"), 20.0);
		Scene->Rebuild(P);
		TestEqual(TEXT("baked: Rebuild(Params) keeps the drawing"), Scene->GetInstanceCount(), Instances);
		TestEqual(TEXT("baked: Rebuild() did not touch W"), Scene->W, 36.0);

		// ---- 2. panel
		Panel->SyncFromScene();
		const double WasD = Panel->GetParam(TEXT("D"));
		Panel->StepParam(1, 1);
		Panel->UserSetSlider(1, 90.f);
		TestEqual(TEXT("baked: a button step is ignored"), Panel->GetParam(TEXT("D")), WasD);
		TestFalse(TEXT("baked: nothing waits for the throttle"), Panel->IsRebuildPending());
		Panel->SetParam(TEXT("D"), 100.0); // the code path marks dirty, but the throttle step must still not rebuild
		const int32 Rebuilds = Panel->GetRebuildCount();
		TestFalse(TEXT("baked: TickRebuild does not rebuild"), Panel->TickRebuild(1000.0));
		TestFalse(TEXT("baked: TickRebuild does not rebuild later either"), Panel->TickRebuild(2000.0));
		TestEqual(TEXT("baked: rebuild count"), Panel->GetRebuildCount(), Rebuilds);
		TestEqual(TEXT("baked: the drawing is unchanged after the panel ticks"), Scene->GetInstanceCount(), Instances);
		TestTrue(TEXT("baked: statistics say BAKED"), Panel->MakeStatsText().EndsWith(TEXT("BAKED")));
		Panel->SyncFromScene(); // refreshes the statistics label and the enabled state
		TestTrue(TEXT("baked: statistics label says BAKED"), Panel->GetStatsText().EndsWith(TEXT("BAKED")));
		bool bAnyEnabled = false;
		for (const UPSParamSlider* S : Panel->GetSliders()) bAnyEnabled |= S->GetIsEnabled();
		for (const UPSStepButton* B : Panel->GetButtons()) bAnyEnabled |= B->GetIsEnabled();
		TestFalse(TEXT("baked: sliders and buttons are disabled"), bAnyEnabled);

		// ---- 3. controller: R and V
		Ctrl->ResetParams();
		TestEqual(TEXT("baked: key R keeps H"), Scene->H, 64.0);
		TestEqual(TEXT("baked: key R keeps D"), Scene->D, 180.0);
		Ctrl->StartPreview();
		TestFalse(TEXT("baked: V does not start the preview"), Ctrl->bPreviewing);
		Ctrl->TogglePreview();
		TestFalse(TEXT("baked: toggle does not start the preview"), Ctrl->bPreviewing);

		// ---- everything works again after Unbake (the flag back to false)
		Scene->bBaked = false;
		Panel->SyncFromScene();
		bool bAllEnabled = true;
		for (const UPSParamSlider* S : Panel->GetSliders()) bAllEnabled &= S->GetIsEnabled();
		for (const UPSStepButton* B : Panel->GetButtons()) bAllEnabled &= B->GetIsEnabled();
		TestTrue(TEXT("unbaked: sliders and buttons enabled again"), bAllEnabled);
		TestFalse(TEXT("unbaked: statistics have no BAKED"), Panel->GetStatsText().Contains(TEXT("BAKED")));
		Scene->H = 64.0; Scene->D = 180.0; Scene->W = 36.0;
		Scene->Rebuild();
		TestEqual(TEXT("unbaked: Rebuild draws again (D180)"), Scene->LastPartCount, LargeParts());
		Ctrl->ResetParams();
		TestEqual(TEXT("unbaked: key R resets D"), Scene->D, 120.0);
		TestEqual(TEXT("unbaked: key R redraws"), Scene->LastPartCount, DefaultParts());
		Ctrl->StartPreview();
		TestTrue(TEXT("unbaked: V starts the preview"), Ctrl->bPreviewing);
		Ctrl->StopPreview();
		Scene->Destroy();
	}

	// ---- 4. BeginPlay safety net (a standalone game does not run OnConstruction of a level actor and the buckets are transient)
	{
		APSSceneActor* Net = SpawnScene(World, false); // bAutoRebuild off at spawn: OnConstruction draws nothing, like a cooked actor with empty buckets
		if (TestNotNull(TEXT("net scene"), Net))
		{
			TestEqual(TEXT("net: nothing drawn at spawn"), Net->GetInstanceCount(), 0);
			Net->bAutoRebuild = true;
			Net->DispatchBeginPlay();
			TestEqual(TEXT("net: BeginPlay builds the scene"), Net->GetInstanceCount(), DefaultParts());
			Net->Destroy();
		}
		APSSceneActor* Off = SpawnScene(World, false);
		if (TestNotNull(TEXT("net off scene"), Off))
		{
			Off->DispatchBeginPlay();
			TestEqual(TEXT("net: bAutoRebuild off -> BeginPlay builds nothing"), Off->GetInstanceCount(), 0);
			Off->Destroy();
		}
		APSSceneActor* Baked = SpawnScene(World, false);
		if (TestNotNull(TEXT("net baked scene"), Baked))
		{
			Baked->bAutoRebuild = true;
			Baked->bBaked = true;
			Baked->DispatchBeginPlay();
			TestEqual(TEXT("net: baked -> BeginPlay builds nothing"), Baked->GetInstanceCount(), 0);
			Baked->Destroy();
		}
	}

	GEngine->DestroyWorldContext(World);
	World->DestroyWorld(false);
	return !HasAnyErrors();
}

#endif // WITH_DEV_AUTOMATION_TESTS
