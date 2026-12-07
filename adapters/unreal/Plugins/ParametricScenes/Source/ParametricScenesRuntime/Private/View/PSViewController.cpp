// Camera controller, see Public/View/PSViewController.h. Source of the behaviour: adapters/roblox/src/client/main.client.ts
// (shotOf, flyTo, playerCamera, ease, the RenderStepped fly / spin block, the key handlers).
#include "View/PSViewController.h"

#include "Adapter/PSConvert.h"
#include "Adapter/PSSceneActor.h"
#include "Scenes/PSWellSanctuary.h"
#include "Weather/PSStorm.h"

#include "CineCameraActor.h"
#include "CineCameraComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "EnhancedInputComponent.h"
#include "EnhancedInputSubsystems.h"
#include "Engine/LocalPlayer.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/SpectatorPawn.h"
#include "Camera/PlayerCameraManager.h"
#include "InputAction.h"
#include "InputMappingContext.h"
#include "Engine/Engine.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "HAL/PlatformMisc.h"
#include "RenderCore.h"
#include "RHI.h"

DEFINE_LOG_CATEGORY_STATIC(LogPSView, Log, All);
DEFINE_LOG_CATEGORY_STATIC(LogPSPerf, Log, All);

namespace
{
	// Name / tag of the scripted camera actor in the level. Change together with PSMakeAssets.
	const TCHAR* const kCameraName = TEXT("PS_Camera");
	// Input assets of the plugin (created by PSMakeAssets). Change together with the commandlet.
	const TCHAR* const kInputDir = TEXT("/ParametricScenes/Input/");

	// Lens limits of PS_Camera: wide enough for every view (the focal length follows the vertical fov) and the f-stop range of a CineCamera. Manually changeable.
	constexpr float kMinFocalLengthMm = 1.0f, kMaxFocalLengthMm = 1000.0f;
	constexpr float kMinFStop = 0.5f, kMaxFStop = 32.0f;

	// Perf run (ps.Preview perf): seconds after the start of the game before the preview starts (the level settles), seconds after the start of the preview that are not
	// counted (the first rebuilds, shader / mesh warm-up), and the frame-time limits that are counted as hitches (ms). Manually changeable.
	constexpr double kPerfWarmupSeconds = 3.0;
	constexpr double kPerfSettleSeconds = 2.0;
	constexpr float kPerfHitch1Ms = 33.4f, kPerfHitch2Ms = 50.0f;

	// A perf request made by the console before the controller exists / has started (consumed by the first controller Tick).
	struct FPSPendingPerf { bool bSet = false; double Seconds = 20.0; bool bFlight = false, bQuit = false; };
	FPSPendingPerf GPendingPerf;

	// Loads an asset of the plugin by short name if the property is still empty.
	template <typename T>
	void LoadIfEmpty(TObjectPtr<T>& Ptr, const TCHAR* Name)
	{
		if (!Ptr) Ptr = LoadObject<T>(nullptr, *(FString(kInputDir) + Name + TEXT(".") + Name));
	}
}

// Constructor: the actor ticks (every frame, also needed for the fly), default free pawn = ASpectatorPawn. Nothing to tune here.
APSViewController::APSViewController()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = true;
	// The camera is moved here, so this actor must tick BEFORE the player controller updates its camera manager (both tick in the default group TG_PrePhysics; without an order the camera shows the
	// previous frame at random, which looks like stutter while it flies). The order itself (player controller after this actor) is set in Start.
	SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Root")));
	FreePawnClass = ASpectatorPawn::StaticClass();
}

// shotOf: view -> lookAt(eye, target, up). Up = PickCameraUp: (0,0,-1) for a (nearly) vertical view direction, else (0,1,0).
bool APSViewController::ShotOf(const FPSParams& Params, const FString& ViewId, FPSShot& Out)
{
	const FPSViewDef* View = PSWell::GetSceneDef().Views.FindByPredicate([&](const FPSViewDef& V) { return V.Id == ViewId; });
	if (!View || !View->Get) return false;
	const FPSViewPose Pose = View->Get(Params);
	Out.Cf = FPSCFrame::LookAt(Pose.Eye, Pose.Target, PSConvert::PickCameraUp(Pose.Eye, Pose.Target));
	Out.Fov = Pose.Fov;
	return true;
}

// ease: cubic in-out. Manually changeable: the curve (e.g. 3t^2 - 2t^3 for a softer start).
double APSViewController::Ease(double T)
{
	return T < 0.5 ? 4.0 * T * T * T : 1.0 - FMath::Pow(-2.0 * T + 2.0, 3.0) / 2.0;
}

// CFrame:Lerp: linear position, quaternion slerp of the rotation (rows of the FMatrix = Right, Up, Back); fov linear.
FPSShot APSViewController::LerpShot(const FPSShot& From, const FPSShot& To, double E)
{
	const auto ToQuat = [](const FPSCFrame& F) { return FQuat(FMatrix(F.RightVector(), F.UpVector(), F.BackVector(), FVector::ZeroVector)); };
	const FQuat Q = FQuat::Slerp(ToQuat(From.Cf), ToQuat(To.Cf), E).GetNormalized();
	FPSShot Out;
	Out.Cf = FPSCFrame::FromMatrix(PSV3::Lerp(From.Cf.P, To.Cf.P, E), Q.GetAxisX(), Q.GetAxisY(), Q.GetAxisZ());
	Out.Fov = From.Fov + (To.Fov - From.Fov) * E;
	return Out;
}

// CFrame.Angles(0, theta, 0) * base: the whole frame (position too) turns about the world Y through the origin.
FPSCFrame APSViewController::SpinFrame(const FPSCFrame& Base, double Theta)
{
	return FPSCFrame::Angles(0.0, Theta, 0.0).Mul(Base);
}

// UE camera -> Roblox frame: look = FromUEDir(X), right = FromUEDir(Y), up = FromUEDir(Z), back = -look.
FPSCFrame APSViewController::FrameFromUE(const FTransform& Cam)
{
	const FQuat Q = Cam.GetRotation();
	return FPSCFrame::FromMatrix(PSConvert::FromUE(Cam.GetLocation()), PSConvert::FromUEDir(Q.GetAxisY()), PSConvert::FromUEDir(Q.GetAxisZ()),
		PSConvert::FromUEDir(Q.GetAxisX()) * -1.0);
}

