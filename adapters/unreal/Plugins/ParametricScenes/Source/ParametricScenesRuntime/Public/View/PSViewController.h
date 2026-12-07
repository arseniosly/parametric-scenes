// Camera controller of the Unreal adapter. Counterpart of the camera part of adapters/roblox/src/client/main.client.ts:
// shotOf, flyTo, playerCamera, ease, the RenderStepped fly / spin block and the keys 1/2/3/T/P/V/R (V = the auto preview, see PSPreview.h).
// docs/ue-port/spec.md sections 1, 2, 3.
//
// ALL camera logic runs in Roblox coordinates (FPSCFrame in studs + vertical fov, like main.client.ts); the only conversion to Unreal
// is PSConvert::ToUECamera at the end of every tick, written to the CineCamera actor PS_Camera (transform + focal length).
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Core/PSCFrame.h"
#include "Core/PSScene.h"
#include "UI/PSRebuildThrottle.h"
#include "View/PSPreview.h"
#include "PSViewController.generated.h"

class APSSceneActor;
class APSStormActor;
class UPSPanelWidget;
class ACineCameraActor;
class APlayerController;
class UInputAction;
class UInputMappingContext;
struct FInputActionValue;

/** Broadcast after ResetParams (key R) has put H/D/W of the scene back to the defaults: the panel re-reads its sliders. */
DECLARE_MULTICAST_DELEGATE(FPSOnParamsReset);
/** Broadcast after a rebuild made by the preview (and by its exit): H/D/W of the scene changed, the panel re-reads its sliders (SyncFromScene). */
DECLARE_MULTICAST_DELEGATE(FPSOnParamsChanged);
/** Broadcast when the camera mode changes: true = scripted camera (cursor over the panel), false = free camera (key P: mouse looks around). */
DECLARE_MULTICAST_DELEGATE_OneParam(FPSOnCameraMode, bool /*bScripted*/);

/** Camera state in Roblox terms: the CFrame (studs, Y up) and the VERTICAL field of view in degrees. Mirrors `Shot` of main.client.ts. */
struct PARAMETRICSCENESRUNTIME_API FPSShot
{
	FPSCFrame Cf;
	double Fov = 70.0;
};

/**
 * Views, smooth fly, spin and keys. Placed in L_WellSanctuary (label PS_ViewController); finds the APSSceneActor and the CineCamera
 * PS_Camera of its level (spawns the camera if missing). Ticks in the game; ticks in the editor only when bTickInEditor is on.
 * Input (Enhanced Input, IMC_PS) is bound in the game only: 1 overview, 2 eye, 3 banner, T top, P free camera, V auto preview, R reset, N storm, L lightning (T13).
 */
UCLASS(BlueprintType, meta = (DisplayName = "PS View Controller"))
class PARAMETRICSCENESRUNTIME_API APSViewController : public AActor
{
	GENERATED_BODY()

public:
	/** Constructor: enables ticking, creates the root. Nothing to tune here (see the properties). */
	APSViewController();

	// ---- links (empty = looked up in the level in Start; the camera is spawned if the level has none)

