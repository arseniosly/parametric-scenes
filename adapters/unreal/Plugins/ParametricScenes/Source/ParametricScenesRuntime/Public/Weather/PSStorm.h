// Thunderstorm of the Unreal adapter (task T13, docs/ue-port/spec.md section 13). Counterpart of the StormFX / WX block and strike() of the Roblox kit
// (branch roblox-kit, src/client/SanctuaryEditor.client.luau, keys N / L) and of the storm group / strike() of apps/web/src/main.ts.
//
// One actor, APSStormActor (label PS_Storm in L_WellSanctuary), owns everything the storm needs: a volumetric overcast deck to the horizon, an exponential
// height fog, a post-process volume (exposure / saturation), two Niagara systems (rain streaks, splashes on the courtyard floor), the lightning bolt
// (an instanced mesh of glowing segments) and the flash light. Clear weather is the level as it was: at storm amount 0 every storm component is hidden
// and every touched value of the level (sun, sky light, sky atmosphere, the material parameter collection) is back at its captured value.
//
// Like the rest of the adapter, the geometry (cloud height, bolt path) is computed in Roblox studs and converted with PSConvert on output.
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Math/RandomStream.h"
#include "PSStorm.generated.h"

class APSSceneActor;
class ADirectionalLight;
class ASkyLight;
class ASkyAtmosphere;
class UExponentialHeightFogComponent;
class UVolumetricCloudComponent;
class UPostProcessComponent;
class UNiagaraComponent;
class UNiagaraSystem;
class UPointLightComponent;
class UInstancedStaticMeshComponent;
class UMaterialParameterCollection;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class UStaticMesh;

/** Numbers of the Roblox kit (WX table) and of the web demo. Manually changeable here; the actor copies them into its UPROPERTY defaults. */
namespace PSStormConst
{
	/** Height of the cloud base above the top of the walls, studs (WX.cloudLift). */
	constexpr double CloudLift = 78.0;
	/** How far the cloud layer reaches past the wall, studs (WX.cloudSpread). */
	constexpr double CloudSpread = 40.0;
	/** Radius of the rain / strike / wet disc = (R + CloudSpread) x this (web: cloud positions up to 1.15 of the layer radius); the visible deck itself reaches the horizon. */
	constexpr double CloudDiscScale = 1.15;
	/** Pause between two automatic strikes, seconds (WX.strikeEvery). */
	constexpr double StrikeEveryMin = 6.0, StrikeEveryMax = 12.0;
	/** Fall speed of the drops, studs per second (WX.dropSpeed). */
	constexpr double DropSpeed = 130.0;
	/** Easing rate of the storm amount, 1/s (web: stormAmt += (target - amt) * min(1, dt * 0.6)). */
	constexpr double EaseRate = 0.6;
	/** Bolt: segments of the main path and their sideways wiggle, studs; thickness of the main bolt and of the branches (Roblox kit boltPath(top, bottom, 10, 6), 0.8 / 0.4). */
	constexpr int32 BoltSegments = 10;
	constexpr double BoltWiggle = 6.0;
	constexpr double BoltThickness = 0.8, BranchThickness = 0.4;
	/** Bolt timing, seconds (web strike(): on 0..0.08 and 0.15..0.4, then fades out until 0.8; removed at 0.85). */
	constexpr double FlashOn1 = 0.08, FlashOn2Start = 0.15, FlashOn2End = 0.4, FlashFadeEnd = 0.8, BoltLifetime = 0.85;
	/** Courtyard floor height used for strikes inside the wall, studs (strike(): groundY = 0.2 inside R + 5). */
	constexpr double CourtFloorY = 0.2;
	/** Thickness of the cloud layer, studs (the default of APSStormActor::CloudThickness and of MPC_PS_Weather.CloudThickness). */
	constexpr double CloudThickness = 60.0;
	/** Design radius of the NS_PS_Rain spawn disc, studs (= the cloud disc at the default D 120: (60 + 40) x 1.15). PSWeatherAssets builds the system with it, the actor scales the component by CloudRadius / this. */
	constexpr double RainDesignRadius = 115.0;
	/** Design radius of the NS_PS_Splash spawn disc, studs (= the courtyard radius at the default D 120). The actor scales the component by R / this. */
	constexpr double SplashDesignRadius = 60.0;
	/** Extra radius around the well kept free of splashes and puddle-free rain marks, studs (the kit: W / 2 + 2.4 + 1.5): MPC WellRadius = (W / 2 + this) x 28. */
	constexpr double WellRimStuds = 3.9;
	/** Seed of the storm random stream (Roblox kit: Random.new(777)). */
	constexpr int32 Seed = 777;
}

