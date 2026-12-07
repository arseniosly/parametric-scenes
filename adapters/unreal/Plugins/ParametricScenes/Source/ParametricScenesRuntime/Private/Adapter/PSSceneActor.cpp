// Port of the drawing part of adapters/roblox/src/shared/adapter.ts (makePart, buildModel, paintGround) to Unreal instancing.
// See PSSceneActor.h and docs/ue-port/spec.md sections 1-4. This file never swaps Roblox -> UE axes by hand: positions, directions,
// transforms and lights all go through PSConvert (ToUE, ToUETransform, ToUELight), including the ground ring height.
#include "Adapter/PSSceneActor.h"

#include "Adapter/PSFixups.h"
#include "Adapter/PSPatches.h"
#include "Adapter/PSLayers.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Components/LightComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SceneComponent.h"
#include "Components/SpotLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/CollisionProfile.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Scenes/PSWellSanctuary.h"

DEFINE_LOG_CATEGORY_STATIC(LogPSScene, Log, All);

namespace
{
	// Content roots of the plugin assets made by the PSMakeAssets commandlet. Change only together with the commandlet.
	const TCHAR* const kMeshDir = TEXT("/ParametricScenes/Meshes/");
	const TCHAR* const kMaterialDir = TEXT("/ParametricScenes/Materials/");

	// PerInstanceCustomData floats per instance: linear RGB read by M_PS_Base. Must stay 3 (the material expects it).
	constexpr int32 kCustomFloats = 3;

	// Shape codes inside the bucket key; templates take kTemplateBase + index of the template id.
	constexpr int32 kShapeBlock = 0, kShapeCylinder = 1, kShapeBall = 2, kTemplateBase = 3;

	// Bucket key packing (BucketKey): group id, shape code (< kShapeCodeLimit), material (< kMaterialCodeLimit), decor bit, shadow bit. Change the limits only with
	// the static_asserts below (more templates -> raise kShapeCodeLimit; a 10th material -> raise kMaterialCodeLimit, it is 16 now).
	constexpr uint64 kShapeCodeLimit = 32, kMaterialCodeLimit = 16, kFlagLimit = 2;
	static_assert(kTemplateBase < (int32)kShapeCodeLimit, "shape codes do not fit into the bucket key");
	static_assert((uint64)EPSMaterial::Neon < kMaterialCodeLimit, "materials do not fit into the bucket key (Neon is the last EPSMaterial)");

	// Rough number of buckets of the scene (about 40 at the defaults): only the initial capacity of the containers. Any value works.
	constexpr int32 kExpectedBuckets = 64;

	// Colour byte -> 0..1 (FColor channels are 0..255). Fixed by the colour format.
	constexpr double kColorByteMax = 255.0;

	// Alpha of the linear colour of a part (PerInstanceCustomData / CustomPrimitiveData carry RGB only; the alpha is not used). Fixed.
	constexpr float kOpaqueAlpha = 1.0f;

	// A beam shorter than this (squared, Roblox studs^2) counts as from == to and is skipped (a zero direction would give a NaN rotation). Tunable.
	constexpr double kMinBeamLengthSq = 1.0e-12;

	// Tolerance, studs, when the scene ground ring is compared with the radii baked into SM_PS_GroundRing. Tunable.
	constexpr double kGroundRingTolerance = 1.0e-6;

	// Keeps letters, digits and '_' of a name so it is usable inside a component name. No tuning.
	FString SafeName(const FString& In)
	{
		FString Out;
		for (const TCHAR C : In) Out.AppendChar(FChar::IsAlnum(C) ? C : TEXT('_'));
		return Out.IsEmpty() ? FString(TEXT("Misc")) : Out;
	}

	// "arch-block" -> "ArchBlock", "transom" -> "Transom": mesh / shape name of a template id. No tuning.
	FString PascalCase(const FString& In)
	{
		FString Out;
		bool bUp = true;
		for (const TCHAR C : In)
		{
			if (!FChar::IsAlnum(C)) { bUp = true; continue; }
			Out.AppendChar(bUp ? FChar::ToUpper(C) : C);
			bUp = false;
		}
		return Out;
	}

	// "stone" -> "Stone": material name for MI_PS_<Material>. No tuning.
	FString MaterialName(EPSMaterial M)
	{
		FString S = PSMaterialToString(M);
		if (!S.IsEmpty()) S[0] = FChar::ToUpper(S[0]);
		return S;
	}

	// Shadow rule of adapter.ts: part.CastShadow = !decor && max(size) > ShadowMin (size = the scene size, not clamped). Tunable: ShadowMinSize of the actor.
	bool CastsShadow(const FPSPrimitive& Prim, double ShadowMin)
	{
		return !Prim.bDecor && FMath::Max3(Prim.Size.X, Prim.Size.Y, Prim.Size.Z) > ShadowMin;
	}

	// Shape label (name part) and mesh asset name of a primitive: block -> Cube, ball -> Sphere, cylinder -> Cylinder, template -> its PascalCase id
	// (arch-block -> SM_PS_ArchBlock, transom -> SM_PS_Transom). Change here to map a shape to another mesh.
	void ShapeInfo(const FPSPrimitive& Prim, FString& OutShape, FString& OutMesh)
	{
		switch (Prim.Shape)
		{
		case EPSShape::Cylinder: OutShape = TEXT("Cylinder"); OutMesh = TEXT("SM_PS_Cylinder"); break;
		case EPSShape::Ball:     OutShape = TEXT("Ball");     OutMesh = TEXT("SM_PS_Sphere");   break;
		case EPSShape::Template: OutShape = PascalCase(Prim.Template); OutMesh = TEXT("SM_PS_") + OutShape; break;
		default:                 OutShape = TEXT("Block");    OutMesh = TEXT("SM_PS_Cube");     break;
		}
	}

