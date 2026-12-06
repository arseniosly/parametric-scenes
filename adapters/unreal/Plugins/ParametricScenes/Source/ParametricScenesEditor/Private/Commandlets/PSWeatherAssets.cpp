// Weather assets of the thunderstorm (task T13), see PSWeatherAssets.h. Every number that changes the look is in the "tunable values" block below:
// change it and run adapters/unreal/scripts/make_assets.ps1 again (this file is part of the asset stamp, so the assets are regenerated).
// Only built-in engine content is used: the volume noise /Engine/EngineSky/VolumetricClouds/VT_PerlinWorley_Balanced and the Niagara template
// /Niagara/DefaultAssets/Templates/Systems/MinimalLightweight. The lightweight (stateless) emitter classes are internal to the Niagara module, so the
// emitter is configured through the reflection system (property names of UNiagaraStatelessEmitter and its modules, UE 5.8).
#include "Commandlets/PSWeatherAssets.h"

#include "Weather/PSStorm.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Curves/RichCurve.h"
#include "Engine/Texture.h"
#include "Factories/MaterialFactoryNew.h"
#include "MaterialEditingLibrary.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionAbs.h"
#include "Materials/MaterialExpressionAdd.h"
#include "Materials/MaterialExpressionCameraVectorWS.h"
#include "Materials/MaterialExpressionCollectionParameter.h"
#include "Materials/MaterialExpressionComponentMask.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Materials/MaterialExpressionDivide.h"
#include "Materials/MaterialExpressionDotProduct.h"
#include "Materials/MaterialExpressionLength.h"
#include "Materials/MaterialExpressionLinearInterpolate.h"
#include "Materials/MaterialExpressionMultiply.h"
#include "Materials/MaterialExpressionNoise.h"
#include "Materials/MaterialExpressionOneMinus.h"
#include "Materials/MaterialExpressionParticleColor.h"
#include "Materials/MaterialExpressionPerInstanceCustomData.h"
#include "Materials/MaterialExpressionPixelNormalWS.h"
#include "Materials/MaterialExpressionPower.h"
#include "Materials/MaterialExpressionSaturate.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionSubtract.h"
#include "Materials/MaterialExpressionTextureCoordinate.h"
#include "Materials/MaterialExpressionTextureSample.h"
#include "Materials/MaterialExpressionTime.h"
#include "Materials/MaterialExpressionUtils.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialExpressionVertexNormalWS.h"
#include "Materials/MaterialExpressionWorldPosition.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialParameterCollection.h"
#include "Misc/PackageName.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraSpriteRendererProperties.h"
#include "NiagaraSystem.h"
#include "Stateless/NiagaraStatelessDistribution.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/UnrealType.h"

DEFINE_LOG_CATEGORY_STATIC(LogPSWeatherAssets, Log, All);

namespace
{
	// ===================================================== tunable values (change here, run make_assets.ps1 again)

	const TCHAR* const kMaterialDir = TEXT("/ParametricScenes/Materials");
	const TCHAR* const kFxDir = TEXT("/ParametricScenes/FX");
	// Studs -> cm (the same K as PSConvert).
	constexpr double kK = 28.0;

	// ---- wet surfaces (M_PS_Base): defaults of the material parameters; the MI_PS_* instances override them through kWetLooks
	constexpr float kWetDarken = 0.62f;         // albedo multiplier when fully wet (1 = no darkening)
	constexpr float kWetRoughness = 0.32f;      // roughness when fully wet
	constexpr float kPuddleCoverage = 0.55f;    // share of the noise that becomes puddles at full wetness (0..1)
	constexpr float kPuddleDarken = 0.82f;      // extra albedo multiplier inside a puddle
	constexpr float kPuddleRoughness = 0.06f;   // roughness inside a puddle (a mirror-like water film)
	constexpr float kPuddleSharpness = 9.0f;    // edge sharpness of the puddles (bigger = harder edges)
	constexpr float kPuddleNoiseCm = 1.0f / 330.0f; // noise frequency, 1 / cm (one blob ~ 12 studs)
	constexpr float kUpFacingFrom = 0.78f;      // world normal Z where puddles start (1 = only exactly flat tops)
	constexpr float kWetFadeCm = 560.0f;        // wet area ends this soft outside the cloud disc (cm)
	constexpr float kWetAreaScale = 1.1f;       // wet area radius = cloud radius x this

	// Per material wet look: albedo darkening, wet roughness, puddle amount (0 = none). Metal darkens little, the floors get puddles.
	struct FWetLook { const TCHAR* Name; float Darken; float Roughness; float Puddles; };
	constexpr FWetLook kWetLooks[] =
	{
		{ TEXT("Stone"),   0.60f, 0.30f, 1.00f },
		{ TEXT("Wood"),    0.62f, 0.38f, 0.40f },
		{ TEXT("Grass"),   0.72f, 0.55f, 0.35f },
		{ TEXT("Leafy"),   0.75f, 0.50f, 0.00f },
		{ TEXT("Ground"),  0.55f, 0.35f, 1.00f },
		{ TEXT("Metal"),   0.92f, 0.22f, 0.00f },
		{ TEXT("Fabric"),  0.60f, 0.70f, 0.00f },
		{ TEXT("Plastic"), 0.85f, 0.25f, 0.30f },
	};

	// ---- storm clouds (M_PS_StormClouds): an overcast deck to the horizon (no disc), billows of the engine volume noise. Colours of the Roblox kit (WX cloudTop /
	// cloudMid / cloudBase). Every value marked (param) is also a material parameter (override it in a material instance without regenerating).
	const FColor kCloudTop(186, 194, 205);      // albedo of the lit tops (sRGB, kit cloudTop)
	const FColor kCloudMid(122, 132, 148);      // albedo of the bottom (sRGB, kit cloudMid); the underside gets darker by self-shadowing
	const FColor kCloudBase(72, 80, 94);        // ambient tint of the underside (sRGB, kit cloudBase): emissive CloudAmbient x this, so the base never goes black
	constexpr float kCloudExtinction = 0.15f;   // (param CloudExtinction) extinction at density 1, 1 / m: 0.15 x ~17 m of deck = optical depth ~2.5 (bigger = denser, darker)
	constexpr float kCloudAmbient = 0.35f;      // (param CloudAmbient) strength of the underside tint (emissive; 0 = only the sun / sky light)
	constexpr float kCloudShapeCm = 1.0f / 4500.0f; // frequency of the billows, 1 / cm (one billow ~ 45 m ~ 160 studs: readable cumulonimbus lumps over the courtyard)
	constexpr float kCloudDetailCm = 1.0f / 1300.0f; // frequency of the eroding detail, 1 / cm
	constexpr float kCloudErosion = 0.55f;      // (param CloudErosion) how much the detail eats the thin edges (0 = smooth blobs)
	constexpr float kCloudCoverageMin = 0.30f;  // coverage at a light storm (StormAmount -> 0)
	constexpr float kCloudCoverageMax = 0.80f;  // coverage at the full storm (1 = closed deck; less = more gaps between the billows)
	constexpr float kCloudDriftCmPerS = 90.0f;  // wind drift of the noise, cm/s
	constexpr float kCloudBottomRound = 3.0f;   // height profile saturate(h x this) x saturate((1 - h) x kCloudTopRound): rounded bottoms of the billows
	constexpr float kCloudTopRound = 1.4f;      // ... and softer, taller tops
	constexpr float kCloudFadeStartCm = 70000.0f; // (param CloudFadeStart) the deck starts to thin out this far from the scene (cm, 700 m) ...
	constexpr float kCloudFadeEndCm = 200000.0f;  // (param CloudFadeEnd) ... and is gone here (2 km): no visible edge, the darkened sky and fog take over
	constexpr float kCloudNearCm = 500.0f;      // no cloud closer than this to the camera (cm) ...
	constexpr float kCloudNearFadeCm = 1200.0f; // ... fading in over this: a camera inside the layer (overview) still sees the scene
	constexpr float kCloudAboveFadeCm = 1400.0f; // a camera above the cloud tops sees the deck fade out over this height (the top view looks down on the scene)
	const FLinearColor kCloudFlashColor(0.75f, 0.82f, 1.0f); // emissive colour of the lit cloud during a flash
	constexpr float kCloudFlashGlow = 1.5f;     // (param FlashGlow) the whole deck lights up during a flash ...
	constexpr float kCloudFlashLocal = 40.0f;   // (param FlashLocal) ... and much more around the bolt (MPC FlashPos) ...
	constexpr float kCloudFlashRadiusCm = 2200.0f; // ... within about this radius (cm): glow x 1 / (1 + (d / r)^2)

