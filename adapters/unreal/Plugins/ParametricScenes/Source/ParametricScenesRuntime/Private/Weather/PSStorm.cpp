// Thunderstorm, see Public/Weather/PSStorm.h. Sources of the behaviour: StormFX / strike() / setRain() of the Roblox kit (branch roblox-kit,
// src/client/SanctuaryEditor.client.luau) and updateStorm() / strike() of apps/web/src/main.ts.
#include "Weather/PSStorm.h"

#include "Adapter/PSConvert.h"
#include "Adapter/PSSceneActor.h"
#include "Scenes/PSWellSanctuary.h"

#include "Components/DirectionalLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/LightComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/PostProcessComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/VolumetricCloudComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Engine.h"
#include "Engine/SkyLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Camera/PlayerCameraManager.h"
#include "GameFramework/PlayerController.h"
#include "EngineUtils.h"
#include "Containers/Ticker.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"

DEFINE_LOG_CATEGORY_STATIC(LogPSStorm, Log, All);

// Names of MPC_PS_Weather (PSMakeAssets makes the collection with exactly these). Change together with the commandlet (PSWeatherAssets.cpp).
const FName APSStormActor::PStormAmount(TEXT("StormAmount"));
const FName APSStormActor::PWetness(TEXT("Wetness"));
const FName APSStormActor::PFlash(TEXT("Flash"));
const FName APSStormActor::PCloudBase(TEXT("CloudBase"));
const FName APSStormActor::PCloudThickness(TEXT("CloudThickness"));
const FName APSStormActor::PCloudRadius(TEXT("CloudRadius"));
const FName APSStormActor::PWellRadius(TEXT("WellRadius"));
const FName APSStormActor::PCourtRadius(TEXT("CourtRadius"));
const FName APSStormActor::PCloudCenter(TEXT("CloudCenter"));
const FName APSStormActor::PFlashPos(TEXT("FlashPos"));
const FName APSStormActor::PViewPos(TEXT("ViewPos"));

// Asset paths (made by PSMakeAssets). Change together with the commandlet.
const TCHAR* const APSStormActor::WeatherCollectionPath = TEXT("/ParametricScenes/Materials/MPC_PS_Weather.MPC_PS_Weather");
const TCHAR* const APSStormActor::RainSystemPath = TEXT("/ParametricScenes/FX/NS_PS_Rain.NS_PS_Rain");
const TCHAR* const APSStormActor::SplashSystemPath = TEXT("/ParametricScenes/FX/NS_PS_Splash.NS_PS_Splash");
const TCHAR* const APSStormActor::CloudMaterialPath = TEXT("/ParametricScenes/Materials/M_PS_StormClouds.M_PS_StormClouds");
const TCHAR* const APSStormActor::BoltMaterialPath = TEXT("/ParametricScenes/Materials/M_PS_Bolt.M_PS_Bolt");
const TCHAR* const APSStormActor::BoltMeshPath = TEXT("/ParametricScenes/Meshes/SM_PS_Cylinder.SM_PS_Cylinder");

namespace
{
	// Splash emitter height above the courtyard floor, studs (the kit's pads at y = 0.45 with the floor top at 0.2).
	constexpr double kSplashLift = 0.25;
	// The rain starts this deep inside the cloud layer (fraction of its thickness), so the drops come out of the cloud and not from its flat bottom.
	constexpr double kRainStartInCloud = 0.15;
	// The Niagara systems are switched on above this storm amount and switched off (drops fall out) below it.
	constexpr double kRainOnAmount = 0.01;
	// Bolt top: this far above the cloud base, studs (the kit: the cloud pivot + 1).
	constexpr double kBoltTopAboveBase = 1.0;
	// Flash light sits at this fraction of the bolt from its top (web: top.lerp(bottom, 0.3)).
	constexpr double kFlashAlong = 0.3;
	// Bolt foot: never in the well shaft (moved out to WellR + this, studs).
	constexpr double kFootWellClear = 6.0;
	// Tolerance of a layout change (studs) that rewrites the clouds / rain transforms and the MPC.
	constexpr double kLayoutTol = 1e-4;

	// A request made by the console before the storm actor exists (from -ExecCmds): applied by the first actor that starts.
	int32 GPendingStorm = -1;   // -1 none, 0 off, 1 on
	int32 GPendingStrikes = 0;

	// Linear interpolation of two colours (all four channels). Nothing to tune.
	FLinearColor LerpColor(const FLinearColor& A, const FLinearColor& B, float T) { return A + (B - A) * T; }
}

// Layout of the storm for the scene parameters: R = D / 2 after Constrain, Ht = the forest floor height of the generator, cloud base H + lift, disc (R + spread) x scale.
FPSStormLayout FPSStormLayout::From(double H, double D, double W, double CloudLift, double CloudSpread, double DiscScale)
{
	FPSParams P;
	P.Add(TEXT("H"), H); P.Add(TEXT("D"), D); P.Add(TEXT("W"), W);
	PSWell::Constrain(P);
	FPSStormLayout L;
	L.H = P.FindRef(TEXT("H"));
	L.R = P.FindRef(TEXT("D")) * 0.5;
	L.WellR = P.FindRef(TEXT("W")) * 0.5;
	L.Ht = PSWell::GroundHeight(L.H);
	L.CloudBaseY = L.H + CloudLift;
	L.CloudRadius = (L.R + CloudSpread) * DiscScale;
	return L;
}

// Layout at the scene defaults, computed on the first call (PSDefaults builds the parameter map) and kept. Nothing to tune (the defaults are in PSWellSanctuary).
const FPSStormLayout& FPSStormLayout::Defaults()
{
	static const FPSStormLayout L = []()
	{
		const FPSParams D = PSDefaults(PSWell::GetSceneDef());
		return From(D.FindRef(TEXT("H")), D.FindRef(TEXT("D")), D.FindRef(TEXT("W")));
	}();
	return L;
}