	// Linear colour of a part (sRGB -> linear, alpha kOpaqueAlpha): the per-instance data of the ISM buckets and the CPD of a baked actor. No tuning.
	FLinearColor PartColor(const FPSPrimitive& Prim)
	{
		return FLinearColor((float)PSConvert::SRGBToLinear(Prim.Color.X), (float)PSConvert::SRGBToLinear(Prim.Color.Y), (float)PSConvert::SRGBToLinear(Prim.Color.Z), kOpaqueAlpha);
	}

	// Packs (group id, shape code, material, decor, shadow) into one integer key of the bucket map. The caller keeps ShapeCode < kShapeCodeLimit
	// (checked in Rebuild). Tunable: the limits above.
	uint64 BucketKey(int32 GroupId, int32 ShapeCode, EPSMaterial Material, bool bDecor, bool bShadow)
	{
		return (((((uint64)GroupId * kShapeCodeLimit + (uint64)ShapeCode) * kMaterialCodeLimit + (uint64)Material) * kFlagLimit + (bDecor ? 1 : 0)) * kFlagLimit) + (bShadow ? 1 : 0);
	}

	// One bucket collected before the components are touched.
	struct FBucketData
	{
		FString Name;
		FString MeshName;
		FString MatName;
		bool bDecor = false;
		bool bShadow = false;
		TArray<FTransform> Transforms;
		TArray<float> Colors;
	};

	// Creates a transient instance component attached to the actor root (not saved in the level). Change Movable to Static only if the
	// scene is never rebuilt at runtime.
	template <class T>
	T* MakeComp(AActor* Owner, const FString& Name)
	{
		T* C = NewObject<T>(Owner, FName(*Name), RF_Transient);
		C->CreationMethod = EComponentCreationMethod::Instance;
		Owner->AddInstanceComponent(C);
		C->SetupAttachment(Owner->GetRootComponent());
		C->SetMobility(EComponentMobility::Movable);
		return C;
	}

	// Allowed differences under which an instance counts as UNCHANGED by an incremental update. They are compared against what the last build WROTE to the engine (the cache), per
	// channel with its own unit: translation in cm (1e-3 cm = 10 micrometres, invisible, but it keeps float noise from touching thousands of instances), rotation as the angle
	// between the two quaternions in radians (1e-5 rad = 0.0006 degrees), scale as a plain factor (1e-5 of the mesh size). Tunable.
	constexpr double kMoveToleranceCm = 1.0e-3;
	constexpr double kRotToleranceRad = 1.0e-5;
	constexpr double kScaleTolerance = 1.0e-5;

	// True when the new transform differs from the cached one by more than the tolerances above (translation cm, rotation angle, scale - each on its own). Tunable: the three constants.
	bool TransformChanged(const FTransform& NewX, const FTransform& Cached)
	{
		return (NewX.GetTranslation() - Cached.GetTranslation()).GetAbsMax() > kMoveToleranceCm
			|| NewX.GetRotation().AngularDistance(Cached.GetRotation()) > kRotToleranceRad
			|| (NewX.GetScale3D() - Cached.GetScale3D()).GetAbsMax() > kScaleTolerance;
	}

