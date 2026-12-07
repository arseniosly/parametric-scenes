// Test ParametricScenes.Panel: the size panel UPSPanelWidget (task T9), outside PIE (scratch world, the widget is driven through its API, no Slate window).
// 1) the widget is created, one UPSParamSlider per ParamDef (3), min / max / step / start value = ParamDef, the title is the scene name;
// 2) Constrain: W = 36 is allowed at D = 120, then D = 90 cuts W to floor(2 * (45 - 28.4)) = 33 (slider and label follow), D = 180 does not bring it back;
// 3) throttle with an injected time (no real waiting): a change after a quiet period is built at once, two changes inside 0.12 s give no rebuild, and the
//    deferred one comes after the interval with the LAST value; the rebuilt scene has H / D / W of the panel and instances = parts;
// 4) buttons: step x 4 with clamping; the sliders of other parameters follow;
// 5) preview flag: "PREVIEW" in the statistics, user edits are ignored; 6) key R (ResetParams of the controller) puts the sliders back to the defaults;
// 7) statistics text against explicit numbers (2316 / 2720 parts), the off-grid value of SetParam is kept (no slider echo); 8) UserSetSlider above max; 9) SyncFromScene;
// 10) OnCameraMode -> cursor flag and panel visibility of APSPlayerController.
#include "Misc/AutomationTest.h"

#include "Adapter/PSFixups.h"
#include "Adapter/PSSceneActorChecks.h"
#include "Adapter/PSSceneActor.h"
#include "Scenes/PSWellSanctuary.h"
#include "UI/PSPanelWidget.h"
#include "View/PSViewController.h"
#include "View/PSGameMode.h"