// Constructor: every storm component is created hidden / off, so a placed actor changes nothing until the storm is switched on. Ticks in the game only.
// Manually changeable: the component defaults below (fog start, post-process priority, the flash light falloff).
APSStormActor::APSStormActor()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = true;
	SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Root")));

	Fog = CreateDefaultSubobject<UExponentialHeightFogComponent>(TEXT("StormFog"));
	Fog->SetupAttachment(GetRootComponent());
	Fog->SetVisibility(false);
	Fog->FogDensity = 0.f;

	Clouds = CreateDefaultSubobject<UVolumetricCloudComponent>(TEXT("StormClouds"));
	Clouds->SetupAttachment(GetRootComponent());
	Clouds->SetVisibility(false);

	PostFX = CreateDefaultSubobject<UPostProcessComponent>(TEXT("StormPostFX"));
	PostFX->SetupAttachment(GetRootComponent());
	PostFX->bUnbound = true;
	PostFX->BlendWeight = 0.f;
	PostFX->Priority = 10.f;

	Rain = CreateDefaultSubobject<UNiagaraComponent>(TEXT("Rain"));
	Rain->SetupAttachment(GetRootComponent());
	Rain->SetAutoActivate(false);
	Rain->SetVisibility(false);
	Rain->SetCastShadow(false);

	Splash = CreateDefaultSubobject<UNiagaraComponent>(TEXT("Splash"));
	Splash->SetupAttachment(GetRootComponent());
	Splash->SetAutoActivate(false);
	Splash->SetVisibility(false);
	Splash->SetCastShadow(false);

	FlashLight = CreateDefaultSubobject<UPointLightComponent>(TEXT("FlashLight"));
	FlashLight->SetupAttachment(GetRootComponent());
	FlashLight->SetMobility(EComponentMobility::Movable);
	FlashLight->SetVisibility(false);
	FlashLight->Intensity = 0.f;
	FlashLight->SetCastShadows(false);
	FlashLight->bUseInverseSquaredFalloff = true;

	Bolt = CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("Bolt"));
	Bolt->SetupAttachment(GetRootComponent());
	Bolt->SetMobility(EComponentMobility::Movable);
	Bolt->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Bolt->SetCastShadow(false);
	Bolt->NumCustomDataFloats = 1;
	Bolt->SetVisibility(false);

	Rng.Initialize(PSStormConst::Seed);
}

// The web formula. Nothing to tune (the rate is an argument).
double APSStormActor::EaseStep(double Value, double Target, double Rate, double Dt)
{
	return Value + (Target - Value) * FMath::Min(1.0, FMath::Max(Dt, 0.0) * Rate);
}

// Up with WetRate, down with DryRate. Nothing to tune (the rates are arguments).
double APSStormActor::WetStep(double Value, double Target, double InWetRate, double InDryRate, double Dt)
{
	return EaseStep(Value, Target, Target > Value ? InWetRate : InDryRate, Dt);
}

// web strike(): on for 0.08 s, off until 0.15, on until 0.4, then a linear fade to 0 at 0.8. Manually changeable: PSStormConst::Flash*.
double APSStormActor::FlashAt(double T)
{
	using namespace PSStormConst;
	if (T < 0.0) return 0.0;
	if (T < FlashOn1) return 1.0;
	if (T < FlashOn2Start) return 0.0;
	if (T < FlashOn2End) return 1.0;
	return FMath::Max(0.0, 1.0 - (T - FlashOn2End) / (FlashFadeEnd - FlashOn2End));
}

// boltPath of the kit: points from Top to Bottom, every inner point moved sideways by +-wiggle * (1 - 0.6 t) and up / down by +-1. Manually changeable: the 0.6 taper and
// the +-1 vertical jitter below (the wiggle and N are arguments).
static void BoltPath(FRandomStream& Rng, const FVector& Top, const FVector& Bottom, int32 N, double Wiggle, TArray<FVector>& Out)
{
	Out.Reset();
	Out.Add(Top);
	for (int32 I = 1; I < N; I++)
	{
		const double T = double(I) / N;
		FVector P = FMath::Lerp(Top, Bottom, T);
		const double J = Wiggle * (1.0 - T * 0.6);
		P += FVector(Rng.FRandRange(-J, J), Rng.FRandRange(-1.0, 1.0), Rng.FRandRange(-J, J));
		Out.Add(P);
	}
	Out.Add(Bottom);
}

// strike() of the kit in Roblox studs: top = a random point of the cloud disc inside the cloud layer, foot +-20 studs aside on the forest floor (outside R + 5) or the
// courtyard floor (never in the well shaft); the main path and 1-2 branches (k = 2..5, 18-30 studs down, never below the foot). Manually changeable: PSStormConst.
FVector APSStormActor::MakeBolt(FRandomStream& Rng, const FPSStormLayout& L, TArray<FPSBoltSegment>& Out)
{
	using namespace PSStormConst;
	Out.Reset();
	const double A = Rng.FRand() * 2.0 * PI;
	const double R = FMath::Sqrt(Rng.FRand()) * L.CloudRadius * 0.86; // the kit picks a cloud of the two rings (0.46 / 0.86 of the layer radius) or the centre
	const FVector Top(FMath::Cos(A) * R, L.CloudBaseY + kBoltTopAboveBase, FMath::Sin(A) * R);
	double Tx = Top.X + Rng.FRandRange(-20.0, 20.0), Tz = Top.Z + Rng.FRandRange(-20.0, 20.0);
	double Rr = FMath::Sqrt(Tx * Tx + Tz * Tz);
	if (Rr < L.WellR + kFootWellClear) // into the well shaft: moved out to the floor next to it (same direction)
	{
		const double Ang = Rr > 1e-6 ? FMath::Atan2(Tz, Tx) : A;
		Rr = L.WellR + kFootWellClear;
		Tx = FMath::Cos(Ang) * Rr; Tz = FMath::Sin(Ang) * Rr;
	}
	const double GroundY = Rr > L.R + 5.0 ? L.Ht : CourtFloorY;
	const FVector Bottom(Tx, GroundY, Tz);
	TArray<FVector> Pts;
	BoltPath(Rng, Top, Bottom, BoltSegments, BoltWiggle, Pts);
	for (int32 I = 0; I + 1 < Pts.Num(); I++) Out.Add({ Pts[I], Pts[I + 1], BoltThickness, false });
	const int32 Branches = Rng.RandRange(1, 2);
	for (int32 B = 0; B < Branches; B++)
	{
		const int32 K = Rng.RandRange(2, 5) - 1; // Lua index 2..5 -> 1..4
		const FVector From = Pts[K];
		FVector To = From + FVector(Rng.FRandRange(-18.0, 18.0), -Rng.FRandRange(18.0, 30.0), Rng.FRandRange(-18.0, 18.0));
		To.Y = FMath::Max(To.Y, GroundY + 2.0); // a branch ends in the air above the foot level, never under the floor
		TArray<FVector> Bp;
		BoltPath(Rng, From, To, 4, 3.0, Bp);
		for (int32 I = 0; I + 1 < Bp.Num(); I++) Out.Add({ Bp[I], Bp[I + 1], BranchThickness, true });
	}
	return Bottom;
}