	// Brings the instances of an EXISTING bucket to the new build IN PLACE (no ClearInstances, no render state recreation): the first min(old, new) instances get the new
	// transform / colour only when it differs from what the engine holds (the Cache), extra instances at the tail are removed, missing ones are added at the tail. The Cache is
	// updated ONLY for the instances that were really written, so a difference below the tolerance can never add up over many rebuilds. The engine then updates only the
	// changed instances (instance data manager; bounds and the physics body of an instance are refreshed by BatchUpdateInstancesTransforms itself, a full render-state
	// recreation is not needed - the test Incremental checks bounds and traces). The result equals a full refill (the test Incremental). Counters: instances moved / added /
	// removed. Manually changeable: the tolerances above.
	void UpdateBucketInPlace(UInstancedStaticMeshComponent* C, const TArray<FTransform>& NewX, const TArray<float>& NewColors, APSSceneActor::FBucketCache& Cache,
		int32& Moved, int32& Added, int32& Removed)
	{
		const int32 StartMoved = Moved, StartAdded = Added, StartRemoved = Removed;
		const int32 N = NewX.Num();
		const int32 Old = Cache.Transforms.Num();
		const int32 Common = FMath::Min(N, Old);
		// Runs of consecutive moved instances go to the engine in ONE batch call (one bounds invalidation and one Modify per run instead of per instance); the cache takes the
		// new transforms of the run only here, when they are written.
		int32 RunStart = INDEX_NONE;
		const auto FlushRun = [&](int32 EndExclusive)
		{
			if (RunStart == INDEX_NONE) return;
			C->BatchUpdateInstancesTransforms(RunStart, TArrayView<const FTransform>(NewX.GetData() + RunStart, EndExclusive - RunStart), /*bWorldSpace=*/false, /*bMarkRenderStateDirty=*/false, /*bTeleport=*/true);
			for (int32 I = RunStart; I < EndExclusive; I++) Cache.Transforms[I] = NewX[I];
			RunStart = INDEX_NONE;
		};
		for (int32 I = 0; I < Common; I++)
		{
			const bool bMoved = TransformChanged(NewX[I], Cache.Transforms[I]);
			const float* NC = &NewColors[I * kCustomFloats];
			float* OC = &Cache.Colors[I * kCustomFloats];
			const bool bColor = NC[0] != OC[0] || NC[1] != OC[1] || NC[2] != OC[2];
			if (bMoved) { if (RunStart == INDEX_NONE) RunStart = I; }
			else FlushRun(I);
			if (bColor)
			{
				C->SetCustomData(I, MakeArrayView(NC, kCustomFloats), false);
				for (int32 K = 0; K < kCustomFloats; K++) OC[K] = NC[K];
			}
			if (bMoved || bColor) Moved++;
		}
		FlushRun(Common);
		if (Old > N)
		{
			TArray<int32> Tail; // highest index first: removing from the end never renumbers the instances that stay
			for (int32 I = Old - 1; I >= N; I--) Tail.Add(I);
			C->RemoveInstances(Tail, /*bInstanceArrayAlreadySortedInReverseOrder=*/true);
			Cache.Transforms.SetNum(N);
			Cache.Colors.SetNum(N * kCustomFloats);
			Removed += Old - N;
		}
		else if (N > Old)
		{
			TArray<FTransform> Extra;
			Extra.Append(NewX.GetData() + Old, N - Old);
			C->AddInstances(Extra, /*bShouldReturnIndices=*/false, /*bWorldSpace=*/false, /*bUpdateNavigation=*/false);
			for (int32 I = Old; I < N; I++) C->SetCustomData(I, MakeArrayView(&NewColors[I * kCustomFloats], kCustomFloats), false);
			Cache.Transforms.Append(Extra);
			Cache.Colors.Append(NewColors.GetData() + Old * kCustomFloats, (N - Old) * kCustomFloats);
			Added += N - Old;
		}
		// The engine keeps the per-instance data and the physics bodies up to date by itself (the data manager and UpdateInstanceBodyTransform), but the stored bounds of the component are
		// only recomputed lazily and were found stale after a pure in-place update (test Incremental, culling would use the old size): recompute them and send them to the render thread
		// (a transform update of the primitive - NOT a render-state recreation). Only when something changed.
		if (Moved + Added + Removed > StartMoved + StartAdded + StartRemoved)
		{
			C->UpdateBounds();
			C->MarkRenderTransformDirty();
		}
	}

	// Destroys a component and frees its name first (a destroyed component keeps its name until GC, which would break NewObject with the same name).
	void KillComp(UActorComponent* C)
	{
		if (!IsValid(C)) return;
		C->Rename(*(FString(TEXT("TRASH_")) + MakeUniqueObjectName(C->GetOuter(), C->GetClass()).ToString()), nullptr, REN_DontCreateRedirectors | REN_NonTransactional);
		C->DestroyComponent();
	}

}

// Constructor: root component + defaults of H / D / W from the scene definition. Nothing to tune (edit the UPROPERTY defaults in the header for the other settings).
APSSceneActor::APSSceneActor()
{
	PrimaryActorTick.bCanEverTick = false;
	USceneComponent* Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	Root->SetMobility(EComponentMobility::Movable);
	SetRootComponent(Root);

	const FPSParams Defaults = PSDefaults(PSWell::GetSceneDef());
	if (const double* V = Defaults.Find(TEXT("H"))) H = *V;
	if (const double* V = Defaults.Find(TEXT("D"))) D = *V;
	if (const double* V = Defaults.Find(TEXT("W"))) W = *V;
}

// Path of a mesh asset ("SM_PS_Cube" -> "/ParametricScenes/Meshes/SM_PS_Cube.SM_PS_Cube"). Tunable: kMeshDir above.
FString APSSceneActor::MeshPath(const FString& Name)
{
	return FString(kMeshDir) + Name + TEXT(".") + Name;
}

// Path of a material asset ("MI_PS_Stone" -> "/ParametricScenes/Materials/MI_PS_Stone.MI_PS_Stone"). Tunable: kMaterialDir above.
FString APSSceneActor::MaterialPath(const FString& Name)
{
	return FString(kMaterialDir) + Name + TEXT(".") + Name;
}

// Bucket (component) name of a primitive: ISM_<Group>_<Shape>_<Material>[_Decor][_NoShadow]. Decor implies _NoShadow. ShadowMin = the shadow threshold (studs).
FString APSSceneActor::BucketName(const FPSPrimitive& Prim, double ShadowMin)
{
	FString Shape, Mesh;
	ShapeInfo(Prim, Shape, Mesh);
	return FString::Printf(TEXT("ISM_%s_%s_%s%s%s"), *SafeName(Prim.Group), *Shape, *MaterialName(Prim.Material),
		Prim.bDecor ? TEXT("_Decor") : TEXT(""), CastsShadow(Prim, ShadowMin) ? TEXT("") : TEXT("_NoShadow"));
}

