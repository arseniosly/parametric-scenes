// Tests of the thunderstorm (task T13, docs/ue-port/spec.md section 13). No PIE and no real waiting: the time is passed to Update.
//   ParametricScenes.StormEasing  the eases of the web demo (amount += (target - amount) x min(1, dt x 0.6), ~2 s), the wetness follows slower and dries slower than it wets;
//   ParametricScenes.StormWorld   in a scratch world: the wetness MPC follows the actor, storm = 0 leaves the level exactly as before (sun, sky light, atmosphere, fog,
//                                 clouds, post process, rain, MPC, scene parts), a strike spawns the bolt + flash and cleans them up, automatic strikes every 6-12 s,
//                                 the bolt geometry (top in the cloud, foot on a floor and never in the well shaft) for many layouts; "sky clear but still wet"
//                                 (amount 0: the level values are the clear ones while Wetness > 0); the game path BeginPlay (tick off while clear and dry,
//                                 SetStorm wakes it) / EndPlay (clear sky and MPC 0 at once);
//   ParametricScenes.StormPreview the auto preview switches the storm and strikes at the script times, the preview exit restores the storm state of before,
//                                 the keys N / L and the panel weather row (also a storm actor linked after the panel).
#include "Misc/AutomationTest.h"
#include "CineCameraActor.h"

#include "Adapter/PSSceneActor.h"
#include "Scenes/PSWellSanctuary.h"
#include "UI/PSPanelWidget.h"
#include "View/PSPreview.h"
#include "View/PSViewController.h"
#include "Weather/PSStorm.h"