// Layout of the linked scene (its H / D / W; the defaults without a scene) with the lift / spread of this actor. Recomputed only when one of these five inputs
// changes (cache CachedLayoutKey / CachedLayout), so the per-frame call costs five compares. Manually changeable: CloudLift / CloudSpread (properties).
FPSStormLayout APSStormActor::GetLayout() const
{
	const FPSStormLayout& Def = FPSStormLayout::Defaults();
	const double Key[5] = { Scene ? Scene->H : Def.H, Scene ? Scene->D : Def.R * 2.0, Scene ? Scene->W : Def.WellR * 2.0, CloudLift, CloudSpread };
	if (FMemory::Memcmp(Key, CachedLayoutKey, sizeof(Key)) != 0)
	{
		CachedLayout = FPSStormLayout::From(Key[0], Key[1], Key[2], CloudLift, CloudSpread, PSStormConst::CloudDiscScale);
		FMemory::Memcpy(CachedLayoutKey, Key, sizeof(Key));
	}
	return CachedLayout;
}

// Links: the first APSSceneActor / ADirectionalLight / ASkyLight / ASkyAtmosphere of the world (only the empty ones). Nothing to tune (set the PS|Links properties
// in the Details panel to use other actors).
void APSStormActor::ResolveLinks()
{
	UWorld* W = GetWorld();
	if (!W) return;
	if (!Scene) for (TActorIterator<APSSceneActor> It(W); It; ++It) { Scene = *It; break; }
	if (!Sun) for (TActorIterator<ADirectionalLight> It(W); It; ++It) { Sun = *It; break; }
	if (!SkyLight) for (TActorIterator<ASkyLight> It(W); It; ++It) { SkyLight = *It; break; }
	if (!Atmosphere) for (TActorIterator<ASkyAtmosphere> It(W); It; ++It) { Atmosphere = *It; break; }
}

// Assets: loaded by path when the hard references are empty; handed to the components (cloud material, Niagara systems, bolt mesh + a dynamic bolt material).
// Manually changeable: the PS|Assets properties (other assets) or the *Path constants at the top of this file.
void APSStormActor::ResolveAssets()
{
	if (!WeatherCollection) WeatherCollection = LoadObject<UMaterialParameterCollection>(nullptr, WeatherCollectionPath);
	if (!RainSystem) RainSystem = LoadObject<UNiagaraSystem>(nullptr, RainSystemPath);
	if (!SplashSystem) SplashSystem = LoadObject<UNiagaraSystem>(nullptr, SplashSystemPath);
	if (!CloudMaterial) CloudMaterial = LoadObject<UMaterialInterface>(nullptr, CloudMaterialPath);
	if (!BoltMaterial) BoltMaterial = LoadObject<UMaterialInterface>(nullptr, BoltMaterialPath);
	if (!BoltMesh) BoltMesh = LoadObject<UStaticMesh>(nullptr, BoltMeshPath);
	if (Clouds && CloudMaterial) Clouds->SetMaterial(CloudMaterial);
	if (Rain && RainSystem && Rain->GetAsset() != RainSystem) Rain->SetAsset(RainSystem);
	if (Splash && SplashSystem && Splash->GetAsset() != SplashSystem) Splash->SetAsset(SplashSystem);
	if (Bolt && BoltMesh) Bolt->SetStaticMesh(BoltMesh);
	if (Bolt && BoltMaterial)
	{
		if (!BoltMID) BoltMID = UMaterialInstanceDynamic::Create(BoltMaterial, this);
		Bolt->SetMaterial(0, BoltMID);
	}
	const bool bAll = WeatherCollection && RainSystem && SplashSystem && CloudMaterial && BoltMaterial && BoltMesh;
	UE_LOG(LogPSStorm, Display, TEXT("PSStorm: assets collection=%s rain=%s splash=%s clouds=%s bolt=%s mesh=%s%s"), *GetNameSafe(WeatherCollection), *GetNameSafe(RainSystem),
		*GetNameSafe(SplashSystem), *GetNameSafe(CloudMaterial), *GetNameSafe(BoltMaterial), *GetNameSafe(BoltMesh), bAll ? TEXT("") : TEXT(" (MISSING assets: run make_assets.ps1)"));
}

// Clear-weather values of the level (once). Nothing to tune.
void APSStormActor::CaptureBase()
{
	if (bBaseCaptured) return;
	bBaseCaptured = true;
	if (Sun && Sun->GetLightComponent()) BaseSunIntensity = Sun->GetLightComponent()->Intensity;
	if (SkyLight && SkyLight->GetLightComponent()) BaseSkyIntensity = SkyLight->GetLightComponent()->Intensity;
	if (Atmosphere && Atmosphere->GetComponent()) BaseSkyLuminance = Atmosphere->GetComponent()->SkyLuminanceFactor;
}