// Rules of one primitive for the buckets and for Bake (mesh, material, decor, shadow, collision, linear colour). Manually changeable: the shadow threshold
// (argument, ShadowMinSize of the actor), the helpers above (shape -> mesh, material names).
FPSPartSpec APSSceneActor::DescribePart(const FPSPrimitive& Prim, double ShadowMin)
{
	FPSPartSpec S;
	FString Shape;
	ShapeInfo(Prim, Shape, S.MeshName);
	S.BucketName = BucketName(Prim, ShadowMin);
	S.MaterialName = TEXT("MI_PS_") + MaterialName(Prim.Material);
	S.bDecor = Prim.bDecor;
	S.bCastShadow = CastsShadow(Prim, ShadowMin);
	S.bCollision = !Prim.bDecor;
	S.Color = PartColor(Prim);
	return S;
}

// Static hooks for the editor commands (see the header). Nothing to tune.
FPSSceneActorCommand& APSSceneActor::BakeHook() { static FPSSceneActorCommand H; return H; }
FPSSceneActorCommand& APSSceneActor::UnbakeHook() { static FPSSceneActorCommand H; return H; }

// Details-panel button: runs the editor module's Bake on this actor. Nothing to tune.
void APSSceneActor::Bake()
{
	if (BakeHook().IsBound()) BakeHook().Execute(this);
	else UE_LOG(LogPSScene, Warning, TEXT("Bake is available only in the editor (ParametricScenesEditor module not loaded)"));
}

// Details-panel button: runs the editor module's Unbake on this actor. Nothing to tune.
void APSSceneActor::Unbake()
{
	if (UnbakeHook().IsBound()) UnbakeHook().Execute(this);
	else UE_LOG(LogPSScene, Warning, TEXT("Unbake is available only in the editor (ParametricScenesEditor module not loaded)"));
}

// Sum of instances over all buckets. Nothing to tune.
int32 APSSceneActor::GetInstanceCount() const
{
	int32 N = 0;
	for (const TPair<FString, TObjectPtr<UInstancedStaticMeshComponent>>& P : Buckets)
		if (P.Value) N += P.Value->GetInstanceCount();
	return N;
}

// Text key of everything that influences the picture; OnConstruction skips a rebuild when it did not change. Nothing to tune.
FString APSSceneActor::MakeKey() const
{
	return FString::Printf(TEXT("%.6f|%.6f|%.6f|%.3f|%.3f|%d%d%d%d%d|%08x|%.3f"), H, D, W, KSpot, KPoint, bShowLights, bShowBeam, bShowGround, bAddFixups, bReplacePatches, GroundColor.ToPackedARGB(), ShadowMinSize);
}

// Rebuild in OnConstruction: runs at spawn, level load and after a property change in the details panel (and on a move, where the
// key is unchanged and the components are alive, so nothing happens). A baked actor never rebuilds. Switch off with bAutoRebuild.
void APSSceneActor::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);
	if (IsTemplate() || !GetWorld()) return;
	if (bBaked)
	{
#if WITH_EDITOR
		// After a level reload a baked source must stay hidden in the editor too (bHidden and the collision flag are saved, the editor-hidden flag is not).
		SetIsTemporarilyHiddenInEditor(true);
#endif
		return;
	}
	if (!bAutoRebuild) return;

	bool bAlive = Buckets.Num() > 0 && LastKey == MakeKey();
	for (const TPair<FString, TObjectPtr<UInstancedStaticMeshComponent>>& P : Buckets)
		if (!IsValid(P.Value) || P.Value->GetOwner() != this) { bAlive = false; break; }
	if (!bAlive) Rebuild();
}

// BeginPlay: the safety net of a standalone / cooked game, where OnConstruction of a placed actor is not run and the transient ISM buckets are absent.
// Builds the scene once when nothing is baked, bAutoRebuild is on and there are no buckets (in PIE / the editor they already exist and nothing happens).
// Manually changeable: bAutoRebuild switches the net off.
void APSSceneActor::BeginPlay()
{
	Super::BeginPlay();
	if (!bBaked && bAutoRebuild && Buckets.Num() == 0)
	{
		UE_LOG(LogPSScene, Display, TEXT("BeginPlay: no buckets yet (standalone / cooked game), building the scene"));
		Rebuild();
		LogRuntimeSummary();
	}
}

// Writes one Display line that proves from a log (packaged game, no screenshots) that the scene is alive: parts, buckets, real ISM instance count, lights, beam,
// ground and whether every bucket has finite bounds (no NaN). Called after the BeginPlay safety-net build. Nothing to tune; the line is a diagnostic only.
void APSSceneActor::LogRuntimeSummary() const
{
	int32 Instances = 0;
	bool bFinite = true;
	for (const TPair<FString, TObjectPtr<UInstancedStaticMeshComponent>>& P : Buckets)
	{
		if (!IsValid(P.Value)) { bFinite = false; continue; }
		Instances += P.Value->GetInstanceCount();
		const FBoxSphereBounds B = P.Value->Bounds;
		if (B.Origin.ContainsNaN() || !FMath::IsFinite(B.SphereRadius)) bFinite = false;
	}
	UE_LOG(LogPSScene, Display, TEXT("PSScene: parts=%d (fixups %d, patches %d -> %d) buckets=%d instances=%d lights=%d beams=%d ground=%d finiteBounds=%d H=%g D=%g W=%g"),
		LastPartCount, LastFixupCount, LastPatchesRemoved, LastPatchPartCount, Buckets.Num(), Instances, LastLightCount, LastBeamCount, LastGroundCount, bFinite ? 1 : 0, H, D, W);
}