// The single conversion to Unreal for the camera: PSConvert::ToUECamera. Nothing to tune.
void APSViewController::ToUE(const FPSShot& Shot, FTransform& OutTransform, double& OutFocalLength)
{
	const FVector Look = Shot.Cf.BackVector() * -1.0;
	const PSConvert::FPSUECamera Cam = PSConvert::ToUECamera(Shot.Cf.P, Shot.Cf.P + Look, Shot.Cf.UpVector(), Shot.Fov);
	OutTransform = Cam.Transform;
	OutFocalLength = Cam.FocalLength;
}

// First local player. In the editor viewport / the tests there is none and the function returns null.
APlayerController* APSViewController::GetPC() const
{
	UWorld* W = GetWorld();
	return (W && W->IsGameWorld()) ? W->GetFirstPlayerController() : nullptr;
}

// Finds the scene actor and the PS_Camera of the level; spawns the camera when missing. Manually changeable: the name / tag kCameraName.
void APSViewController::ResolveLinks()
{
	UWorld* W = GetWorld();
	if (!W) return;
	if (!Scene)
		for (TActorIterator<APSSceneActor> It(W); It; ++It) { Scene = *It; break; }
	if (!Camera)
		for (TActorIterator<ACineCameraActor> It(W); It; ++It)
			if (It->GetFName() == kCameraName || It->Tags.Contains(kCameraName)) { Camera = *It; break; }
	if (!Camera)
	{
		FActorSpawnParameters SP;
		SP.Name = kCameraName;
		SP.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		Camera = W->SpawnActor<ACineCameraActor>(FVector::ZeroVector, FRotator::ZeroRotator, SP);
		if (Camera) { Camera->Tags.AddUnique(kCameraName); UE_LOG(LogPSView, Display, TEXT("PSView: PS_Camera not in the level, spawned")); }
	}
	if (!Storm)
		for (TActorIterator<APSStormActor> It(W); It; ++It) { Storm = *It; break; }
	if (!Storm && W->IsGameWorld()) // a level made before T13: the storm is spawned for the game (the editor level is not changed; make_assets.ps1 adds PS_Storm to it)
	{
		FActorSpawnParameters SP;
		SP.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		Storm = W->SpawnActor<APSStormActor>(FVector::ZeroVector, FRotator::ZeroRotator, SP);
		if (Storm) UE_LOG(LogPSView, Display, TEXT("PSView: no APSStormActor in the level, spawned one"));
	}
}

// Camera setup. Manually changeable: the sensor (PSConvert::SensorWidthMm / SensorHeightMm, 16:9), the focal length limits.
// bConstrainAspectRatio is REQUIRED: without it CineCamera keeps the HORIZONTAL angle for the window aspect and the vertical fov drifts
// away from Roblox (spec section 3). Focus method Disable = no depth of field (the Roblox camera has none).
void APSViewController::ConfigureCineCamera(ACineCameraActor* Cam)
{
	if (!Cam) return;
	UCineCameraComponent* C = Cam->GetCineCameraComponent();
	C->Filmback.SensorWidth = static_cast<float>(PSConvert::SensorWidthMm);
	C->Filmback.SensorHeight = static_cast<float>(PSConvert::SensorHeightMm);
	C->bConstrainAspectRatio = true;
	C->SetAspectRatio(static_cast<float>(PSConvert::SensorWidthMm / PSConvert::SensorHeightMm));
	C->FocusSettings.FocusMethod = ECameraFocusMethod::Disable;
	C->LensSettings.MinFocalLength = kMinFocalLengthMm;
	C->LensSettings.MaxFocalLength = kMaxFocalLengthMm;
	C->LensSettings.MinFStop = kMinFStop;
	C->LensSettings.MaxFStop = kMaxFStop;
}

// Writes the Roblox state Cur to the camera actor every step: transform and focal length (vertical fov).
void APSViewController::ApplyToCamera()
{
	if (!Camera) return;
	FTransform T;
	double Focal = 35.0;
	ToUE(Cur, T, Focal);
	Camera->SetActorTransform(T);
	Camera->GetCineCameraComponent()->SetCurrentFocalLength(static_cast<float>(Focal));
}

// Loads the assets, adds IMC_PS to the local player and binds the 9 actions (trigger Started = one call per key press).
void APSViewController::SetupInput(APlayerController* PC)
{
	if (!PC) return;
	LoadIfEmpty(MappingContext, TEXT("IMC_PS"));
	LoadIfEmpty(ActionView1, TEXT("IA_PS_View1")); LoadIfEmpty(ActionView2, TEXT("IA_PS_View2")); LoadIfEmpty(ActionView3, TEXT("IA_PS_View3"));
	LoadIfEmpty(ActionTop, TEXT("IA_PS_Top")); LoadIfEmpty(ActionPlayer, TEXT("IA_PS_Player"));
	LoadIfEmpty(ActionPreview, TEXT("IA_PS_Preview")); LoadIfEmpty(ActionReset, TEXT("IA_PS_Reset"));
	LoadIfEmpty(ActionStorm, TEXT("IA_PS_Storm")); LoadIfEmpty(ActionStrike, TEXT("IA_PS_Strike"));
	if (!MappingContext) UE_LOG(LogPSView, Warning, TEXT("PSView: IMC_PS is not set and could not be loaded from /ParametricScenes/Input (run make_assets.ps1); the keys will not work"));
	ULocalPlayer* LP = PC->GetLocalPlayer();
	UEnhancedInputLocalPlayerSubsystem* Sub = LP ? LP->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>() : nullptr;
	if (!LP) { UE_LOG(LogPSView, Warning, TEXT("PSView: the player controller has no local player; the mapping context is not added")); }
	else if (!Sub) { UE_LOG(LogPSView, Warning, TEXT("PSView: no Enhanced Input local player subsystem; the mapping context is not added")); }
	else if (MappingContext) Sub->AddMappingContext(MappingContext, 0);
	EnableInput(PC);
	UEnhancedInputComponent* EIC = Cast<UEnhancedInputComponent>(InputComponent);
	if (!EIC) { UE_LOG(LogPSView, Warning, TEXT("PSView: the input component is not an EnhancedInputComponent, keys are not bound")); return; }
	const auto Bind = [&](UInputAction* A, void (APSViewController::*F)(const FInputActionValue&))
	{
		if (A) EIC->BindAction(A, ETriggerEvent::Started, this, F); else UE_LOG(LogPSView, Warning, TEXT("PSView: input action missing (run make_assets.ps1)"));
	};
	Bind(ActionView1, &APSViewController::OnView1); Bind(ActionView2, &APSViewController::OnView2); Bind(ActionView3, &APSViewController::OnView3);
	Bind(ActionTop, &APSViewController::OnTop); Bind(ActionPlayer, &APSViewController::OnPlayer);
	Bind(ActionPreview, &APSViewController::OnPreview); Bind(ActionReset, &APSViewController::OnReset);
	Bind(ActionStorm, &APSViewController::OnStorm); Bind(ActionStrike, &APSViewController::OnStrike);
}

