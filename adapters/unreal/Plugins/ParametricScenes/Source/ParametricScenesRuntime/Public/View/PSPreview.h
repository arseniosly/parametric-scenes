// Auto-preview script player of the Unreal adapter. Counterpart of runPreview / tweenParam of
// adapters/roblox/src/client/main.client.ts. No world, no actors and no real clock inside (the only outside call is the pure static APSViewController::Ease): the time is passed to Advance(Dt), so the tests run a
// whole cycle in microseconds and the controller drives it from Tick. docs/ue-port/spec.md section 8.
#pragma once

#include "CoreMinimal.h"
#include "Core/PSScene.h"

/** Numbers of the preview taken from main.client.ts. Manually changeable here (the script itself - durations, targets, spins - lives in PSWellSanctuary.cpp). */
namespace PSPreviewConst
{
	/** Step kinds that are effects of the scene, not of the camera or the parameters: "toggle" (the storm switch) and "strike" (lightning). Since T13 they ACT
	 *  (an action for the controller, which drives APSStormActor), but they take no script time. */
	inline bool IsEffect(EPSPreviewStepKind Kind) { return Kind == EPSPreviewStepKind::Toggle || Kind == EPSPreviewStepKind::Strike; }

	/** Rounding of every parameter on exit (main.client.ts: math.round(v) = a step of 1). Manually changeable: e.g. 2 snaps to even values. */
	constexpr double ExitRoundStep = 1.0;

	/** Lower bound of PreviewRoundStep (a step of 0 would divide by zero). */
	constexpr double MinRoundStep = 0.01;

	/** Upper bound of steps run without any time passing (a script without a wait would loop forever; it is stopped after this many). */
	constexpr int32 MaxZeroTimeSteps = 4096;
}

/**
 * What the player asks the controller to do at a moment of the script: a view step (fly + spin), a toggle step (Key = "storm", bOn) or a strike step.
 * Params are not actions: they are read from FPSPreviewPlayer::P.
 */
struct PARAMETRICSCENESRUNTIME_API FPSPreviewAction
{
	/** View, Toggle or Strike (the kind of the step). */
	EPSPreviewStepKind Kind = EPSPreviewStepKind::View;
	/** Index of the step in FPSSceneDef::Preview. */
	int32 StepIndex = 0;
	/** Script time of the step, seconds from the start (exact, not the frame time). */
	double Time = 0.0;
	/** Seconds between the step and the end of the Advance call (the fly has already run this long: sub-frame accuracy). */
	double Lead = 0.0;
	/** View id of the step. */
	FString View;
	/** Fly duration (the step's dur) and the spin speed afterwards, rad/s (0 when the step has none: `st.spin ?? 0`). */
	double Dur = 0.0;
	double Spin = 0.0;
	/** Toggle: the switched key ("storm") and its new state. */
	FString Key;
	bool bOn = false;
};

/** One executed step in the optional log (the tests compare it with expected.json). */
struct PARAMETRICSCENESRUNTIME_API FPSPreviewLogEntry
{
	int32 StepIndex = 0;
	double Time = 0.0;
	EPSPreviewStepKind Kind = EPSPreviewStepKind::Wait;
};

/**
 * Runs FPSSceneDef::Preview in a loop like runPreview: steps run one after another; "wait" holds the script for its dur; "view" starts a fly (reported as an
 * action) and sets the spin; "param" starts a tween of P[key] (from = the current value, ease, parallel to the script, the same key replaces the old tween);
 * "toggle" and "strike" are reported as actions (the controller switches the storm / strikes; T13) and take no time. After the last step the script starts again
 * from the first, at once.
 */
struct PARAMETRICSCENESRUNTIME_API FPSPreviewPlayer
{
	/** Parameter values the tweens write (the sample's `P`). The controller copies them to the scene and writes the constrained W back with SetValue. */
	FPSParams P;

	/** True when a tween moved P since the last ClearDirty (the controller then asks the rebuild throttle for a rebuild). */
	bool bDirty = false;

	/** Record every executed step in Log (off by default: the log grows forever). Used by the tests. */
	bool bRecordLog = false;
	TArray<FPSPreviewLogEntry> Log;

	/** Script clock, seconds since Begin (sum of the Advance dts). */
	double Now = 0.0;
	/** Index of the next step and the number of finished loops. */
	int32 NextStep = 0;
	int32 Loops = 0;
	/** True between Begin and Stop. */
	bool bRunning = false;

	/** Starts the script: the steps of `Def.Preview`, P = `Start` (the controller passes the defaults, like `for (k, v) in defaults(scene) P[k] = v`), clock 0, step 0. */
	void Begin(const TArray<FPSPreviewStep>& InSteps, const FPSParams& Start);

	/** Stops: tweens dropped, nothing runs any more. P keeps its last values. */
	void Stop();

	/**
	 * Moves the script clock by Dt seconds: runs every step due (a step due at time T runs at exactly T, in order), appends the view / toggle / strike steps to OutActions, then
	 * evaluates the tweens at the new time (P[key] = from + (to - from) * ease(t), t = clamp((Now - t0) / dur, 0, 1); a tween ends at t = 1). Dt = 0 runs the steps due now.
	 */
	void Advance(double Dt, TArray<FPSPreviewAction>& OutActions);

	/** Overwrites one value of P (the controller writes the constrained W back after a rebuild, like the constrain of the sample changes P in place). */
	void SetValue(const FString& Key, double Value) { P.Add(Key, Value); }

	/** True while a tween of the key is running. */
	bool IsTweening(const FString& Key) const { return Tweens.Contains(Key); }

	/** Total length of one loop, seconds: the sum of the wait durs (the loop closes at this time). */
	static double LoopLength(const TArray<FPSPreviewStep>& Steps);

	/** The sample's tween value: From + (To - From) * Ease(clamp((T - T0) / Dur, 0, 1)); Dur <= 0 gives To. Static: the tests check it against the formula. */
	static double TweenValue(double From, double To, double T0, double Dur, double T);

private:
	/** A running tween: start time (script clock), duration, start and end value. */
	struct FTween { double From = 0.0, To = 0.0, T0 = 0.0, Dur = 0.0; };
	TArray<FPSPreviewStep> Steps;
	TMap<FString, FTween> Tweens;
	/** Script time at which the next step runs (the end of the current wait). */
	double WaitUntil = 0.0;

	/** Evaluates all tweens at script time T (writes P, sets bDirty, drops the finished ones). */
	void EvalTweens(double T);
};