// Rebuild from the properties H, D, W: Constrain, write the constrained W back, then the full Rebuild(Params). Refused (warning) while bBaked. Nothing to tune.
void APSSceneActor::Rebuild()
{
	if (bBaked)
	{
		UE_LOG(LogPSScene, Warning, TEXT("Rebuild refused on %s: the scene is baked (Unbake first)"), *GetName());
		return;
	}
	FPSParams P;
	P.Add(TEXT("H"), H);
	P.Add(TEXT("D"), D);
	P.Add(TEXT("W"), W);
	const FPSSceneDef& Def = PSWell::GetSceneDef();
	if (Def.Constrain) Def.Constrain(P);
	W = P.FindRef(TEXT("W"));
	Rebuild(P);
}

// The main function: Constrain -> Build -> buckets -> components, lights, beam, ground. Reuses components with the same key.
// Manually changeable: ShadowMinSize (shadow threshold, adapter.ts 2.5), KSpot / KPoint, the show flags, GroundColor,
// collision (BlockAll for solid parts, none for decor - see the collision block), mesh / material names (shape switch below).
void APSSceneActor::Rebuild(const FPSParams& Params)
{
	if (IsTemplate() || !GetWorld()) return;
	if (bBaked)
	{
		UE_LOG(LogPSScene, Warning, TEXT("Rebuild(Params) refused on %s: the scene is baked (Unbake first)"), *GetName());
		return;
	}
	const double T0 = FPlatformTime::Seconds();

	// ---- 1. generator (Constrain first, as the scene requires)
	const FPSSceneDef& Def = PSWell::GetSceneDef();
	FPSParams P = PSDefaults(Def);
	for (const TPair<FString, double>& KV : Params) P.Add(KV.Key, KV.Value);
	if (Def.Constrain) Def.Constrain(P);
	PSFixups::FReport FixReport;
	PSPatches::FReport PatchReport;
	// generator + (bReplacePatches) rocks / tufts instead of the floor patches + (bAddFixups) the support parts; Bake calls the same function
	const FPSSceneOutput Out = PSFixups::BuildScene(Def, P, bAddFixups, &FixReport, bReplacePatches, &PatchReport);
	const double T1 = FPlatformTime::Seconds();

	// ---- 1b. final transforms: PSConvert + the anti z-fighting lift of PSLayers (the same function Bake uses, so Bake == ISM)
	int32 Raised = 0;
	const TArray<FTransform> PartXf = PSLayers::ToUETransforms(Out, &Raised);
	LastRaisedParts = Raised;
	LastLayersMs = (FPlatformTime::Seconds() - T1) * 1000.0;

	// ---- 2. buckets: key = (group, shape or template, material, decor, shadow); transforms only through PSConvert / PSLayers
	TArray<FBucketData> Data;
	TMap<uint64, int32> KeyToBucket;
	TMap<FString, int32> GroupIds, TemplateIds;
	Data.Reserve(kExpectedBuckets);
	KeyToBucket.Reserve(kExpectedBuckets);
	for (int32 PrimIdx = 0; PrimIdx < Out.Prims.Num(); PrimIdx++)
	{
		const FPSPrimitive& Prim = Out.Prims[PrimIdx];
		const bool bShadow = CastsShadow(Prim, ShadowMinSize);
		int32 ShapeCode = kShapeBlock;
		if (Prim.Shape == EPSShape::Cylinder) ShapeCode = kShapeCylinder;
		else if (Prim.Shape == EPSShape::Ball) ShapeCode = kShapeBall;
		else if (Prim.Shape == EPSShape::Template) ShapeCode = kTemplateBase + TemplateIds.FindOrAdd(Prim.Template, TemplateIds.Num());
		if (ShapeCode >= (int32)kShapeCodeLimit) // too many template ids for the key packing: would merge unrelated buckets
		{
			UE_LOG(LogPSScene, Error, TEXT("template '%s' of part %s: shape code %d does not fit into the bucket key (limit %d), part skipped"), *Prim.Template, *Prim.Group, ShapeCode, (int32)kShapeCodeLimit);
			continue;
		}
		const int32 GroupId = GroupIds.FindOrAdd(Prim.Group, GroupIds.Num());
		const uint64 Key = BucketKey(GroupId, ShapeCode, Prim.Material, Prim.bDecor, bShadow);

		int32* Found = KeyToBucket.Find(Key);
		if (!Found)
		{
			// The names, mesh, material and flags depend only on the key, so DescribePart (string building) runs once per bucket, not once per part
			// (measured: it was about a third of the generator-less Rebuild time at 3778 parts). The colour is per part (PartColor).
			const FPSPartSpec Spec = DescribePart(Prim, ShadowMinSize); // the same rules as Bake (one source of truth)
			FBucketData B;
			B.Name = Spec.BucketName;
			B.MeshName = Spec.MeshName;
			B.MatName = Spec.MaterialName; // neon -> MI_PS_Neon (made from M_PS_Neon by the commandlet)
			B.bDecor = Spec.bDecor;
			B.bShadow = bShadow;
			Found = &KeyToBucket.Add(Key, Data.Add(MoveTemp(B)));
		}
		FBucketData& B = Data[*Found];
		B.Transforms.Add(PartXf[PrimIdx]);
		const FLinearColor Color = PartColor(Prim);
		B.Colors.Add(Color.R);
		B.Colors.Add(Color.G);
		B.Colors.Add(Color.B);
	}

	const double T3 = FPlatformTime::Seconds();
	// ---- 3. components: reuse (same name = same key), create the missing, destroy the obsolete
	EnsureAssets();
	TSet<FString> Used;
	int32 Created = 0, Reused = 0, Removed = 0, Parts = 0;
	int32 Moved = 0, AddedInst = 0, RemovedInst = 0; // instance counters of the reused buckets (LastInstancesMoved / Added / Removed)
	for (FBucketData& B : Data)
	{
		UStaticMesh* Mesh = Cast<UStaticMesh>(GetAssetObject(B.MeshName));
		UMaterialInterface* Mat = Cast<UMaterialInterface>(GetAssetObject(B.MatName));
		if (!Mesh || !Mat) // a bucket without its mesh / material is not drawn: say so, the scene would silently lose these parts
		{
			FString Missing;
			if (!Mesh) Missing = B.MeshName;
			if (!Mat) Missing += (Missing.IsEmpty() ? TEXT("") : TEXT(" + ")) + B.MatName;
			UE_LOG(LogPSScene, Error, TEXT("bucket %s skipped (%d parts): %s not loaded (run make_assets.ps1)"), *B.Name, B.Transforms.Num(), *Missing);
			continue;
		}

		UInstancedStaticMeshComponent* C = Buckets.FindRef(B.Name);
		const bool bReuse = IsValid(C) && C->GetOwner() == this && C->GetStaticMesh() == Mesh;
		if (!bReuse)
		{
			KillComp(C);
			C = MakeComp<UInstancedStaticMeshComponent>(this, B.Name);
			C->SetStaticMesh(Mesh);
			C->SetMaterial(0, Mat);
			C->SetNumCustomDataFloats(kCustomFloats);
			C->SetCastShadow(B.bShadow);
			C->SetCanEverAffectNavigation(false);
			// Collision: decor has none (adapter.ts CanCollide = false); everything else blocks. Manually changeable.
			if (B.bDecor) C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			else { C->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName); C->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics); }
			Buckets.Add(B.Name, C);
			Created++;
		}
		FBucketCache& Cache = BucketCache.FindOrAdd(B.Name);
		// Reuse = incremental update in place (see UpdateBucketInPlace). The cache must describe exactly what the component holds; if it does not (never in normal use),
		// the bucket is refilled from scratch like a new one.
		const bool bInPlace = bReuse && Cache.Transforms.Num() == C->GetInstanceCount() && Cache.Colors.Num() == Cache.Transforms.Num() * kCustomFloats;
		if (bInPlace)
		{
			UpdateBucketInPlace(C, B.Transforms, B.Colors, Cache, Moved, AddedInst, RemovedInst);
			Reused++;
		}
		else
		{
			if (bReuse) { C->ClearInstances(); Reused++; }
			C->PreAllocateInstancesMemory(B.Transforms.Num());
			C->AddInstances(B.Transforms, /*bShouldReturnIndices=*/false, /*bWorldSpace=*/false, /*bUpdateNavigation=*/false);
			for (int32 I = 0; I < B.Transforms.Num(); I++)
				C->SetCustomData(I, MakeArrayView(&B.Colors[I * kCustomFloats], kCustomFloats), false);
			Cache.Transforms = B.Transforms;
			Cache.Colors = B.Colors;
			if (!bReuse) C->RegisterComponent();
			else C->MarkRenderStateDirty();
		}
		Used.Add(B.Name);
		Parts += B.Transforms.Num();
	}
	TArray<FString> Obsolete;
	for (const TPair<FString, TObjectPtr<UInstancedStaticMeshComponent>>& KV : Buckets)
		if (!Used.Contains(KV.Key)) Obsolete.Add(KV.Key);
	for (const FString& Name : Obsolete)
	{
		KillComp(Buckets.FindRef(Name));
		Buckets.Remove(Name);
		BucketCache.Remove(Name);
		Removed++;
	}

	const double T4 = FPlatformTime::Seconds();
	// ---- 4. lights, beam, ground
	SyncLights(Out);
	SyncBeams(Out);
	SyncGround(Out);
	LastApplyMs = (T4 - T3) * 1000.0;
	LastFxMs = (FPlatformTime::Seconds() - T4) * 1000.0;

	LastKey = MakeKey();
	LastPartCount = Parts;
	LastFixupCount = FixReport.Added;
	LastPatchesRemoved = PatchReport.Removed;
	LastPatchPartCount = PatchReport.Added;
	LastBucketCount = Buckets.Num();
	LastBucketsCreated = Created;
	LastBucketsReused = Reused;
	LastInstancesMoved = Moved;
	LastInstancesAdded = AddedInst;
	LastInstancesRemoved = RemovedInst;
	LastBucketsRemoved = Removed;
	LastLightCount = LightComps.Num();
	LastBeamCount = BeamComps.Num();
	LastGroundCount = GroundComp ? 1 : 0;
	LastBuildMs = (T1 - T0) * 1000.0;
	LastRebuildMs = (FPlatformTime::Seconds() - T0) * 1000.0;
	UE_LOG(LogPSScene, Verbose, TEXT("Rebuild H=%.0f D=%.0f W=%.0f: %d parts, %d buckets (%d created, %d reused, %d removed), generator %.2f ms, total %.2f ms"),
		P.FindRef(TEXT("H")), P.FindRef(TEXT("D")), P.FindRef(TEXT("W")), Parts, Buckets.Num(), Created, Reused, Removed, LastBuildMs, LastRebuildMs);
}