	// ---- rain (M_PS_Rain + NS_PS_Rain). Spawn disc radius = PSStormConst::RainDesignRadius (shared with the actor, which scales the component to the cloud disc).
	constexpr double kRainBandStuds = 3.0;      // height of the spawn band inside the cloud
	constexpr double kRainSpeedStuds = PSStormConst::DropSpeed; // fall speed, studs/s (the web demo: 130)
	constexpr float kRainLifeMin = 1.15f, kRainLifeMax = 1.25f; // seconds: covers the highest cloud base (H 64 + 78 + 9) down to the courtyard floor
	constexpr float kRainRate = 4200.0f;        // drops per second at the full storm (fewer are shown by the material while StormAmount < 1)
	constexpr float kRainWidthCm = 6.0f, kRainLengthCm = 95.0f; // streak sprite size
	constexpr float kRainOpacity = 0.32f;       // streak opacity in the middle
	const FLinearColor kRainColor(0.55f, 0.6f, 0.68f); // streak colour (unlit, linear)
	constexpr float kRainFlashBoost = 3.0f;     // streaks x (1 + Flash x this) during a lightning flash

	// ---- splashes (M_PS_Splash + NS_PS_Splash). Spawn ring radius = PSStormConst::SplashDesignRadius (shared with the actor, which scales to the courtyard radius).
	// The splash sprites lie flat on the floor (facing world up), so they never cut into it.
	constexpr float kSplashRate = 950.0f;       // splashes per second at the full storm
	constexpr float kSplashLifeMin = 0.22f, kSplashLifeMax = 0.34f; // seconds
	constexpr float kSplashSizeCm = 34.0f;      // sprite size at the end of its life (it grows from kSplashStartScale)
	constexpr float kSplashStartScale = 0.35f;
	constexpr float kSplashOpacity = 0.55f;
	const FLinearColor kSplashColor(0.7f, 0.75f, 0.82f);
	constexpr float kSplashRingRadius = 0.58f, kSplashRingWidth = 5.0f; // ring in the sprite (0..1 = centre..edge), 1 / width
	constexpr float kSplashEdgeCm = 28.0f;      // splashes end this far inside the courtyard wall (cm)

	// ---- bolt (M_PS_Bolt): the actor writes BoltColor / BoltIntensity on its dynamic instance
	constexpr float kBoltEdgePower = 1.6f;      // soft cylinder edge: emissive x pow(facing, this)

	// Engine content used (built-in, no Fab / Marketplace).
	const TCHAR* const kCloudNoisePath = TEXT("/Engine/EngineSky/VolumetricClouds/VT_PerlinWorley_Balanced.VT_PerlinWorley_Balanced");
	const TCHAR* const kNiagaraTemplatePath = TEXT("/Niagara/DefaultAssets/Templates/Systems/MinimalLightweight.MinimalLightweight");

	// ===================================================== asset helpers (the same rules as the commandlet: find or create, save to .uasset)

	// Saves the package of an asset. Returns false and logs on failure. Nothing to tune.
	bool SaveAsset(UObject* Asset)
	{
		UPackage* Pkg = Asset->GetOutermost();
		const FString File = FPackageName::LongPackageNameToFilename(Pkg->GetName(), FPackageName::GetAssetPackageExtension());
		FSavePackageArgs Args;
		Args.TopLevelFlags = RF_Public | RF_Standalone;
		Args.SaveFlags = SAVE_NoError;
		Pkg->FullyLoad();
		if (!UPackage::SavePackage(Pkg, Asset, *File, Args)) { UE_LOG(LogPSWeatherAssets, Error, TEXT("Failed to save %s"), *File); return false; }
		return true;
	}

	// Loads Dir/Name or creates it with Create (bCreated tells which). Nothing to tune.
	template <class T>
	T* FindOrCreate(const FString& Dir, const FString& Name, bool& bCreated, TFunctionRef<T*(UPackage*, FName, EObjectFlags)> Create)
	{
		const FString PackageName = Dir / Name;
		T* Existing = LoadObject<T>(nullptr, *(PackageName + TEXT(".") + Name), nullptr, LOAD_Quiet | LOAD_NoWarn);
		bCreated = (Existing == nullptr);
		if (Existing) return Existing;
		UPackage* Pkg = CreatePackage(*PackageName);
		T* NewAsset = Create(Pkg, FName(*Name), RF_Public | RF_Standalone | RF_Transactional);
		if (NewAsset) FAssetRegistryModule::AssetCreated(NewAsset);
		return NewAsset;
	}

	// sRGB colour -> linear (material constants are linear).
	FLinearColor Lin(const FColor& C) { return FLinearColor::FromSRGBColor(C); }

	// ===================================================== material graph builder

	// An input of a math node: an expression output or a constant. Nothing to tune.
	struct FIn
	{
		UMaterialExpression* E = nullptr;
		int32 Out = 0;
		float C = 0.f;
		FIn(UMaterialExpression* InE, int32 InOut = 0) : E(InE), Out(InOut) {}
		FIn(float InC) : C(InC) {}
		FIn(double InC) : C(static_cast<float>(InC)) {}
	};

	// Small builder of material graphs: every call adds one expression (positions only matter for the editor layout, LayoutMaterialExpressions tidies them).
	class FGraph
	{
	public:
		UMaterial* M;
		UMaterialParameterCollection* MPC;
		explicit FGraph(UMaterial* InM, UMaterialParameterCollection* InMPC) : M(InM), MPC(InMPC) {}

		// Creates an expression of class T. Nothing to tune.
		template <class T> T* Node() { Y += 60; return Cast<T>(UMaterialEditingLibrary::CreateMaterialExpression(M, T::StaticClass(), -1200, Y)); }

		// Binary math node of class T (Add / Subtract / Multiply / Divide / Max): each side an expression or a constant (ConstA / ConstB).
		template <class T> UMaterialExpression* Bin(const FIn& A, const FIn& B)
		{
			T* N = Node<T>();
			if (A.E) N->A.Connect(A.Out, A.E); else N->ConstA = A.C;
			if (B.E) N->B.Connect(B.Out, B.E); else N->ConstB = B.C;
			return N;
		}
		UMaterialExpression* Add(const FIn& A, const FIn& B) { return Bin<UMaterialExpressionAdd>(A, B); }
		UMaterialExpression* Sub(const FIn& A, const FIn& B) { return Bin<UMaterialExpressionSubtract>(A, B); }
		UMaterialExpression* Mul(const FIn& A, const FIn& B) { return Bin<UMaterialExpressionMultiply>(A, B); }
		UMaterialExpression* Div(const FIn& A, const FIn& B) { return Bin<UMaterialExpressionDivide>(A, B); }

		// Lerp(A, B, Alpha) with constants allowed on every side.
		UMaterialExpression* Lerp(const FIn& A, const FIn& B, const FIn& Alpha)
		{
			UMaterialExpressionLinearInterpolate* N = Node<UMaterialExpressionLinearInterpolate>();
			if (A.E) N->A.Connect(A.Out, A.E); else N->ConstA = A.C;
			if (B.E) N->B.Connect(B.Out, B.E); else N->ConstB = B.C;
			if (Alpha.E) N->Alpha.Connect(Alpha.Out, Alpha.E); else N->ConstAlpha = Alpha.C;
			return N;
		}

