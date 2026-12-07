// Scene actor of the Unreal adapter. Counterpart of buildModel + paintGround in adapters/roblox/src/shared/adapter.ts
// (docs/ue-port/spec.md sections 1, 2, 4): runs the Well Sanctuary generator (Constrain -> Build) and draws the result
// with one UInstancedStaticMeshComponent per bucket (group x shape/template x material x decor x shadow), lights, the beam
// and the grass ring. Transforms come ONLY from PSConvert (Roblox axes -> UE); this file never swaps axes itself.
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Adapter/PSConvert.h"
#include "Core/PSScene.h"
#include "PSSceneActor.generated.h"

class UInstancedStaticMeshComponent;
class UStaticMeshComponent;
class ULightComponent;
class UMaterialInstanceDynamic;
class APSSceneActor;

/** Command hook for the editor-only Bake / Unbake (bound by the ParametricScenesEditor module, so the runtime module never links editor code). */
DECLARE_DELEGATE_OneParam(FPSSceneActorCommand, APSSceneActor*);

/**
 * How one primitive is drawn by the adapter: the single source of the rules shared by the ISM buckets (Rebuild) and the Bake actors.
 * Filled by APSSceneActor::DescribePart. Nothing to tune here; the rules are the helpers in PSSceneActor.cpp (ShapeInfo, CastsShadow, MaterialName).
 */
struct PARAMETRICSCENESRUNTIME_API FPSPartSpec
{
	/** Bucket (ISM component) name ISM_<Group>_<Shape>_<Material>[_Decor][_NoShadow]. */
	FString BucketName;
	/** Mesh asset (SM_PS_Cube / Cylinder / Sphere / ArchBlock / Transom) and material asset (MI_PS_<Material>). */
	FString MeshName;
	FString MaterialName;
	/** Decor part: no collision, no shadow. */
	bool bDecor = false;
	/** Casts a shadow: !decor && max(size) > ShadowMin. */
	bool bCastShadow = false;
	/** Blocks (BlockAll, QueryAndPhysics): every part except decor. */
	bool bCollision = true;
	/** Linear RGB (sRGB -> linear): PerInstanceCustomData of the ISM, CustomPrimitiveData[0..2] of a baked actor. */
	FLinearColor Color = FLinearColor::White;
};

/**
 * Well Sanctuary in the level. Tag/label "PS_WellSanctuary" is set by whoever places it (level L_WellSanctuary).
 * Rebuild() regenerates the scene; the actor also rebuilds itself in OnConstruction (spawn, level load, a property edited in the
 * details panel) and, as a safety net, in BeginPlay (standalone game) unless bAutoRebuild is off. Components are transient (not saved in the
 * level): the level stores only the parameters. While bBaked is set every Rebuild is refused with a warning (the baked actors are the picture).
 */
UCLASS(BlueprintType, meta = (DisplayName = "PS Scene Actor"))
class PARAMETRICSCENESRUNTIME_API APSSceneActor : public AActor
{
	GENERATED_BODY()

public:
	/**
	 * The beam cone is made LONGER than the Roblox beam by this fraction of |to - from|, along the same axis (from stays, the end moves past `to`). Reason: the cone end is a ring
	 * perpendicular to a slanted axis, so its upper half would hang in the air about 10 studs above the floor; past `to` the cone sinks into the floor and the well and is cut by
	 * the geometry. The fade ramp in M_PS_Beam is stretched to match (keys in the commandlet; they follow this constant, then run make_assets.ps1). 0 = exactly the Roblox length.
	 * The limit is the end of the tail axis: with 0.15 it leaves the well and hangs under the courtyard floor at D = 180 (tail end 11 studs below `to`, floor slab bottom at -0.6 stud);
	 * the test ParametricScenes.BeamTail finds the largest fraction without such a point (0.103 over the grid H 44 / 64, D 90 / 120 / 180, W 18 / 22 / 36), so 0.10. Manually changeable (keep it <= the test result).
	 */
	static constexpr double kBeamExtendFraction = 0.10;