/** One straight piece of the bolt in Roblox studs: from A to B, thickness, and whether it belongs to a branch (thinner, dimmer). */
struct PARAMETRICSCENESRUNTIME_API FPSBoltSegment
{
	FVector A = FVector::ZeroVector;
	FVector B = FVector::ZeroVector;
	double Thickness = PSStormConst::BoltThickness;
	bool bBranch = false;
};

/** Where the storm sits for the current scene parameters (Roblox studs): cloud base height, disc radius, courtyard radius, forest floor height, well radius. */
struct PARAMETRICSCENESRUNTIME_API FPSStormLayout
{
	double R = 60.0;          // courtyard radius = D / 2
	double H = 44.0;          // wall height
	double Ht = 32.56;        // forest floor height (PSWell::GroundHeight(H))
	double WellR = 11.0;      // W / 2
	double CloudBaseY = 122.0; // H + CloudLift
	double CloudRadius = 115.0; // (R + CloudSpread) x CloudDiscScale
	// (the member defaults above are the numbers at the default H 44 / D 120 / W 22; code that needs the defaults uses Defaults())

	/** Layout from H / D / W (constrained like the scene) and the lift / spread / disc numbers. Nothing to tune here (see the arguments). */
	static FPSStormLayout From(double H, double D, double W, double CloudLift = PSStormConst::CloudLift, double CloudSpread = PSStormConst::CloudSpread,
		double DiscScale = PSStormConst::CloudDiscScale);

	/** Layout at the default H / D / W of the scene definition (PSDefaults), computed once and cached. Nothing to tune here (the defaults live in PSWellSanctuary). */
	static const FPSStormLayout& Defaults();
};

/**
 * The thunderstorm. Placed in L_WellSanctuary by PSMakeAssets (label PS_Storm); APSViewController spawns one in a game world that has none.
 * Control: SetStorm / ToggleStorm (key N, panel Storm, console ps.Storm, preview step "toggle storm"), Strike (key L, panel Lightning, console ps.Strike,
 * preview step "strike", and automatically every StrikeIntervalMin..Max seconds while the storm is on). Update(Dt) does all the work; Tick calls it in
 * the game, the tests call it with their own dt.
 */
UCLASS(BlueprintType, meta = (DisplayName = "PS Storm"))
class PARAMETRICSCENESRUNTIME_API APSStormActor : public AActor
{
	GENERATED_BODY()

public:
	/** Constructor: creates the (hidden) storm components and loads nothing. Nothing to tune here (see the properties). */
	APSStormActor();

	// ---- state