// Start: links, assets, the clear-weather values, the clear state written once; then a request made by the console before the actor existed. Nothing to tune.
void APSStormActor::Start()
{
	if (bStarted) return;
	bStarted = true;
	ResolveLinks();
	ResolveAssets();
	CaptureBase();
	ApplyCloudQuality();
	NextStrikeIn = NextInterval();
	bClearApplied = false;
	if (Amount <= 0.0 && Wetness <= 0.0) ApplyClear(); else ApplyToWorld();
	UE_LOG(LogPSStorm, Display, TEXT("PSStorm: started, storm=%d, scene=%s, sun=%s, sky=%s, atmosphere=%s"), bStormOn ? 1 : 0, *GetNameSafe(Scene), *GetNameSafe(Sun), *GetNameSafe(SkyLight), *GetNameSafe(Atmosphere));
	if (GPendingStorm >= 0) { SetStorm(GPendingStorm == 1); GPendingStorm = -1; }
	for (; GPendingStrikes > 0; GPendingStrikes--) Strike();
}

// Cloud component quality: samples per view / shadow / reflection ray, trace distance, sky light occlusion. Manually changeable: the PS|Storm|Clouds properties.
void APSStormActor::ApplyCloudQuality()
{
	if (!Clouds) return;
	Clouds->SetViewSampleCountScale(static_cast<float>(CloudViewSampleScale));
	Clouds->SetShadowViewSampleCountScale(static_cast<float>(CloudShadowSampleScale));
	Clouds->SetReflectionViewSampleCountScale(static_cast<float>(CloudReflectionSampleScale));
	Clouds->SetShadowReflectionViewSampleCountScale(static_cast<float>(CloudReflectionSampleScale));
	Clouds->SetTracingMaxDistance(static_cast<float>(CloudTraceMaxKm));
	Clouds->SetSkyLightCloudBottomOcclusion(static_cast<float>(CloudBottomOcclusion));
	Clouds->SetStopTracingTransmittanceThreshold(0.01f);
}

// The engine sizes the cloud ray march for thick skies: SampleMinCount (default 2) samples on short rays and the full count only at DistanceToSampleMaxCount
// (default 15 km). The thin storm deck needs more on short rays; the console variables are global, so they are set only while the clouds are shown and the
// values found before come back afterwards. Manually changeable: CloudSampleMinCount, CloudDistanceToSampleMaxKm (0 = leave the variable alone).
void APSStormActor::SetCloudConsoleVars(bool bOn)
{
	if (bOn == bCloudVarsSet) return; // called every frame from ApplyToWorld: only a change does anything
	IConsoleVariable* MinCount = IConsoleManager::Get().FindConsoleVariable(TEXT("r.VolumetricCloud.SampleMinCount"));
	IConsoleVariable* MaxDist = IConsoleManager::Get().FindConsoleVariable(TEXT("r.VolumetricCloud.DistanceToSampleMaxCount"));
	bCloudVarsSet = bOn;
	if (bOn)
	{
		if (MinCount) { SavedSampleMinCount = MinCount->GetInt(); if (CloudSampleMinCount > 0) MinCount->Set(CloudSampleMinCount, ECVF_SetByCode); }
		if (MaxDist) { SavedDistanceToSampleMax = MaxDist->GetFloat(); if (CloudDistanceToSampleMaxKm > 0.0) MaxDist->Set(static_cast<float>(CloudDistanceToSampleMaxKm), ECVF_SetByCode); }
	}
	else
	{
		if (MinCount && CloudSampleMinCount > 0) MinCount->Set(SavedSampleMinCount, ECVF_SetByCode);
		if (MaxDist && CloudDistanceToSampleMaxKm > 0.0) MaxDist->Set(SavedDistanceToSampleMax, ECVF_SetByCode);
	}
}

// The sun casts the deck shadow on the scene while the clouds are shown (fields without setters: written, then the render state is marked dirty), the values found
// before come back in clear weather. Manually changeable: bCloudShadowsOnScene, CloudShadowOnSurface, CloudShadowExtentKm.
void APSStormActor::SetSunCloudShadows(bool bOn)
{
	UDirectionalLightComponent* L = Sun ? Cast<UDirectionalLightComponent>(Sun->GetLightComponent()) : nullptr;
	if (!L || bOn == bSunShadowsSet) return;
	if (bOn && !bCloudShadowsOnScene) return;
	bSunShadowsSet = bOn;
	if (bOn)
	{
		bSavedCastCloudShadows = L->bCastCloudShadows;
		SavedCloudShadowOnSurface = L->CloudShadowOnSurfaceStrength;
		SavedCloudShadowExtent = L->CloudShadowExtent;
		L->bCastCloudShadows = true;
		L->CloudShadowOnSurfaceStrength = static_cast<float>(CloudShadowOnSurface);
		L->CloudShadowExtent = static_cast<float>(FMath::Max(CloudShadowExtentKm, 1.0));
	}
	else
	{
		L->bCastCloudShadows = bSavedCastCloudShadows;
		L->CloudShadowOnSurfaceStrength = SavedCloudShadowOnSurface;
		L->CloudShadowExtent = SavedCloudShadowExtent;
	}
	L->MarkRenderStateDirty();
	UE_LOG(LogPSStorm, Display, TEXT("PSStorm: sun cloud shadows %s (strength on surface %.2f, extent %.1f km, atmosphere sun %d)"), bOn ? TEXT("on") : TEXT("off"), L->CloudShadowOnSurfaceStrength, L->CloudShadowExtent, L->IsUsedAsAtmosphereSunLight() ? 1 : 0);
}

// BeginPlay: Start in the game. Nothing to tune.
void APSStormActor::BeginPlay()
{
	Super::BeginPlay();
	Start();
	if (IsIdle()) SetActorTickEnabled(false); // clear and dry: nothing to do until SetStorm / Strike
}

// EndPlay: the level values (sun, sky, atmosphere) and the MPC go back to clear weather. Nothing to tune.
void APSStormActor::EndPlay(const EEndPlayReason::Type Reason)
{
	Amount = 0.0; Wetness = 0.0;
	bClearApplied = false;
	ApplyClear();
	Super::EndPlay(Reason);
}