	/** Default of ShadowMinSize: the shadow rule of adapter.ts (part.CastShadow = !decor && max(size) > 2.5). */
	static constexpr double DefaultShadowMinSize = 2.5;

	/** Constructor: creates the root and takes H / D / W defaults from the scene definition (ParamDef.Default). Nothing to tune here. */
	APSSceneActor();

	// ---- parameters (ParamDef of PSWell::GetSceneDef): ranges are those of the sliders; W is clamped by Constrain.

	/** Wall height, studs (slider 36..64, default 44). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Params", meta = (ClampMin = "36", ClampMax = "64"))
	double H = 44.0;

	/** Courtyard diameter, studs (slider 90..180, default 120). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Params", meta = (ClampMin = "90", ClampMax = "180"))
	double D = 120.0;

	/** Well diameter, studs (slider 12..36, default 22). Constrain shrinks it if it does not fit into the courtyard. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Params", meta = (ClampMin = "12", ClampMax = "36"))
	double W = 22.0;

	// ---- adapter settings

	/** Spot-light intensity (candelas) per Roblox Brightness unit. Calibrate by eye; not parity-critical. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Lights")
	double KSpot = PSConvert::KLightSpotDefault;

	/** Point-light intensity (candelas) per Roblox Brightness unit. Calibrate by eye; not parity-critical. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Lights")
	double KPoint = PSConvert::KLightPointDefault;

	/** Create the light components of the scene. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Show")
	bool bShowLights = true;

	/** Create the light shaft (cone mesh with M_PS_Beam). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Show")
	bool bShowBeam = true;

	/** Create the grass ring around the scene (the Roblox Terrain counterpart). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Show")
	bool bShowGround = true;

	/**
	 * sRGB colour of the grass ring. The scene has no ground colour. (106, 127, 63) is my ASSUMPTION of the default colour of Roblox terrain
	 * grass (Terrain:GetMaterialColor(Enum.Material.Grass) in a new place): to be checked against Studio, change here if it differs.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Show")
	FColor GroundColor = FColor(106, 127, 63);

	/** Shadow threshold, studs: a part casts a shadow when it is not decor and its largest side is above this (adapter.ts: > 2.5). Part of the bucket name (_NoShadow). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Show", meta = (ClampMin = "0"))
	double ShadowMinSize = DefaultShadowMinSize;

	/**
	 * Add the support parts of Adapter/PSFixups.h: a few short wooden parts (2 bars + 2 clamp plates on the Hoist, 2 tie beams on the Walkway) under the free ends that the
	 * generator leaves hanging in the air. The Roblox scene does not have them. false = exactly the Roblox scene (the generator output, nothing appended). Part of the rebuild key.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Show")
	bool bAddFixups = true;

	/**
	 * Replace the forest-floor patches of the generator (flattened ellipsoids "Patch") by rocks (earth patches) and grass tufts (grass patches), Adapter/PSPatches.h.
	 * The Roblox scene keeps the ellipsoids. false = the generator patches as they are. Part of the rebuild key.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Show")
	bool bReplacePatches = true;

	/** Rebuild in OnConstruction / BeginPlay (spawn, load, property change, move). Switch off to rebuild only by hand (Rebuild button). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PS|Show")
	bool bAutoRebuild = true;

	// ---- statistics of the last Rebuild (read only; used by the tests and by the panel text "N parts - X ms")

	/** Number of primitives drawn (instances in all buckets). Counts the PSFixups and PSPatches parts too: the generator's part count is LastPartCount - LastFixupCount - LastPatchPartCount + LastPatchesRemoved (the number the panel shows is LastPartCount). */
	UPROPERTY(VisibleAnywhere, Transient, Category = "PS|Stats")
	int32 LastPartCount = 0;