		// One-input nodes: saturate, abs, 1 - x, length.
		template <class T> UMaterialExpression* Un(const FIn& X) { T* N = Node<T>(); N->Input.Connect(X.Out, X.E); return N; }
		UMaterialExpression* Sat(const FIn& X) { return Un<UMaterialExpressionSaturate>(X); }
		UMaterialExpression* Abs(const FIn& X) { return Un<UMaterialExpressionAbs>(X); }
		UMaterialExpression* OneMinus(const FIn& X) { return Un<UMaterialExpressionOneMinus>(X); }
		UMaterialExpression* Length(const FIn& X) { return Un<UMaterialExpressionLength>(X); }

		// pow(Base, Exponent) with a constant exponent.
		UMaterialExpression* Pow(const FIn& Base, float Exponent)
		{
			UMaterialExpressionPower* N = Node<UMaterialExpressionPower>();
			N->Base.Connect(Base.Out, Base.E);
			N->ConstExponent = Exponent;
			return N;
		}

		// dot(A, B).
		UMaterialExpression* Dot(const FIn& A, const FIn& B)
		{
			UMaterialExpressionDotProduct* N = Node<UMaterialExpressionDotProduct>();
			N->A.Connect(A.Out, A.E); N->B.Connect(B.Out, B.E);
			return N;
		}

		// Component mask, e.g. Mask(X, "rg").
		UMaterialExpression* Mask(const FIn& X, const TCHAR* Channels)
		{
			UMaterialExpressionComponentMask* N = Node<UMaterialExpressionComponentMask>();
			N->Input.Connect(X.Out, X.E);
			const FString C(Channels);
			N->R = C.Contains(TEXT("r")); N->G = C.Contains(TEXT("g")); N->B = C.Contains(TEXT("b")); N->A = C.Contains(TEXT("a"));
			return N;
		}

		// Constant RGB.
		UMaterialExpression* Const3(const FLinearColor& C) { UMaterialExpressionConstant3Vector* N = Node<UMaterialExpressionConstant3Vector>(); N->Constant = C; return N; }

		// Scalar / vector material parameters (the instances can override them).
		UMaterialExpression* Scalar(const TCHAR* Name, float Default)
		{
			UMaterialExpressionScalarParameter* N = Node<UMaterialExpressionScalarParameter>();
			N->ParameterName = Name; N->DefaultValue = Default;
			return N;
		}
		UMaterialExpression* Vector(const TCHAR* Name, const FLinearColor& Default)
		{
			UMaterialExpressionVectorParameter* N = Node<UMaterialExpressionVectorParameter>();
			N->ParameterName = Name; N->DefaultValue = Default;
			return N;
		}

		// A value of MPC_PS_Weather (scalar or vector; the id is taken from the collection, so a renamed parameter still resolves).
		UMaterialExpression* Coll(FName Name)
		{
			UMaterialExpressionCollectionParameter* N = Node<UMaterialExpressionCollectionParameter>();
			N->Collection = MPC;
			N->ParameterName = Name;
			N->ParameterId = MPC ? MPC->GetParameterId(Name) : FGuid();
			return N;
		}

		// Absolute world position of the pixel (xyz, cm).
		UMaterialExpression* WorldPos() { return Node<UMaterialExpressionWorldPosition>(); }

	private:
		int32 Y = 0;
	};

	// Finds or creates an empty material (expressions removed on update). Nothing to tune.
	UMaterial* PrepareMaterial(const FString& Name, int32& Errors)
	{
		bool bCreated = false;
		UMaterial* M = FindOrCreate<UMaterial>(kMaterialDir, Name, bCreated, [](UPackage* Pkg, FName N, EObjectFlags F)
		{
			UMaterialFactoryNew* Factory = NewObject<UMaterialFactoryNew>();
			return Cast<UMaterial>(Factory->FactoryCreateNew(UMaterial::StaticClass(), Pkg, N, F, nullptr, GWarn));
		});
		if (!M) { UE_LOG(LogPSWeatherAssets, Error, TEXT("cannot create material %s"), *Name); Errors++; return nullptr; }
		if (!bCreated) UMaterialEditingLibrary::DeleteAllMaterialExpressions(M);
		UE_LOG(LogPSWeatherAssets, Display, TEXT("%s material %s"), bCreated ? TEXT("created") : TEXT("updating"), *Name);
		return M;
	}

	// Lays out, recompiles (shader errors are counted) and saves. Nothing to tune.
	void CompileAndSave(UMaterial* M, int32& Errors)
	{
		UMaterialEditingLibrary::LayoutMaterialExpressions(M);
		for (const FString& E : UMaterialEditingLibrary::RecompileMaterial(M)) { UE_LOG(LogPSWeatherAssets, Error, TEXT("%s compile error: %s"), *M->GetName(), *E); Errors++; }
		if (!SaveAsset(M)) Errors++;
	}

	// ===================================================== materials