#include "Blueprint/UserWidget.h"
#include "Engine/Engine.h"
#include "Engine/World.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPSPanelTest, "ParametricScenes.Panel", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Runs the checks listed in the file header. Manually changeable: the times of the throttle sequence below (they are relative to RebuildInterval = 0.12 s).
bool FPSPanelTest::RunTest(const FString& Parameters)
{
	const FPSSceneDef& Def = PSWell::GetSceneDef();
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false, TEXT("PSPanelTestWorld"));
	if (!TestNotNull(TEXT("scratch world"), World)) return false;
	FWorldContext& Ctx = GEngine->CreateNewWorldContext(EWorldType::EditorPreview);
	Ctx.SetCurrentWorld(World);

	FActorSpawnParameters SP;
	SP.bDeferConstruction = true;
	APSSceneActor* Scene = World->SpawnActor<APSSceneActor>(APSSceneActor::StaticClass(), FTransform::Identity, SP);
	APSViewController* Ctrl = World->SpawnActor<APSViewController>();
	UPSPanelWidget* Panel = CreateWidget<UPSPanelWidget>(World, UPSPanelWidget::StaticClass());
	const bool bOk = TestNotNull(TEXT("scene"), Scene) && TestNotNull(TEXT("controller"), Ctrl) && TestNotNull(TEXT("widget"), Panel);
	if (bOk)
	{
		Scene->FinishSpawning(FTransform::Identity);
		Ctrl->Scene = Scene;
		Panel->BuildUI();
		Panel->SetLinks(Scene, Ctrl);

		// ---- 1. widgets
		TestEqual(TEXT("title = scene name"), Panel->GetTitleText(), Def.Title.ToUpper());
		TestEqual(TEXT("sliders = parameters"), Panel->GetSliders().Num(), Def.Params.Num());
		for (int32 I = 0; I < Def.Params.Num() && I < Panel->GetSliders().Num(); I++)
		{
			const FPSParamDef& D = Def.Params[I];
			const UPSParamSlider* S = Panel->GetSliders()[I];
			TestEqual(*(D.Key + TEXT(" slider min")), S->GetMinValue(), static_cast<float>(D.Min));
			TestEqual(*(D.Key + TEXT(" slider max")), S->GetMaxValue(), static_cast<float>(D.Max));
			TestEqual(*(D.Key + TEXT(" slider step")), S->GetStepSize(), static_cast<float>(D.Step));
			TestEqual(*(D.Key + TEXT(" slider value = default")), S->GetValue(), static_cast<float>(D.Default));
			TestEqual(*(D.Key + TEXT(" label")), Panel->GetValueText(I), FString::FromInt(FMath::RoundToInt(D.Default)));
		}
		AddInfo(FString::Printf(TEXT("Panel: %d sliders, title '%s', stats '%s'"), Panel->GetSliders().Num(), *Panel->GetTitleText(), *Panel->GetStatsText()));

		// ---- 2. Constrain through the panel API
		TestTrue(TEXT("SetParam W = 36"), Panel->SetParam(TEXT("W"), 36.0));
		TestEqual(TEXT("W = 36 at D = 120 (allowed)"), Panel->GetParam(TEXT("W")), 36.0);
		Panel->SetParam(TEXT("D"), 90.0);
		const double MaxW90 = FMath::FloorToDouble(2.0 * (90.0 / 2.0 - 28.4));
		TestEqual(TEXT("D = 90 cuts W to 33"), Panel->GetParam(TEXT("W")), MaxW90);
		TestEqual(TEXT("W = floor(2 * (45 - 28.4))"), MaxW90, 33.0);
		TestEqual(TEXT("W slider follows"), Panel->GetSliders()[2]->GetValue(), static_cast<float>(MaxW90));
		TestEqual(TEXT("W label follows"), Panel->GetValueText(2), FString(TEXT("33")));
		Panel->SetParam(TEXT("D"), 180.0);
		TestEqual(TEXT("D = 180 does not bring W back"), Panel->GetParam(TEXT("W")), MaxW90);
		TestFalse(TEXT("unknown key"), Panel->SetParam(TEXT("Z"), 1.0));
		Panel->SetParam(TEXT("D"), 1000.0);
		TestEqual(TEXT("D is clamped to Max"), Panel->GetParam(TEXT("D")), 180.0);
		Panel->SetParam(TEXT("D"), 90.0);

		// ---- 3. throttle with the injected time (RebuildInterval = 0.12)
		const double T0 = 100.0;
		TestEqual(TEXT("interval"), Panel->RebuildInterval, 0.12);
		TestEqual(TEXT("no rebuild yet"), Panel->GetRebuildCount(), 0);
		TestTrue(TEXT("immediate: the first change after a quiet period is built at once"), Panel->TickRebuild(T0));
		TestEqual(TEXT("rebuilds = 1"), Panel->GetRebuildCount(), 1);
		TestEqual(TEXT("scene D = 90"), Scene->D, 90.0);
		TestEqual(TEXT("scene W = 33 (constrained)"), Scene->W, 33.0);
		Panel->SetParam(TEXT("D"), 100.0);
		TestFalse(TEXT("2nd change at +0.05 s: no rebuild"), Panel->TickRebuild(T0 + 0.05));
		Panel->SetParam(TEXT("D"), 110.0);
		Panel->SetParam(TEXT("H"), 50.0);
		TestFalse(TEXT("3rd change at +0.119 s: still waiting"), Panel->TickRebuild(T0 + 0.119));
		TestTrue(TEXT("pending"), Panel->IsRebuildPending());
		TestEqual(TEXT("rebuilds still 1"), Panel->GetRebuildCount(), 1);
		TestEqual(TEXT("scene still shows D = 90"), Scene->D, 90.0);
		TestTrue(TEXT("deferred: rebuilt after the interval"), Panel->TickRebuild(T0 + 0.13));
		TestEqual(TEXT("rebuilds = 2 (one immediate + one deferred for three changes)"), Panel->GetRebuildCount(), 2);
		TestEqual(TEXT("last value wins: D"), Scene->D, 110.0);
		TestEqual(TEXT("last value wins: H"), Scene->H, 50.0);
		TestFalse(TEXT("nothing pending afterwards"), Panel->TickRebuild(T0 + 5.0));
		TestEqual(TEXT("rebuilds = 2"), Panel->GetRebuildCount(), 2);
		FPSParams Check = PSDefaults(Def);
		Check.Add(TEXT("H"), 50.0); Check.Add(TEXT("D"), 110.0); Check.Add(TEXT("W"), Scene->W);
		if (Def.Constrain) Def.Constrain(Check);
		const int32 Parts = PSFixups::BuildScene(Def, Check, Scene->bAddFixups, nullptr, Scene->bReplacePatches).Prims.Num();
		TestEqual(TEXT("scene replaced: part count"), Scene->LastPartCount, Parts);
		TestEqual(TEXT("scene replaced: instances = parts"), Scene->GetInstanceCount(), Parts);

		// ---- 7. statistics against explicit numbers (README parity case D=90 H=36 W=12: 2316 parts)
		Panel->SetParam(TEXT("H"), 36.0); Panel->SetParam(TEXT("D"), 90.0); Panel->SetParam(TEXT("W"), 12.0);
		TestTrue(TEXT("rebuild of the 2316-part case"), Panel->TickRebuild(T0 + 6.0));
		TestEqual(TEXT("explicit part count 2316 + fixups"), Scene->LastPartCount, PSTest::DrawnParts(36, 90, 12));
		TestTrue(*FString::Printf(TEXT("statistics start with '%d parts \u00B7 '"), PSTest::DrawnParts(36, 90, 12)), Panel->MakeStatsText().StartsWith(FString::Printf(TEXT("%d parts \u00B7 "), PSTest::DrawnParts(36, 90, 12))));
		TestTrue(TEXT("statistics end with ' ms'"), Panel->MakeStatsText().EndsWith(TEXT(" ms")));
		TestTrue(TEXT("measured time is positive and sane"), Scene->LastRebuildMs > 0.0 && Scene->LastRebuildMs < 5000.0);
		AddInfo(FString::Printf(TEXT("Panel: rebuilt scene '%s', measured %.2f ms"), *Panel->MakeStatsText(), Scene->LastRebuildMs));

		// ---- 7b. a programmatic off-grid value is kept (the slider echo must not snap it or mark dirty)
		Panel->SetParam(TEXT("D"), 121.3);
		TestEqual(TEXT("SetParam D = 121.3 outside the preview is kept (no snap to 122)"), Panel->GetParam(TEXT("D")), 121.3);
		TestTrue(TEXT("flush"), Panel->TickRebuild(T0 + 7.0));
		TestFalse(TEXT("no pending rebuild after the flush (the echo did not mark dirty)"), Panel->IsRebuildPending());
		TestEqual(TEXT("D still 121.3 after the widgets were refreshed"), Panel->GetParam(TEXT("D")), 121.3);
		TestEqual(TEXT("scene got 121.3"), Scene->D, 121.3);
		Panel->SyncFromScene();
		TestFalse(TEXT("SyncFromScene does not mark dirty"), Panel->IsRebuildPending());
		TestEqual(TEXT("SyncFromScene keeps 121.3"), Panel->GetParam(TEXT("D")), 121.3);

		// ---- 4. buttons
		Panel->SetParam(TEXT("D"), 120.0);
		Panel->StepParam(1, +1);
		TestEqual(TEXT("D + step 2 x 4"), Panel->GetParam(TEXT("D")), 128.0);
		Panel->SetParam(TEXT("H"), 50.0);
		Panel->StepParam(0, -1);
		TestEqual(TEXT("H - step 1 x 4"), Panel->GetParam(TEXT("H")), 46.0);
		Panel->SetParam(TEXT("D"), 178.0);
		Panel->StepParam(1, +1);
		TestEqual(TEXT("D clamped to 180"), Panel->GetParam(TEXT("D")), 180.0);
		Panel->UserSetSlider(1, 101.3f);
		TestEqual(TEXT("slider drag snaps to the step (90 + 2k)"), Panel->GetParam(TEXT("D")), 102.0);

		// ---- 5. preview flag
		Panel->TickRebuild(T0 + 10.0);
		Ctrl->bPreviewing = true;
		TestTrue(TEXT("statistics: PREVIEW"), Panel->MakeStatsText().EndsWith(TEXT("· PREVIEW")));
		const double DBefore = Panel->GetParam(TEXT("D"));
		Panel->StepParam(1, +1);
		Panel->UserSetSlider(1, 150.f);
		TestEqual(TEXT("user edits are ignored during the preview"), Panel->GetParam(TEXT("D")), DBefore);
		Panel->SetParam(TEXT("D"), 140.0);
		TestEqual(TEXT("SetParam (preview tween) is not blocked"), Panel->GetParam(TEXT("D")), 140.0);
		Ctrl->bPreviewing = false;
		TestFalse(TEXT("no PREVIEW after the preview"), Panel->MakeStatsText().Contains(TEXT("PREVIEW")));

		// ---- 6. key R
		Ctrl->ResetParams();
		for (int32 I = 0; I < Def.Params.Num(); I++)
		{
			TestEqual(*(Def.Params[I].Key + TEXT(" slider after R")), Panel->GetSliders()[I]->GetValue(), static_cast<float>(Def.Params[I].Default));
			TestEqual(*(Def.Params[I].Key + TEXT(" value after R")), Panel->GetParam(Def.Params[I].Key), Def.Params[I].Default);
		}
		TestTrue(*FString::Printf(TEXT("statistics after R: '%d parts \u00B7 '"), PSTest::DrawnParts(44, 120, 22)), Panel->MakeStatsText().StartsWith(FString::Printf(TEXT("%d parts \u00B7 "), PSTest::DrawnParts(44, 120, 22))));
		Ctrl->bPreviewing = true;
		TestTrue(TEXT("statistics with the preview: ' · PREVIEW'"), Panel->MakeStatsText().EndsWith(TEXT(" ms \u00B7 PREVIEW")));
		Ctrl->bPreviewing = false;

		// ---- 8. clipping of a slider drag above the maximum
		Panel->UserSetSlider(1, 500.f);
		TestEqual(TEXT("UserSetSlider D above max is clipped to 180"), Panel->GetParam(TEXT("D")), 180.0);
		Panel->UserSetSlider(2, 1000.f);
		TestEqual(TEXT("UserSetSlider W above max is clipped to 36"), Panel->GetParam(TEXT("W")), 36.0);
		Panel->UserSetSlider(0, -5.f);
		TestEqual(TEXT("UserSetSlider H below min is clipped to 36"), Panel->GetParam(TEXT("H")), 36.0);

		// ---- 9. SyncFromScene takes the values of the scene (and constrains them)
		Scene->H = 60.0; Scene->D = 100.0; Scene->W = 30.0;
		Panel->SyncFromScene();
		TestEqual(TEXT("Sync H"), Panel->GetParam(TEXT("H")), 60.0);
		TestEqual(TEXT("Sync D"), Panel->GetParam(TEXT("D")), 100.0);
		TestEqual(TEXT("Sync W (30 <= floor(2 * (50 - 28.4)) = 43)"), Panel->GetParam(TEXT("W")), 30.0);
		TestEqual(TEXT("Sync: slider H"), Panel->GetSliders()[0]->GetValue(), 60.f);
		TestEqual(TEXT("Sync: label D"), Panel->GetValueText(1), FString(TEXT("100")));
		Scene->W = 36.0; Scene->D = 90.0; // a scene that breaks the rule: the panel constrains what it takes
		Panel->SyncFromScene();
		TestEqual(TEXT("Sync constrains W to 33 at D = 90"), Panel->GetParam(TEXT("W")), 33.0);

		// ---- 10. camera mode -> input mode / visibility (outside PIE: no local player, so only the cursor flag and the panel visibility are checked)
		APSPlayerController* PC = World->SpawnActor<APSPlayerController>();
		if (TestNotNull(TEXT("player controller"), PC))
		{
			PC->Panel = Panel;
			Panel->InputOwner = PC;
			Ctrl->OnCameraMode.Broadcast(false);
			TestFalse(TEXT("free camera: cursor hidden"), PC->bShowMouseCursor);
			TestEqual(TEXT("free camera: panel does not take clicks"), Panel->GetVisibility(), ESlateVisibility::HitTestInvisible);
			Ctrl->OnCameraMode.Broadcast(true);
			TestTrue(TEXT("scripted camera: cursor visible"), PC->bShowMouseCursor);
			TestEqual(TEXT("scripted camera: panel takes clicks"), Panel->GetVisibility(), ESlateVisibility::Visible);
		}
	}

	GEngine->DestroyWorldContext(World);
	World->DestroyWorld(false);
	return !HasAnyErrors();
}

#endif // WITH_DEV_AUTOMATION_TESTS