	/** Support parts (PSFixups) among LastPartCount in the last Rebuild; 0 when bAddFixups is off. */
	UPROPERTY(VisibleAnywhere, Transient, Category = "PS|Stats")
	int32 LastFixupCount = 0;

	/** PSPatches in the last Rebuild: generator patches removed and rocks / tufts added (0 / 0 when bReplacePatches is off). LastPartCount counts the added parts, not the removed ones. */
	UPROPERTY(VisibleAnywhere, Transient, Category = "PS|Stats")
	int32 LastPatchesRemoved = 0;
	UPROPERTY(VisibleAnywhere, Transient, Category = "PS|Stats")
	int32 LastPatchPartCount = 0;

	/** Number of ISM buckets alive after the last Rebuild. */
	UPROPERTY(VisibleAnywhere, Transient, Category = "PS|Stats")
	int32 LastBucketCount = 0;

	/** Buckets created / reused / removed by the last Rebuild (reuse = same key, instances updated IN PLACE, see LastInstancesMoved). */
	UPROPERTY(VisibleAnywhere, Transient, Category = "PS|Stats")
	int32 LastBucketsCreated = 0;
	UPROPERTY(VisibleAnywhere, Transient, Category = "PS|Stats")
	int32 LastBucketsReused = 0;
	UPROPERTY(VisibleAnywhere, Transient, Category = "PS|Stats")
	int32 LastBucketsRemoved = 0;

	/**
	 * Instances of REUSED buckets changed by the last Rebuild: moved (transform and / or colour differs from the last build), added at the tail, removed from the tail. The
	 * unchanged ones are not touched at all (no render update, no physics update); the render state of a reused bucket is never recreated (it used to be: Clear + Add + dirty).
	 */
	UPROPERTY(VisibleAnywhere, Transient, Category = "PS|Stats")
	int32 LastInstancesMoved = 0;
	UPROPERTY(VisibleAnywhere, Transient, Category = "PS|Stats")
	int32 LastInstancesAdded = 0;
	UPROPERTY(VisibleAnywhere, Transient, Category = "PS|Stats")
	int32 LastInstancesRemoved = 0;

	/** Time of Constrain + Build alone, ms. */
	UPROPERTY(VisibleAnywhere, Transient, Category = "PS|Stats")
	double LastBuildMs = 0.0;

	/** Time of the whole Rebuild (generator + bucketing + components), ms. Target: about 30 ms for 3800 parts in the editor. */
	UPROPERTY(VisibleAnywhere, Transient, Category = "PS|Stats")
	double LastRebuildMs = 0.0;

	/** Parts whose top was lifted by PSLayers (visible faces closer than PSLayers::kMinGapCm) in the last Rebuild, and the time of that pass, ms. */
	UPROPERTY(VisibleAnywhere, Transient, Category = "PS|Stats")
	int32 LastRaisedParts = 0;
	UPROPERTY(VisibleAnywhere, Transient, Category = "PS|Stats")
	double LastLayersMs = 0.0;

	/** Time of the bucket (components) step of the last Rebuild, ms: the instance updates, without the generator, the layers pass, bucketing and the lights / beam / ground. */
	UPROPERTY(VisibleAnywhere, Transient, Category = "PS|Stats")
	double LastApplyMs = 0.0;
	/** Time of the lights + beam + ground step of the last Rebuild, ms. */
	UPROPERTY(VisibleAnywhere, Transient, Category = "PS|Stats")
	double LastFxMs = 0.0;

	/** Number of lights / beams / 1 if the ground ring exists after the last Rebuild. */
	UPROPERTY(VisibleAnywhere, Transient, Category = "PS|Stats")
	int32 LastLightCount = 0;
	UPROPERTY(VisibleAnywhere, Transient, Category = "PS|Stats")
	int32 LastBeamCount = 0;
	UPROPERTY(VisibleAnywhere, Transient, Category = "PS|Stats")
	int32 LastGroundCount = 0;