	/** Scene whose H/D/W the views are computed from. Empty = the first APSSceneActor of the level. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Links")
	TObjectPtr<APSSceneActor> Scene;

	/** The scripted camera. Empty = the ACineCameraActor tagged / labelled PS_Camera, else a new one is spawned. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Links")
	TObjectPtr<ACineCameraActor> Camera;

	/** The thunderstorm (keys N / L, the preview steps "toggle storm" and "strike"). Empty = the first APSStormActor of the level; a game world without one gets a new one. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Links")
	TObjectPtr<APSStormActor> Storm;

	// ---- settings

	/** Default duration of FlyTo, seconds (main.client.ts: flyTo(viewId, dur = 1)). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|View", meta = (ClampMin = "0.01"))
	double DefaultFlyDuration = 1.0;

	/** Rounding step of the parameters when the preview ends (main.client.ts: math.round = 1). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Preview", meta = (ClampMin = "0.01"))
	double PreviewRoundStep = PSPreviewConst::ExitRoundStep;

	/** Minimum time between two rebuilds during the preview, seconds (same 0.12 as the panel). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Preview", meta = (ClampMin = "0"))
	double PreviewRebuildInterval = PSPanel::DefaultRebuildInterval;

	/** View the camera flies to when the preview ends (main.client.ts: flyTo("overview")). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Preview")
	FName PreviewExitView = TEXT("overview");

	/** Vertical field of view of the free camera (key P), degrees (Roblox: camera.FieldOfView = 70). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|View", meta = (ClampMin = "5", ClampMax = "150"))
	double FreeCameraFov = 70.0;

	/** View the game starts in (main.client.ts: flyTo("overview", 0.01)). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|View")
	FName StartView = TEXT("overview");

	/** Duration of the start fly, seconds (0.01 = practically a cut, like the sample). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|View", meta = (ClampMin = "0.01"))
	double StartFlyDuration = 0.01;

	/** Pawn class of the free camera (key P). ASpectatorPawn: flies, no collision, WASD + mouse look. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|View")
	TSubclassOf<APawn> FreePawnClass;

	/** Tick (and drive PS_Camera) in the editor viewport too. Off by default: the controller works in the game only. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|View")
	bool bTickInEditor = false;

	/** True while the auto preview (key V) runs: keys 1/2/3/T/P/R and the user edits of the panel are ignored then (V still works). Set by StartPreview / StopPreview. */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "PS|View")
	bool bPreviewing = false;

	// ---- panel

	/**
	 * Hard reference to the panel Widget Blueprint WBP_PS_Panel. It exists so that a packaged build contains the Blueprint: this actor is saved in the level,
	 * and the cooker follows the reference (a TSoftClassPtr alone would not pull it into the package). Filled by the PSMakeAssets level step (only when empty,
	 * a manual choice is never overwritten); APSPlayerController::ShowPanel reads it. Empty = the soft PanelClass of the player controller, then the native class.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Panel")
	TSubclassOf<UPSPanelWidget> PanelWidgetClass;

	// ---- input assets (created by the PSMakeAssets commandlet in /ParametricScenes/Input; empty = loaded by path in Start)

	UPROPERTY(EditAnywhere, Category = "PS|Input") TObjectPtr<UInputMappingContext> MappingContext;
	UPROPERTY(EditAnywhere, Category = "PS|Input") TObjectPtr<UInputAction> ActionView1;
	UPROPERTY(EditAnywhere, Category = "PS|Input") TObjectPtr<UInputAction> ActionView2;
	UPROPERTY(EditAnywhere, Category = "PS|Input") TObjectPtr<UInputAction> ActionView3;
	UPROPERTY(EditAnywhere, Category = "PS|Input") TObjectPtr<UInputAction> ActionTop;
	UPROPERTY(EditAnywhere, Category = "PS|Input") TObjectPtr<UInputAction> ActionPlayer;
	UPROPERTY(EditAnywhere, Category = "PS|Input") TObjectPtr<UInputAction> ActionPreview;
	UPROPERTY(EditAnywhere, Category = "PS|Input") TObjectPtr<UInputAction> ActionReset;
	UPROPERTY(EditAnywhere, Category = "PS|Input") TObjectPtr<UInputAction> ActionStorm;
	UPROPERTY(EditAnywhere, Category = "PS|Input") TObjectPtr<UInputAction> ActionStrike;

	// ---- events (the size panel listens)

	/** Broadcast by ResetParams (key R) after the rebuild. */
	FPSOnParamsReset OnParamsReset;
	/** Broadcast after every rebuild made by the preview (tween steps and the exit): the panel syncs its sliders. */
	FPSOnParamsChanged OnParamsChanged;
	/** Broadcast when the camera switches between scripted (true) and free (false). */
	FPSOnCameraMode OnCameraMode;

	// ---- pure helpers (static: no world needed, used by the tests)

	/**
	 * shotOf of main.client.ts: view `ViewId` of the well scene for the parameters `Params` -> lookAt(eye, target, up) + fov,
	 * up = PickCameraUp (0,0,-1 for the top-down view). Returns false for an unknown id. Nothing to tune.
	 */
	static bool ShotOf(const FPSParams& Params, const FString& ViewId, FPSShot& Out);

	/** `ease` of main.client.ts: cubic in-out, t in 0..1 -> 0..1 (0.5 -> 0.5). Change here for another fly feel. */
	static double Ease(double T);

	/** CFrame:Lerp + fov lerp: position and fov linear, rotation by quaternion slerp (shortest arc); E = eased fraction 0..1. */
	static FPSShot LerpShot(const FPSShot& From, const FPSShot& To, double E);

	/** One spin step: CFrame.Angles(0, Theta, 0) * Base, i.e. a turn about the world Y through the origin (Theta > 0 = counter-clockwise seen from above). */
	static FPSCFrame SpinFrame(const FPSCFrame& Base, double Theta);

	/** UE camera transform -> Roblox CFrame (FromUE of the position, FromUEDir of the X / Y / Z axes). Used to start a fly from the player view. */
	static FPSCFrame FrameFromUE(const FTransform& Cam);

	/** Roblox camera state -> UE camera (location, rotation, focal length): PSConvert::ToUECamera on eye = P, target = P + look, up = frame up. */
	static void ToUE(const FPSShot& Shot, FTransform& OutTransform, double& OutFocalLength);

	/**
	 * Camera setup (also used by the level maker): filmback 36 x 20.25 mm (16:9), bConstrainAspectRatio = true, focus disabled (no DOF),
	 * focal length limits wide enough for every view. Manually changeable: the sensor (PSConvert::SensorWidthMm / SensorHeightMm).
	 */
	static void ConfigureCineCamera(ACineCameraActor* Cam);

	// ---- operations

	/** Resolves the links, configures PS_Camera, binds the keys (game only), makes PS_Camera the view target and flies to StartView. Called by BeginPlay; C++ tests call it directly. */
	void Start();

	/** shotOf for the current scene parameters (H/D/W of Scene constrained like Rebuild, or the defaults without a scene). */
	bool ShotOfView(const FString& ViewId, FPSShot& Out) const;

	/** flyTo(viewId, dur) of main.client.ts: scripted camera, from = current state, to = ShotOf(view); Dur <= 0 becomes 0.01 s (math.max(dur, 0.01)). C++ only. */
	void FlyTo(FName ViewId, double Dur);

	/** flyTo(viewId) with the default duration DefaultFlyDuration (the sample's `dur = 1`). Called by the keys 1/2/3/T; Blueprint-callable. */
	UFUNCTION(BlueprintCallable, Category = "PS")
	void FlyTo(FName ViewId);

	/** playerCamera (key P): scripted = false, no fly / spin, a free pawn is possessed at the current camera pose, fov FreeCameraFov (vertical). */
	UFUNCTION(BlueprintCallable, Category = "PS")
	void PlayerCamera();

	/** Key R: H/D/W of the scene = the defaults, Rebuild. The camera stays where it is (like the sample). */
	UFUNCTION(BlueprintCallable, Category = "PS")
	void ResetParams();

	/** Key V: turns the auto preview on or off (StartPreview / StopPreview). Also the console command `ps.Preview`. */
	UFUNCTION(BlueprintCallable, Category = "PS")
	void TogglePreview();

	/**
	 * Preview on (main.client.ts togglePreview, previewing = true): H/D/W of the scene = the defaults, spin off, the script starts from step 0 (bPreviewing = true, the
	 * keys and the panel edits are blocked). Does nothing when it already runs.
	 */
	UFUNCTION(BlueprintCallable, Category = "PS")
	void StartPreview();

	/**
	 * Preview off: tweens dropped, spin 0, every parameter rounded (PreviewRoundStep), the scene constrain applied, the rebuild asked from the throttle, the camera flies to
	 * PreviewExitView, bPreviewing = false (the panel loses "PREVIEW"). Does nothing when it does not run.
	 */
	UFUNCTION(BlueprintCallable, Category = "PS")
	void StopPreview();

	/**
	 * One frame of the controller: the preview (script clock +Dt, flies / spin from the view steps, tween values -> the scene through the rebuild throttle), then Step(Dt) of
	 * the camera. Tick calls it; the tests call it with exact dt and no waiting (the time is a parameter).
	 */
	void Update(double Dt);

	/** Preview part of Update: the script and the throttled rebuild only (no camera step). */
	void AdvancePreview(double Dt);

	/** Number of rebuilds made by the preview and its exit (read only; the tests compare it with what the 0.12 s throttle allows). */
	int32 GetPreviewRebuildCount() const { return PreviewRebuilds; }
	/** The script player (read only; the tests read the log and the values). */
	const FPSPreviewPlayer& GetPreviewPlayer() const { return Player; }
	/** The script player for the tests / the console command (log switch, values). */
	FPSPreviewPlayer& EditPreviewPlayer() { return Player; }
	/**
	 * 1 = every throttled preview step really rebuilds the scene (the game); N > 1 = only every N-th does, the others only apply constrain + write the values (used by `ps.Preview sim`
	 * so that 128 s of virtual time do not mean hundreds of synchronous rebuilds). The throttle itself (0.12 s) and the count are the same.
	 */
	int32 PreviewRebuildStride = 1;
	/** true = the preview steps "toggle storm" / "strike" switch the storm actor (the game); false = they are only logged (`ps.Preview sim`, virtual time). */
	bool bPreviewDrivesStorm = true;
	/** Number of throttled steps that really called Scene->Rebuild (equals GetPreviewRebuildCount while the stride is 1). */
	int32 GetPreviewRealRebuildCount() const { return PreviewRealRebuilds; }
	/** Clock of the rebuild throttle, seconds (sum of all Update dts). */
	double GetClock() const { return Clock; }

	/**
	 * Frame-time measurement of the preview (console: `ps.Preview perf <seconds> [flight] [quit]`). Starts the preview (after kPerfWarmupSeconds), records the real wall time of
	 * every frame and of every scene rebuild for Seconds, logs the summary (LogPSPerf: avg / max / p99 frame, frames over 33 and 50 ms, rebuild avg / max, engine thread times)
	 * and stops the preview. bFlightOnly = the preview flies and spins but the scene is NOT rebuilt (the baseline without rebuilds). bQuit = exits the game when done
	 * (for a `-game` run). Manually changeable: the numbers kPerf* at the top of PSViewController.cpp.
	 */
	void BeginPerfRun(double Seconds, bool bFlightOnly, bool bQuit);
	/** True while a perf run (or its warmup) is going on. */
	bool IsPerfRunning() const { return bPerfActive; }

	/** Sets the spin speed, rad/s about the world Roblox Y (0 = none); the auto preview sets it from the view steps. */
	void SetSpin(double RadPerSec) { Spin = RadPerSec; }

	/**
	 * One camera step of dt seconds (the RenderStepped block of main.client.ts): fly (ease, lerp / slerp / fov lerp) or, without a fly, spin;
	 * then the state is written to PS_Camera. Tick calls it; the tests call it with exact dt. Only while scripted.
	 */
	void Step(double Dt);

	/** Current Roblox camera state (CFrame + vertical fov); read only, for the tests and the panel. */
	const FPSShot& GetShot() const { return Cur; }
	/** True while PS_Camera is the view (false in the free camera mode). */
	bool IsScripted() const { return bScripted; }
	/** True while a fly is in progress. */
	bool IsFlying() const { return bFlying; }
	/** Current spin speed, rad/s. */
	double GetSpin() const { return Spin; }
	/** The free pawn of key P (null when none); for the tests. */
	APawn* GetFreePawn() const { return FreePawn; }