// Start: links, camera config, input, view target = PS_Camera, then flyTo(StartView, StartFlyDuration) finished at once (like flyTo("overview", 0.01)).
// In a game world without a player controller yet nothing is done (bStarted stays false and Tick tries again), so the keys and the view target are never missed.
void APSViewController::Start()
{
	if (bStarted) return;
	UWorld* W = GetWorld();
	if (W && W->IsGameWorld() && !W->GetFirstPlayerController()) return;
	bStarted = true;
	ResolveLinks();
	ConfigureCineCamera(Camera);
	if (Camera) { Cur.Cf = FrameFromUE(Camera->GetActorTransform()); Cur.Fov = FreeCameraFov; }
	bScripted = true;
	if (APlayerController* PC = GetPC())
	{
		SetupInput(PC);
		PC->AddTickPrerequisiteActor(this); // the controller (camera pose) ticks first, then the player controller updates the camera manager from it
		if (Camera) PC->SetViewTargetWithBlend(Camera, 0.f);
	}
	FlyTo(StartView, StartFlyDuration);
	Step(StartFlyDuration);
	UE_LOG(LogPSView, Display, TEXT("PSView: started, view=%s, camera=%s, scene=%s, viewtarget=%s"), *StartView.ToString(),
		Camera ? *Camera->GetName() : TEXT("none"), Scene ? *Scene->GetName() : TEXT("none (defaults)"),
		(GetPC() && GetPC()->GetViewTarget()) ? *GetPC()->GetViewTarget()->GetName() : TEXT("n/a (no player)"));
}

// BeginPlay: Start() in the game. Nothing to tune.
void APSViewController::BeginPlay()
{
	Super::BeginPlay();
	Start();
}

// EndPlay: removes the tick order set in Start (the player controller no longer waits for this actor, which is going away). Nothing to tune.
void APSViewController::EndPlay(const EEndPlayReason::Type Reason)
{
	if (bStarted)
		if (APlayerController* PC = GetPC()) PC->RemoveTickPrerequisiteActor(this);
	Super::EndPlay(Reason);
}

// Tick: Step(dt). In the editor (bTickInEditor) Start() runs on the first tick. Nothing to tune.
void APSViewController::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!bStarted) Start();
	if (!bStarted) return;
	if (GPendingPerf.bSet) { GPendingPerf.bSet = false; BeginPerfRun(GPendingPerf.Seconds, GPendingPerf.bFlight, GPendingPerf.bQuit); }
	if (!bScripted) UpdateFreeCameraFov(GetPC()); // the window can be resized: keep the vertical fov at FreeCameraFov
	Update(DeltaSeconds);
	if (bPerfActive) TickPerf();
}

// Horizontal fov for the viewport aspect so that the VERTICAL fov is always FreeCameraFov (Roblox FieldOfView is vertical, UE's is horizontal).
// Manually changeable: FreeCameraFov.
void APSViewController::UpdateFreeCameraFov(APlayerController* PC)
{
	if (!PC || !PC->PlayerCameraManager) return;
	int32 SX = 0, SY = 0;
	PC->GetViewportSize(SX, SY);
	const double Aspect = (SX > 0 && SY > 0) ? static_cast<double>(SX) / SY : PSConvert::SensorWidthMm / PSConvert::SensorHeightMm;
	const double HFov = FMath::RadiansToDegrees(2.0 * FMath::Atan(FMath::Tan(FMath::DegreesToRadians(FreeCameraFov) * 0.5) * Aspect));
	PC->PlayerCameraManager->SetFOV(static_cast<float>(HFov));
}

// Parameters of the scene (H, D, W, constrained like Rebuild) -> ShotOf. Without a scene: the defaults.
bool APSViewController::ShotOfView(const FString& ViewId, FPSShot& Out) const
{
	const FPSSceneDef& Def = PSWell::GetSceneDef();
	FPSParams P = PSDefaults(Def);
	if (Scene) { P.Add(TEXT("H"), Scene->H); P.Add(TEXT("D"), Scene->D); P.Add(TEXT("W"), Scene->W); }
	if (Def.Constrain) Def.Constrain(P);
	return ShotOf(P, ViewId, Out);
}

// Back to the scripted camera from the free one: unpossess, destroy the free pawn, free the fov lock, PS_Camera = view target.
void APSViewController::EnterScripted(APlayerController* PC)
{
	if (PC)
	{
		PC->UnPossess();
		if (PC->PlayerCameraManager) PC->PlayerCameraManager->UnlockFOV();
		if (Camera) PC->SetViewTargetWithBlend(Camera, 0.f);
	}
	if (FreePawn) { FreePawn->Destroy(); FreePawn = nullptr; }
}

// flyTo(viewId) with the default duration. Manually changeable: DefaultFlyDuration.
void APSViewController::FlyTo(FName ViewId)
{
	FlyTo(ViewId, DefaultFlyDuration);
}