	// ---- operations

	/**
	 * Regenerates the scene from H, D, W (Constrain is applied first; the constrained W is written back to the property).
	 * Same-key buckets are reused and updated IN PLACE (only the changed instances are written, extra ones removed from the tail, missing ones added; no ClearInstances, no render-state recreation), obsolete buckets are destroyed, the grass ring is only moved.
	 * Does nothing (warning) while bBaked. Manually changeable: the properties above.
	 */
	UFUNCTION(BlueprintCallable, CallInEditor, Category = "PS")
	void Rebuild();

	/**
	 * Regenerates the scene from an explicit parameter set (keys H, D, W; missing keys take the defaults), e.g. from the panel sliders
	 * or the tests. Does not change the H / D / W properties (except through Rebuild()). Does nothing (warning) while bBaked. C++ only.
	 */
	void Rebuild(const FPSParams& Params);

	// ---- Bake (editor only; the work is done by the ParametricScenesEditor module, see Bake/PSBake.h)

	/** Replaces the scene by StaticMeshActors (one per part) + light / beam / ground actors; this actor is hidden and stops auto-rebuilding. Details-panel button; console: ps.Bake. */
	UFUNCTION(CallInEditor, Category = "PS|Bake")
	void Bake();

	/** Removes the baked actors of this scene and brings the scene actor back (visible, collision, auto-rebuild as before). Console: ps.Unbake. */
	UFUNCTION(CallInEditor, Category = "PS|Bake")
	void Unbake();

	/** Hooks bound by the editor module at startup (Bake / Unbake only log a warning while unbound, e.g. in a packaged game). */
	static FPSSceneActorCommand& BakeHook();
	static FPSSceneActorCommand& UnbakeHook();

	/** True after Bake: the actor is hidden, does not rebuild in OnConstruction / BeginPlay, Rebuild() refuses (warning); the panel, R and V are inactive. Set / cleared by the editor module. */
	UPROPERTY(VisibleAnywhere, Category = "PS|Bake")
	bool bBaked = false;

	/** CustomPrimitiveData index of the colour of a baked actor (vector parameter BakeColor of M_PS_Base / M_PS_Neon). One constant for the commandlet, Bake and the tests. */
	static constexpr int32 BakeColorPrimitiveIndex = 0;

	/** Collision flag of the actor before Bake (bActorEnableCollision), restored by Unbake. */
	UPROPERTY(VisibleAnywhere, AdvancedDisplay, Category = "PS|Bake")
	bool bActorCollisionBeforeBake = true;

	/** bAutoRebuild before Bake, restored by Unbake. */
	UPROPERTY(VisibleAnywhere, AdvancedDisplay, Category = "PS|Bake")
	bool bAutoRebuildBeforeBake = true;

	/** All instances of all buckets (sum of GetInstanceCount). */
	int32 GetInstanceCount() const;

	/** Buckets by component name (ISM_<Group>_<Shape>_<Material>[_Decor][_NoShadow]). Read only; for the tests and tools. */
	const TMap<FString, TObjectPtr<UInstancedStaticMeshComponent>>& GetBuckets() const { return Buckets; }

	/** Light, beam and ground-ring components of the last Rebuild. */
	const TArray<TObjectPtr<ULightComponent>>& GetLights() const { return LightComps; }
	const TArray<TObjectPtr<UStaticMeshComponent>>& GetBeams() const { return BeamComps; }
	UInstancedStaticMeshComponent* GetGround() const { return GroundComp; }

	/** Rules of drawing one primitive (mesh, material, shadow, collision, linear colour); same function for the buckets and Bake. ShadowMin = shadow threshold, studs. */
	static FPSPartSpec DescribePart(const FPSPrimitive& Prim, double ShadowMin = DefaultShadowMinSize);

	/** Component name of the bucket a primitive goes to: ISM_<Group>_<Shape>_<Material>[_Decor][_NoShadow] (shadow rule: !decor && max(size) > 2.5). */
	static FString BucketName(const FPSPrimitive& Prim, double ShadowMin = DefaultShadowMinSize);

