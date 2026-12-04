// Camera controller, see Public/View/PSViewController.h. Source of the behaviour: adapters/roblox/src/client/main.client.ts
// (shotOf, flyTo, playerCamera, ease, the RenderStepped fly / spin block, the key handlers).
#include "View/PSViewController.h"

#include "Adapter/PSConvert.h"
#include "Adapter/PSSceneActor.h"
#include "Scenes/PSWellSanctuary.h"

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

DEFINE_LOG_CATEGORY_STATIC(LogPSView, Log, All);

namespace
{
	// Name / tag of the scripted camera actor in the level. Change together with PSMakeAssets.
	const TCHAR* const kCameraName = TEXT("PS_Camera");
	// Input assets of the plugin (created by PSMakeAssets). Change together with the commandlet.
	const TCHAR* const kInputDir = TEXT("/ParametricScenes/Input/");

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
	C->LensSettings.MinFocalLength = 1.0f;
	C->LensSettings.MaxFocalLength = 1000.0f;
	C->LensSettings.MinFStop = 0.5f;
	C->LensSettings.MaxFStop = 32.0f;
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

// Loads the assets, adds IMC_PS to the local player and binds the 7 actions (trigger Started = one call per key press).
void APSViewController::SetupInput(APlayerController* PC)
{
	if (!PC) return;
	LoadIfEmpty(MappingContext, TEXT("IMC_PS"));
	LoadIfEmpty(ActionView1, TEXT("IA_PS_View1")); LoadIfEmpty(ActionView2, TEXT("IA_PS_View2")); LoadIfEmpty(ActionView3, TEXT("IA_PS_View3"));
	LoadIfEmpty(ActionTop, TEXT("IA_PS_Top")); LoadIfEmpty(ActionPlayer, TEXT("IA_PS_Player"));
	LoadIfEmpty(ActionPreview, TEXT("IA_PS_Preview")); LoadIfEmpty(ActionReset, TEXT("IA_PS_Reset"));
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

// Tick: Step(dt). In the editor (bTickInEditor) Start() runs on the first tick. Nothing to tune.
void APSViewController::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!bStarted) Start();
	if (!bStarted) return;
	if (!bScripted) UpdateFreeCameraFov(GetPC()); // the window can be resized: keep the vertical fov at FreeCameraFov
	Step(DeltaSeconds);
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

// Key R: parameters back to the defaults (ParamDef.Default) and Rebuild; the camera is not touched.
void APSViewController::ResetParams()
{
	if (!Scene) { UE_LOG(LogPSView, Warning, TEXT("PSView: reset without a scene")); return; }
	const FPSParams D = PSDefaults(PSWell::GetSceneDef());
	Scene->H = D.FindRef(TEXT("H")); Scene->D = D.FindRef(TEXT("D")); Scene->W = D.FindRef(TEXT("W"));
	Scene->Rebuild();
	OnParamsReset.Broadcast();
	UE_LOG(LogPSView, Display, TEXT("PSView: reset H=%g D=%g W=%g"), Scene->H, Scene->D, Scene->W);
}

// Stub of T10: only a log line, no preview logic yet.
void APSViewController::TogglePreview()
{
	UE_LOG(LogPSView, Display, TEXT("PSView: preview (V) is not implemented yet (task T10)"));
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
// Key V (IA_PS_Preview): the preview toggle (stub of T10); never blocked by bPreviewing, because V is what turns the preview off.
void APSViewController::OnPreview(const FInputActionValue&) { TogglePreview(); }
// Key R (IA_PS_Reset): H/D/W back to the defaults; ignored while the preview runs.
void APSViewController::OnReset(const FInputActionValue&) { if (!bPreviewing) ResetParams(); }