#include "Components/DirectionalLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/PostProcessComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/VolumetricCloudComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Engine.h"
#include "Engine/SkyLight.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "InputActionValue.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "NiagaraComponent.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	// A scratch world with the level pieces the storm talks to (sun, sky light, atmosphere, the scene) and a storm actor; destroyed by the destructor.
	// Manually changeable: nothing (the level values are the engine defaults, the storm compares against whatever they are).
	struct FStormWorld
	{
		UWorld* World = nullptr;
		APSSceneActor* Scene = nullptr;
		ADirectionalLight* Sun = nullptr;
		ASkyLight* Sky = nullptr;
		ASkyAtmosphere* Atmo = nullptr;
		APSStormActor* Storm = nullptr;

		// Creates the world and the actors (the scene is built at the defaults). Storm is spawned last, not started.
		explicit FStormWorld(const TCHAR* Name)
		{
			World = UWorld::CreateWorld(EWorldType::EditorPreview, false, Name);
			FWorldContext& Ctx = GEngine->CreateNewWorldContext(EWorldType::EditorPreview);
			Ctx.SetCurrentWorld(World);
			FActorSpawnParameters SP;
			SP.bDeferConstruction = true;
			Scene = World->SpawnActor<APSSceneActor>(APSSceneActor::StaticClass(), FTransform::Identity, SP);
			if (Scene) Scene->FinishSpawning(FTransform::Identity);
			Sun = World->SpawnActor<ADirectionalLight>();
			Sky = World->SpawnActor<ASkyLight>();
			Atmo = World->SpawnActor<ASkyAtmosphere>();
			if (Sun) Sun->GetLightComponent()->SetMobility(EComponentMobility::Movable);
			if (Sky) Sky->GetLightComponent()->SetMobility(EComponentMobility::Movable);
			Storm = World->SpawnActor<APSStormActor>();
		}
		// Destroys the world context and the world.
		~FStormWorld()
		{
			if (!World) return;
			GEngine->DestroyWorldContext(World);
			World->DestroyWorld(false);
		}
		// MPC value of this world (NaN when the collection is missing). Nothing to tune.
		float Mpc(FName Name) const
		{
			float V = NAN;
			if (Storm && Storm->WeatherCollection)
				if (UMaterialParameterCollectionInstance* I = World->GetParameterCollectionInstance(Storm->WeatherCollection)) I->GetScalarParameterValue(Name, V);
			return V;
		}
	};

	// Everything the storm may change in the level, read at one moment (exact values: "unchanged" means bit for bit).
	struct FLevelLook
	{
		float Sun = 0.f, Sky = 0.f;
		FLinearColor Luminance;
		bool bFog = false, bClouds = false, bRain = false, bSplash = false, bRainShown = false, bSplashShown = false, bBolt = false, bFlash = false;
		float FogDensity = 0.f, PostWeight = 0.f, FlashIntensity = 0.f;
		int32 BoltInstances = 0, Parts = 0;
		bool bSunCloudShadows = false;
		float SunCloudShadowOnSurface = 0.f, SunCloudShadowExtent = 0.f, CloudSampleMinCount = 0.f, CloudDistanceToSampleMax = 0.f;

		// Reads the look of the world. Nothing to tune.
		static FLevelLook Of(const FStormWorld& W)
		{
			FLevelLook L;
			L.Sun = W.Sun->GetLightComponent()->Intensity;
			L.Sky = W.Sky->GetLightComponent()->Intensity;
			L.Luminance = W.Atmo->GetComponent()->SkyLuminanceFactor;
			const APSStormActor* S = W.Storm;
			L.bFog = S->Fog->IsVisible(); L.FogDensity = S->Fog->FogDensity;
			L.bClouds = S->Clouds->IsVisible();
			L.PostWeight = S->PostFX->BlendWeight;
			L.bRain = S->Rain->IsActive(); L.bSplash = S->Splash->IsActive();
			L.bRainShown = S->Rain->IsVisible(); L.bSplashShown = S->Splash->IsVisible();
			L.bBolt = S->Bolt->IsVisible(); L.BoltInstances = S->Bolt->GetInstanceCount();
			L.bFlash = S->FlashLight->IsVisible(); L.FlashIntensity = S->FlashLight->Intensity;
			L.Parts = W.Scene ? W.Scene->LastPartCount : 0;
			const UDirectionalLightComponent* D = Cast<UDirectionalLightComponent>(W.Sun->GetLightComponent());
			L.bSunCloudShadows = D && D->bCastCloudShadows; L.SunCloudShadowOnSurface = D ? D->CloudShadowOnSurfaceStrength : 0.f; L.SunCloudShadowExtent = D ? D->CloudShadowExtent : 0.f;
			const IConsoleVariable* MinCount = IConsoleManager::Get().FindConsoleVariable(TEXT("r.VolumetricCloud.SampleMinCount"));
			const IConsoleVariable* MaxDist = IConsoleManager::Get().FindConsoleVariable(TEXT("r.VolumetricCloud.DistanceToSampleMaxCount"));
			L.CloudSampleMinCount = MinCount ? MinCount->GetFloat() : 0.f; L.CloudDistanceToSampleMax = MaxDist ? MaxDist->GetFloat() : 0.f;
			return L;
		}
		// Exact comparison, every difference named in the test log.
		void Expect(FAutomationTestBase& T, const FString& Tag, const FLevelLook& O) const
		{
			T.TestTrue(Tag + TEXT(": sun intensity"), Sun == O.Sun);
			T.TestTrue(Tag + TEXT(": sky light intensity"), Sky == O.Sky);
			T.TestTrue(Tag + TEXT(": sky luminance factor"), Luminance == O.Luminance);
			T.TestTrue(Tag + TEXT(": fog hidden / density"), bFog == O.bFog && FogDensity == O.FogDensity);
			T.TestTrue(Tag + TEXT(": clouds hidden"), bClouds == O.bClouds);
			T.TestTrue(Tag + TEXT(": post process weight"), PostWeight == O.PostWeight);
			T.TestTrue(Tag + TEXT(": rain / splash inactive"), bRain == O.bRain && bSplash == O.bSplash);
			T.TestTrue(Tag + TEXT(": rain / splash hidden"), bRainShown == O.bRainShown && bSplashShown == O.bSplashShown);
			T.TestTrue(Tag + TEXT(": no bolt"), bBolt == O.bBolt && BoltInstances == O.BoltInstances);
			T.TestTrue(Tag + TEXT(": no flash light"), bFlash == O.bFlash && FlashIntensity == O.FlashIntensity);
			T.TestTrue(Tag + TEXT(": scene parts"), Parts == O.Parts);
			T.TestTrue(Tag + TEXT(": sun cloud shadows"), bSunCloudShadows == O.bSunCloudShadows && SunCloudShadowOnSurface == O.SunCloudShadowOnSurface && SunCloudShadowExtent == O.SunCloudShadowExtent);
			T.TestTrue(Tag + TEXT(": cloud console variables"), CloudSampleMinCount == O.CloudSampleMinCount && CloudDistanceToSampleMax == O.CloudDistanceToSampleMax);
		}
	};

	// Script times of the preview steps of one kind (sum of the waits before them, first loop). Nothing to tune (the script is the preview of PSWellSanctuary).
	TArray<double> StepTimes(EPSPreviewStepKind Kind, TArray<bool>* OutOn = nullptr)
	{
		TArray<double> Out;
		double T = 0.0;
		for (const FPSPreviewStep& S : PSWell::GetSceneDef().Preview)
		{
			if (S.Kind == Kind) { Out.Add(T); if (OutOn) OutOn->Add(S.bOn); }
			if (S.Kind == EPSPreviewStepKind::Wait) T += S.Dur;
		}
		return Out;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPSStormEasingTest, "ParametricScenes.StormEasing", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The eases (pure functions). Manually changeable: the frame times below.
bool FPSStormEasingTest::RunTest(const FString& Parameters)
{
	// the web formula, written out
	const double Dt = 1.0 / 60.0;
	TestTrue(TEXT("EaseStep: one frame of 1/60 s at rate 0.6 = 0.01"), FMath::Abs(APSStormActor::EaseStep(0.0, 1.0, 0.6, Dt) - 0.01) < 1e-12);
	TestEqual(TEXT("EaseStep: a huge dt reaches the target, no overshoot"), APSStormActor::EaseStep(0.3, 1.0, 0.6, 10.0), 1.0);
	TestEqual(TEXT("EaseStep: dt 0 keeps the value"), APSStormActor::EaseStep(0.3, 1.0, 0.6, 0.0), 0.3);
	double A = 0.0, Want = 0.0;
	for (int32 I = 0; I < 120; I++) { A = APSStormActor::EaseStep(A, 1.0, PSStormConst::EaseRate, Dt); Want = Want + (1.0 - Want) * FMath::Min(1.0, Dt * 0.6); }
	TestTrue(*FString::Printf(TEXT("2 s of storm: amount %.4f = web %.4f"), A, Want), FMath::Abs(A - Want) < 1e-12);
	TestTrue(*FString::Printf(TEXT("~2 s ease: amount after 2 s = %.3f (0.6 .. 0.8)"), A), A > 0.6 && A < 0.8);

	// the wetness lags behind and dries slower than it wets
	double Amount = 0.0, Wet = 0.0;
	const double WetRate = 0.35, DryRate = 0.06;
	for (int32 I = 0; I < 120; I++) { Amount = APSStormActor::EaseStep(Amount, 1.0, 0.6, Dt); Wet = APSStormActor::WetStep(Wet, Amount, WetRate, DryRate, Dt); }
	TestTrue(*FString::Printf(TEXT("wetting: wetness %.3f < amount %.3f after 2 s"), Wet, Amount), Wet < Amount && Wet > 0.0);
	for (int32 I = 0; I < 60 * 20; I++) { Amount = APSStormActor::EaseStep(Amount, 1.0, 0.6, Dt); Wet = APSStormActor::WetStep(Wet, Amount, WetRate, DryRate, Dt); }
	const double WetAtFull = Wet;
	double TimeToHalfDry = 0.0;
	for (int32 I = 0; I < 60 * 300 && Wet > 0.5 * WetAtFull; I++) { Amount = APSStormActor::EaseStep(Amount, 0.0, 0.6, Dt); Wet = APSStormActor::WetStep(Wet, Amount, WetRate, DryRate, Dt); TimeToHalfDry += Dt; }
	double Wet2 = 0.0, Amount2 = 0.0, TimeToHalfWet = 0.0;
	for (int32 I = 0; I < 60 * 300 && Wet2 < 0.5 * WetAtFull; I++) { Amount2 = APSStormActor::EaseStep(Amount2, 1.0, 0.6, Dt); Wet2 = APSStormActor::WetStep(Wet2, Amount2, WetRate, DryRate, Dt); TimeToHalfWet += Dt; }
	TestTrue(*FString::Printf(TEXT("drying (%.1f s to half) is slower than wetting (%.1f s to half)"), TimeToHalfDry, TimeToHalfWet), TimeToHalfDry > 2.0 * TimeToHalfWet);
	TestTrue(TEXT("wetness never above the amount it follows (no overshoot)"), WetAtFull <= 1.0 + 1e-12);

	// flash timeline of the web strike(): on, off, on, fade, 0
	TestEqual(TEXT("flash at 0.0"), APSStormActor::FlashAt(0.0), 1.0);
	TestEqual(TEXT("flash at 0.1 (the gap)"), APSStormActor::FlashAt(0.1), 0.0);
	TestEqual(TEXT("flash at 0.3"), APSStormActor::FlashAt(0.3), 1.0);
	TestTrue(TEXT("flash fades at 0.6"), FMath::Abs(APSStormActor::FlashAt(0.6) - 0.5) < 1e-12);
	TestEqual(TEXT("flash off at 0.8"), APSStormActor::FlashAt(0.8), 0.0);
	AddInfo(FString::Printf(TEXT("StormEasing: amount after 2 s %.3f, wetness half-time wet %.1f s / dry %.1f s"), A, TimeToHalfWet, TimeToHalfDry));
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPSStormWorldTest, "ParametricScenes.StormWorld", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The storm actor in a scratch world (see the file header). Manually changeable: the frame time and the durations below.
bool FPSStormWorldTest::RunTest(const FString& Parameters)
{
	// ---- bolt geometry over many layouts (pure)
	{
		int32 Bad = 0, Bolts = 0;
		FRandomStream Rng(12345);
		for (int32 I = 0; I < 400; I++)
		{
			const double H = 36.0 + (I % 29), D = 90.0 + 2.0 * (I % 46), W = 12.0 + (I % 25);
			const FPSStormLayout L = FPSStormLayout::From(H, D, W);
			TArray<FPSBoltSegment> Segs;
			const FVector Foot = APSStormActor::MakeBolt(Rng, L, Segs);
			Bolts++;
			const double R = FMath::Sqrt(Foot.X * Foot.X + Foot.Z * Foot.Z);
			const bool bCourt = FMath::Abs(Foot.Y - PSStormConst::CourtFloorY) < 1e-9, bForest = FMath::Abs(Foot.Y - L.Ht) < 1e-9;
			const bool bOk = Segs.Num() >= PSStormConst::BoltSegments + 3 && R >= L.WellR + 6.0 - 1e-6 && (bCourt || bForest) && (bForest == (R > L.R + 5.0))
				&& FMath::Abs(Segs[0].A.Y - (L.CloudBaseY + 1.0)) < 1e-9 && !Segs.ContainsByPredicate([&](const FPSBoltSegment& S) { return S.A.ContainsNaN() || S.B.ContainsNaN() || (S.bBranch && S.B.Y < Foot.Y + 2.0 - 1e-9); });
			if (!bOk && ++Bad <= 5) AddError(FString::Printf(TEXT("bolt %d (H %.0f D %.0f W %.0f): foot (%.1f, %.1f, %.1f) r %.1f, %d segments"), I, H, D, W, Foot.X, Foot.Y, Foot.Z, R, Segs.Num()));
		}
		AddInfo(FString::Printf(TEXT("StormWorld: %d bolts checked, %d bad"), Bolts, Bad));
	}

	FStormWorld W(TEXT("PSStormTestWorld"));
	if (!TestNotNull(TEXT("world"), W.World) || !TestNotNull(TEXT("scene"), W.Scene) || !TestNotNull(TEXT("storm"), W.Storm) || !TestNotNull(TEXT("sun"), W.Sun)
		|| !TestNotNull(TEXT("sky"), W.Sky) || !TestNotNull(TEXT("atmosphere"), W.Atmo)) return false;
	APSStormActor* S = W.Storm;
	S->bAutoStrikes = false;
	S->Reseed(7);

	// ---- clear weather at the start: the level as it was
	FLevelLook Before;
	Before.Sun = W.Sun->GetLightComponent()->Intensity; Before.Sky = W.Sky->GetLightComponent()->Intensity; Before.Luminance = W.Atmo->GetComponent()->SkyLuminanceFactor;
	Before.Parts = W.Scene->LastPartCount;
	{
		// the sun cloud shadows and the cloud console variables as the level / engine had them (the storm must give them back)
		const FLevelLook Raw = FLevelLook::Of(W);
		Before.bSunCloudShadows = Raw.bSunCloudShadows; Before.SunCloudShadowOnSurface = Raw.SunCloudShadowOnSurface; Before.SunCloudShadowExtent = Raw.SunCloudShadowExtent;
		Before.CloudSampleMinCount = Raw.CloudSampleMinCount; Before.CloudDistanceToSampleMax = Raw.CloudDistanceToSampleMax;
	}
	S->Start();
	TestTrue(TEXT("linked to the scene / sun / sky / atmosphere"), S->Scene == W.Scene && S->Sun == W.Sun && S->SkyLight == W.Sky && S->Atmosphere == W.Atmo);
	TestTrue(TEXT("assets resolved (MPC, rain, splash, clouds, bolt)"), S->WeatherCollection && S->RainSystem && S->SplashSystem && S->CloudMaterial && S->BoltMaterial && S->BoltMesh);
	const FLevelLook Start = FLevelLook::Of(W);
	Before.Expect(*this, TEXT("start (storm 0)"), Start);
	TestTrue(TEXT("start: clear"), S->IsClear());
	TestEqual(TEXT("start: MPC StormAmount 0"), W.Mpc(APSStormActor::PStormAmount), 0.f);
	TestEqual(TEXT("start: MPC Wetness 0"), W.Mpc(APSStormActor::PWetness), 0.f);
	for (int32 I = 0; I < 30; I++) S->Update(1.0 / 30.0); // clear frames change nothing
	Before.Expect(*this, TEXT("1 s of clear frames"), FLevelLook::Of(W));
	TestFalse(TEXT("strike needs the storm (bStrikeNeedsStorm)"), S->Strike());
	TestEqual(TEXT("no bolt in clear weather"), S->Bolt->GetInstanceCount(), 0);

	// ---- storm on: amount eases up, the wetness MPC follows the actor, the level darkens
	S->SetStorm(true);
	const double Dt = 1.0 / 30.0;
	for (int32 I = 0; I < 60; I++) S->Update(Dt);
	TestTrue(*FString::Printf(TEXT("2 s: amount %.3f in 0.6 .. 0.8"), S->GetStormAmount()), S->GetStormAmount() > 0.6 && S->GetStormAmount() < 0.8);
	TestTrue(TEXT("2 s: wetness behind the amount"), S->GetWetness() > 0.0 && S->GetWetness() < S->GetStormAmount());
	TestEqual(TEXT("MPC StormAmount = actor"), W.Mpc(APSStormActor::PStormAmount), static_cast<float>(S->GetStormAmount()));
	TestEqual(TEXT("MPC Wetness = actor"), W.Mpc(APSStormActor::PWetness), static_cast<float>(S->GetWetness()));
	for (int32 I = 0; I < 30 * 30; I++) S->Update(Dt);
	TestEqual(TEXT("30 s: full storm"), S->GetStormAmount(), 1.0);
	TestTrue(TEXT("30 s: wet"), S->GetWetness() > 0.99);
	TestEqual(TEXT("MPC Wetness follows (full)"), W.Mpc(APSStormActor::PWetness), static_cast<float>(S->GetWetness()));
	TestTrue(TEXT("full storm: sun dimmed to SunScale"), FMath::IsNearlyEqual(W.Sun->GetLightComponent()->Intensity, Before.Sun * static_cast<float>(S->SunScale), 1e-4f));
	TestTrue(TEXT("full storm: sky light dimmed"), W.Sky->GetLightComponent()->Intensity < Before.Sky);
	TestTrue(TEXT("full storm: fog and clouds shown, post process weight 1"), S->Fog->IsVisible() && S->Fog->FogDensity > 0.f && S->Clouds->IsVisible() && S->PostFX->BlendWeight == 1.f);
	// Niagara may refuse to activate in a -nullrhi scratch world, so the test checks the request (visible = switched on by the actor); the packaged game log shows IsActive (ps.Storm status: rain=1).
	TestTrue(TEXT("full storm: rain and splashes switched on"), S->Rain->IsVisible() && S->Splash->IsVisible());
	const float CloudBase = W.Mpc(APSStormActor::PCloudBase);
	TestTrue(*FString::Printf(TEXT("MPC CloudBase %.0f cm = (H + 78) x 28"), CloudBase), FMath::IsNearlyEqual(CloudBase, static_cast<float>((W.Scene->H + PSStormConst::CloudLift) * 28.0), 0.01f));

	// ---- strike: bolt + flash, cleaned up after the flash
	TestTrue(TEXT("strike works in the storm"), S->Strike());
	TestTrue(TEXT("strike: bolt instances (core + glow per segment)"), S->Bolt->GetInstanceCount() >= 2 * (PSStormConst::BoltSegments + 3) && S->Bolt->IsVisible());
	TestTrue(TEXT("strike: flash light on"), S->FlashLight->IsVisible() && S->FlashLight->Intensity > 0.f && S->GetFlash() == 1.0);
	TestEqual(TEXT("strike: MPC Flash 1"), W.Mpc(APSStormActor::PFlash), 1.f);
	S->Update(0.1);
	TestEqual(TEXT("flash gap at 0.1 s"), S->GetFlash(), 0.0);
	for (int32 I = 0; I < 10; I++) S->Update(0.1);
	TestFalse(TEXT("bolt gone after its lifetime"), S->IsBoltActive());
	TestTrue(TEXT("bolt instances cleaned up, flash light dark"), S->Bolt->GetInstanceCount() == 0 && !S->Bolt->IsVisible() && !S->FlashLight->IsVisible() && S->FlashLight->Intensity == 0.f);
	TestEqual(TEXT("MPC Flash back to 0"), W.Mpc(APSStormActor::PFlash), 0.f);
	TestTrue(TEXT("two strikes in a row: the second replaces the first"), S->Strike() && S->Strike() && S->GetStrikeCount() == 3);
	const int32 Instances = S->Bolt->GetInstanceCount();
	TestTrue(TEXT("replaced bolt has one set of instances"), Instances >= 2 * (PSStormConst::BoltSegments + 3) && Instances <= 2 * (PSStormConst::BoltSegments + 2 * 4)); // main path + at most 2 branches of 4, core + glow each
	for (int32 I = 0; I < 10; I++) S->Update(0.1);

	// ---- automatic strikes every 6..12 s
	{
		S->bAutoStrikes = true;
		S->SetStorm(false); S->SetStorm(true); // restarts the strike timer
		TArray<double> Times;
		int32 Last = S->GetStrikeCount();
		double T = 0.0;
		for (int32 I = 0; I < 30 * 120; I++)
		{
			S->Update(Dt); T += Dt;
			if (S->GetStrikeCount() != Last) { Last = S->GetStrikeCount(); Times.Add(T); }
		}
		bool bGaps = Times.Num() > 0 && Times[0] >= PSStormConst::StrikeEveryMin - Dt && Times[0] <= PSStormConst::StrikeEveryMax + Dt;
		for (int32 I = 1; I < Times.Num(); I++) bGaps &= (Times[I] - Times[I - 1]) >= PSStormConst::StrikeEveryMin - Dt && (Times[I] - Times[I - 1]) <= PSStormConst::StrikeEveryMax + Dt;
		TestTrue(*FString::Printf(TEXT("120 s of storm: %d automatic strikes, every gap 6..12 s"), Times.Num()), bGaps && Times.Num() >= 9 && Times.Num() <= 20);
		S->bAutoStrikes = false;
	}

	// ---- storm off: the amount eases to 0, the stones dry slowly, then the level is exactly as before
	S->SetStorm(false);
	double T = 0.0, TAmountZero = -1.0;
	while (!S->IsClear() && T < 400.0)
	{
		S->Update(Dt); T += Dt;
		if (TAmountZero < 0.0 && S->GetStormAmount() == 0.0)
		{
			TAmountZero = T;
			// sky clear, stones still wet: every level value is already the clear one, only the wetness (MPC) is left
			TestTrue(*FString::Printf(TEXT("sky clear at %.1f s while still wet (wetness %.3f)"), T, S->GetWetness()), S->GetWetness() > 0.0 && !S->IsClear());
			Before.Expect(*this, TEXT("sky clear, still wet"), FLevelLook::Of(W));
			TestEqual(TEXT("sky clear, still wet: MPC StormAmount 0"), W.Mpc(APSStormActor::PStormAmount), 0.f);
			TestTrue(TEXT("sky clear, still wet: MPC Wetness > 0"), W.Mpc(APSStormActor::PWetness) > 0.f);
		}
	}
	TestTrue(*FString::Printf(TEXT("off: the sky clears first (%.1f s), the stones dry later (%.1f s)"), TAmountZero, T), TAmountZero > 0.0 && T > TAmountZero + 10.0);
	TestTrue(TEXT("off: clear again"), S->IsClear());
	Before.Expect(*this, TEXT("after the storm"), FLevelLook::Of(W));
	TestEqual(TEXT("after: MPC StormAmount 0"), W.Mpc(APSStormActor::PStormAmount), 0.f);
	TestEqual(TEXT("after: MPC Wetness 0"), W.Mpc(APSStormActor::PWetness), 0.f);
	TestEqual(TEXT("after: MPC Flash 0"), W.Mpc(APSStormActor::PFlash), 0.f);
	TestTrue(TEXT("after: idle (nothing to tick)"), S->IsIdle());

	// ---- the game path: BeginPlay (Start; the tick sleeps while clear and dry), SetStorm / Strike wake it, EndPlay puts the clear sky and MPC 0 back at once
	S->DispatchBeginPlay();
	TestTrue(TEXT("BeginPlay: begun play"), S->HasActorBegunPlay());
	TestFalse(TEXT("BeginPlay in clear dry weather: tick off"), S->IsActorTickEnabled());
	S->SetStorm(true);
	TestTrue(TEXT("SetStorm wakes the tick"), S->IsActorTickEnabled());
	for (int32 I = 0; I < 30 * 5; I++) S->Update(Dt);
	TestTrue(TEXT("storm again before EndPlay"), !S->IsClear() && S->GetStormAmount() > 0.5 && S->GetWetness() > 0.0);
	S->EndPlay(EEndPlayReason::Destroyed); // what RouteEndPlay calls in a game world (the scratch world has no initialised actors)
	TestFalse(TEXT("EndPlay: play ended"), S->HasActorBegunPlay());
	TestTrue(TEXT("EndPlay: clear at once"), S->IsClear());
	Before.Expect(*this, TEXT("after EndPlay"), FLevelLook::Of(W));
	TestEqual(TEXT("after EndPlay: MPC StormAmount 0"), W.Mpc(APSStormActor::PStormAmount), 0.f);
	TestEqual(TEXT("after EndPlay: MPC Wetness 0"), W.Mpc(APSStormActor::PWetness), 0.f);
	TestEqual(TEXT("after EndPlay: MPC Flash 0"), W.Mpc(APSStormActor::PFlash), 0.f);
	AddInfo(FString::Printf(TEXT("StormWorld: sky clear after %.1f s, dry after %.1f s, %d strikes in total"), TAmountZero, T, S->GetStrikeCount()));
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPSStormPreviewTest, "ParametricScenes.StormPreview", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The preview drives the storm (see the file header). Manually changeable: the frame time below (0.5 s: every wait of the script is a multiple of it).
bool FPSStormPreviewTest::RunTest(const FString& Parameters)
{
	TArray<bool> ToggleOn;
	const TArray<double> Toggles = StepTimes(EPSPreviewStepKind::Toggle, &ToggleOn);
	const TArray<double> Strikes = StepTimes(EPSPreviewStepKind::Strike);
	if (!TestTrue(TEXT("the script switches the storm on and off and strikes"), Toggles.Num() == 2 && ToggleOn.Num() == 2 && ToggleOn[0] && !ToggleOn[1] && Strikes.Num() > 0)) return false;

	FStormWorld W(TEXT("PSStormPreviewWorld"));
	if (!TestNotNull(TEXT("scene"), W.Scene) || !TestNotNull(TEXT("storm"), W.Storm)) return false;
	FActorSpawnParameters CamSP; CamSP.Name = TEXT("PS_Camera");
	ACineCameraActor* Cam = W.World->SpawnActor<ACineCameraActor>(FVector::ZeroVector, FRotator::ZeroRotator, CamSP);
	APSViewController* Ctrl = W.World->SpawnActor<APSViewController>();
	if (!TestNotNull(TEXT("camera"), Cam) || !TestNotNull(TEXT("controller"), Ctrl)) return false;
	APSStormActor* S = W.Storm;
	S->bAutoStrikes = false; // only the script strikes
	S->Start();
	Ctrl->Scene = W.Scene;
	Ctrl->Start();
	TestTrue(TEXT("the controller found the storm actor"), Ctrl->Storm == S);

	// ---- one loop from clear weather: toggle on, the strikes, toggle off, at the script times; the exit restores "off"
	const double Dt = 0.5;
	const auto Run = [&](double Until) { while (Ctrl->GetPreviewPlayer().Now < Until - 1e-9) { Ctrl->Update(Dt); S->Update(Dt); } };
	Ctrl->StartPreview();
	Run(Toggles[0] - Dt);
	TestFalse(TEXT("before the toggle step: no storm"), S->bStormOn);
	Run(Toggles[0] + Dt);
	TestTrue(TEXT("toggle step: storm on"), S->bStormOn);
	int32 Struck = 0;
	for (const double St : Strikes)
	{
		Run(St + Dt);
		Struck++;
		TestEqual(*FString::Printf(TEXT("strike step at %.1f s struck"), St), S->GetStrikeCount(), Struck);
	}
	Run(Toggles[1] + Dt);
	TestFalse(TEXT("second toggle step: storm off"), S->bStormOn);
	Ctrl->StopPreview();
	TestFalse(TEXT("exit: storm back to off (as before the preview)"), S->bStormOn);

	// ---- the exit in the middle of the storm restores "off"; a storm that was on before the preview is on again after it
	Ctrl->StartPreview();
	Run(Toggles[0] + Dt);
	TestTrue(TEXT("second run: storm on by the script"), S->bStormOn);
	Ctrl->StopPreview();
	TestFalse(TEXT("exit in the storm: back to off"), S->bStormOn);
	S->SetStorm(true);
	Ctrl->StartPreview();
	Run(Toggles[1] + Dt);
	TestFalse(TEXT("third run: the script switched it off"), S->bStormOn);
	Ctrl->StopPreview();
	TestTrue(TEXT("exit: the storm that was on before the preview is on again"), S->bStormOn);

	// ---- keys N / L (handlers called directly) and the panel weather row
	const FInputActionValue None;
	const int32 Before = S->GetStrikeCount();
	Ctrl->OnStrike(None);
	TestEqual(TEXT("key L: one strike"), S->GetStrikeCount(), Before + 1);
	Ctrl->OnStorm(None);
	TestFalse(TEXT("key N: storm off"), S->bStormOn);
	TestFalse(TEXT("key L with the storm off: no strike"), (Ctrl->OnStrike(None), S->GetStrikeCount() != Before + 1));
	UPSPanelWidget* Panel = CreateWidget<UPSPanelWidget>(W.World, UPSPanelWidget::StaticClass());
	if (TestNotNull(TEXT("panel"), Panel))
	{
		Panel->BuildUI();
		Panel->SetLinks(W.Scene, Ctrl);
		TestEqual(TEXT("panel: two weather buttons"), Panel->GetWeatherButtons().Num(), 2);
		TestTrue(TEXT("panel: the storm actor is linked through the controller"), Panel->Storm == S);
		Panel->PressWeather(EPSWeatherButton::Storm);
		TestTrue(TEXT("panel Storm button: storm on"), S->bStormOn);
		TestEqual(TEXT("panel Storm button text"), Panel->GetStormButtonText(), FString(TEXT("Storm: on")));
		TestTrue(TEXT("panel Lightning enabled in the storm"), Panel->GetWeatherButtons()[1]->GetIsEnabled());
		const int32 C = S->GetStrikeCount();
		Panel->PressWeather(EPSWeatherButton::Lightning);
		TestEqual(TEXT("panel Lightning button: one strike"), S->GetStrikeCount(), C + 1);
		Panel->PressWeather(EPSWeatherButton::Storm);
		TestFalse(TEXT("panel Storm button again: storm off"), S->bStormOn);
		TestEqual(TEXT("panel Storm button text off"), Panel->GetStormButtonText(), FString(TEXT("Storm: off")));
		TestFalse(TEXT("panel Lightning disabled without the storm"), Panel->GetWeatherButtons()[1]->GetIsEnabled());
		// a storm actor that appears after the panel (spawned late): the next refresh links it and enables the Storm button
		Panel->Storm = nullptr;
		Panel->RefreshStats();
		TestTrue(TEXT("panel: late storm actor linked by the refresh"), Panel->Storm == S && Panel->GetWeatherButtons()[0]->GetIsEnabled());
	}
	AddInfo(FString::Printf(TEXT("StormPreview: toggles at %.1f / %.1f s, %d strike steps"), Toggles[0], Toggles[1], Strikes.Num()));
	return !HasAnyErrors();
}

#endif // WITH_DEV_AUTOMATION_TESTS