	/** The storm switch (the target of the easing). Set it with SetStorm / ToggleStorm (they also wake the tick, which sleeps in clear dry weather); a Details edit is read at the next Update. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "PS|Storm")
	bool bStormOn = false;

	/** Strikes start by themselves every StrikeIntervalMin..StrikeIntervalMax seconds while the storm is on (the kit's loop). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Storm")
	bool bAutoStrikes = true;

	/** A manual strike (L, ps.Strike, panel) needs the storm (the Roblox kit: strike() returns when the rain is off). false = a strike works in clear weather too. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Storm")
	bool bStrikeNeedsStorm = true;

	// ---- easing (how fast the storm comes and goes, and how fast the surfaces get wet and dry)

	/** Easing rate of the storm amount, 1/s: amount += (target - amount) * min(1, dt * rate) (web demo 0.6: about 2 s to 70 %, 5 s to 95 %). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Storm|Easing", meta = (ClampMin = "0.01"))
	double StormEaseRate = PSStormConst::EaseRate;

	/** Wetting rate, 1/s (wetness follows the storm amount up with this rate). Bigger = the stones get wet sooner. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Storm|Easing", meta = (ClampMin = "0.01"))
	double WetRate = 0.35;

	/** Drying rate, 1/s (wetness follows the storm amount down with this rate). Smaller = the stones stay wet longer after the rain. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Storm|Easing", meta = (ClampMin = "0.001"))
	double DryRate = 0.06;

	/** Below this the amount / wetness snap to exactly 0 (clear weather: everything restored, components hidden). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Storm|Easing", meta = (ClampMin = "0"))
	double ClearEpsilon = 0.002;

	// ---- lightning

	/** Pause between two automatic strikes, seconds (WX.strikeEvery = 6..12). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Storm|Lightning", meta = (ClampMin = "0.5"))
	double StrikeIntervalMin = PSStormConst::StrikeEveryMin;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Storm|Lightning", meta = (ClampMin = "0.5"))
	double StrikeIntervalMax = PSStormConst::StrikeEveryMax;

	/** Bolt colour (sRGB; WX.bolt = 225, 236, 255) and emissive strength of the core (the glow around it is BoltGlowBrightness of that). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Storm|Lightning")
	FColor BoltColor = FColor(225, 236, 255);
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Storm|Lightning", meta = (ClampMin = "0"))
	double BoltBrightness = 60.0;

	/** Glow around the bolt: an extra, wider segment per segment (thickness x BoltGlowScale, brightness x BoltGlowBrightness). 0 brightness = no glow. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Storm|Lightning", meta = (ClampMin = "1"))
	double BoltGlowScale = 5.0;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Storm|Lightning", meta = (ClampMin = "0"))
	double BoltGlowBrightness = 0.08;

	/** Flash point light at 30 % of the bolt from its top: peak intensity (candela) and radius (studs; the kit's PointLight Range 60 is too small for the UE exposure). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Storm|Lightning", meta = (ClampMin = "0"))
	double FlashIntensity = 400000.0;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Storm|Lightning", meta = (ClampMin = "1"))
	double FlashRadiusStuds = 320.0;

	/** Sky flash: the sky light is multiplied by (1 + SkyFlashBoost x flash) and the clouds glow from inside (MPC Flash). 0 = no sky flash. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Storm|Lightning", meta = (ClampMin = "0"))
	double SkyFlashBoost = 3.0;

	// ---- sky (all values are the FULL storm; they blend with the storm amount)

	/** Cloud base above the walls and the reach past the wall, studs (WX.cloudLift / cloudSpread); thickness of the cloud layer, studs. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Storm|Sky", meta = (ClampMin = "0"))
	double CloudLift = PSStormConst::CloudLift;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Storm|Sky", meta = (ClampMin = "0"))
	double CloudSpread = PSStormConst::CloudSpread;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Storm|Sky", meta = (ClampMin = "5"))
	double CloudThickness = PSStormConst::CloudThickness;

	/** Sun and sky light at full storm, as a fraction of their clear-weather intensity (web: sun 2.4 -> 1.2 = 0.5). Here the sun drops more and the sky light less:
	 *  under a storm deck the light is diffuse (soft, no sharp shadows), and the auto exposure keeps the overall level. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Storm|Sky", meta = (ClampMin = "0", ClampMax = "1"))
	double SunScale = 0.15;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Storm|Sky", meta = (ClampMin = "0", ClampMax = "1"))
	double SkyLightScale = 0.8;

	/** Sky atmosphere luminance at full storm (multiplies the sky; clear = the level's own value). Greyer and darker = a heavier storm sky. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Storm|Sky")
	FLinearColor StormSkyLuminance = FLinearColor(0.30f, 0.32f, 0.36f, 1.0f);

	/** Height fog at full storm: density, height falloff, colour (linear; web SKY_STORM #7b8794), start distance in studs. The fog is hidden in clear weather. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Storm|Sky", meta = (ClampMin = "0"))
	double FogDensity = 0.03;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Storm|Sky", meta = (ClampMin = "0.001"))
	double FogHeightFalloff = 0.3;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Storm|Sky")
	FLinearColor FogColor = FLinearColor(0.20f, 0.24f, 0.29f, 1.0f);
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Storm|Sky", meta = (ClampMin = "0"))
	double FogStartStuds = 20.0;

	// ---- cloud rendering quality (the deck is thin, 60 studs ~ 17 m, while the engine sizes its ray march for kilometre-thick skies: without these the ray gets
	// 2 samples and the clouds look grainy). Applied in Start (component) and while the clouds are shown (console variables; the previous values come back in clear weather).

	/** Samples along a view ray, x the engine default (UVolumetricCloudComponent::ViewSampleCountScale). More = smoother and slower. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Storm|Clouds", meta = (ClampMin = "0.05", ClampMax = "8"))
	double CloudViewSampleScale = 1.0;
	/** Samples of the sun shadow ray inside the cloud, x the engine default (ShadowViewSampleCountScale). Fewer = flatter, faster. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Storm|Clouds", meta = (ClampMin = "0.05", ClampMax = "8"))
	double CloudShadowSampleScale = 1.0;
	/** Samples in the sky-light reflection capture, x the engine default (ReflectionViewSampleCountScale); the capture is low-res, keep it low. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Storm|Clouds", meta = (ClampMin = "0.05", ClampMax = "8"))
	double CloudReflectionSampleScale = 0.5;
	/** How far the rays trace the deck, km (TracingMaxDistance). The material fades the deck out at CloudFadeEnd 2 km: more is wasted. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Storm|Clouds", meta = (ClampMin = "0.1"))
	double CloudTraceMaxKm = 2.5;
	/** r.VolumetricCloud.SampleMinCount while the clouds are shown: every ray gets at least this many samples (engine default 2 = the grain). 0 = leave the variable alone. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Storm|Clouds", meta = (ClampMin = "0", ClampMax = "128"))
	int32 CloudSampleMinCount = 24;
	/** r.VolumetricCloud.DistanceToSampleMaxCount while the clouds are shown, km: a ray this long gets the full sample count (engine default 15 km, far too long
	 *  for this deck). 0 = leave the variable alone. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Storm|Clouds", meta = (ClampMin = "0"))
	double CloudDistanceToSampleMaxKm = 1.0;
	/** How much the deck darkens the sky light from below (SkyLightCloudBottomOcclusion, 0..1): the courtyard under the storm is lit less from the sky. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Storm|Clouds", meta = (ClampMin = "0", ClampMax = "1"))
	double CloudBottomOcclusion = 0.3;
	/** The deck shadows the scene while it is shown (the sun gets Cast Cloud Shadows; its own values come back in clear weather): no sharp sun shadows under a
	 *  closed storm sky, lighter patches under the gaps. false = the sun is left alone. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Storm|Clouds")
	bool bCloudShadowsOnScene = true;
	/** Strength of that shadow on the ground, 0..1 (CloudShadowOnSurfaceStrength of the sun). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Storm|Clouds", meta = (ClampMin = "0", ClampMax = "1"))
	double CloudShadowOnSurface = 0.85;
	/** Size of the cloud shadow map around the camera, km (CloudShadowExtent of the sun; the engine default 150 km blurs a deck this small away; min 1). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Storm|Clouds", meta = (ClampMin = "1"))
	double CloudShadowExtentKm = 1.0;

	/** Post process at full storm: exposure bias (EV, negative = darker; the auto exposure would otherwise undo the dimming) and colour saturation. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Storm|Sky")
	double ExposureBias = -0.8;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Storm|Sky", meta = (ClampMin = "0", ClampMax = "2"))
	double Saturation = 0.75;

	// ---- links (empty = looked up in the level in Start)

	/** Scene whose H / D / W place the clouds, rain and strikes. Empty = the first APSSceneActor (none = the defaults). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Links")
	TObjectPtr<APSSceneActor> Scene;
	/** Sun, sky light and sky atmosphere of the level that the storm dims. Empty = the first of each class. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Links")
	TObjectPtr<ADirectionalLight> Sun;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Links")
	TObjectPtr<ASkyLight> SkyLight;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Links")
	TObjectPtr<ASkyAtmosphere> Atmosphere;

	// ---- assets (made by PSMakeAssets; hard references so that a packaged game contains them; empty = loaded by path in Start)

	UPROPERTY(EditAnywhere, Category = "PS|Assets") TObjectPtr<UMaterialParameterCollection> WeatherCollection;
	UPROPERTY(EditAnywhere, Category = "PS|Assets") TObjectPtr<UNiagaraSystem> RainSystem;
	UPROPERTY(EditAnywhere, Category = "PS|Assets") TObjectPtr<UNiagaraSystem> SplashSystem;
	UPROPERTY(EditAnywhere, Category = "PS|Assets") TObjectPtr<UMaterialInterface> CloudMaterial;
	UPROPERTY(EditAnywhere, Category = "PS|Assets") TObjectPtr<UMaterialInterface> BoltMaterial;
	UPROPERTY(EditAnywhere, Category = "PS|Assets") TObjectPtr<UStaticMesh> BoltMesh;

	// ---- components (hidden in clear weather)

	UPROPERTY(VisibleAnywhere, Category = "PS|Components") TObjectPtr<UExponentialHeightFogComponent> Fog;
	UPROPERTY(VisibleAnywhere, Category = "PS|Components") TObjectPtr<UVolumetricCloudComponent> Clouds;
	UPROPERTY(VisibleAnywhere, Category = "PS|Components") TObjectPtr<UPostProcessComponent> PostFX;
	UPROPERTY(VisibleAnywhere, Category = "PS|Components") TObjectPtr<UNiagaraComponent> Rain;
	UPROPERTY(VisibleAnywhere, Category = "PS|Components") TObjectPtr<UNiagaraComponent> Splash;
	UPROPERTY(VisibleAnywhere, Category = "PS|Components") TObjectPtr<UPointLightComponent> FlashLight;
	UPROPERTY(VisibleAnywhere, Category = "PS|Components") TObjectPtr<UInstancedStaticMeshComponent> Bolt;


	// ---- names of the material parameter collection MPC_PS_Weather (the commandlet makes the same names; change both together)

	static const FName PStormAmount;
	static const FName PWetness;
	static const FName PFlash;
	static const FName PCloudBase;
	static const FName PCloudThickness;
	static const FName PCloudRadius;
	static const FName PWellRadius;
	static const FName PCourtRadius;
	static const FName PCloudCenter;
	static const FName PFlashPos;
	static const FName PViewPos;
	/** Asset paths used when the properties are empty. */
	static const TCHAR* const WeatherCollectionPath;
	static const TCHAR* const RainSystemPath;
	static const TCHAR* const SplashSystemPath;
	static const TCHAR* const CloudMaterialPath;
	static const TCHAR* const BoltMaterialPath;
	static const TCHAR* const BoltMeshPath;