	// M_PS_StormClouds: volumetric cloud material (MD_Volume, used with volumetric clouds). An overcast deck to the horizon: billows = the large Perlin-Worley channel of
	// VT_PerlinWorley_Balanced (drifting with the wind) shaped by a height profile (rounded bottoms, soft tops) and cut by a coverage that grows with StormAmount; the
	// Worley detail erodes the thin edges. Faded out far from the scene (no edge), near the camera and when the camera is above the tops (the overview / top views keep
	// the scene visible). Albedo kit cloudMid (bottom) -> cloudTop (top), self-shadowed by the sun; an emissive underside tint (kit cloudBase) keeps the base from going
	// black; a flash lights the deck, most of all around the bolt (MPC FlashPos). Manually changeable: the kCloud* values (and the (param) ones in a material instance).
	void MakeCloudMaterial(UMaterialParameterCollection* MPC, int32& Errors)
	{
		UMaterial* M = PrepareMaterial(TEXT("M_PS_StormClouds"), Errors);
		if (!M) return;
		M->MaterialDomain = MD_Volume;
		M->BlendMode = BLEND_Additive;
		M->SetShadingModel(MSM_DefaultLit);
		M->CheckMaterialUsage(MATUSAGE_VolumetricCloud);
		FGraph G(M, MPC);
		UMaterialExpression* WP = G.WorldPos();
		UMaterialExpression* Base = G.Coll(APSStormActor::PCloudBase);
		UMaterialExpression* Thick = G.Coll(APSStormActor::PCloudThickness);
		UMaterialExpression* Center = G.Coll(APSStormActor::PCloudCenter);
		UMaterialExpression* Amount = G.Coll(APSStormActor::PStormAmount);
		UMaterialExpression* Flash = G.Coll(APSStormActor::PFlash);
		UMaterialExpression* FlashPos = G.Mask(G.Coll(APSStormActor::PFlashPos), TEXT("rgb"));
		UMaterialExpression* Cam = G.Mask(G.Coll(APSStormActor::PViewPos), TEXT("rgb")); // the player camera (the actor writes it; a pass camera would differ in the shadow map)

		// height inside the layer 0..1 and the profile (rounded bottoms, soft tops)
		UMaterialExpression* H = G.Sat(G.Div(G.Sub(G.Mask(WP, TEXT("b")), Base), Thick));
		UMaterialExpression* Profile = G.Mul(G.Sat(G.Mul(H, kCloudBottomRound)), G.Sat(G.Mul(G.OneMinus(H), kCloudTopRound)));
		// masks: far from the scene (no edge), near the camera, camera above the tops
		UMaterialExpression* Dist = G.Length(G.Sub(G.Mask(WP, TEXT("rg")), G.Mask(Center, TEXT("rg"))));
		UMaterialExpression* FadeStart = G.Scalar(TEXT("CloudFadeStart"), kCloudFadeStartCm);
		UMaterialExpression* Far = G.OneMinus(G.Sat(G.Div(G.Sub(Dist, FadeStart), G.Sub(G.Scalar(TEXT("CloudFadeEnd"), kCloudFadeEndCm), FadeStart))));
		UMaterialExpression* CamDist = G.Length(G.Sub(WP, Cam));
		UMaterialExpression* Near = G.Sat(G.Div(G.Sub(CamDist, kCloudNearCm), kCloudNearFadeCm));
		UMaterialExpression* Above = G.OneMinus(G.Sat(G.Div(G.Sub(G.Mask(Cam, TEXT("b")), G.Add(Base, Thick)), kCloudAboveFadeCm)));
		// the engine volume noise, drifting: R = Perlin-Worley (shape), G = Worley (detail)
		UTexture* Noise = LoadObject<UTexture>(nullptr, kCloudNoisePath);
		if (!Noise) { UE_LOG(LogPSWeatherAssets, Error, TEXT("engine texture %s missing"), kCloudNoisePath); Errors++; return; }
		UMaterialExpressionTime* Time = G.Node<UMaterialExpressionTime>();
		UMaterialExpression* Drift = G.Mul(Time, G.Const3(FLinearColor(kCloudDriftCmPerS, kCloudDriftCmPerS * 0.4f, 0.f)));
		UMaterialExpression* Moved = G.Add(WP, Drift);
		const auto Sample = [&](UMaterialExpression* Coords)
		{
			UMaterialExpressionTextureSample* S = G.Node<UMaterialExpressionTextureSample>();
			S->Texture = Noise;
			S->SamplerType = MaterialExpressionUtils::GetSamplerTypeForTexture(Noise);
			S->MipValueMode = TMVM_MipLevel; // the cloud ray marcher has no pixel derivatives
			S->ConstMipValue = 0;
			S->Coordinates.Connect(0, Coords);
			return S;
		};
		UMaterialExpression* Shape = G.Mask(Sample(G.Mul(Moved, kCloudShapeCm)), TEXT("r"));
		UMaterialExpression* Detail = G.Mask(Sample(G.Mul(Moved, kCloudDetailCm)), TEXT("g"));
		// coverage on the profiled shape: base = saturate((shape x profile - (1 - cov)) / cov); the detail erodes the thin parts
		UMaterialExpression* Cov = G.Lerp(kCloudCoverageMin, kCloudCoverageMax, Amount);
		UMaterialExpression* Base0 = G.Sat(G.Div(G.Sub(G.Mul(Shape, Profile), G.OneMinus(Cov)), Cov));
		UMaterialExpression* Erode = G.Mul(G.Mul(G.OneMinus(Detail), G.Scalar(TEXT("CloudErosion"), kCloudErosion)), G.OneMinus(Base0));
		UMaterialExpression* Dens0 = G.Sat(G.Sub(Base0, Erode));
		UMaterialExpression* Dens = G.Mul(G.Mul(G.Mul(G.Mul(Dens0, Far), Near), Above), Amount);
		UMaterialExpression* Ext = G.Mul(Dens, G.Scalar(TEXT("CloudExtinction"), kCloudExtinction));
		UMaterialExpression* Albedo = G.Lerp(G.Const3(Lin(kCloudMid)), G.Const3(Lin(kCloudTop)), G.Sat(G.Mul(H, 1.5f)));
		// emissive: the underside tint (strongest at the bottom) + the flash (whole deck + a hot spot around the bolt)
		UMaterialExpression* Ambient = G.Mul(G.Mul(G.Const3(Lin(kCloudBase)), G.Scalar(TEXT("CloudAmbient"), kCloudAmbient)), G.OneMinus(G.Mul(H, 0.6f)));
		UMaterialExpression* FlashD = G.Div(G.Length(G.Sub(WP, FlashPos)), kCloudFlashRadiusCm);
		UMaterialExpression* Spot = G.Div(1.f, G.Add(1.f, G.Mul(FlashD, FlashD)));
		UMaterialExpression* FlashK = G.Mul(Flash, G.Add(G.Scalar(TEXT("FlashGlow"), kCloudFlashGlow), G.Mul(Spot, G.Scalar(TEXT("FlashLocal"), kCloudFlashLocal))));
		UMaterialExpression* Glow = G.Mul(G.Add(Ambient, G.Mul(G.Const3(kCloudFlashColor), FlashK)), Dens);
		UMaterialEditingLibrary::ConnectMaterialProperty(Albedo, TEXT(""), MP_BaseColor);      // volume: albedo
		UMaterialEditingLibrary::ConnectMaterialProperty(Ext, TEXT(""), MP_SubsurfaceColor);   // volume: extinction
		UMaterialEditingLibrary::ConnectMaterialProperty(Glow, TEXT(""), MP_EmissiveColor);
		CompileAndSave(M, Errors);
	}

	// The common part of the rain / splash sprites: translucent, unlit, used with Niagara sprites, no depth write. The particle colour R is a random key 0..1
	// (set by NS_PS_*): the sprite shows only while key < StormAmount, so the density follows the storm without touching the emitter. Returns the "shown" factor.
	UMaterialExpression* SpriteBase(FGraph& G)
	{
		UMaterial* M = G.M;
		M->MaterialDomain = MD_Surface;
		M->BlendMode = BLEND_Translucent;
		M->SetShadingModel(MSM_Unlit);
		M->TwoSided = true;
		M->CheckMaterialUsage(MATUSAGE_NiagaraSprites);
		UMaterialExpression* Key = G.Node<UMaterialExpressionParticleColor>();
		return G.Sat(G.Mul(G.Sub(G.Coll(APSStormActor::PStormAmount), FIn(Key, 1)), 40.f));
	}

	// M_PS_Rain: a soft vertical streak (across: (1 - |2u - 1|)^1.5, along: faded ends) x shown x RainOpacity; colour brightened by the lightning flash.
	// Manually changeable: kRain* values (opacity and colour are also material parameters).
	void MakeRainMaterial(UMaterialParameterCollection* MPC, int32& Errors)
	{
		UMaterial* M = PrepareMaterial(TEXT("M_PS_Rain"), Errors);
		if (!M) return;
		FGraph G(M, MPC);
		UMaterialExpression* Shown = SpriteBase(G);
		UMaterialExpressionTextureCoordinate* Uv = G.Node<UMaterialExpressionTextureCoordinate>();
		UMaterialExpression* U = G.Mask(Uv, TEXT("r"));
		UMaterialExpression* V = G.Mask(Uv, TEXT("g"));
		UMaterialExpression* Across = G.Pow(G.Sat(G.OneMinus(G.Abs(G.Mul(G.Sub(U, 0.5f), 2.f)))), 1.5f);
		UMaterialExpression* Along = G.Mul(G.Sat(G.Mul(V, 3.f)), G.Sat(G.Mul(G.OneMinus(V), 3.f)));
		UMaterialExpression* Opacity = G.Mul(G.Mul(G.Mul(Across, Along), Shown), G.Scalar(TEXT("RainOpacity"), kRainOpacity));
		UMaterialExpression* Color = G.Mul(G.Vector(TEXT("RainColor"), kRainColor), G.Add(1.f, G.Mul(G.Coll(APSStormActor::PFlash), kRainFlashBoost)));
		UMaterialEditingLibrary::ConnectMaterialProperty(Opacity, TEXT(""), MP_Opacity);
		UMaterialEditingLibrary::ConnectMaterialProperty(Color, TEXT(""), MP_EmissiveColor);
		CompileAndSave(M, Errors);
	}