// Lights: USpotLightComponent / UPointLightComponent via PSConvert::ToUELight (Movable, candelas). Components of the right kind are
// updated in place. Manually changeable: KSpot / KPoint (intensity per Roblox Brightness), Shadows (taken from the scene light).
void APSSceneActor::SyncLights(const FPSSceneOutput& Out)
{
	const int32 N = bShowLights ? Out.Lights.Num() : 0;
	for (int32 I = N; I < LightComps.Num(); I++) KillComp(LightComps[I]);
	LightComps.SetNum(FMath::Min(LightComps.Num(), N));
	for (int32 I = 0; I < N; I++)
	{
		const FPSLight& L = Out.Lights[I];
		const PSConvert::FPSUELight U = PSConvert::ToUELight(L, KSpot, KPoint);
		UClass* Want = U.bIsSpot ? USpotLightComponent::StaticClass() : UPointLightComponent::StaticClass();
		ULocalLightComponent* LC = I < LightComps.Num() ? Cast<ULocalLightComponent>(LightComps[I].Get()) : nullptr;
		const bool bNew = !IsValid(LC) || LC->GetClass() != Want;
		if (bNew)
		{
			KillComp(LC);
			const FString Name = FString::Printf(TEXT("Light_%d_%s"), I, *SafeName(L.Name));
			LC = U.bIsSpot ? static_cast<ULocalLightComponent*>(MakeComp<USpotLightComponent>(this, Name)) : static_cast<ULocalLightComponent*>(MakeComp<UPointLightComponent>(this, Name));
			if (I < LightComps.Num()) LightComps[I] = LC; else LightComps.Add(LC);
		}
		LC->SetRelativeLocationAndRotation(U.Location, U.Rotation);
		LC->IntensityUnits = ELightUnits::Candelas;
		LC->SetLightColor(U.Color, /*bSRGB=*/false);
		LC->SetIntensity((float)U.Intensity);
		LC->SetAttenuationRadius((float)U.AttenuationRadius);
		LC->SetCastShadows(L.Shadows.Get(false));
		if (USpotLightComponent* Spot = Cast<USpotLightComponent>(LC))
		{
			Spot->SetInnerConeAngle(0.0f);
			Spot->SetOuterConeAngle((float)U.OuterConeAngle);
		}
		if (bNew) LC->RegisterComponent();
	}
}