	// ---- pure helpers (static, used by the tests)

	/** One easing step: Amount + (Target - Amount) * min(1, Dt * Rate) (the web demo formula). */
	static double EaseStep(double Amount, double Target, double Rate, double Dt);

	/**
	 * Wetness step: follows Target with WetRate going up and DryRate going down (the same formula as EaseStep). Manually changeable: the rates (properties).
	 */
	static double WetStep(double Wetness, double Target, double WetRate, double DryRate, double Dt);

	/**
	 * The bolt of one strike in Roblox studs (the kit's strike(): a random point of the cloud disc at the cloud base, the foot +-20 studs aside on the forest
	 * floor (outside R + 5) or on the courtyard floor; a jagged main path of BoltSegments pieces with BoltWiggle, and 1-2 branches of 4 pieces 18-30 studs down).
	 * Fills Out and returns the foot point. Manually changeable: the PSStormConst numbers.
	 */
	static FVector MakeBolt(FRandomStream& Rng, const FPSStormLayout& L, TArray<FPSBoltSegment>& Out);

	/** Flash level 0..1 at T seconds after a strike (web strike(): on, off, on, then a linear fade to 0 at FlashFadeEnd). */
	static double FlashAt(double T);

	// ---- operations

	/** Resolves the links and the assets, captures the clear-weather values of the level (once). Called by BeginPlay; the tests call it directly. */
	void Start();