	// M_PS_Splash: a thin ring in the sprite x shown x the particle alpha (fades over the life) x a mask that keeps the splashes out of the well opening
	// (WellRadius) and off the courtyard wall (CourtRadius - kSplashEdgeCm), both measured from CloudCenter in the horizontal plane. Manually changeable: kSplash*.
	void MakeSplashMaterial(UMaterialParameterCollection* MPC, int32& Errors)
	{
		UMaterial* M = PrepareMaterial(TEXT("M_PS_Splash"), Errors);
		if (!M) return;
		FGraph G(M, MPC);
		UMaterialExpression* Shown = SpriteBase(G);
		UMaterialExpressionTextureCoordinate* Uv = G.Node<UMaterialExpressionTextureCoordinate>();
		UMaterialExpression* R = G.Length(G.Mul(G.Sub(Uv, 0.5f), 2.f));
		UMaterialExpression* Ring = G.Sat(G.OneMinus(G.Mul(G.Abs(G.Sub(R, kSplashRingRadius)), kSplashRingWidth)));
		UMaterialExpression* Life = G.Node<UMaterialExpressionParticleColor>();
		UMaterialExpression* Dist = G.Length(G.Sub(G.Mask(G.WorldPos(), TEXT("rg")), G.Mask(G.Coll(APSStormActor::PCloudCenter), TEXT("rg"))));
		UMaterialExpression* OutWell = G.Sat(G.Mul(G.Sub(Dist, G.Coll(APSStormActor::PWellRadius)), 0.05f));
		UMaterialExpression* InCourt = G.Sat(G.Mul(G.Sub(G.Sub(G.Coll(APSStormActor::PCourtRadius), kSplashEdgeCm), Dist), 0.05f));
		UMaterialExpression* Opacity = G.Mul(G.Mul(G.Mul(G.Mul(G.Mul(Ring, Shown), FIn(Life, 4)), OutWell), InCourt), G.Scalar(TEXT("SplashOpacity"), kSplashOpacity));
		UMaterialExpression* Color = G.Mul(G.Vector(TEXT("SplashColor"), kSplashColor), G.Add(1.f, G.Mul(G.Coll(APSStormActor::PFlash), kRainFlashBoost)));
		UMaterialEditingLibrary::ConnectMaterialProperty(Opacity, TEXT(""), MP_Opacity);
		UMaterialEditingLibrary::ConnectMaterialProperty(Color, TEXT(""), MP_EmissiveColor);
		CompileAndSave(M, Errors);
	}

	// M_PS_Bolt: additive, unlit, two-sided, used with instanced static meshes. Emissive = BoltColor x BoltIntensity x PerInstanceCustomData[0] (core 1, glow
	// ~0.08, branches x0.7; written by APSStormActor::DrawBolt) x pow(facing, BoltEdgePower) (soft cylinder edges). BoltIntensity defaults to 0: without the actor's
	// dynamic instance nothing glows. Additive light never z-fights with itself or the scene. Manually changeable: kBoltEdgePower.
	void MakeBoltMaterial(UMaterialParameterCollection* MPC, int32& Errors)
	{
		UMaterial* M = PrepareMaterial(TEXT("M_PS_Bolt"), Errors);
		if (!M) return;
		M->BlendMode = BLEND_Additive;
		M->SetShadingModel(MSM_Unlit);
		M->TwoSided = true;
		M->CheckMaterialUsage(MATUSAGE_InstancedStaticMeshes);
		FGraph G(M, MPC);
		UMaterialExpressionPerInstanceCustomData* Data = G.Node<UMaterialExpressionPerInstanceCustomData>();
		Data->DataIndex = 0;
		Data->ConstDefaultValue = 1.f;
		UMaterialExpression* Facing = G.Sat(G.Abs(G.Dot(G.Node<UMaterialExpressionPixelNormalWS>(), G.Node<UMaterialExpressionCameraVectorWS>())));
		UMaterialExpression* Soft = G.Pow(Facing, kBoltEdgePower);
		UMaterialExpression* E = G.Mul(G.Mul(G.Mul(G.Vector(TEXT("BoltColor"), FLinearColor(0.75f, 0.84f, 1.f)), G.Scalar(TEXT("BoltIntensity"), 0.f)), Data), Soft);
		UMaterialEditingLibrary::ConnectMaterialProperty(E, TEXT(""), MP_EmissiveColor);
		CompileAndSave(M, Errors);
	}

	// ===================================================== Niagara (lightweight emitters through reflection)

	// The stateless emitter of an emitter handle (UPROPERTY StatelessEmitter; the class itself is internal to Niagara). Nothing to tune.
	UObject* StatelessEmitterOf(FNiagaraEmitterHandle& Handle)
	{
		UScriptStruct* HS = FindObject<UScriptStruct>(nullptr, TEXT("/Script/Niagara.NiagaraEmitterHandle"));
		FObjectPropertyBase* P = HS ? FindFProperty<FObjectPropertyBase>(HS, TEXT("StatelessEmitter")) : nullptr;
		return P ? P->GetObjectPropertyValue_InContainer(&Handle) : nullptr;
	}

	// Pointer to the struct member Name of type StructName in Container (Owner = its UStruct); null when the name or type differs (an engine change). Nothing to tune.
	void* Member(const UStruct* Owner, void* Container, const TCHAR* Name, const TCHAR* StructName)
	{
		FStructProperty* P = FindFProperty<FStructProperty>(Owner, Name);
		if (!P || P->Struct->GetName() != StructName)
		{
			UE_LOG(LogPSWeatherAssets, Error, TEXT("Niagara: %s.%s (%s) not found"), *Owner->GetName(), Name, StructName);
			return nullptr;
		}
		return P->ContainerPtrToValuePtr<void>(Container);
	}

	// Sets any simple property (enum, bool, number) from its text form ("Cylinder", "True", "Rate"). Returns false and logs when it does not exist / parse. Nothing to tune.
	bool SetText(const UStruct* Owner, void* Container, const TCHAR* Name, const TCHAR* Value)
	{
		FProperty* P = FindFProperty<FProperty>(Owner, Name);
		if (!P || !P->ImportText_Direct(Value, P->ContainerPtrToValuePtr<void>(Container), nullptr, PPF_None))
		{
			UE_LOG(LogPSWeatherAssets, Error, TEXT("Niagara: cannot set %s.%s = %s"), *Owner->GetName(), Name, Value);
			return false;
		}
		return true;
	}

	// The members of an emitter / module used below.
	FNiagaraDistributionRangeFloat* RangeFloat(UObject* O, const TCHAR* Name) { return static_cast<FNiagaraDistributionRangeFloat*>(Member(O->GetClass(), O, Name, TEXT("NiagaraDistributionRangeFloat"))); }
	FNiagaraDistributionRangeVector2* RangeVec2(UObject* O, const TCHAR* Name) { return static_cast<FNiagaraDistributionRangeVector2*>(Member(O->GetClass(), O, Name, TEXT("NiagaraDistributionRangeVector2"))); }
	FNiagaraDistributionRangeVector3* RangeVec3(UObject* O, const TCHAR* Name) { return static_cast<FNiagaraDistributionRangeVector3*>(Member(O->GetClass(), O, Name, TEXT("NiagaraDistributionRangeVector3"))); }
	FNiagaraDistributionColor* ColorDist(UObject* O, const TCHAR* Name) { return static_cast<FNiagaraDistributionColor*>(Member(O->GetClass(), O, Name, TEXT("NiagaraDistributionColor"))); }
	FNiagaraDistributionVector2* Vec2Dist(UObject* O, const TCHAR* Name) { return static_cast<FNiagaraDistributionVector2*>(Member(O->GetClass(), O, Name, TEXT("NiagaraDistributionVector2"))); }

	// Objects of an instanced object array property (Modules, RendererProperties). Nothing to tune.
	TArray<UObject*> ObjectArray(UObject* O, const TCHAR* Name)
	{
		TArray<UObject*> Out;
		FArrayProperty* AP = FindFProperty<FArrayProperty>(O->GetClass(), Name);
		FObjectPropertyBase* Inner = AP ? CastField<FObjectPropertyBase>(AP->Inner) : nullptr;
		if (!Inner) { UE_LOG(LogPSWeatherAssets, Error, TEXT("Niagara: %s.%s is not an object array"), *O->GetClass()->GetName(), Name); return Out; }
		FScriptArrayHelper H(AP, AP->ContainerPtrToValuePtr<void>(O));
		for (int32 I = 0; I < H.Num(); I++) Out.Add(Inner->GetObjectPropertyValue(H.GetRawPtr(I)));
		return Out;
	}