// Tick: Update(dt); the tick switches itself off once everything is clear and dry (IsIdle), SetStorm / Strike switch it on again. Nothing to tune.
void APSStormActor::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	Update(DeltaSeconds);
	if (IsIdle()) SetActorTickEnabled(false);
}

// Random pause of the automatic strikes. Manually changeable: StrikeIntervalMin / Max.
double APSStormActor::NextInterval()
{
	const double Lo = FMath::Min(StrikeIntervalMin, StrikeIntervalMax), Hi = FMath::Max(StrikeIntervalMin, StrikeIntervalMax);
	return Rng.FRandRange(Lo, Hi);
}

// Switch: the amount eases toward it in Update; switching on restarts the strike timer (the first automatic strike comes after 6-12 s, like the kit's loop) and
// wakes the tick. Manually changeable: StormEaseRate (how fast it comes), StrikeIntervalMin / Max and bAutoStrikes (the automatic strikes).
void APSStormActor::SetStorm(bool bOn)
{
	if (!bStarted) Start();
	if (bStormOn == bOn) return;
	bStormOn = bOn;
	if (bOn) NextStrikeIn = NextInterval();
	SetActorTickEnabled(true);
	UE_LOG(LogPSStorm, Display, TEXT("PSStorm: storm %s (amount %.3f, wetness %.3f)"), bOn ? TEXT("ON") : TEXT("OFF"), Amount, Wetness);
}

// Switch plus amount / wetness snapped to the target (no easing), written to the level at once. Nothing to tune.
void APSStormActor::SetStormInstant(bool bOn)
{
	SetStorm(bOn);
	Amount = bOn ? 1.0 : 0.0;
	Wetness = Amount;
	SetActorTickEnabled(true);
	ApplyToWorld();
}

// Key N. Nothing to tune.
void APSStormActor::ToggleStorm()
{
	SetStorm(!bStormOn);
}

// One strike: the bolt (MakeBolt) is drawn, the flash timeline starts at 0, the flash light moves to 30 % of the bolt from its top, the tick wakes up. A new strike
// replaces a running one. Manually changeable: bStrikeNeedsStorm (false = strikes in clear weather too), bAutoStrikes (the automatic ones), the PS|Storm|Lightning look.
bool APSStormActor::Strike()
{
	if (!bStarted) Start();
	if (bStrikeNeedsStorm && !bStormOn) { UE_LOG(LogPSStorm, Display, TEXT("PSStorm: strike ignored: the storm is off (key N / ps.Storm on)")); return false; }
	const FPSStormLayout L = GetLayout();
	TArray<FPSBoltSegment> Segs;
	const FVector Foot = MakeBolt(Rng, L, Segs);
	const FVector Top = Segs.Num() > 0 ? Segs[0].A : Foot;
	const FVector Origin = Scene ? Scene->GetActorLocation() : FVector::ZeroVector;
	FlashPosCm = Origin + PSConvert::ToUE(FMath::Lerp(Top, Foot, kFlashAlong));
	// the cloud material glows most around the top of the bolt (inside the deck)
	const FVector CloudFlash = Origin + PSConvert::ToUE(Top);
	SetMPCVector(PFlashPos, FLinearColor(CloudFlash.X, CloudFlash.Y, CloudFlash.Z, 0.0));
	DrawBolt(Segs);
	bBoltActive = true;
	BoltAge = 0.0;
	Flash = FlashAt(0.0);
	StrikeCount++;
	SetActorTickEnabled(true);
	UE_LOG(LogPSStorm, Display, TEXT("PSStorm: strike %d, %d segments, foot (%.1f, %.1f, %.1f) studs"), StrikeCount, Segs.Num(), Foot.X, Foot.Y, Foot.Z);
	ApplyToWorld();
	return true;
}

// Bolt segments -> instances of SM_PS_Cylinder (axis Y, 100 cm): per segment a core (thickness, brightness 1) and a glow (thickness x BoltGlowScale, brightness
// BoltGlowBrightness). Each piece is longer by half its thickness (the kit) so the joints close. The material is additive: overlaps only add light, nothing z-fights.
// Manually changeable: BoltGlowScale (glow width), BoltGlowBrightness (glow strength, 0 = no glow), the 0.7 brightness of the branches below.
void APSStormActor::DrawBolt(const TArray<FPSBoltSegment>& Segs)
{
	if (!Bolt) return;
	Bolt->ClearInstances();
	const FVector Origin = Scene ? Scene->GetActorLocation() : FVector::ZeroVector;
	const double K = PSConvert::K;
	for (const FPSBoltSegment& S : Segs)
	{
		const FVector A = Origin + PSConvert::ToUE(S.A), B = Origin + PSConvert::ToUE(S.B);
		const FVector Dir = (B - A).GetSafeNormal();
		if (Dir.IsNearlyZero()) continue;
		const FQuat Q = FRotationMatrix::MakeFromY(Dir).ToQuat();
		for (const bool bGlow : { false, true })
		{
			if (bGlow && BoltGlowBrightness <= 0.0) continue;
			const double Thick = S.Thickness * K * (bGlow ? BoltGlowScale : 1.0);
			const double Len = (B - A).Size() + S.Thickness * K * 0.5;
			const FTransform T(Q, (A + B) * 0.5, FVector(Thick / PSConvert::kUnitMeshCm, Len / PSConvert::kUnitMeshCm, Thick / PSConvert::kUnitMeshCm));
			const int32 I = Bolt->AddInstance(T, true);
			const double Bright = (bGlow ? BoltGlowBrightness : 1.0) * (S.bBranch ? 0.7 : 1.0);
			Bolt->SetCustomDataValue(I, 0, static_cast<float>(Bright), true);
		}
	}
	Bolt->SetVisibility(true);
}