	/** Storm on / off (the amount eases toward it in Update). Starts the automatic strike timer when switched on and wakes the tick. */
	UFUNCTION(BlueprintCallable, Category = "PS")
	void SetStorm(bool bOn);

	/** ps.Storm full / clear: the switch AND the amount / wetness at once (no easing; screenshots and checks). Wakes the tick. */
	UFUNCTION(BlueprintCallable, Category = "PS")
	void SetStormInstant(bool bOn);
	/** Key N / panel Storm / ps.Storm toggle: SetStorm(!bStormOn). */
	UFUNCTION(BlueprintCallable, Category = "PS")
	void ToggleStorm();

	/** One lightning strike now (key L / panel / ps.Strike / the preview). Refused (returns false, log) while the storm is off and bStrikeNeedsStorm. */
	UFUNCTION(BlueprintCallable, Category = "PS")
	bool Strike();

	/**
	 * One frame of dt seconds: storm amount and wetness ease, automatic strikes, the bolt / flash timeline, and everything written to the level (ApplyToWorld).
	 * Tick calls it; the tests call it with exact dt and no waiting.
	 */
	void Update(double Dt);

	/** Current eased storm amount 0..1. */
	double GetStormAmount() const { return Amount; }
	/** Current wetness 0..1 (eases slower than the storm, dries slowest). */
	double GetWetness() const { return Wetness; }
	/** Current flash level 0..1 of the active bolt (0 without a bolt). */
	double GetFlash() const { return Flash; }
	/** True while a bolt is drawn (from Strike until BoltLifetime seconds later). */
	bool IsBoltActive() const { return bBoltActive; }
	/** Number of strikes since Start (manual and automatic). */
	int32 GetStrikeCount() const { return StrikeCount; }
	/** Seconds until the next automatic strike (only counts while the storm is on). */
	double GetNextStrikeIn() const { return NextStrikeIn; }
	/** Layout of the current scene parameters (where the clouds / rain / bolts are). */
	FPSStormLayout GetLayout() const;
	/** True when nothing of the storm is applied: amount, wetness and flash are 0 and all values of the level are the captured clear ones. */
	bool IsClear() const { return bClearApplied; }
	/** True when the actor has nothing to do (storm off, amount and wetness 0, no bolt): the game tick is switched off then. */
	bool IsIdle() const { return !bStormOn && Amount <= 0.0 && Wetness <= 0.0 && !bBoltActive; }