// flyTo(viewId, dur): the fly starts from the CURRENT state (from the free camera view when leaving it), to = ShotOf(view).
// The duration is max(Dur, 0.01) exactly like main.client.ts (a value <= 0 is a practical cut, not "use the default").
void APSViewController::FlyTo(FName ViewId, double Dur)
{
	FPSShot To;
	if (!ShotOfView(ViewId.ToString(), To)) { UE_LOG(LogPSView, Warning, TEXT("PSView: unknown view '%s'"), *ViewId.ToString()); return; }
	APlayerController* PC = GetPC();
	if (!bScripted)
	{
		if (PC)
		{
			FVector L; FRotator R;
			PC->GetPlayerViewPoint(L, R);
			Cur.Cf = FrameFromUE(FTransform(R, L));
			Cur.Fov = FreeCameraFov;
			ApplyToCamera();
		}
		EnterScripted(PC);
		bScripted = true;
		OnCameraMode.Broadcast(true);
	}
	FlyFrom = Cur;
	FlyTarget = To;
	FlyElapsed = 0.0;
	FlyDur = FMath::Max(Dur, 0.01);
	bFlying = true;
	UE_LOG(LogPSView, Display, TEXT("PSView: FlyTo %s (%.2f s)"), *ViewId.ToString(), FlyDur);
}

// playerCamera: free pawn at the current camera pose. The vertical fov FreeCameraFov is turned into the horizontal one for the window aspect.
void APSViewController::PlayerCamera()
{
	APlayerController* PC = GetPC();
	if (!PC) { UE_LOG(LogPSView, Display, TEXT("PSView: PlayerCamera ignored: it needs a player controller (game only)")); return; }
	if (!bScripted) return;
	bScripted = false;
	bFlying = false;
	Spin = 0.0;
	FTransform T;
	double Focal;
	ToUE(Cur, T, Focal);
	FRotator Rot = T.Rotator();
	Rot.Roll = 0.0;
	FActorSpawnParameters SP;
	SP.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	UClass* PawnClass = FreePawnClass ? FreePawnClass.Get() : ASpectatorPawn::StaticClass();
	FreePawn = GetWorld()->SpawnActor<APawn>(PawnClass, T.GetLocation(), Rot, SP);
	if (!FreePawn) { UE_LOG(LogPSView, Warning, TEXT("PSView: cannot spawn the free pawn")); bScripted = true; return; }
	PC->Possess(FreePawn);
	PC->SetControlRotation(Rot);
	PC->SetViewTargetWithBlend(FreePawn, 0.f);
	UpdateFreeCameraFov(PC);
	OnCameraMode.Broadcast(false);
	UE_LOG(LogPSView, Display, TEXT("PSView: player camera at %s, vertical fov %.1f (horizontal fov is recomputed every tick from the viewport aspect)"), *T.GetLocation().ToString(), FreeCameraFov);
}

// Key R: parameters back to the defaults (ParamDef.Default) and Rebuild; the camera is not touched. Refused (warning) while the scene is baked.
// Deliberately NOT throttled (one rebuild per key press, not a slider stream) - see spec section 7.
void APSViewController::ResetParams()
{
	if (!Scene) { UE_LOG(LogPSView, Warning, TEXT("PSView: reset without a scene")); return; }
	if (Scene->bBaked) { UE_LOG(LogPSView, Warning, TEXT("PSView: reset ignored: the scene is baked (Unbake first)")); return; }
	const FPSParams D = PSDefaults(PSWell::GetSceneDef());
	Scene->H = D.FindRef(TEXT("H")); Scene->D = D.FindRef(TEXT("D")); Scene->W = D.FindRef(TEXT("W"));
	Scene->Rebuild();
	OnParamsReset.Broadcast();
	UE_LOG(LogPSView, Display, TEXT("PSView: reset H=%g D=%g W=%g"), Scene->H, Scene->D, Scene->W);
}

// Key V / console `ps.Preview`: on <-> off (main.client.ts togglePreview).
void APSViewController::TogglePreview()
{
	if (bPreviewing) StopPreview(); else StartPreview();
}

// Preview on: like togglePreview with previewing = true: tweens cleared, spin 0, H/D/W = defaults (also in the scene properties, so that the first fly's shotOf
// sees the defaults, not the old slider values), the rebuild is asked from the throttle, the script starts at step 0. Manually changeable: nothing here
// (the script is in PSWellSanctuary.cpp, the numbers in the PS|Preview properties). Refused (warning) while the scene is baked: the preview would rebuild a
// picture that is hidden and change the numbers of the panel.
void APSViewController::StartPreview()
{
	if (bPreviewing) return;
	if (!bStarted) Start();
	if (!bStarted) { UE_LOG(LogPSView, Warning, TEXT("PSPreview: not started: the controller has no player yet (Start() waits for the player controller), try again")); return; }
	if (Scene && Scene->bBaked) { UE_LOG(LogPSView, Warning, TEXT("PSPreview: not started: the scene is baked (Unbake first)")); return; }
	const FPSSceneDef& Def = PSWell::GetSceneDef();
	const FPSParams D = PSDefaults(Def);
	bPreviewing = true;
	Spin = 0.0;
	bStormBeforePreview = Storm && Storm->bStormOn; // the script switches the storm; the exit puts this back
	if (Scene) { Scene->H = D.FindRef(TEXT("H")); Scene->D = D.FindRef(TEXT("D")); Scene->W = D.FindRef(TEXT("W")); }
	Player.Begin(Def.Preview, D);
	PreviewThrottle.MarkDirty();
	UE_LOG(LogPSView, Display, TEXT("PSPreview: ON (%d steps, loop %.1f s, defaults H=%g D=%g W=%g)"), Def.Preview.Num(), FPSPreviewPlayer::LoopLength(Def.Preview),
		D.FindRef(TEXT("H")), D.FindRef(TEXT("D")), D.FindRef(TEXT("W")));
}