// Removes the bolt, the flash light goes dark and hidden. Nothing to tune.
void APSStormActor::ClearBolt()
{
	bBoltActive = false;
	BoltAge = 0.0;
	Flash = 0.0;
	if (Bolt) { Bolt->ClearInstances(); Bolt->SetVisibility(false); }
	if (FlashLight) { FlashLight->SetIntensity(0.f); FlashLight->SetVisibility(false); }
}

// One frame (see the header): ease, automatic strikes, bolt timeline, then the level is written. The amount / wetness snap to exactly 0 or 1 within ClearEpsilon,
// so clear weather is exact (ApplyClear restores the captured values bit for bit). Manually changeable: ClearEpsilon, the easing rates (properties).
void APSStormActor::Update(double Dt)
{
	if (!bStarted) Start();
	Dt = FMath::Max(Dt, 0.0);
	Amount = EaseStep(Amount, bStormOn ? 1.0 : 0.0, StormEaseRate, Dt);
	if (!bStormOn && Amount < ClearEpsilon) Amount = 0.0;
	if (bStormOn && 1.0 - Amount < ClearEpsilon) Amount = 1.0;
	Wetness = WetStep(Wetness, Amount, WetRate, DryRate, Dt);
	if (Amount <= 0.0 && Wetness < ClearEpsilon) Wetness = 0.0;
	if (Amount >= 1.0 && 1.0 - Wetness < ClearEpsilon) Wetness = 1.0;
	if (bStormOn && bAutoStrikes)
	{
		NextStrikeIn -= Dt;
		if (NextStrikeIn <= 0.0) { Strike(); NextStrikeIn = NextInterval(); }
	}
	if (bBoltActive)
	{
		BoltAge += Dt;
		Flash = FlashAt(BoltAge);
		if (BoltAge >= PSStormConst::BoltLifetime) ClearBolt();
	}
	ApplyToWorld();
}

// The first local player camera; without one (editor world, tests) a point 1 km below the scene, where the material fades nothing. Nothing to tune.
FVector APSStormActor::ViewPosCm() const
{
	const UWorld* W = GetWorld();
	const APlayerController* PC = W ? W->GetFirstPlayerController() : nullptr;
	if (PC && PC->PlayerCameraManager) return PC->PlayerCameraManager->GetCameraLocation();
	return (Scene ? Scene->GetActorLocation() : FVector::ZeroVector) - FVector(0.0, 0.0, 100000.0);
}

// Writes one MPC scalar of this world. Nothing to tune.
void APSStormActor::SetMPC(FName Name, float Value)
{
	UWorld* W = GetWorld();
	if (!W || !WeatherCollection) return;
	if (UMaterialParameterCollectionInstance* I = W->GetParameterCollectionInstance(WeatherCollection)) I->SetScalarParameterValue(Name, Value);
}

// Writes one MPC vector of this world. Nothing to tune.
void APSStormActor::SetMPCVector(FName Name, const FLinearColor& Value)
{
	UWorld* W = GetWorld();
	if (!W || !WeatherCollection) return;
	if (UMaterialParameterCollectionInstance* I = W->GetParameterCollectionInstance(WeatherCollection)) I->SetVectorParameterValue(Name, Value);
}

// Clouds / rain / splash placement and the layout part of the MPC, in UE cm. The cloud layer altitude is absolute (km above the planet ground = world z 0 of the sky
// atmosphere); the scene actor's z is added. Manually changeable: CloudLift / CloudSpread / CloudThickness (properties).
void APSStormActor::ApplyLayout(const FPSStormLayout& L)
{
	const double K = PSConvert::K;
	const FVector Origin = Scene ? Scene->GetActorLocation() : FVector::ZeroVector;
	const double BaseCm = Origin.Z + L.CloudBaseY * K;
	const double ThickCm = CloudThickness * K;
	if (Clouds)
	{
		Clouds->SetLayerBottomAltitude(static_cast<float>(BaseCm / 100000.0));
		Clouds->SetLayerHeight(static_cast<float>(FMath::Max(ThickCm / 100000.0, 0.001)));
		// the sun shadow ray inside the deck: twice its thickness (the engine default 15 km spreads the shadow samples over kilometres of empty sky)
		Clouds->SetShadowTracingDistance(static_cast<float>(FMath::Max(2.0 * ThickCm / 100000.0, 0.01)));
	}
	if (Rain)
	{
		Rain->SetWorldLocation(Origin + FVector(0.0, 0.0, BaseCm - Origin.Z + kRainStartInCloud * ThickCm));
		const double S = L.CloudRadius / PSStormConst::RainDesignRadius;
		Rain->SetWorldScale3D(FVector(S, S, 1.0));
	}
	if (Splash)
	{
		Splash->SetWorldLocation(Origin + PSConvert::ToUE(FVector(0.0, PSStormConst::CourtFloorY + kSplashLift, 0.0)));
		const double S = L.R / PSStormConst::SplashDesignRadius;
		Splash->SetWorldScale3D(FVector(S, S, 1.0));
	}
	if (FlashLight) FlashLight->SetAttenuationRadius(static_cast<float>(FlashRadiusStuds * K));
	SetMPC(PCloudBase, static_cast<float>(BaseCm));
	SetMPC(PCloudThickness, static_cast<float>(ThickCm));
	SetMPC(PCloudRadius, static_cast<float>(L.CloudRadius * K));
	SetMPC(PWellRadius, static_cast<float>((L.WellR + PSStormConst::WellRimStuds) * K));
	SetMPC(PCourtRadius, static_cast<float>(L.R * K));
	SetMPCVector(PCloudCenter, FLinearColor(Origin.X, Origin.Y, Origin.Z, 0.0));
	AppliedLayout = L;
	bLayoutApplied = true;
}