protected:
	virtual void BeginPlay() override;
	/** Takes this actor out of the tick prerequisites of the player controller (set in Start). */
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual void Tick(float DeltaSeconds) override;
	/** Lets the actor tick in the editor viewport (not only in game) when bTickInEditor is on. Manually changeable: the bTickInEditor property (or return true here to always tick). */
	virtual bool ShouldTickIfViewportsOnly() const override { return bTickInEditor; }

private:
	friend class FPSPreviewTest; // the automation test reads FlyElapsed and calls the key handlers outside PIE
	friend class FPSStormPreviewTest; // T13: the storm test calls the keys N / L outside PIE
	/** Current state (Roblox CFrame + vertical fov) = what the scripted camera shows. */
	FPSShot Cur;
	/** Fly in progress: start / end shots, elapsed and total seconds. */
	FPSShot FlyFrom, FlyTarget;
	double FlyElapsed = 0.0, FlyDur = 1.0;
	bool bFlying = false;
	/** Spin speed, rad/s (main.client.ts: `spin`). */
	double Spin = 0.0;
	/** True while PS_Camera is the view (false in the free camera mode). */
	bool bScripted = false;
	bool bStarted = false;
	/** Storm switch before the preview started (the preview toggles the storm; its exit puts this back). */
	bool bStormBeforePreview = false;
	/** Preview: the script player, the rebuild throttle, the clock of the throttle and the number of rebuilds. */
	FPSPreviewPlayer Player;
	FPSRebuildThrottle PreviewThrottle;
	double Clock = 0.0;
	int32 PreviewRebuilds = 0;
	int32 PreviewRealRebuilds = 0;
	/** Perf run state (see BeginPerfRun): request, clocks and the collected samples (milliseconds). */
	bool bPerfActive = false, bPerfFlight = false, bPerfQuit = false, bPerfRecording = false;
	/** Diagnostics only (set by the perf run in flight mode): the throttled preview steps skip Scene->Rebuild (the values and the constrain still run). */
	bool bDebugSkipRebuild = false;
	double PerfSeconds = 0.0, PerfWallStart = 0.0, PerfLastWall = 0.0;
	TArray<float> PerfFrameMs, PerfRebuildMs, PerfGenMs, PerfGameMs, PerfRenderMs, PerfGpuMs, PerfApplyMs, PerfFxMs, PerfLayersMs;
	/** Per-frame part of the perf run: warmup -> start preview -> record -> finish. */
	void TickPerf();
	/** Logs the summary of the perf run and stops it. */
	void FinishPerf();
	/** Pawn spawned by PlayerCamera (destroyed when a fly starts). */
	UPROPERTY(Transient) TObjectPtr<APawn> FreePawn;

	/** The throttle step: when due, Player values -> scene H/D/W, Rebuild, the constrained W goes back to the player, OnParamsChanged. */
	void TickPreviewRebuild();
	/** Finds Scene / Camera in the level, spawns the camera if missing. */
	void ResolveLinks();
	/** Loads the input assets by path when the properties are empty, adds the mapping context and binds the actions (game, local player only). */
	void SetupInput(APlayerController* PC);
	/** Writes Cur to PS_Camera (PSConvert::ToUECamera -> actor transform + CurrentFocalLength). */
	void ApplyToCamera();
	/** First local player controller (null in the editor / tests). */
	APlayerController* GetPC() const;
	/** Gives control back to the scripted camera: unpossess + destroy the free pawn, PS_Camera becomes the view target. */
	void EnterScripted(APlayerController* PC);

	/** Key 1: fly to "overview" (ignored while bPreviewing). */
	void OnView1(const FInputActionValue&);
	/** Key 2: fly to "eye" (ignored while bPreviewing). */
	void OnView2(const FInputActionValue&);
	/** Key 3: fly to "banner" (ignored while bPreviewing). */
	void OnView3(const FInputActionValue&);
	/** Key T: fly to the top-down view "top" (ignored while bPreviewing). */
	void OnTop(const FInputActionValue&);
	/** Key P: free camera (PlayerCamera; ignored while bPreviewing). */
	void OnPlayer(const FInputActionValue&);
	/** Key V: preview toggle (TogglePreview); works also while bPreviewing, like the sample; refused while the scene is baked. */
	void OnPreview(const FInputActionValue&);
	/** Key R: reset H/D/W to the defaults (ignored while bPreviewing; refused while the scene is baked). */
	void OnReset(const FInputActionValue&);
	/** Key N: storm on / off (APSStormActor::ToggleStorm). Works also during the preview (the preview exit puts the storm back as it was before the preview). */
	void OnStorm(const FInputActionValue&);
	/** Key L: one lightning strike (APSStormActor::Strike; refused while the storm is off). */
	void OnStrike(const FInputActionValue&);
	/** Sets the horizontal fov of the player camera from the vertical FreeCameraFov and the current viewport aspect (called every tick in the free mode). */
	void UpdateFreeCameraFov(APlayerController* PC);
};