// Preview off: previewToken++, tweens cleared, spin 0; every parameter = round(v) (step PreviewRoundStep), then the scene constrain (the sample constrains in rebuild(),
// here the same Constrain runs at once so that the values are final); the values go to the scene properties and the rebuild is asked from the throttle (never more often
// than every 0.12 s); the camera flies to PreviewExitView with the default duration (shotOf sees the rounded values). The panel loses "PREVIEW" at once (bPreviewing = false)
// and follows the values with the rebuild (OnParamsChanged). Manually changeable: PreviewRoundStep, PreviewExitView.
void APSViewController::StopPreview()
{
	if (!bPreviewing) return;
	// A perf run ends with the preview: a manual stop (key V, ps.Preview off, the panel) during the recording logs what was measured so far; during the warmup it cancels the run.
	if (bPerfActive)
	{
		if (bPerfRecording) { FinishPerf(); return; } // FinishPerf clears bPerfActive and calls StopPreview again
		bPerfActive = false; bDebugSkipRebuild = false;
		UE_LOG(LogPSPerf, Warning, TEXT("perf: the preview was stopped during the warmup, run cancelled"));
	}
	Player.Stop();
	FPSParams Final = Player.P;
	const double Step = FMath::Max(PreviewRoundStep, PSPreviewConst::MinRoundStep);
	for (TPair<FString, double>& KV : Final) KV.Value = FMath::FloorToDouble(KV.Value / Step + 0.5) * Step; // floor(x + 0.5) = Luau math.round (halves go up)
	const FPSSceneDef& Def = PSWell::GetSceneDef();
	if (Def.Constrain) Def.Constrain(Final);
	Player.P = Final;
	bPreviewing = false;
	Spin = 0.0;
	if (Scene) { Scene->H = Final.FindRef(TEXT("H")); Scene->D = Final.FindRef(TEXT("D")); Scene->W = Final.FindRef(TEXT("W")); }
	PreviewThrottle.MarkDirty();
	if (Storm && bPreviewDrivesStorm) Storm->SetStorm(bStormBeforePreview); // T13: the storm returns to its state before the preview (it eases there, the stones dry slowly)
	FlyTo(PreviewExitView);
	UE_LOG(LogPSView, Display, TEXT("PSPreview: OFF (rounded H=%g D=%g W=%g, flying to %s, %d rebuilds so far)"), Final.FindRef(TEXT("H")), Final.FindRef(TEXT("D")),
		Final.FindRef(TEXT("W")), *PreviewExitView.ToString(), PreviewRebuilds);
}

// Starts a perf run (see the header). The preview starts after kPerfWarmupSeconds; the first kPerfSettleSeconds of it are not counted. Manually changeable: the arguments.
void APSViewController::BeginPerfRun(double Seconds, bool bFlightOnly, bool bQuit)
{
	if (bPerfActive) return;
	bPerfActive = true; bPerfRecording = false;
	bPerfFlight = bFlightOnly; bPerfQuit = bQuit;
	PerfSeconds = Seconds;
	PerfWallStart = FPlatformTime::Seconds();
	PerfLastWall = PerfWallStart;
	PerfFrameMs.Reset(); PerfRebuildMs.Reset(); PerfGenMs.Reset(); PerfGameMs.Reset(); PerfRenderMs.Reset(); PerfGpuMs.Reset(); PerfApplyMs.Reset(); PerfFxMs.Reset(); PerfLayersMs.Reset();
	UE_LOG(LogPSPerf, Display, TEXT("perf: run requested: %.1f s, %s, warmup %.1f s, settle %.1f s"), Seconds, bFlightOnly ? TEXT("flight only (no rebuilds)") : TEXT("with rebuilds"), kPerfWarmupSeconds, kPerfSettleSeconds);
}

// Per-frame part of the perf run: wall time since the previous frame; after the warmup the preview starts; after the settle time every frame is recorded together with the
// thread times of the engine (game / render / GPU, ms, as `stat unit` shows them) until PerfSeconds have passed. Nothing to tune (see the kPerf* numbers).
void APSViewController::TickPerf()
{
	const double Now = FPlatformTime::Seconds();
	const double FrameMs = (Now - PerfLastWall) * 1000.0;
	PerfLastWall = Now;
	const double Since = Now - PerfWallStart;
	if (!bPerfRecording)
	{
		if (!bPreviewing && Since >= kPerfWarmupSeconds)
		{
			bDebugSkipRebuild = bPerfFlight;
			StartPreview();
			PerfWallStart = Now; // the clock of the run restarts with the preview
			if (!bPreviewing) { UE_LOG(LogPSPerf, Warning, TEXT("perf: the preview did not start, run cancelled")); bPerfActive = false; bDebugSkipRebuild = false; }
		}
		else if (bPreviewing && Since >= kPerfSettleSeconds) { bPerfRecording = true; PerfWallStart = Now; }
		return;
	}
	PerfFrameMs.Add(static_cast<float>(FrameMs));
	PerfGameMs.Add(static_cast<float>(FPlatformTime::ToMilliseconds(GGameThreadTime)));
	PerfRenderMs.Add(static_cast<float>(FPlatformTime::ToMilliseconds(GRenderThreadTime)));
	PerfGpuMs.Add(static_cast<float>(FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles())));
	if (Since >= PerfSeconds) FinishPerf();
}