// Beam: SM_PS_BeamCone (cone along +X, 100 cm long, end diameter 100 cm) scaled X = |to - from| * K / 100, Y = Z = W1 * K / 100,
// start at ToUE(from), X axis towards ToUE(to). Colour = BeamColor of the dynamic instance of M_PS_Beam (sRGB -> linear).
// W0 is fixed in the mesh (0.3 / 0.92 of the end width; the test Actor checks that the scene still gives this ratio). Manually changeable: bShowBeam.
void APSSceneActor::SyncBeams(const FPSSceneOutput& Out)
{
	// Degenerate beams (from == to, or no width) are skipped: no NaN rotation / zero scale.
	TArray<const FPSBeam*> Valid;
	if (bShowBeam)
		for (const FPSBeam& Bm : Out.Beams)
			if ((Bm.To - Bm.From).SizeSquared() > kMinBeamLengthSq && Bm.W1 > 0.0) Valid.Add(&Bm);
	const int32 N = Valid.Num();
	for (int32 I = N; I < BeamComps.Num(); I++) KillComp(BeamComps[I]);
	BeamComps.SetNum(FMath::Min(BeamComps.Num(), N));
	if (N == 0) return;
	UStaticMesh* Mesh = Cast<UStaticMesh>(GetAssetObject(TEXT("SM_PS_BeamCone")));
	if (!Mesh) return;
	for (int32 I = 0; I < N; I++)
	{
		const FPSBeam& B = *Valid[I];
		UStaticMeshComponent* C = I < BeamComps.Num() ? BeamComps[I].Get() : nullptr;
		const bool bNew = !IsValid(C);
		if (bNew)
		{
			C = MakeComp<UStaticMeshComponent>(this, FString::Printf(TEXT("Beam_%d_%s"), I, *SafeName(B.Name)));
			C->SetStaticMesh(Mesh);
			C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			C->SetCastShadow(false);
			C->SetCanEverAffectNavigation(false);
			C->CreateDynamicMaterialInstance(0);
			if (I < BeamComps.Num()) BeamComps[I] = C; else BeamComps.Add(C);
		}
		const FVector A = PSConvert::ToUE(B.From), E = PSConvert::ToUE(B.To);
		const double LenScale = (B.To - B.From).Size() * (1.0 + APSSceneActor::kBeamExtendFraction) * PSConvert::K / PSConvert::kUnitMeshCm;
		const double WScale = B.W1 * PSConvert::K / PSConvert::kUnitMeshCm;
		const FQuat Rot = FRotationMatrix::MakeFromX(E - A).ToQuat();
		C->SetRelativeTransform(FTransform(Rot, A, FVector(LenScale, WScale, WScale)));
		if (UMaterialInstanceDynamic* Mid = Cast<UMaterialInstanceDynamic>(C->GetMaterial(0)))
			Mid->SetVectorParameterValue(TEXT("BeamColor"), FLinearColor((float)PSConvert::SRGBToLinear(B.Color.X), (float)PSConvert::SRGBToLinear(B.Color.Y), (float)PSConvert::SRGBToLinear(B.Color.Z)));
		if (bNew) C->RegisterComponent();
	}
}