	// A colour distribution "random per particle between two colours" (NonUniformRange) written the way the Niagara editor does (channel values -> Values).
	void ColorRange(FNiagaraDistributionColor& D, const FLinearColor& A, const FLinearColor& B)
	{
		D.Mode = ENiagaraDistributionMode::NonUniformRange;
		D.ChannelConstantsAndRanges = { A.R, A.G, A.B, A.A, B.R, B.G, B.B, B.A };
		D.UpdateValuesFromDistribution();
	}

	// Linear curves over the particle life (NonUniformCurve, one curve per channel from Start to End), then Values from the curves like the editor.
	void LifeCurves(FNiagaraDistributionBase& D, TConstArrayView<float> Start, TConstArrayView<float> End)
	{
		D.Mode = ENiagaraDistributionMode::NonUniformCurve;
		D.ChannelCurves.Reset();
		for (int32 C = 0; C < Start.Num(); C++)
		{
			FRichCurve& Curve = D.ChannelCurves.AddDefaulted_GetRef();
			Curve.AddKey(0.f, Start[C]);
			Curve.AddKey(1.f, End[C]);
		}
		D.UpdateValuesFromDistribution();
	}

	// What one lightweight system should look like (filled by MakeRainSystem / MakeSplashSystem).
	struct FFxSpec
	{
		FString Name;
		UMaterialInterface* Material = nullptr;
		float Rate = 100.f;
		float LifeMin = 1.f, LifeMax = 1.f;
		FVector2f SpriteSize = FVector2f(10.f);
		bool bVelocityAligned = false;
		FVector3f Velocity = FVector3f::ZeroVector;   // cm/s, 0 = AddVelocity off
		bool bCylinder = true;                       // cylinder (rain) or ring / disc (splash)
		float Radius = 100.f, Height = 10.f;         // cm
		bool bFadeOverLife = false;                  // ScaleColor alpha 1 -> 0
		float GrowFrom = 1.f;                        // ScaleSpriteSize from this to 1 (1 = off)
		bool bFlatUp = false;                        // sprites lie flat, facing world up (SpriteFacingAndAlignment + CustomFacingVector); false = face the camera
		FBox Bounds = FBox(FVector(-100.0), FVector(100.0));
	};

	// Writes FFxSpec into the stateless emitter of the system: fixed bounds, one rate spawn, the modules (InitializeParticle, ShapeLocation, AddVelocity,
	// SolveVelocitiesAndForces, ScaleColor, ScaleSpriteSize, SpriteFacingAndAlignment; every other module off), the sprite renderer (material, alignment, facing).
	// Returns false on a missing piece. Manually changeable: nothing here (the FFxSpec values are filled from the constants at the top).
	bool ConfigureEmitter(UNiagaraSystem* Sys, const FFxSpec& S)
	{
		TArray<FNiagaraEmitterHandle>& Handles = Sys->GetEmitterHandles();
		if (Handles.Num() < 1) { UE_LOG(LogPSWeatherAssets, Error, TEXT("%s: no emitter"), *S.Name); return false; }
		for (int32 I = 1; I < Handles.Num(); I++) Handles[I].SetIsEnabled(false, *Sys, false);
		UObject* E = StatelessEmitterOf(Handles[0]);
		if (!E || Handles[0].GetEmitterMode() != ENiagaraEmitterMode::Stateless) { UE_LOG(LogPSWeatherAssets, Error, TEXT("%s: the template emitter is not a lightweight emitter"), *S.Name); return false; }
		bool bOk = true;
		E->Modify();

		if (FBox* B = static_cast<FBox*>(Member(E->GetClass(), E, TEXT("FixedBounds"), TEXT("Box")))) *B = S.Bounds; else bOk = false;

		// spawn: the first entry becomes a constant rate, the others are switched off
		FArrayProperty* SpawnProp = FindFProperty<FArrayProperty>(E->GetClass(), TEXT("SpawnInfos"));
		FStructProperty* SpawnInner = SpawnProp ? CastField<FStructProperty>(SpawnProp->Inner) : nullptr;
		if (SpawnInner)
		{
			FScriptArrayHelper H(SpawnProp, SpawnProp->ContainerPtrToValuePtr<void>(E));
			if (H.Num() == 0) H.AddValue();
			for (int32 I = 0; I < H.Num(); I++)
			{
				void* Info = H.GetRawPtr(I);
				bOk &= SetText(SpawnInner->Struct, Info, TEXT("bEnabled"), I == 0 ? TEXT("True") : TEXT("False"));
				if (I > 0) continue;
				bOk &= SetText(SpawnInner->Struct, Info, TEXT("Type"), TEXT("Rate"));
				if (FNiagaraDistributionRangeFloat* Rate = static_cast<FNiagaraDistributionRangeFloat*>(Member(SpawnInner->Struct, Info, TEXT("Rate"), TEXT("NiagaraDistributionRangeFloat")))) Rate->InitConstant(S.Rate);
				else bOk = false;
			}
		}
		else { UE_LOG(LogPSWeatherAssets, Error, TEXT("%s: SpawnInfos missing"), *S.Name); bOk = false; }

		// modules
		const TSet<FString> Wanted = { TEXT("InitializeParticle"), TEXT("ShapeLocation"), TEXT("SolveVelocitiesAndForces") };
		TSet<FString> Found;
		for (UObject* Mod : ObjectArray(E, TEXT("Modules")))
		{
			if (!Mod) continue;
			FString Short = Mod->GetClass()->GetName();
			Short.RemoveFromStart(TEXT("NiagaraStatelessModule_"));
			Found.Add(Short);
			Mod->Modify();
			bool bOn = Wanted.Contains(Short);
			if (Short == TEXT("AddVelocity")) bOn = !S.Velocity.IsZero();
			if (Short == TEXT("ScaleColor")) bOn = S.bFadeOverLife;
			if (Short == TEXT("ScaleSpriteSize")) bOn = S.GrowFrom != 1.f;
			if (Short == TEXT("SpriteFacingAndAlignment")) bOn = S.bFlatUp;
			if (FindFProperty<FProperty>(Mod->GetClass(), TEXT("bModuleEnabled"))) bOk &= SetText(Mod->GetClass(), Mod, TEXT("bModuleEnabled"), bOn ? TEXT("True") : TEXT("False"));
			if (Short == TEXT("InitializeParticle"))
			{
				if (auto* L = RangeFloat(Mod, TEXT("LifetimeDistribution"))) L->InitRange(S.LifeMin, S.LifeMax); else bOk = false;
				if (auto* C = ColorDist(Mod, TEXT("ColorDistribution"))) ColorRange(*C, FLinearColor(0.f, 1.f, 1.f, 1.f), FLinearColor(1.f, 1.f, 1.f, 1.f)); else bOk = false; // R = the density key
				if (auto* Sz = RangeVec2(Mod, TEXT("SpriteSizeDistribution"))) Sz->InitConstant(S.SpriteSize); else bOk = false;
			}
			else if (Short == TEXT("ShapeLocation"))
			{
				bOk &= SetText(Mod->GetClass(), Mod, TEXT("ShapePrimitive"), S.bCylinder ? TEXT("Cylinder") : TEXT("Ring"));
				if (S.bCylinder)
				{
					if (auto* R = RangeFloat(Mod, TEXT("CylinderRadius"))) R->InitConstant(S.Radius); else bOk = false;
					if (auto* Hh = RangeFloat(Mod, TEXT("CylinderHeight"))) Hh->InitConstant(S.Height); else bOk = false;
					if (auto* Mid = RangeFloat(Mod, TEXT("CylinderHeightMidpoint"))) Mid->InitConstant(0.5f); else bOk = false;
				}
				else
				{
					if (auto* R = RangeFloat(Mod, TEXT("RingRadius"))) R->InitConstant(S.Radius); else bOk = false;
					if (auto* Cov = RangeFloat(Mod, TEXT("DiscCoverage"))) Cov->InitConstant(1.f); else bOk = false;
				}
			}
			else if (Short == TEXT("AddVelocity") && bOn)
			{
				bOk &= SetText(Mod->GetClass(), Mod, TEXT("VelocityType"), TEXT("Linear"));
				if (auto* V = RangeVec3(Mod, TEXT("LinearVelocityDistribution"))) V->InitConstant(S.Velocity); else bOk = false;
			}
			else if (Short == TEXT("ScaleColor") && bOn)
			{
				if (auto* C = ColorDist(Mod, TEXT("ScaleDistribution"))) LifeCurves(*C, { 1.f, 1.f, 1.f, 1.f }, { 1.f, 1.f, 1.f, 0.f }); else bOk = false;
			}
			else if (Short == TEXT("ScaleSpriteSize") && bOn)
			{
				if (auto* V = Vec2Dist(Mod, TEXT("ScaleDistribution"))) LifeCurves(*V, { S.GrowFrom, S.GrowFrom }, { 1.f, 1.f }); else bOk = false;
			}
			else if (Short == TEXT("SpriteFacingAndAlignment") && bOn)
			{
				bOk &= SetText(Mod->GetClass(), Mod, TEXT("bSpriteFacingEnabled"), TEXT("True"));
				bOk &= SetText(Mod->GetClass(), Mod, TEXT("bSpriteAlignmentEnabled"), TEXT("False"));
				if (auto* V = RangeVec3(Mod, TEXT("SpriteFacing"))) V->InitConstant(FVector3f(0.f, 0.f, 1.f)); else bOk = false; // world up: a flat ring on the floor
			}
		}
		for (const TCHAR* Need : { TEXT("InitializeParticle"), TEXT("ShapeLocation"), TEXT("SolveVelocitiesAndForces"), TEXT("AddVelocity"), TEXT("ScaleColor"), TEXT("ScaleSpriteSize"), TEXT("SpriteFacingAndAlignment") })
			if (!Found.Contains(Need)) { UE_LOG(LogPSWeatherAssets, Error, TEXT("%s: module %s missing in the template emitter"), *S.Name, Need); bOk = false; }
		UE_LOG(LogPSWeatherAssets, Display, TEXT("%s: modules of the template: %s"), *S.Name, *FString::Join(Found.Array(), TEXT(", ")));

		// renderer
		int32 Sprites = 0;
		for (UObject* R : ObjectArray(E, TEXT("RendererProperties")))
			if (UNiagaraSpriteRendererProperties* SR = Cast<UNiagaraSpriteRendererProperties>(R))
			{
				SR->Modify();
				SR->Material = S.Material;
				SR->Alignment = S.bVelocityAligned ? ENiagaraSpriteAlignment::VelocityAligned : ENiagaraSpriteAlignment::Unaligned;
				SR->FacingMode = S.bFlatUp ? ENiagaraSpriteFacingMode::CustomFacingVector : ENiagaraSpriteFacingMode::FaceCamera;
				SR->PostEditChange();
				Sprites++;
			}
		if (Sprites != 1) { UE_LOG(LogPSWeatherAssets, Error, TEXT("%s: %d sprite renderers (want 1)"), *S.Name, Sprites); bOk = false; }
		E->PostEditChange();
		return bOk;
	}