// Clear weather, written once: storm components hidden / off, the level values back at the captured ones, the MPC storm values 0, no bolt. Nothing to tune.
void APSStormActor::ApplyClear()
{
	if (bClearApplied) return;
	bClearApplied = true;
	ClearBolt();
	if (Fog) { Fog->SetFogDensity(0.f); Fog->SetVisibility(false); }
	if (Clouds) Clouds->SetVisibility(false);
	SetCloudConsoleVars(false);
	SetSunCloudShadows(false);
	if (PostFX) PostFX->BlendWeight = 0.f;
	if (Rain) { if (Rain->IsActive()) Rain->DeactivateImmediate(); Rain->SetVisibility(false); }
	if (Splash) { if (Splash->IsActive()) Splash->DeactivateImmediate(); Splash->SetVisibility(false); }
	if (bBaseCaptured)
	{
		if (Sun && Sun->GetLightComponent() && Sun->GetLightComponent()->Intensity != BaseSunIntensity) Sun->GetLightComponent()->SetIntensity(BaseSunIntensity);
		if (SkyLight && SkyLight->GetLightComponent() && SkyLight->GetLightComponent()->Intensity != BaseSkyIntensity) SkyLight->GetLightComponent()->SetIntensity(BaseSkyIntensity);
		if (Atmosphere && Atmosphere->GetComponent() && Atmosphere->GetComponent()->SkyLuminanceFactor != BaseSkyLuminance) Atmosphere->GetComponent()->SetSkyLuminanceFactor(BaseSkyLuminance);
	}
	SetMPC(PStormAmount, 0.f);
	SetMPC(PWetness, 0.f);
	SetMPC(PFlash, 0.f);
}

// The storm amount A, the wetness and the flash written to the level. Everything blends linearly between the captured clear values (A = 0) and the full-storm
// properties (A = 1). Manually changeable: the PS|Storm|Sky / Lightning properties.
void APSStormActor::ApplyToWorld()
{
	if (Amount <= 0.0 && Wetness <= 0.0 && !bBoltActive) { ApplyClear(); return; }
	bClearApplied = false;
	const FPSStormLayout L = GetLayout();
	if (!bLayoutApplied || FMath::Abs(L.CloudBaseY - AppliedLayout.CloudBaseY) > kLayoutTol || FMath::Abs(L.CloudRadius - AppliedLayout.CloudRadius) > kLayoutTol
		|| FMath::Abs(L.R - AppliedLayout.R) > kLayoutTol || FMath::Abs(L.WellR - AppliedLayout.WellR) > kLayoutTol)
		ApplyLayout(L);
	const float A = static_cast<float>(Amount);
	const bool bSky = A > 0.f;
	if (Fog)
	{
		// The setters mark the render state dirty only when the value changes (nothing is re-sent while the storm stands still).
		Fog->SetVisibility(bSky);
		Fog->SetFogDensity(static_cast<float>(FogDensity) * A);
		Fog->SetFogHeightFalloff(static_cast<float>(FogHeightFalloff));
		Fog->SetStartDistance(static_cast<float>(FogStartStuds * PSConvert::K));
		Fog->SetFogInscatteringColor(FogColor);
	}
	if (Clouds) Clouds->SetVisibility(bSky);
	SetCloudConsoleVars(bSky);
	SetSunCloudShadows(bSky);
	if (bSky)
	{
		// the cloud material fades by this position, not by the view of the pass: the sun shadow map of the clouds (a view from the sun) must see the same deck
		const FVector V = ViewPosCm();
		SetMPCVector(PViewPos, FLinearColor(V.X, V.Y, V.Z, 0.0));
	}
	if (PostFX)
	{
		PostFX->BlendWeight = A;
		PostFX->Settings.bOverride_AutoExposureBias = true;
		PostFX->Settings.AutoExposureBias = static_cast<float>(ExposureBias);
		PostFX->Settings.bOverride_ColorSaturation = true;
		PostFX->Settings.ColorSaturation = FVector4(Saturation, Saturation, Saturation, 1.0);
	}
	for (UNiagaraComponent* N : { Rain.Get(), Splash.Get() })
	{
		if (!N || !N->GetAsset()) continue;
		if (A > kRainOnAmount && bStormOn)
		{
			if (!N->IsActive())
			{
				N->SetVisibility(true);
				N->Activate(true);
				// One line per switch-on (only when Niagara really started, so a -nullrhi world that refuses activation does not spam every frame).
				if (N->IsActive()) UE_LOG(LogPSStorm, Display, TEXT("PSStorm: %s active (%s)"), *N->GetName(), *GetNameSafe(N->GetAsset()));
			}
		}
		else if (N->IsActive() && !bStormOn) N->Deactivate(); // the drops in the air fall out
		if (A <= 0.f) { if (N->IsActive()) N->DeactivateImmediate(); N->SetVisibility(false); } // sky clear: no drops left, hidden even if Niagara never started
	}
	const float F = static_cast<float>(Flash);
	if (bBaseCaptured)
	{
		if (Sun && Sun->GetLightComponent()) Sun->GetLightComponent()->SetIntensity(BaseSunIntensity * FMath::Lerp(1.f, static_cast<float>(SunScale), A));
		if (SkyLight && SkyLight->GetLightComponent())
			SkyLight->GetLightComponent()->SetIntensity(BaseSkyIntensity * FMath::Lerp(1.f, static_cast<float>(SkyLightScale), A) * (1.f + static_cast<float>(SkyFlashBoost) * F));
		if (Atmosphere && Atmosphere->GetComponent()) Atmosphere->GetComponent()->SetSkyLuminanceFactor(LerpColor(BaseSkyLuminance, StormSkyLuminance, A));
	}
	if (FlashLight)
	{
		FlashLight->SetWorldLocation(FlashPosCm);
		FlashLight->SetLightColor(FLinearColor::FromSRGBColor(BoltColor));
		FlashLight->SetIntensity(static_cast<float>(FlashIntensity) * F);
		FlashLight->SetVisibility(bBoltActive);
	}
	if (BoltMID)
	{
		BoltMID->SetScalarParameterValue(TEXT("BoltIntensity"), static_cast<float>(BoltBrightness) * F);
		BoltMID->SetVectorParameterValue(TEXT("BoltColor"), FLinearColor::FromSRGBColor(BoltColor));
	}
	SetMPC(PStormAmount, A);
	SetMPC(PWetness, static_cast<float>(Wetness));
	SetMPC(PFlash, F);
}