// Logs the summary (avg / max / p99 of the frame, hitch counts, rebuild avg / max, thread times) and stops the preview; quits the game when asked.
void APSViewController::FinishPerf()
{
	const auto Stats = [](const TArray<float>& A, double& Avg, double& Max, double& P99)
	{
		Avg = Max = P99 = 0.0;
		if (A.Num() == 0) return;
		TArray<float> S = A; S.Sort();
		double Sum = 0.0; for (const float V : S) Sum += V;
		Avg = Sum / S.Num(); Max = S.Last(); P99 = S[FMath::Min(S.Num() - 1, FMath::FloorToInt(S.Num() * 0.99))];
	};
	double FA, FM, FP, RA, RM, RP, GA, GM, GP, DA, DM, DP, TA, TM, TP, PA, PM, PP, AA, AM, AP, XA, XM, XP, LA, LM, LP;
	Stats(PerfFrameMs, FA, FM, FP); Stats(PerfRebuildMs, RA, RM, RP); Stats(PerfGenMs, GA, GM, GP);
	Stats(PerfGameMs, DA, DM, DP); Stats(PerfRenderMs, TA, TM, TP); Stats(PerfGpuMs, PA, PM, PP); Stats(PerfApplyMs, AA, AM, AP); Stats(PerfFxMs, XA, XM, XP); Stats(PerfLayersMs, LA, LM, LP);
	int32 Over1 = 0, Over2 = 0;
	for (const float V : PerfFrameMs) { if (V > kPerfHitch1Ms) Over1++; if (V > kPerfHitch2Ms) Over2++; }
	UE_LOG(LogPSPerf, Display, TEXT("perf RESULT mode=%s: %d frames in %.1f s%s; frame ms avg %.2f (%.1f fps) p99 %.2f max %.2f; frames > %.0f ms: %d, > %.0f ms: %d; rebuilds %d: total ms avg %.2f max %.2f, generator ms avg %.2f, layers %.2f, instance apply %.2f (max %.2f), lights+beam+ground %.2f; thread ms avg/max game %.2f/%.2f render %.2f/%.2f gpu %.2f/%.2f; instances %d"),
		bPerfFlight ? TEXT("flight") : TEXT("rebuild"), PerfFrameMs.Num(), FPlatformTime::Seconds() - PerfWallStart, (FPlatformTime::Seconds() - PerfWallStart) < PerfSeconds - 0.5 ? TEXT(" (stopped early)") : TEXT(""), FA, FA > 0.0 ? 1000.0 / FA : 0.0, FP, FM, kPerfHitch1Ms, Over1, kPerfHitch2Ms, Over2,
		PerfRebuildMs.Num(), RA, RM, GA, LA, AA, AM, XA, DA, DM, TA, TM, PA, PM, Scene ? Scene->GetInstanceCount() : 0);
	bPerfActive = false; bPerfRecording = false; bDebugSkipRebuild = false;
	StopPreview();
	if (bPerfQuit) FPlatformMisc::RequestExit(false);
}

// The throttle step: Now = Clock; when due (dirty and Now - last > interval) the player values go to the scene, Rebuild constrains and draws, the constrained W is written back
// to the player (in the sample constrain(P) changes P in place), the panel is told. Without a scene the dirty flag is kept. Manually changeable: PreviewRebuildInterval.
void APSViewController::TickPreviewRebuild()
{
	PreviewThrottle.MinInterval = PreviewRebuildInterval;
	if (!PreviewThrottle.bDirty) return;
	if (!Scene) return; // nothing to draw into: the value is not lost, the flag stays
	if (!PreviewThrottle.ShouldRebuild(Clock)) return;
	// While the preview runs the tween values are the source; after the exit the scene already holds the rounded values (StopPreview), a user edit made since then is kept.
	if (bPreviewing) { Scene->H = Player.P.FindRef(TEXT("H")); Scene->D = Player.P.FindRef(TEXT("D")); Scene->W = Player.P.FindRef(TEXT("W")); }
	const int32 Stride = FMath::Max(PreviewRebuildStride, 1);
	if (!bDebugSkipRebuild && PreviewRebuilds % Stride == 0)
	{
		const double R0 = FPlatformTime::Seconds();
		Scene->Rebuild();
		if (bPerfRecording) { PerfRebuildMs.Add(static_cast<float>((FPlatformTime::Seconds() - R0) * 1000.0)); PerfGenMs.Add(static_cast<float>(Scene->LastBuildMs)); PerfApplyMs.Add(static_cast<float>(Scene->LastApplyMs)); PerfFxMs.Add(static_cast<float>(Scene->LastFxMs)); PerfLayersMs.Add(static_cast<float>(Scene->LastLayersMs)); }
		PreviewRealRebuilds++;
	}
	else // stride > 1 (sim): no heavy rebuild, but the same constrain and write-back as Rebuild does
	{
		FPSParams Tmp = Player.P;
		if (const FPSSceneDef& Def = PSWell::GetSceneDef(); Def.Constrain) Def.Constrain(Tmp);
		Scene->W = Tmp.FindRef(TEXT("W"));
	}
	Player.SetValue(TEXT("W"), Scene->W);
	PreviewRebuilds++;
	OnParamsChanged.Broadcast();
}

// Preview part of the frame: clock += dt; the script runs (view steps -> FlyTo + spin, with the fly already Lead seconds old; param tweens -> Player.P, dirty;
// T13: toggle "storm" -> Storm->SetStorm(on), strike -> Storm->Strike(), unless bPreviewDrivesStorm is false (ps.Preview sim: virtual time, only logged); the throttled
// rebuild. Also runs after the exit (the last rebuild of the rounded values). Nothing to tune. Without a storm actor the toggle / strike steps only appear in the verbose log.
void APSViewController::AdvancePreview(double Dt)
{
	Clock += FMath::Max(Dt, 0.0);
	if (bPreviewing)
	{
		TArray<FPSPreviewAction> Actions;
		Player.Advance(Dt, Actions);
		for (const FPSPreviewAction& A : Actions)
		{
			if (A.Kind == EPSPreviewStepKind::Toggle)
			{
				if (Storm && bPreviewDrivesStorm && A.Key == TEXT("storm")) Storm->SetStorm(A.bOn);
				UE_LOG(LogPSView, Verbose, TEXT("PSPreview: step %d toggle %s %d at %.3f s"), A.StepIndex, *A.Key, A.bOn ? 1 : 0, A.Time);
				continue;
			}
			if (A.Kind == EPSPreviewStepKind::Strike)
			{
				if (Storm && bPreviewDrivesStorm) Storm->Strike();
				UE_LOG(LogPSView, Verbose, TEXT("PSPreview: step %d strike at %.3f s"), A.StepIndex, A.Time);
				continue;
			}
			FlyTo(FName(*A.View), A.Dur);
			FlyElapsed = A.Lead - Dt; // Step(Dt) of the same Update adds the Dt back: the fly is Lead seconds old after this frame
			Spin = A.Spin; // main.client.ts: spin = st.spin ?? 0
			UE_LOG(LogPSView, Verbose, TEXT("PSPreview: step %d view %s dur %.2f spin %.3f at %.3f s (loop %d)"), A.StepIndex, *A.View, A.Dur, A.Spin, A.Time, Player.Loops);
		}
		if (Player.bDirty) { PreviewThrottle.MarkDirty(); Player.bDirty = false; }
	}
	TickPreviewRebuild();
}