	/** Seed of the strike random stream (Roblox kit: 777). The tests reseed it to get a fixed bolt. */
	void Reseed(int32 Seed) { Rng.Initialize(Seed); }

protected:
	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

	/** The storm test calls EndPlay directly (a scratch world does not initialise actors for play, so RouteEndPlay would skip it). */
	friend class FPSStormWorldTest;

private:
	double Amount = 0.0;
	double Wetness = 0.0;
	double Flash = 0.0;
	bool bStarted = false;
	bool bClearApplied = false;
	bool bBoltActive = false;
	double BoltAge = 0.0;
	double NextStrikeIn = 0.0;
	int32 StrikeCount = 0;
	FRandomStream Rng;
	FVector FlashPosCm = FVector::ZeroVector;

	/** Clear-weather values of the level, captured once in Start (restored exactly at amount 0). */
	bool bBaseCaptured = false;
	float BaseSunIntensity = 0.f, BaseSkyIntensity = 0.f;
	FLinearColor BaseSkyLuminance = FLinearColor::White;

	/** Cloud console variables: set while the clouds are shown, the values found before are restored in clear weather (SetCloudConsoleVars). */
	bool bCloudVarsSet = false;
	int32 SavedSampleMinCount = 0;
	float SavedDistanceToSampleMax = 0.f;
	/** Sun cloud-shadow values found before the storm (SetSunCloudShadows). */
	bool bSunShadowsSet = false;
	bool bSavedCastCloudShadows = false;
	float SavedCloudShadowOnSurface = 0.f, SavedCloudShadowExtent = 0.f;