	/** Mesh asset paths and material names used by the adapter (constants in the .cpp: /ParametricScenes/Meshes/SM_PS_*, /Materials/MI_PS_*). */
	static FString MeshPath(const FString& Name);
	static FString MaterialPath(const FString& Name);

	/** Assets the adapter draws with: name (SM_PS_Cube, MI_PS_Stone, ...) -> object. Filled by Rebuild (EnsureAssets) and SAVED WITH THE LEVEL: the level then holds hard references, so the cooker packs all meshes and materials into a packaged game. */
	const TMap<FString, TObjectPtr<UObject>>& GetAssets() const { return Assets; }

	/** Names of all adapter assets (7 meshes SM_PS_*, 9 materials MI_PS_*): the list EnsureAssets loads. Change together with the commandlet. */
	static TArray<FString> AllAssetNames();

protected:
	/** Rebuilds when bAutoRebuild is on and the parameters or components changed since the last Rebuild. Nothing to tune. */
	virtual void OnConstruction(const FTransform& Transform) override;

	/**
	 * Safety net for a standalone / cooked game: OnConstruction of a level actor does not run there and the ISM components are transient, so the scene
	 * would stay empty. Rebuilds once when the actor is not baked, bAutoRebuild is on and no bucket exists yet. Nothing to tune.
	 */
	virtual void BeginPlay() override;

	/** Logs one summary line (parts, buckets, instances, finite bounds); a diagnostic for packaged builds, see BeginPlay. */
	void LogRuntimeSummary() const;

private:
	/** Hard references to the meshes and materials (see GetAssets). Empty in the class defaults on purpose: an instance whose map is filled differs from the defaults, so the level saves the references (a map equal to the CDO would not be saved and the cooker would not see it). */
	UPROPERTY(EditAnywhere, Category = "PS|Assets")
	TMap<FString, TObjectPtr<UObject>> Assets;

	/** Bucket components by name. */
	UPROPERTY(Transient)
	TMap<FString, TObjectPtr<UInstancedStaticMeshComponent>> Buckets;

	UPROPERTY(Transient)
	TArray<TObjectPtr<ULightComponent>> LightComps;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UStaticMeshComponent>> BeamComps;

	UPROPERTY(Transient)
	TObjectPtr<UInstancedStaticMeshComponent> GroundComp;

	/** Transforms and colours (3 floats per instance) written to a bucket by the last Rebuild: the incremental update compares the new build against them (the engine hides its own copy). */
public:
	struct FBucketCache
	{
		TArray<FTransform> Transforms;
		TArray<float> Colors;
	};
private:
	TMap<FString, FBucketCache> BucketCache;

	/** Key of the parameters of the last Rebuild (H, D, W, KSpot, KPoint, flags, ground colour) - OnConstruction skips identical ones. */
	FString LastKey;

	/** Creates / updates / removes the light components from Out.Lights (ToUELight; bShowLights, KSpot, KPoint). */
	void SyncLights(const FPSSceneOutput& Out);
	/** Creates / updates / removes the beam cones from Out.Beams (bShowBeam); skips degenerate beams (from == to, W1 <= 0). */
	void SyncBeams(const FPSSceneOutput& Out);
	/** Creates the grass ring once and then only moves it to ground.Y (bShowGround, GroundColor). */
	void SyncGround(const FPSSceneOutput& Out);
	/** Text key of everything that changes the picture (H, D, W, KSpot, KPoint, ShadowMinSize, show flags, GroundColor). */
	FString MakeKey() const;
	/** Loads every adapter asset into Assets (hard references); logs the missing ones. */
	void EnsureAssets();
	/** Asset from Assets by name, loaded and stored on first use; null (and an error log) if missing. */
	UObject* GetAssetObject(const FString& Name);
};
