// Test ParametricScenes.Preview: the auto preview of task T10 (no PIE, no real waiting: the time is passed to Advance / Update).
// 1) the executed steps of 2 loops + 2 steps of the third (view and wait at 2 x LoopLength) = the "preview" array of expected.json (times from the sum of the waits; since T13 the storm toggle / strike steps run too: no script time, an action for the controller);
//    view steps give fly (view, dur) and spin (st.spin ?? 0) like the sample; 2) tween values at control times = from + (to - from) * ease(t) with the cubic in-out of
//    main.client.ts (formula written out in the test), the same key replaces a running tween, the result does not depend on dt; 3) the loop closes: after
//    LoopLength the script starts again at step 0 and the parameters are back at the defaults; 4) exit: parameters rounded, constrain applied (D 90.4 / W 36.2 -> 90 / 33),
//    spin off, camera flies to overview, the panel follows and loses PREVIEW; 5) rebuilds: between two rebuilds more than 0.12 s, count <= floor(T / 0.12) + 1.
#include "Misc/AutomationTest.h"
#include "CineCameraActor.h"

#include "Adapter/PSSceneActor.h"
#include "Scenes/PSWellSanctuary.h"
#include "Tests/PSTestUtil.h"
#include "UI/PSPanelWidget.h"
#include "View/PSPreview.h"
#include "View/PSViewController.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "InputActionValue.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	// Tolerance of the exact checks.
	constexpr double kTol = 1e-9;

	// The cubic in-out of main.client.ts, written out independently of APSViewController::Ease.
	double SampleEase(double T) { return T < 0.5 ? 4.0 * T * T * T : 1.0 - FMath::Pow(-2.0 * T + 2.0, 3.0) / 2.0; }

	// A step of expected.json: kind name, time (sum of the previous waits) and fields.
	struct FExpectedStep { int32 Index = 0; FString Do; double Time = 0.0; FString View; double Dur = 0.0; double Spin = 0.0; FString Key; bool bOn = false; };

	// The "preview" array of expected.json -> steps of `Loops` loops (all kinds, the storm toggle / strike included since T13), with the script time of each; only steps with Time <= MaxTime.
	// LoopLen receives the sum of the waits. Manually changeable: nothing.
	bool ExpectedSequence(const TSharedPtr<FJsonObject>& Root, int32 Loops, double MaxTime, TArray<FExpectedStep>& Out, double& LoopLen)
	{
		const TArray<TSharedPtr<FJsonValue>>* Arr = nullptr;
		if (!Root.IsValid() || !Root->TryGetArrayField(TEXT("preview"), Arr)) return false;
		LoopLen = 0.0;
		for (const TSharedPtr<FJsonValue>& V : *Arr)
		{
			const TSharedPtr<FJsonObject>* O = nullptr;
			FString Do; double D = 0.0;
			if (V->TryGetObject(O) && (*O)->TryGetStringField(TEXT("do"), Do) && Do == TEXT("wait") && (*O)->TryGetNumberField(TEXT("dur"), D)) LoopLen += D;
		}
		double T = 0.0;
		for (int32 L = 0; L < Loops; L++)
			for (int32 I = 0; I < Arr->Num(); I++)
			{
				const TSharedPtr<FJsonObject>* O = nullptr;
				if (!(*Arr)[I]->TryGetObject(O)) return false;
				FExpectedStep S;
				S.Index = I;
				(*O)->TryGetStringField(TEXT("do"), S.Do);
				S.Time = T;
				(*O)->TryGetStringField(TEXT("view"), S.View);
				(*O)->TryGetNumberField(TEXT("dur"), S.Dur);
				(*O)->TryGetNumberField(TEXT("spin"), S.Spin);
				(*O)->TryGetStringField(TEXT("key"), S.Key);
				(*O)->TryGetBoolField(TEXT("on"), S.bOn);
				if (S.Do == TEXT("wait")) T += S.Dur;
				if (S.Time <= MaxTime) Out.Add(S);
			}
		return true;
	}

	const TCHAR* KindName(EPSPreviewStepKind K)
	{
		switch (K) { case EPSPreviewStepKind::View: return TEXT("view"); case EPSPreviewStepKind::Param: return TEXT("param"); case EPSPreviewStepKind::Toggle: return TEXT("toggle");
		case EPSPreviewStepKind::Strike: return TEXT("strike"); default: return TEXT("wait"); }
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPSPreviewTest, "ParametricScenes.Preview", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Runs the checks listed in the file header. Manually changeable: the control times and the number of loops below.
bool FPSPreviewTest::RunTest(const FString& Parameters)
{
	const FPSSceneDef& Def = PSWell::GetSceneDef();
	const FPSParams Defaults = PSDefaults(Def);
	const TSharedPtr<FJsonObject> Root = PSTest::LoadExpectedJson();
	if (!TestTrue(TEXT("expected.json loaded"), Root.IsValid())) return false;

	// ---- 1. sequence of 2 loops + 2 steps of the third against expected.json (dt = 0.5: every wait of the script is a multiple of 0.5, the times are exact)
	{
		TArray<FExpectedStep> Want;
		double LoopLen = 0.0;
		const double Total = 2.0 * FPSPreviewPlayer::LoopLength(Def.Preview);
		if (!TestTrue(TEXT("expected.json preview array"), ExpectedSequence(Root, 3, Total, Want, LoopLen))) return false;
		TestEqual(TEXT("LoopLength = sum of the waits of expected.json"), FPSPreviewPlayer::LoopLength(Def.Preview), LoopLen);
		FPSPreviewPlayer Pl;
		Pl.bRecordLog = true;
		Pl.Begin(Def.Preview, Defaults);
		TArray<FPSPreviewAction> Actions;
		for (double T = 0.0; T < Total; T += 0.5) Pl.Advance(0.5, Actions);
		const TArray<FPSPreviewLogEntry>& Run = Pl.Log;
		if (TestEqual(TEXT("executed steps (storm / strike included) = expected.json"), Run.Num(), Want.Num()))
			for (int32 I = 0; I < Want.Num(); I++)
			{
				const FString Tag = FString::Printf(TEXT("run[%d]"), I);
				TestEqual(*(Tag + TEXT(" step index")), Run[I].StepIndex, Want[I].Index);
				TestEqual(*(Tag + TEXT(" kind")), FString(KindName(Run[I].Kind)), Want[I].Do);
				TestTrue(*FString::Printf(TEXT("%s time %.3f = %.3f"), *Tag, Run[I].Time, Want[I].Time), FMath::Abs(Run[I].Time - Want[I].Time) < kTol);
			}
		// view steps -> view actions with (view, dur, spin ?? 0); toggle / strike steps -> effect actions (T13) at their exact script time, in order
		TArray<FExpectedStep> WantViews = Want.FilterByPredicate([](const FExpectedStep& S) { return S.Do == TEXT("view"); });
		TArray<FExpectedStep> WantFx = Want.FilterByPredicate([](const FExpectedStep& S) { return S.Do == TEXT("toggle") || S.Do == TEXT("strike"); });
		const TArray<FPSPreviewAction> Views = Actions.FilterByPredicate([](const FPSPreviewAction& A) { return A.Kind == EPSPreviewStepKind::View; });
		const TArray<FPSPreviewAction> Fx = Actions.FilterByPredicate([](const FPSPreviewAction& A) { return PSPreviewConst::IsEffect(A.Kind); });
		TestEqual(TEXT("every action is a view or an effect"), Views.Num() + Fx.Num(), Actions.Num());
		if (TestEqual(TEXT("view actions = view steps"), Views.Num(), WantViews.Num()))
			for (int32 I = 0; I < WantViews.Num(); I++)
			{
				TestEqual(*FString::Printf(TEXT("action[%d] view"), I), Views[I].View, WantViews[I].View);
				TestEqual(*FString::Printf(TEXT("action[%d] dur"), I), Views[I].Dur, WantViews[I].Dur);
				TestEqual(*FString::Printf(TEXT("action[%d] spin (unset = 0)"), I), Views[I].Spin, WantViews[I].Spin);
			}
		if (TestTrue(TEXT("the script has storm / strike steps"), WantFx.Num() > 0) && TestEqual(TEXT("effect actions = toggle / strike steps"), Fx.Num(), WantFx.Num()))
			for (int32 I = 0; I < WantFx.Num(); I++)
			{
				TestEqual(*FString::Printf(TEXT("fx[%d] kind"), I), FString(KindName(Fx[I].Kind)), WantFx[I].Do);
				TestTrue(*FString::Printf(TEXT("fx[%d] time %.3f = %.3f"), I, Fx[I].Time, WantFx[I].Time), FMath::Abs(Fx[I].Time - WantFx[I].Time) < kTol);
				if (WantFx[I].Do == TEXT("toggle"))
				{
					TestEqual(*FString::Printf(TEXT("fx[%d] key"), I), Fx[I].Key, WantFx[I].Key);
					TestEqual(*FString::Printf(TEXT("fx[%d] on"), I), Fx[I].bOn, WantFx[I].bOn);
				}
			}
		AddInfo(FString::Printf(TEXT("Preview: loop %.1f s, %d steps run in 2 loops + 2 steps of the third, %d fly actions, %d storm / strike actions"), LoopLen, Run.Num(), Views.Num(), Fx.Num()));

		// ---- 3. the loop closes
		TestEqual(TEXT("2 loops closed"), Pl.Loops, 2);
		const bool bRestart = Pl.Log.ContainsByPredicate([&](const FPSPreviewLogEntry& E) { return E.StepIndex == 0 && FMath::Abs(E.Time - Total) < kTol; });
		TestTrue(TEXT("the script started again: step 0 ran at 2 x LoopLength"), bRestart);
		for (const FPSParamDef& D : Def.Params)
			TestTrue(*(D.Key + TEXT(" is back at the default after the loop")), FMath::Abs(Pl.P.FindRef(D.Key) - D.Default) < kTol);

		// ---- 1b. one huge frame: the same 2 loops + 2 steps in ONE Advance(Total) give the same steps, times, actions and values as 508 frames of 0.5 s
		FPSPreviewPlayer Big;
		Big.bRecordLog = true;
		Big.Begin(Def.Preview, Defaults);
		TArray<FPSPreviewAction> BigActions;
		Big.Advance(Total, BigActions);
		if (TestEqual(TEXT("big dt: same number of steps"), Big.Log.Num(), Pl.Log.Num()))
			for (int32 I = 0; I < Big.Log.Num(); I++)
				TestTrue(*FString::Printf(TEXT("big dt: step %d index and time"), I), Big.Log[I].StepIndex == Pl.Log[I].StepIndex && FMath::Abs(Big.Log[I].Time - Pl.Log[I].Time) < kTol);
		TestEqual(TEXT("big dt: same fly actions"), BigActions.Num(), Actions.Num());
		TestEqual(TEXT("big dt: 2 loops closed"), Big.Loops, 2);
		TestTrue(TEXT("big dt: first action Lead = the whole frame"), BigActions.Num() > 0 && FMath::Abs(BigActions[0].Lead - Total) < kTol);
		for (const FPSParamDef& D : Def.Params)
			TestTrue(*(D.Key + TEXT(" big dt: back at the default")), FMath::Abs(Big.P.FindRef(D.Key) - D.Default) < kTol);
	}

	// ---- 2. tween values at control times (the real script: D 120 -> 168 starts at 4 s, 6 s long; then D 168 -> 96 at 4 + 7 = 11 s, 6.5 s long)
	{
		FPSPreviewPlayer Pl;
		Pl.Begin(Def.Preview, Defaults);
		TArray<FPSPreviewAction> Dummy;
		double Now = 0.0;
		const auto AdvanceTo = [&](double T) { Pl.Advance(T - Now, Dummy); Now = T; };
		AdvanceTo(4.0);
		TestTrue(TEXT("t = 4: D = 120 (tween just started)"), FMath::Abs(Pl.P.FindRef(TEXT("D")) - 120.0) < kTol);
		TestTrue(TEXT("tween of D is running"), Pl.IsTweening(TEXT("D")));
		for (const double U : { 0.1, 0.25, 0.5, 0.75, 0.9, 1.0 })
		{
			AdvanceTo(4.0 + 6.0 * U);
			const double Want = 120.0 + (168.0 - 120.0) * SampleEase(U);
			TestTrue(*FString::Printf(TEXT("D at u = %.2f: %.9f = %.9f"), U, Pl.P.FindRef(TEXT("D")), Want), FMath::Abs(Pl.P.FindRef(TEXT("D")) - Want) < kTol);
		}
		TestFalse(TEXT("tween of D ended at t = 1"), Pl.IsTweening(TEXT("D")));
		TestTrue(TEXT("D stays 168 during the wait"), (AdvanceTo(10.5), FMath::Abs(Pl.P.FindRef(TEXT("D")) - 168.0) < kTol));
		AdvanceTo(11.0 + 6.5 * 0.5); // second D tween: 168 -> 96, middle: ease(0.5) = 0.5 -> 132
		TestTrue(TEXT("second D tween starts from the CURRENT value (168), middle = 132"), FMath::Abs(Pl.P.FindRef(TEXT("D")) - 132.0) < kTol);
		TestTrue(TEXT("dirty flag set by the tween"), Pl.bDirty);

		// the result does not depend on the frame time: dt = 1/60 against one big step to the same time
		FPSPreviewPlayer A, B;
		A.Begin(Def.Preview, Defaults); B.Begin(Def.Preview, Defaults);
		for (int32 I = 0; I < 60 * 7; I++) A.Advance(1.0 / 60.0, Dummy);
		B.Advance(A.Now, Dummy);
		TestTrue(TEXT("D at 7 s is the same for dt = 1/60 and one step"), FMath::Abs(A.P.FindRef(TEXT("D")) - B.P.FindRef(TEXT("D"))) < 1e-6);

		// the same key replaces a running tween (tweens.set(key, ...)) and starts from the current value
		TArray<FPSPreviewStep> Two;
		FPSPreviewStep S1; S1.Kind = EPSPreviewStepKind::Param; S1.Key = TEXT("D"); S1.To = 180.0; S1.Dur = 10.0; Two.Add(S1);
		FPSPreviewStep W1; W1.Kind = EPSPreviewStepKind::Wait; W1.Dur = 5.0; Two.Add(W1);
		FPSPreviewStep S2; S2.Kind = EPSPreviewStepKind::Param; S2.Key = TEXT("D"); S2.To = 90.0; S2.Dur = 4.0; Two.Add(S2);
		FPSPreviewStep W2; W2.Kind = EPSPreviewStepKind::Wait; W2.Dur = 100.0; Two.Add(W2);
		FPSPreviewPlayer R;
		R.Begin(Two, Defaults);
		R.Advance(5.0, Dummy); // the first tween at u = 0.5: 120 + 60 * 0.5 = 150, the second starts here and replaces it
		TestTrue(TEXT("replacing tween: at its start D = 150"), FMath::Abs(R.P.FindRef(TEXT("D")) - 150.0) < kTol);
		R.Advance(2.0, Dummy); // 2 s into the second: u = 0.5 -> 150 + (90 - 150) * 0.5 = 120
		TestTrue(TEXT("replacing tween: middle of the second = 120"), FMath::Abs(R.P.FindRef(TEXT("D")) - 120.0) < kTol);
		R.Advance(2.0, Dummy);
		TestTrue(TEXT("replacing tween: the end = 90, the old one is gone"), FMath::Abs(R.P.FindRef(TEXT("D")) - 90.0) < kTol && !R.IsTweening(TEXT("D")));
	}

	// ---- controller in a scratch world: exit and rebuild throttle
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false, TEXT("PSPreviewTestWorld"));
	if (!TestNotNull(TEXT("scratch world"), World)) return false;
	FWorldContext& Ctx = GEngine->CreateNewWorldContext(EWorldType::EditorPreview);
	Ctx.SetCurrentWorld(World);
	FActorSpawnParameters SP;
	SP.bDeferConstruction = true;
	APSSceneActor* Scene = World->SpawnActor<APSSceneActor>(APSSceneActor::StaticClass(), FTransform::Identity, SP);
	FActorSpawnParameters CamSP; CamSP.Name = TEXT("PS_Camera");
	ACineCameraActor* Cam = World->SpawnActor<ACineCameraActor>(FVector::ZeroVector, FRotator::ZeroRotator, CamSP);
	APSViewController* Ctrl = World->SpawnActor<APSViewController>();
	UPSPanelWidget* Panel = CreateWidget<UPSPanelWidget>(World, UPSPanelWidget::StaticClass());
	if (TestNotNull(TEXT("scene"), Scene) && TestNotNull(TEXT("camera"), Cam) && TestNotNull(TEXT("controller"), Ctrl) && TestNotNull(TEXT("panel"), Panel))
	{
		Scene->FinishSpawning(FTransform::Identity);
		Scene->H = 55.0; Scene->D = 150.0; Scene->W = 30.0; // the user's values before V: the preview must start from the defaults
		Ctrl->Scene = Scene;
		Ctrl->Start();
		Panel->BuildUI();
		Panel->SetLinks(Scene, Ctrl);

		// ---- 5. rebuilds during 12 s of the preview (dt = 0.02): spacing and count
		TArray<double> RebuildTimes;
		Ctrl->OnParamsChanged.AddLambda([&]() { RebuildTimes.Add(Ctrl->GetClock()); });
		Ctrl->StartPreview();
		TestTrue(TEXT("bPreviewing"), Ctrl->bPreviewing);
		TestEqual(TEXT("scene H = default at the start of the preview"), Scene->H, 44.0);
		TestEqual(TEXT("scene D = default at the start of the preview"), Scene->D, 120.0);
		Ctrl->EditPreviewPlayer().P.Add(TEXT("D"), 90.4); // a value that Constrain must cut: W 22 stays, but W 36 below breaks the rule at D = 90
		Ctrl->EditPreviewPlayer().P.Add(TEXT("W"), 36.0);
		Ctrl->Update(0.05); // the first throttled rebuild takes the player values
		TestEqual(TEXT("write-back: scene W cut to 33 at D = 90.4"), Scene->W, 33.0);
		TestEqual(TEXT("write-back: the player W is the constrained 33"), Ctrl->GetPreviewPlayer().P.FindRef(TEXT("W")), 33.0);
		Ctrl->EditPreviewPlayer().SetValue(TEXT("D"), 120.0);
		Ctrl->EditPreviewPlayer().SetValue(TEXT("W"), 22.0);
		const double Dt = 0.02;
		const double Span = 12.0;
		for (double T = 0.0; T < Span; T += Dt) Ctrl->Update(Dt);
		TestTrue(TEXT("statistics label has PREVIEW"), Panel->GetStatsText().EndsWith(TEXT("PREVIEW")));
		const int32 Count = Ctrl->GetPreviewRebuildCount();
		const double Limit = FMath::FloorToDouble(Ctrl->GetClock() / PSPanel::DefaultRebuildInterval) + 1.0;
		TestTrue(*FString::Printf(TEXT("rebuilds %d <= throttle limit %.0f"), Count, Limit), Count <= Limit);
		TestTrue(TEXT("rebuilds happened (the tween of D runs from 4 s)"), Count >= 20);
		double MinGap = 1e9;
		for (int32 I = 1; I < RebuildTimes.Num(); I++) MinGap = FMath::Min(MinGap, RebuildTimes[I] - RebuildTimes[I - 1]);
		TestTrue(*FString::Printf(TEXT("gap between rebuilds %.4f s > 0.12"), MinGap), MinGap > PSPanel::DefaultRebuildInterval);
		TestFalse(TEXT("the first fly (3 s) has ended by 12 s"), Ctrl->IsFlying());
		TestEqual(TEXT("spin of the first view step (0.08) is active after its fly"), Ctrl->GetSpin(), 0.08);// Test ParametricScenes.Preview: the auto preview of task T10 (no PIE, no real waiting: the time is passed to Advance / Update).
		const double SceneD = Scene->D;
		TestTrue(TEXT("scene D follows the tween (> 120 at 12 s: 4 s + 6 s tween finished = 168)"), SceneD > 120.0);
		TestEqual(TEXT("panel D follows the preview"), Panel->GetParam(TEXT("D")), Scene->D);
		AddInfo(FString::Printf(TEXT("Preview: %d rebuilds in %.1f s (limit %.0f), min gap %.3f s, D = %.2f"), Count, Span, Limit, MinGap, SceneD));
		const double UserEdit = Panel->GetParam(TEXT("H"));
		Panel->StepParam(0, +1);
		TestEqual(TEXT("user edit blocked during the preview"), Panel->GetParam(TEXT("H")), UserEdit);

		// keys 1/2/3/T/P/R are ignored during the preview (handlers called directly, no PIE needed); V is not blocked
		{
			const FInputActionValue None;
			Scene->H = 60.0;
			Ctrl->OnView1(None); TestFalse(TEXT("key 1 blocked"), Ctrl->IsFlying());
			Ctrl->OnView2(None); TestFalse(TEXT("key 2 blocked"), Ctrl->IsFlying());
			Ctrl->OnView3(None); TestFalse(TEXT("key 3 blocked"), Ctrl->IsFlying());
			Ctrl->OnTop(None); TestFalse(TEXT("key T blocked"), Ctrl->IsFlying());
			Ctrl->OnPlayer(None); TestTrue(TEXT("key P blocked: still the scripted camera"), Ctrl->IsScripted());
			Ctrl->OnReset(None); TestEqual(TEXT("key R blocked: H not reset"), Scene->H, 60.0);
		}

		// sub-frame start of a fly: one frame of 12.2 s jumps from 12 s to 24.2 s, the view step at 24 s ("court") starts 0.2 s before the end of the frame
		const double WantLead = Ctrl->GetPreviewPlayer().Now + 12.2 - 24.0; // the script clock is not exactly 12 s (the extra frame of the write-back check, 601 frames of 0.02)
		Ctrl->Update(12.2);
		TestTrue(TEXT("jump: the fly of the step at 24 s is running"), Ctrl->IsFlying());
		TestTrue(*FString::Printf(TEXT("jump: FlyElapsed = Lead = %.6f (got %.9f)"), WantLead, Ctrl->FlyElapsed), WantLead > 0.0 && FMath::Abs(Ctrl->FlyElapsed - WantLead) < 1e-9);
		TestEqual(TEXT("jump: fly duration of the step (3.5 s)"), Ctrl->FlyDur, 3.5);

		// ---- 4. exit: round, constrain, overview, spin off
		Ctrl->EditPreviewPlayer().P.Add(TEXT("D"), 90.4);
		Ctrl->EditPreviewPlayer().P.Add(TEXT("W"), 36.2);
		Ctrl->EditPreviewPlayer().P.Add(TEXT("H"), 50.5);
		Ctrl->StopPreview();
		TestFalse(TEXT("bPreviewing off"), Ctrl->bPreviewing);
		TestEqual(TEXT("spin 0"), Ctrl->GetSpin(), 0.0);
		TestEqual(TEXT("H rounded 50.5 -> 51 (floor(x + 0.5), like math.round)"), Ctrl->GetPreviewPlayer().P.FindRef(TEXT("H")), 51.0);
		TestEqual(TEXT("D rounded 90.4 -> 90"), Ctrl->GetPreviewPlayer().P.FindRef(TEXT("D")), 90.0);
		TestEqual(TEXT("W rounded 36.2 -> 36, constrain at D = 90 -> 33"), Ctrl->GetPreviewPlayer().P.FindRef(TEXT("W")), 33.0);
		TestTrue(TEXT("the exit fly started"), Ctrl->IsFlying());
		const int32 Before = Ctrl->GetPreviewRebuildCount();
		for (int32 I = 0; I < 100 && (I < 10 || Ctrl->IsFlying()); I++) Ctrl->Update(0.05);
		TestEqual(TEXT("exactly one rebuild for the exit"), Ctrl->GetPreviewRebuildCount(), Before + 1);
		TestEqual(TEXT("scene H = 51"), Scene->H, 51.0);
		TestEqual(TEXT("scene D = 90"), Scene->D, 90.0);
		TestEqual(TEXT("scene W = 33"), Scene->W, 33.0);
		TestEqual(TEXT("panel H follows"), Panel->GetParam(TEXT("H")), 51.0);
		TestEqual(TEXT("panel W follows"), Panel->GetParam(TEXT("W")), 33.0);
		TestEqual(TEXT("panel slider D follows"), Panel->GetSliders()[1]->GetValue(), 90.f);
		TestTrue(TEXT("statistics label has no PREVIEW after the exit rebuild"), !Panel->GetStatsText().Contains(TEXT("PREVIEW")));
		TestTrue(TEXT("exit fly ends the spin of the view step: spin 0"), Ctrl->GetSpin() == 0.0);
		TestFalse(TEXT("fly finished"), Ctrl->IsFlying());
		FPSParams Final; Final.Add(TEXT("H"), 51.0); Final.Add(TEXT("D"), 90.0); Final.Add(TEXT("W"), 33.0);
		FPSShot Overview; APSViewController::ShotOf(Final, TEXT("overview"), Overview);
		TestTrue(TEXT("camera at overview of the final values"), (Ctrl->GetShot().Cf.P - Overview.Cf.P).GetAbsMax() < 1e-6 && FMath::Abs(Ctrl->GetShot().Fov - Overview.Fov) < 1e-9);
		for (int32 I = 0; I < 100; I++) Ctrl->Update(0.05);
		TestEqual(TEXT("rebuild count after 100 more frames is stable"), Ctrl->GetPreviewRebuildCount(), Before + 1);
		Ctrl->StopPreview();
		TestEqual(TEXT("StopPreview twice does nothing"), Ctrl->GetPreviewRebuildCount(), Before + 1);
	}

	GEngine->DestroyWorldContext(World);
	World->DestroyWorld(false);
	return !HasAnyErrors();
}

#endif // WITH_DEV_AUTOMATION_TESTS