// ---------------------------------------------------------------- console commands ps.Storm / ps.Strike

namespace
{
	// The first storm actor of a game (PIE / game) world: the given world first, then every other game world. The editor world is skipped (the storm changes the level
	// lights). Nothing to tune.
	APSStormActor* FindGameStorm(UWorld* Hint)
	{
		const auto InWorld = [](UWorld* W) -> APSStormActor*
		{
			if (!W || !W->IsGameWorld()) return nullptr;
			for (TActorIterator<APSStormActor> It(W); It; ++It) return *It;
			return nullptr;
		};
		if (APSStormActor* S = InWorld(Hint)) return S;
		if (GEngine)
			for (const FWorldContext& Ctx : GEngine->GetWorldContexts())
				if (APSStormActor* S = InWorld(Ctx.World())) return S;
		return nullptr;
	}

	// ps.Storm [on|off|toggle|status]: without arguments = toggle (key N). Before the game world exists (-ExecCmds) on / off / toggle wait for the first storm actor.
	// Nothing to tune (the storm look is in the actor properties).
	void RunStormCommand(const TArray<FString>& Args, UWorld* World)
	{
		const FString Cmd = Args.Num() > 0 ? Args[0].ToLower() : TEXT("toggle");
		APSStormActor* S = FindGameStorm(World);
		if (!S)
		{
			if (Cmd == TEXT("on")) GPendingStorm = 1; else if (Cmd == TEXT("off")) GPendingStorm = 0; else if (Cmd == TEXT("toggle")) GPendingStorm = GPendingStorm == 1 ? 0 : 1;
			UE_LOG(LogPSStorm, Display, TEXT("ps.Storm: no storm actor in a game world yet; request '%s' kept for the first one"), *Cmd);
			return;
		}
		if (Cmd == TEXT("on")) S->SetStorm(true);
		else if (Cmd == TEXT("off")) S->SetStorm(false);
		else if (Cmd == TEXT("toggle")) S->ToggleStorm();
		else if (Cmd == TEXT("full")) S->SetStormInstant(true);
		else if (Cmd == TEXT("clear")) S->SetStormInstant(false);
		else if (Cmd == TEXT("status"))
		{
			const FPSStormLayout L = S->GetLayout();
			UE_LOG(LogPSStorm, Display, TEXT("ps.Storm: on=%d amount=%.3f wetness=%.3f flash=%.3f bolt=%d strikes=%d next=%.2f s clear=%d cloudBase=%.1f cloudRadius=%.1f studs rain=%d splash=%d"),
				S->bStormOn ? 1 : 0, S->GetStormAmount(), S->GetWetness(), S->GetFlash(), S->IsBoltActive() ? 1 : 0, S->GetStrikeCount(), S->GetNextStrikeIn(), S->IsClear() ? 1 : 0,
				L.CloudBaseY, L.CloudRadius, S->Rain && S->Rain->IsActive() ? 1 : 0, S->Splash && S->Splash->IsActive() ? 1 : 0);
		}
		else UE_LOG(LogPSStorm, Warning, TEXT("ps.Storm: unknown argument '%s' (on | off | toggle | full | clear | status)"), *Cmd);
	}

	// ps.Strike: one lightning strike (key L). Before the game world exists the strike waits for the first storm actor. Nothing to tune (bStrikeNeedsStorm decides
	// whether it works in clear weather).
	void RunStrikeCommand(const TArray<FString>& Args, UWorld* World)
	{
		APSStormActor* S = FindGameStorm(World);
		if (!S) { GPendingStrikes++; UE_LOG(LogPSStorm, Display, TEXT("ps.Strike: no storm actor in a game world yet; the strike waits for it")); return; }
		S->Strike();
	}

	FAutoConsoleCommandWithWorldAndArgs GPSStormCommand(TEXT("ps.Storm"),
		TEXT("Thunderstorm of the parametric scene (same as the key N). ps.Storm [on|off|toggle|full|clear|status] (full / clear = at once, no easing). Game / PIE only."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&RunStormCommand));
	// ps.Delay <seconds> <command ...>: runs the console command later in the first game world (core ticker, real time). For -ExecCmds sequences that need the game to run
	// first (screenshots after the storm / the camera settled). Nothing to tune.
	void RunDelayCommand(const TArray<FString>& Args, UWorld* World)
	{
		if (Args.Num() < 2) { UE_LOG(LogPSStorm, Warning, TEXT("ps.Delay <seconds> <command ...>")); return; }
		const float Seconds = FMath::Max(FCString::Atof(*Args[0]), 0.f);
		FString Cmd;
		for (int32 I = 1; I < Args.Num(); I++) { if (I > 1) Cmd += TEXT(" "); Cmd += Args[I]; }
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Cmd](float) -> bool
		{
			UWorld* Target = nullptr;
			if (GEngine) for (const FWorldContext& Ctx : GEngine->GetWorldContexts()) if (Ctx.World() && Ctx.World()->IsGameWorld()) { Target = Ctx.World(); break; }
			UE_LOG(LogPSStorm, Display, TEXT("ps.Delay: %s"), *Cmd);
			// through the local player (its viewport client handles Shot / HighResShot / quit), else the engine
			if (APlayerController* PC = Target ? Target->GetFirstPlayerController() : nullptr) PC->ConsoleCommand(Cmd, true);
			else if (GEngine) GEngine->Exec(Target, *Cmd);
			return false; // once
		}), Seconds);
	}

	FAutoConsoleCommandWithWorldAndArgs GPSDelayCommand(TEXT("ps.Delay"),
		TEXT("ps.Delay <seconds> <command ...>: runs a console command later (for -ExecCmds sequences, e.g. screenshots)."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&RunDelayCommand));
	FAutoConsoleCommandWithWorldAndArgs GPSStrikeCommand(TEXT("ps.Strike"),
		TEXT("One lightning strike (same as the key L; needs the storm on). Game / PIE only."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&RunStrikeCommand));
}