// Ground ring (paintGround): SM_PS_GroundRing (inner 97.5, outer 258 studs, top at local z = 0) with MI_PS_Grass; ONE instance,
// created once - later rebuilds only move the component to Z = ground.Y * K - kGroundSinkCm (paintGround also caches; the sink is the one deliberate
// difference from Roblox, see PSConvert.h kGroundSinkCm). If the scene ever changes
// Inner / Outer the baked mesh no longer matches: a warning is logged. Manually changeable: GroundColor, bShowGround.
void APSSceneActor::SyncGround(const FPSSceneOutput& Out)
{
	if (!bShowGround || !Out.Ground.IsSet())
	{
		if (GroundComp) { KillComp(GroundComp); GroundComp = nullptr; }
		return;
	}
	const FPSGroundRing& G = Out.Ground.GetValue();
	if (!FMath::IsNearlyEqual(G.Inner, PSWell::GroundRing::Inner, kGroundRingTolerance) || !FMath::IsNearlyEqual(G.Outer, PSWell::GroundRing::Outer, kGroundRingTolerance))
		UE_LOG(LogPSScene, Warning, TEXT("ground ring %.3f..%.3f differs from the baked mesh %.3f..%.3f; re-run PSMakeAssets"), G.Inner, G.Outer, PSWell::GroundRing::Inner, PSWell::GroundRing::Outer);

	const FLinearColor Lin(PSConvert::SRGBToLinear(GroundColor.R / kColorByteMax), PSConvert::SRGBToLinear(GroundColor.G / kColorByteMax), PSConvert::SRGBToLinear(GroundColor.B / kColorByteMax));
	if (!IsValid(GroundComp))
	{
		UStaticMesh* Mesh = Cast<UStaticMesh>(GetAssetObject(TEXT("SM_PS_GroundRing")));
		UMaterialInterface* Mat = Cast<UMaterialInterface>(GetAssetObject(TEXT("MI_PS_Grass")));
		if (!Mesh || !Mat) return;
		GroundComp = MakeComp<UInstancedStaticMeshComponent>(this, TEXT("Ground"));
		GroundComp->SetStaticMesh(Mesh);
		GroundComp->SetMaterial(0, Mat);
		GroundComp->SetNumCustomDataFloats(kCustomFloats);
		GroundComp->SetCastShadow(false);
		GroundComp->SetCanEverAffectNavigation(false);
		GroundComp->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
		GroundComp->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
		GroundComp->AddInstance(FTransform::Identity, /*bWorldSpace=*/false);
		GroundComp->RegisterComponent();
	}
	const float Rgb[kCustomFloats] = { Lin.R, Lin.G, Lin.B };
	GroundComp->SetCustomData(0, MakeArrayView(Rgb, kCustomFloats), true);
	// Height through PSConvert (Roblox up = Y): (0, 0, G.Y * K - kGroundSinkCm). The sink keeps the ring top out of the plane of the forest slab tops (z-fighting).
	GroundComp->SetRelativeLocation(PSConvert::ToUEGroundRing(G.Y));
}

// Names of all assets of the adapter: 10 meshes (with the PSPatches rocks / tuft) + 9 materials (MI_PS_<Material>). Change together with PSMakeAssets.
TArray<FString> APSSceneActor::AllAssetNames()
{
	TArray<FString> Names = { TEXT("SM_PS_Cube"), TEXT("SM_PS_Sphere"), TEXT("SM_PS_Cylinder"), TEXT("SM_PS_ArchBlock"), TEXT("SM_PS_Transom"), TEXT("SM_PS_BeamCone"), TEXT("SM_PS_GroundRing"),
		PSPatches::kRockMeshes[0], PSPatches::kRockMeshes[1], PSPatches::kTuftMesh };
	for (const TCHAR* M : { TEXT("Stone"), TEXT("Wood"), TEXT("Grass"), TEXT("Leafy"), TEXT("Ground"), TEXT("Metal"), TEXT("Fabric"), TEXT("Plastic"), TEXT("Neon") })
		Names.Add(FString(TEXT("MI_PS_")) + M);
	return Names;
}

// Loads every adapter asset into the Assets map (hard references, saved with the level so the cooker packs them). Missing assets are logged.
// Nothing to tune.
void APSSceneActor::EnsureAssets()
{
	for (const FString& Name : AllAssetNames()) GetAssetObject(Name);
}

// One asset by name ("SM_PS_Cube"): from the Assets map, else loaded from /ParametricScenes/Meshes|Materials and stored. Null + error log if missing.
UObject* APSSceneActor::GetAssetObject(const FString& Name)
{
	if (const TObjectPtr<UObject>* Hit = Assets.Find(Name)) if (IsValid(Hit->Get())) return Hit->Get();
	const FString Path = Name.StartsWith(TEXT("SM_")) ? MeshPath(Name) : MaterialPath(Name);
	UObject* Obj = LoadObject<UObject>(nullptr, *Path, nullptr, LOAD_Quiet | LOAD_NoWarn);
	if (!Obj) { UE_LOG(LogPSScene, Error, TEXT("asset not found: %s (run adapters/unreal/scripts/make_assets.ps1)"), *Path); return nullptr; }
	Assets.Add(Name, Obj);
	return Obj;
}