	/** Layout written last time (the clouds / rain / splash transforms and the MPC are rewritten only when it changes). */
	FPSStormLayout AppliedLayout;
	bool bLayoutApplied = false;

	/** GetLayout cache: the inputs (H, D, W, CloudLift, CloudSpread) of the last computed layout and the result (FPSStormLayout::From builds a parameter map). */
	mutable FPSStormLayout CachedLayout;
	mutable double CachedLayoutKey[5] = { -1.0, -1.0, -1.0, -1.0, -1.0 };

	/** Dynamic material of the bolt (BoltIntensity is animated). */
	UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> BoltMID;

	/** Finds the scene / sun / sky light / atmosphere in the level when the links are empty. */
	void ResolveLinks();
	/** Loads the assets by path when the properties are empty and hands them to the components. */
	void ResolveAssets();
	/** Remembers the clear-weather values of the sun, sky light and sky atmosphere (once). */
	void CaptureBase();
	/** Writes the current amount / wetness / flash to the components, the level lights and the material parameter collection. */
	void ApplyToWorld();
	/** Hands the PS|Storm|Clouds quality values to the cloud component (Start). */
	void ApplyCloudQuality();
	/** bOn: remembers and sets the cloud console variables (CloudSampleMinCount, CloudDistanceToSampleMaxKm); false: puts the remembered values back. */
	void SetCloudConsoleVars(bool bOn);
	/** bOn: remembers the sun cloud-shadow values and sets bCloudShadowsOnScene / CloudShadowOnSurface / CloudShadowExtentKm; false: puts them back. */
	void SetSunCloudShadows(bool bOn);
	/** The player camera position for the cloud material (MPC ViewPos: the deck fades near the camera and when the camera is above it); far below the scene
	 *  when there is no player camera (no fade). */
	FVector ViewPosCm() const;
	/** Writes the clear-weather state exactly once (components hidden, captured values back, MPC zero). */
	void ApplyClear();
	/** Moves / scales the clouds, rain and splashes and writes the layout parameters of the MPC for the layout L. */
	void ApplyLayout(const FPSStormLayout& L);
	/** Draws the bolt segments (UE cm) into the instanced mesh: a bright core and a wide dim glow per segment. */
	void DrawBolt(const TArray<FPSBoltSegment>& Segs);
	/** Removes the bolt and switches the flash off. */
	void ClearBolt();
	/** Writes one scalar of the material parameter collection (no-op without the collection / world). */
	void SetMPC(FName Name, float Value);
	/** Writes one vector of the material parameter collection. */
	void SetMPCVector(FName Name, const FLinearColor& Value);
	/** Next pause of the automatic strikes (random in StrikeIntervalMin..Max). */
	double NextInterval();
};