// One frame: preview, then the camera step. Tick calls it. Nothing to tune.
void APSViewController::Update(double Dt)
{
	AdvancePreview(Dt);
	Step(Dt);
}

// The RenderStepped block: fly = ease + lerp / slerp + fov lerp (t = elapsed / dur, finished at t >= 1); else spin = Angles(0, spin*dt, 0) * cf.
void APSViewController::Step(double Dt)
{
	if (!bScripted) return;
	if (bFlying)
	{
		FlyElapsed += Dt;
		const double T = FMath::Clamp(FlyElapsed / FlyDur, 0.0, 1.0);
		Cur = LerpShot(FlyFrom, FlyTarget, Ease(T));
		if (T >= 1.0) bFlying = false;
	}
	else if (Spin != 0.0)
	{
		Cur.Cf = SpinFrame(Cur.Cf, Spin * Dt);
	}
	ApplyToCamera();
}

// Key 1 (IA_PS_View1): flyTo("overview") with the default duration; ignored while the preview runs (main.client.ts: `else if (previewing) return`).
void APSViewController::OnView1(const FInputActionValue&) { if (!bPreviewing) FlyTo(TEXT("overview")); }
// Key 2 (IA_PS_View2): flyTo("eye"); ignored while the preview runs.
void APSViewController::OnView2(const FInputActionValue&) { if (!bPreviewing) FlyTo(TEXT("eye")); }
// Key 3 (IA_PS_View3): flyTo("banner"); ignored while the preview runs.
void APSViewController::OnView3(const FInputActionValue&) { if (!bPreviewing) FlyTo(TEXT("banner")); }
// Key T (IA_PS_Top): flyTo("top"), the top-down view (up vector (0,0,-1)); ignored while the preview runs.
void APSViewController::OnTop(const FInputActionValue&) { if (!bPreviewing) FlyTo(TEXT("top")); }
// Key P (IA_PS_Player): free camera (PlayerCamera); ignored while the preview runs.
void APSViewController::OnPlayer(const FInputActionValue&) { if (!bPreviewing) PlayerCamera(); }
// Key V (IA_PS_Preview): the preview toggle (TogglePreview); never blocked by bPreviewing, because V is what turns the preview off.
void APSViewController::OnPreview(const FInputActionValue&) { TogglePreview(); }
// Key R (IA_PS_Reset): H/D/W back to the defaults; ignored while the preview runs.
void APSViewController::OnReset(const FInputActionValue&) { if (!bPreviewing) ResetParams(); }
// Key N (IA_PS_Storm): storm on / off (APSStormActor::ToggleStorm, eased); works during the preview too (the preview exit restores the state before it). Nothing to tune.
void APSViewController::OnStorm(const FInputActionValue&) { if (Storm) Storm->ToggleStorm(); }
// Key L (IA_PS_Strike): one lightning strike now (APSStormActor::Strike; bStrikeNeedsStorm decides whether it works in clear weather). Nothing to tune.
void APSViewController::OnStrike(const FInputActionValue&) { if (Storm) Storm->Strike(); }

// ---------------------------------------------------------------- console command ps.Preview

namespace
{
	// The first view controller of a game (PIE / game) world: the given world first, then every other game world. The editor world is skipped on purpose:
	// the command changes H/D/W of the scene and would make the level dirty.
	APSViewController* FindGameController(UWorld* Hint)
	{
		const auto InWorld = [](UWorld* W) -> APSViewController*
		{
			if (!W || !W->IsGameWorld()) return nullptr;
			for (TActorIterator<APSViewController> It(W); It; ++It) return *It;
			return nullptr;
		};
		if (APSViewController* C = InWorld(Hint)) return C;
		if (GEngine)
			for (const FWorldContext& Ctx : GEngine->GetWorldContexts())
				if (APSViewController* C = InWorld(Ctx.World())) return C;
		return nullptr;
	}

	// Numbers of `ps.Preview sim`. Manually changeable.
	constexpr double kSimDefaultDt = 1.0 / 60.0;     // frame time of the simulation, seconds
	constexpr double kSimMinDt = 1.0e-4;             // lower bound of the dt argument (a dt of 0 would never finish)
	constexpr double kSimExtraSeconds = 1.0;         // default length = one loop + this (so that the loop closes and step 0 runs again)
	constexpr int32 kSimRealRebuildEvery = 8;        // only every 8th throttled step really rebuilds the scene (see APSViewController::PreviewRebuildStride)
	constexpr int32 kSimExitMinFrames = 10;          // frames after the exit at least (the throttled rebuild of the rounded values)
	constexpr int32 kSimExitMaxFrames = 600;         // ... and at most (the fly to overview must end by then)
	constexpr int32 kSimStepsPerLogLine = 20;        // the step list is printed in lines of this many entries (a log line is cut at about 1000 characters)

