// Auto-preview script player, see Public/View/PSPreview.h. Source of the behaviour: runPreview / tweenParam of adapters/roblox/src/client/main.client.ts.
#include "View/PSPreview.h"

#include "View/PSViewController.h"

DEFINE_LOG_CATEGORY_STATIC(LogPSPreview, Log, All);

// tween = from + (to - from) * ease(t), t = clamp((T - T0) / Dur, 0, 1). Ease = APSViewController::Ease (cubic in-out, the same function as the camera fly).
// Manually changeable: the curve (APSViewController::Ease).
double FPSPreviewPlayer::TweenValue(double From, double To, double T0, double Dur, double T)
{
	const double U = Dur > 0.0 ? FMath::Clamp((T - T0) / Dur, 0.0, 1.0) : 1.0;
	return From + (To - From) * APSViewController::Ease(U);
}

// Sum of the wait durs = the time after which the script starts again. Nothing to tune.
double FPSPreviewPlayer::LoopLength(const TArray<FPSPreviewStep>& Steps)
{
	double Sum = 0.0;
	for (const FPSPreviewStep& S : Steps)
		if (S.Kind == EPSPreviewStepKind::Wait) Sum += S.Dur;
	return Sum;
}

// Begin: copy of the steps, P = start values, clock and step counter to zero. Nothing to tune (the start values are chosen by the controller).
void FPSPreviewPlayer::Begin(const TArray<FPSPreviewStep>& InSteps, const FPSParams& Start)
{
	Steps = InSteps;
	P = Start;
	Tweens.Reset();
	Log.Reset();
	bDirty = false;
	Now = 0.0;
	WaitUntil = 0.0;
	NextStep = 0;
	Loops = 0;
	bRunning = Steps.Num() > 0;
}

// Stop: the sample's `previewToken++; tweens.clear()`. Nothing to tune.
void FPSPreviewPlayer::Stop()
{
	bRunning = false;
	Tweens.Reset();
}

// Evaluates the tweens at script time T like the RenderStepped loop (`dirty = true` for every evaluated tween, the finished one is removed at t >= 1).
void FPSPreviewPlayer::EvalTweens(double T)
{
	for (auto It = Tweens.CreateIterator(); It; ++It)
	{
		const FTween& W = It.Value();
		P.Add(It.Key(), TweenValue(W.From, W.To, W.T0, W.Dur, T));
		bDirty = true;
		if (W.Dur <= 0.0 || T - W.T0 >= W.Dur) It.RemoveCurrent();
	}
}

// Advance: see the header. The steps run at their exact script time (WaitUntil), the tweens are brought to that time first so that `from` of a new tween is the value
// at that moment; the clock never drifts because a wait extends WaitUntil, not Now. Manually changeable: PSPreviewConst::MaxZeroTimeSteps (the guard against a script without waits).
void FPSPreviewPlayer::Advance(double Dt, TArray<FPSPreviewAction>& OutActions)
{
	if (!bRunning) return;
	const double Target = Now + FMath::Max(Dt, 0.0);
	int32 ZeroTime = 0;
	while (WaitUntil <= Target)
	{
		if (NextStep >= Steps.Num()) { NextStep = 0; Loops++; }
		const double Before = WaitUntil;
		EvalTweens(WaitUntil);
		const int32 Index = NextStep++;
		const FPSPreviewStep& St = Steps[Index];
		if (bRecordLog) Log.Add({ Index, WaitUntil, St.Kind });
		switch (St.Kind)
		{
		case EPSPreviewStepKind::View:
		case EPSPreviewStepKind::Toggle: // T13: the storm switch and the strike act (the controller drives APSStormActor); they take no script time
		case EPSPreviewStepKind::Strike:
		{
			FPSPreviewAction A;
			A.Kind = St.Kind;
			A.StepIndex = Index; A.Time = WaitUntil; A.Lead = Target - WaitUntil; A.View = St.View; A.Dur = St.Dur;
			A.Spin = St.Spin.IsSet() ? St.Spin.GetValue() : 0.0;
			A.Key = St.Key; A.bOn = St.bOn;
			OutActions.Add(A);
			break;
		}
		case EPSPreviewStepKind::Param:
		{
			FTween W;
			W.From = P.FindRef(St.Key); W.To = St.To; W.T0 = WaitUntil; W.Dur = St.Dur;
			Tweens.Add(St.Key, W); // the same key replaces the running tween (tweens.set(key, ...))
			break;
		}
		case EPSPreviewStepKind::Wait:
			WaitUntil += St.Dur;
			break;
		default:
			break;
		}
		ZeroTime = (WaitUntil > Before) ? 0 : ZeroTime + 1;
		if (ZeroTime > PSPreviewConst::MaxZeroTimeSteps)
		{
			UE_LOG(LogPSPreview, Warning, TEXT("PSPreview: the script has no waits (%d steps without time passing), stopped"), ZeroTime);
			bRunning = false;
			break;
		}
	}
	EvalTweens(Target);
	Now = Target;
}