	// Creates (a duplicate of the engine template) or updates NS_<Name>, configures it (ConfigureEmitter), compiles and saves it. Returns the number of errors.
	int32 MakeFxSystem(const FFxSpec& S)
	{
		const FString PackageName = FString(kFxDir) / S.Name;
		UNiagaraSystem* Sys = LoadObject<UNiagaraSystem>(nullptr, *(PackageName + TEXT(".") + S.Name), nullptr, LOAD_Quiet | LOAD_NoWarn);
		const bool bCreated = Sys == nullptr;
		if (!Sys)
		{
			UNiagaraSystem* Template = LoadObject<UNiagaraSystem>(nullptr, kNiagaraTemplatePath);
			if (!Template) { UE_LOG(LogPSWeatherAssets, Error, TEXT("engine Niagara template %s missing"), kNiagaraTemplatePath); return 1; }
			UPackage* Pkg = CreatePackage(*PackageName);
			Sys = DuplicateObject<UNiagaraSystem>(Template, Pkg, FName(*S.Name));
			if (!Sys) { UE_LOG(LogPSWeatherAssets, Error, TEXT("cannot duplicate the Niagara template into %s"), *PackageName); return 1; }
			Sys->SetFlags(RF_Public | RF_Standalone | RF_Transactional);
			FAssetRegistryModule::AssetCreated(Sys);
		}
		Sys->Modify();
		const bool bOk = ConfigureEmitter(Sys, S);
		Sys->RequestCompile(false);
		Sys->WaitForCompilationComplete(true, false);
		Sys->MarkPackageDirty();
		const bool bSaved = SaveAsset(Sys);
		UE_LOG(LogPSWeatherAssets, Display, TEXT("%s system %s: rate %.0f/s, life %.2f..%.2f s, sprite %.0f x %.0f cm"), bCreated ? TEXT("created") : TEXT("updated"), *S.Name,
			S.Rate, S.LifeMin, S.LifeMax, S.SpriteSize.X, S.SpriteSize.Y);
		return (bOk ? 0 : 1) + (bSaved ? 0 : 1);
	}

	// Long package name of a material / FX asset.
	FString MatPkg(const TCHAR* Name) { return FString(kMaterialDir) / Name; }
	FString FxPkg(const TCHAR* Name) { return FString(kFxDir) / Name; }
}

namespace PSWeatherAssets
{
	// MPC_PS_Weather: scalars StormAmount / Wetness / Flash (0 = clear weather), the layout (cm, for the default scene FPSStormLayout::Defaults(): cloud base (H + lift) x 28,
	// thickness PSStormConst::CloudThickness x 28, cloud radius, well radius (W / 2 + PSStormConst::WellRimStuds) x 28, courtyard radius D / 2 x 28) and the vector CloudCenter
	// (the scene origin). The actor rewrites all of them in a game. Manually changeable: nothing here (the names are shared with APSStormActor, the numbers are PSStormConst).
	UMaterialParameterCollection* MakeCollection(int32& OutErrors)
	{
		bool bCreated = false;
		UMaterialParameterCollection* MPC = FindOrCreate<UMaterialParameterCollection>(kMaterialDir, TEXT("MPC_PS_Weather"), bCreated,
			[](UPackage* Pkg, FName N, EObjectFlags F) { return NewObject<UMaterialParameterCollection>(Pkg, N, F); });
		if (!MPC) { UE_LOG(LogPSWeatherAssets, Error, TEXT("cannot create MPC_PS_Weather")); OutErrors++; return nullptr; }
		MPC->Modify();
		const FPSStormLayout& L = FPSStormLayout::Defaults();
		const TPair<FName, float> Scalars[] = {
			{ APSStormActor::PStormAmount, 0.f }, { APSStormActor::PWetness, 0.f }, { APSStormActor::PFlash, 0.f },
			{ APSStormActor::PCloudBase, float(L.CloudBaseY * kK) }, { APSStormActor::PCloudThickness, float(PSStormConst::CloudThickness * kK) },
			{ APSStormActor::PCloudRadius, float(L.CloudRadius * kK) }, { APSStormActor::PWellRadius, float((L.WellR + PSStormConst::WellRimStuds) * kK) },
			{ APSStormActor::PCourtRadius, float(L.R * kK) } };
		for (const TPair<FName, float>& S : Scalars)
		{
			FCollectionScalarParameter* P = MPC->ScalarParameters.FindByPredicate([&](const FCollectionScalarParameter& X) { return X.ParameterName == S.Key; });
			if (!P) { P = &MPC->ScalarParameters.AddDefaulted_GetRef(); P->ParameterName = S.Key; } // the constructor made a new id
			P->DefaultValue = S.Value;
		}
		for (const FName VName : { APSStormActor::PCloudCenter, APSStormActor::PFlashPos, APSStormActor::PViewPos })
		{
			FCollectionVectorParameter* C = MPC->VectorParameters.FindByPredicate([&](const FCollectionVectorParameter& X) { return X.ParameterName == VName; });
			if (!C) { C = &MPC->VectorParameters.AddDefaulted_GetRef(); C->ParameterName = VName; }
			C->DefaultValue = FLinearColor(0.f, 0.f, 0.f, 0.f);
		}
		MPC->PostEditChange(); // rebuilds the uniform buffer layout of the collection
		if (!SaveAsset(MPC)) OutErrors++;
		UE_LOG(LogPSWeatherAssets, Display, TEXT("%s MPC_PS_Weather: %d scalars, %d vectors"), bCreated ? TEXT("created") : TEXT("updated"), MPC->ScalarParameters.Num(), MPC->VectorParameters.Num());
		return MPC;
	}