	// ps.Preview sim <seconds> [dt]: runs the preview in virtual time (no waiting) and prints the result. Real rebuilds are limited by kSimRealRebuildEvery, the
	// 0.12 s throttle and the number of throttled steps are unchanged. The storm / strike steps are only logged (bPreviewDrivesStorm = false): the virtual time must
	// not switch the real storm or use up the strike random stream of the storm actor. Also prints the measured wall time.
	void RunSim(APSViewController* C, const TArray<FString>& Args)
	{
		const double Seconds = Args.Num() > 1 ? FCString::Atod(*Args[1]) : FPSPreviewPlayer::LoopLength(PSWell::GetSceneDef().Preview) + kSimExtraSeconds;
		const double Dt = FMath::Max(Args.Num() > 2 ? FCString::Atod(*Args[2]) : kSimDefaultDt, kSimMinDt);
		const double Wall0 = FPlatformTime::Seconds();
		if (C->bPreviewing) C->StopPreview();
		const int32 Steps0 = C->GetPreviewRebuildCount(), Real0 = C->GetPreviewRealRebuildCount();
		C->PreviewRebuildStride = kSimRealRebuildEvery;
		C->bPreviewDrivesStorm = false;
		C->StartPreview();
		if (!C->bPreviewing) { C->PreviewRebuildStride = 1; C->bPreviewDrivesStorm = true; return; }
		C->EditPreviewPlayer().bRecordLog = true;
		int32 Frames = 0;
		for (double T = 0.0; T < Seconds; T += Dt, Frames++) C->Update(Dt);
		const FPSPreviewPlayer& P = C->GetPreviewPlayer();
		UE_LOG(LogPSView, Display, TEXT("ps.Preview sim: %.2f s in %d frames (dt %.4f), %d steps run, loops closed=%d, throttled steps=%d (limit %d), real rebuilds=%d, H=%.3f D=%.3f W=%.3f"), Seconds, Frames, Dt,
			P.Log.Num(), P.Loops, C->GetPreviewRebuildCount() - Steps0, FMath::FloorToInt(Seconds / C->PreviewRebuildInterval) + 1, C->GetPreviewRealRebuildCount() - Real0,
			P.P.FindRef(TEXT("H")), P.P.FindRef(TEXT("D")), P.P.FindRef(TEXT("W")));
		for (int32 I = 0; I < P.Log.Num(); I += kSimStepsPerLogLine)
		{
			FString Line;
			for (int32 J = I; J < FMath::Min(I + kSimStepsPerLogLine, P.Log.Num()); J++) Line += FString::Printf(TEXT("%d@%.2f "), P.Log[J].StepIndex, P.Log[J].Time);
			UE_LOG(LogPSView, Display, TEXT("ps.Preview sim steps (index@time) [%d..]: %s"), I, *Line);
		}
		C->EditPreviewPlayer().bRecordLog = false;
		C->PreviewRebuildStride = 1; // the exit rebuild is a real one
		C->StopPreview();
		C->bPreviewDrivesStorm = true;
		for (int32 I = 0; I < kSimExitMaxFrames && (I < kSimExitMinFrames || C->IsFlying()); I++) C->Update(Dt); // exit: the throttled rebuild and the fly to overview
		UE_LOG(LogPSView, Display, TEXT("ps.Preview sim exit: previewing=%d H=%g D=%g W=%g scene H=%g D=%g W=%g spin=%g flying=%d; wall time %.2f s"), C->bPreviewing ? 1 : 0, P.P.FindRef(TEXT("H")), P.P.FindRef(TEXT("D")),
			P.P.FindRef(TEXT("W")), C->Scene ? C->Scene->H : 0.0, C->Scene ? C->Scene->D : 0.0, C->Scene ? C->Scene->W : 0.0, C->GetSpin(), C->IsFlying() ? 1 : 0, FPlatformTime::Seconds() - Wall0);
	}

	// ps.Preview [on|off|toggle|status|sim <seconds> [dt]]. Without arguments = toggle (like the key V). `sim` runs the preview WITHOUT real waiting: it starts the preview, calls
	// Update(dt) for <seconds> of script time (default dt = 1/60), stops it, runs the exit frames and prints the log (steps, tween values, rebuild count, exit values).
	// Manually changeable: the default dt and the log density below.
	void RunPreviewCommand(const TArray<FString>& Args, UWorld* World)
	{
		APSViewController* C = FindGameController(World);
		if (!C && Args.Num() > 0 && Args[0].ToLower() == TEXT("perf")) // from -ExecCmds the controller may not exist yet: the request waits for its first Tick
		{
			GPendingPerf.bSet = true;
			GPendingPerf.Seconds = Args.Num() > 1 ? FMath::Max(FCString::Atod(*Args[1]), 1.0) : 20.0;
			GPendingPerf.bFlight = GPendingPerf.bQuit = false;
			for (int32 I = 2; I < Args.Num(); I++) { if (Args[I].ToLower() == TEXT("flight")) GPendingPerf.bFlight = true; else if (Args[I].ToLower() == TEXT("quit")) GPendingPerf.bQuit = true; }
			return;
		}
		if (!C) { UE_LOG(LogPSView, Warning, TEXT("ps.Preview: no APSViewController in a game world (start PIE first)")); return; }
		const FString Cmd = Args.Num() > 0 ? Args[0].ToLower() : TEXT("toggle");
		if (Cmd == TEXT("on")) C->StartPreview();
		else if (Cmd == TEXT("off")) C->StopPreview();
		else if (Cmd == TEXT("toggle")) C->TogglePreview();
		else if (Cmd == TEXT("status"))
		{
			const FPSPreviewPlayer& P = C->GetPreviewPlayer();
			UE_LOG(LogPSView, Display, TEXT("ps.Preview: previewing=%d step=%d loops=%d script=%.2f s rebuilds=%d H=%.3f D=%.3f W=%.3f spin=%.3f"), C->bPreviewing ? 1 : 0, P.NextStep, P.Loops, P.Now,
				C->GetPreviewRebuildCount(), P.P.FindRef(TEXT("H")), P.P.FindRef(TEXT("D")), P.P.FindRef(TEXT("W")), C->GetSpin());
		}
		else if (Cmd == TEXT("sim")) RunSim(C, Args);
		else if (Cmd == TEXT("view") && Args.Num() > 1) C->FlyTo(FName(*Args[1]), 0.0); // jump to a view (overview, eye, storm, ...): screenshots / checks
		else if (Cmd == TEXT("perf")) // ps.Preview perf <seconds> [flight] [quit]
		{
			const double Sec = Args.Num() > 1 ? FMath::Max(FCString::Atod(*Args[1]), 1.0) : 20.0;
			bool bFlight = false, bQuit = false;
			for (int32 I = 2; I < Args.Num(); I++) { if (Args[I].ToLower() == TEXT("flight")) bFlight = true; else if (Args[I].ToLower() == TEXT("quit")) bQuit = true; }
			C->BeginPerfRun(Sec, bFlight, bQuit);
		}
		else UE_LOG(LogPSView, Warning, TEXT("ps.Preview: unknown argument '%s' (on | off | toggle | status | sim <seconds> [dt])"), *Cmd);
	}

	FAutoConsoleCommandWithWorldAndArgs GPSPreviewCommand(TEXT("ps.Preview"),
		TEXT("Auto preview of the parametric scene (same as the key V). ps.Preview [on|off|toggle|status|view <name>|sim <seconds> [dt]|perf <seconds> [flight] [quit]]; perf measures real frame times; sim runs the script in virtual time and logs it. Game / PIE only."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&RunPreviewCommand));
}