	// The wet graph (see the header). Wet = Wetness x (inside the rain area: the cloud disc x kWetAreaScale, soft edge kWetFadeCm). Albedo x lerp(1, WetDarken, Wet);
	// roughness lerp(R, WetRoughness, Wet). Puddles: up = saturate((normal.z - kUpFacingFrom) / (1 - kUpFacingFrom)), p = saturate((noise + Wet x PuddleCoverage - 1)
	// x sharpness) x up x PuddleAmount -> albedo x lerp(1, PuddleDarken, p), roughness -> PuddleRoughness. Manually changeable: the kWet* / kPuddle* values.
	void AddWetness(UMaterial* M, UMaterialParameterCollection* MPC, UMaterialExpression*& InOutColor, UMaterialExpression*& InOutRoughness)
	{
		if (!M || !MPC || !InOutColor || !InOutRoughness) return;
		FGraph G(M, MPC);
		UMaterialExpression* WP = G.WorldPos();
		UMaterialExpression* Dist = G.Length(G.Sub(G.Mask(WP, TEXT("rg")), G.Mask(G.Coll(APSStormActor::PCloudCenter), TEXT("rg"))));
		UMaterialExpression* InRain = G.Sat(G.Mul(G.Sub(G.Mul(G.Coll(APSStormActor::PCloudRadius), kWetAreaScale), Dist), 1.f / kWetFadeCm));
		UMaterialExpression* Wet = G.Mul(G.Coll(APSStormActor::PWetness), InRain);

		UMaterialExpression* Up = G.Sat(G.Mul(G.Sub(G.Mask(G.Node<UMaterialExpressionVertexNormalWS>(), TEXT("b")), kUpFacingFrom), 1.f / (1.f - kUpFacingFrom)));
		UMaterialExpressionNoise* Noise = G.Node<UMaterialExpressionNoise>();
		Noise->NoiseFunction = NOISEFUNCTION_GradientTex3D;
		Noise->Scale = kPuddleNoiseCm;
		Noise->Levels = 2;
		Noise->OutputMin = 0.f;
		Noise->OutputMax = 1.f;
		Noise->bTurbulence = false;
		UMaterialExpression* P0 = G.Sat(G.Mul(G.Sub(G.Add(Noise, G.Mul(Wet, G.Scalar(TEXT("PuddleCoverage"), kPuddleCoverage))), 1.f), kPuddleSharpness));
		UMaterialExpression* Puddle = G.Mul(G.Mul(P0, Up), G.Scalar(TEXT("PuddleAmount"), 0.f));

		UMaterialExpression* Darken = G.Lerp(1.f, G.Scalar(TEXT("WetDarken"), kWetDarken), Wet);
		UMaterialExpression* PuddleDark = G.Lerp(1.f, G.Scalar(TEXT("PuddleDarken"), kPuddleDarken), Puddle);
		InOutColor = G.Mul(G.Mul(InOutColor, Darken), PuddleDark);
		UMaterialExpression* WetRough = G.Lerp(InOutRoughness, G.Scalar(TEXT("WetRoughness"), kWetRoughness), Wet);
		InOutRoughness = G.Lerp(WetRough, G.Scalar(TEXT("PuddleRoughness"), kPuddleRoughness), Puddle);
	}

	// One MI_PS_<Look>: WetDarken / WetRoughness / PuddleAmount from kWetLooks. Manually changeable: kWetLooks.
	void SetWetLook(UMaterialInstanceConstant* MI, const TCHAR* LookName)
	{
		if (!MI) return;
		for (const FWetLook& L : kWetLooks)
			if (FCString::Stricmp(L.Name, LookName) == 0)
			{
				UMaterialEditingLibrary::SetMaterialInstanceScalarParameterValue(MI, TEXT("WetDarken"), L.Darken);
				UMaterialEditingLibrary::SetMaterialInstanceScalarParameterValue(MI, TEXT("WetRoughness"), L.Roughness);
				UMaterialEditingLibrary::SetMaterialInstanceScalarParameterValue(MI, TEXT("PuddleAmount"), L.Puddles);
				return;
			}
	}

	// Materials first (the systems reference them), then the two Niagara systems. Manually changeable: the kRain* / kSplash* values.
	int32 MakeStormAssets(UMaterialParameterCollection* MPC)
	{
		int32 Errors = 0;
		if (!MPC) return 1;
		MakeCloudMaterial(MPC, Errors);
		MakeRainMaterial(MPC, Errors);
		MakeSplashMaterial(MPC, Errors);
		MakeBoltMaterial(MPC, Errors);

		FFxSpec Rain;
		Rain.Name = TEXT("NS_PS_Rain");
		Rain.Material = LoadObject<UMaterialInterface>(nullptr, *(MatPkg(TEXT("M_PS_Rain")) + TEXT(".M_PS_Rain")));
		Rain.Rate = kRainRate;
		Rain.LifeMin = kRainLifeMin; Rain.LifeMax = kRainLifeMax;
		Rain.SpriteSize = FVector2f(kRainWidthCm, kRainLengthCm);
		Rain.bVelocityAligned = true;
		Rain.Velocity = FVector3f(0.f, 0.f, float(-kRainSpeedStuds * kK));
		Rain.bCylinder = true;
		Rain.Radius = float(PSStormConst::RainDesignRadius * kK);
		Rain.Height = float(kRainBandStuds * kK);
		const double RainFall = kRainSpeedStuds * kK * kRainLifeMax + kRainLengthCm;
		Rain.Bounds = FBox(FVector(-Rain.Radius - 200.0, -Rain.Radius - 200.0, -RainFall - 200.0), FVector(Rain.Radius + 200.0, Rain.Radius + 200.0, Rain.Height + 200.0));
		Errors += MakeFxSystem(Rain);

		FFxSpec Splash;
		Splash.Name = TEXT("NS_PS_Splash");
		Splash.Material = LoadObject<UMaterialInterface>(nullptr, *(MatPkg(TEXT("M_PS_Splash")) + TEXT(".M_PS_Splash")));
		Splash.Rate = kSplashRate;
		Splash.LifeMin = kSplashLifeMin; Splash.LifeMax = kSplashLifeMax;
		Splash.SpriteSize = FVector2f(kSplashSizeCm, kSplashSizeCm);
		Splash.bCylinder = false;
		Splash.Radius = float(PSStormConst::SplashDesignRadius * kK);
		Splash.bFlatUp = true;
		Splash.bFadeOverLife = true;
		Splash.GrowFrom = kSplashStartScale;
		Splash.Bounds = FBox(FVector(-Splash.Radius - 100.0, -Splash.Radius - 100.0, -100.0), FVector(Splash.Radius + 100.0, Splash.Radius + 100.0, 100.0));
		Errors += MakeFxSystem(Splash);
		return Errors;
	}

	// Every package made here (the commandlet's "all assets present" check). Nothing to tune.
	TArray<FString> AssetPackages()
	{
		return { MatPkg(TEXT("MPC_PS_Weather")), MatPkg(TEXT("M_PS_StormClouds")), MatPkg(TEXT("M_PS_Rain")), MatPkg(TEXT("M_PS_Splash")), MatPkg(TEXT("M_PS_Bolt")),
			FxPkg(TEXT("NS_PS_Rain")), FxPkg(TEXT("NS_PS_Splash")) };
	}
}
