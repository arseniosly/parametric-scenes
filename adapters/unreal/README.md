# Unreal adapter (UE 5.8)

A hand-made C++ port of the Well Sanctuary generator. `packages/core` and `packages/scene-well` are ported
line by line: the same names, the same order of RNG calls, the same primitives. The scene is built at runtime
and drawn with instanced meshes. The `packages/` sources stay the only source of truth. Coordinates are converted
once, on output (`PSConvert`), so the generator code does not know about Unreal axes.

Parity with the Roblox adapter is checked against `test/expected.json` (see `docs/ue-port/parity.md`).

| File | What it does |
| --- | --- |
| `Plugins/ParametricScenes/ParametricScenes.uplugin` | Plugin descriptor: modules `ParametricScenesRuntime` and `ParametricScenesEditor`, depends on EnhancedInput and Niagara |
| `Source/ParametricScenesRuntime/Public\|Private/Core/` | `PSCFrame`, `PSRng`, `PSEmitter`, `PSScene` — port of `packages/core` |
| `Source/ParametricScenesRuntime/Public\|Private/Scenes/` | `PSWellSanctuary` — port of `packages/scene-well` (build, views, preview, constrain) |
| `Source/ParametricScenesRuntime/Public\|Private/Adapter/` | `PSConvert` (Roblox → UE), `APSSceneActor` (ISM buckets, lights, beam, ground ring), `PSFixups` (support parts), `PSPatches` (rocks / tufts instead of the floor patches), `PSSceneActorChecks.h` (actor checks shared by the Runtime and Editor tests) |
| `Source/ParametricScenesRuntime/Public\|Private/View/` | `APSViewController` (views, fly, spin, free camera, preview, keys), `FPSPreviewPlayer`, `APSGameMode` |
| `Source/ParametricScenesRuntime/Public\|Private/UI/` | `UPSPanelWidget` (title, stats, sliders, − / +, Storm / Lightning row), `FPSRebuildThrottle` |
| `Source/ParametricScenesRuntime/Public\|Private/Weather/` | `APSStormActor` — thunderstorm: clouds, rain, splashes, lightning, wet surfaces (T13) |
| `Source/ParametricScenesRuntime/Public/Tests/` | `PSTestUtil.h` — finds and parses `expected.json` (used by the tests of both modules) |
| `Source/ParametricScenesRuntime/Private/Tests/` | Runtime tests: `Parity.*`, `Actor`, `View`, `Preview`, `Panel`, `BakedGuard`, `Patches`, `Storm*` |
| `Source/ParametricScenesEditor/Private/Commandlets/` | `PSMakeAssets` — meshes, materials, `WBP_PS_Panel`, the level; `PSWeatherAssets` — the storm assets (MPC, cloud / rain / splash / bolt materials, Niagara systems) |
| `Source/ParametricScenesEditor/Private/Bake/` | Bake / Unbake: current scene → StaticMeshActors |
| `Source/ParametricScenesEditor/Private/Tests/` | Editor tests: `Assets`, `Bake`, `BakeLevel`, `ActorLevel` |
| `Plugins/ParametricScenes/Content/` | `SM_PS_*` meshes, `M_PS_*` / `MI_PS_*` materials, `WBP_PS_Panel`, `IA_PS_*` / `IMC_PS` inputs, `Maps/L_WellSanctuary`, `ps_assets.stamp`; storm: `Materials/MPC_PS_Weather`, `M_PS_StormClouds`, `M_PS_Rain`, `M_PS_Splash`, `M_PS_Bolt`, `FX/NS_PS_Rain`, `FX/NS_PS_Splash` |
| `scripts/link_plugin.ps1` | Junction `<UE project>\Plugins\ParametricScenes` → this folder |
| `scripts/make_assets.ps1` | Runs the `PSMakeAssets` commandlet with the editor closed |
| `test/dump_expected.ts` | Reference dump from the TypeScript core (Node 22.6+) |
| `test/expected.json` | References: checksums, groups, RNG, views, preview script |

## Setup

1. Close the editor of the project.
2. Link the plugin (junction, nothing is copied):
   ```powershell
   adapters/unreal/scripts/link_plugin.ps1 -ProjectDir "D:\Unreal Projects\Parametric\ParametricScene"
   ```
   If `Plugins\ParametricScenes` already exists, the script changes nothing: it reports "Already linked" (exit 0),
   or warns and exits 1 if the folder or junction points elsewhere.
3. Build the editor target (editor closed), after any change in C++:
   ```bat
   "<UE 5.8>\Engine\Build\BatchFiles\Build.bat" ParametricSceneEditor Win64 Development -Project="<path>\ParametricScene.uproject" -WaitMutex -NoHotReloadFromIDE
   ```
   `-Project` is required (project target). `-NoHotReloadFromIDE` keeps UBT from refusing to build when a leftover
   editor process (e.g. a Project Browser window) still holds Live Coding; this is the command used for every build of the port.
4. Create or refresh the assets (editor closed):
   ```powershell
   adapters/unreal/scripts/make_assets.ps1            # regenerates only if generator sources changed (ps_assets.stamp)
   adapters/unreal/scripts/make_assets.ps1 -ForceLevel # also recreates L_WellSanctuary (default: an existing level is kept)
   ```
   `-ForceAssets` regenerates meshes and materials always; `-WriteStamp` only records the current signature after an
   edit that does not change the assets. The exit code is 0 when the commandlet reports `errors = 0`; the log is
   `Plugins/ParametricScenes/Saved/Logs/PSMakeAssets.log`.

## Usage

- Open `/ParametricScenes/Maps/L_WellSanctuary` and press Play (PIE). The level has `PS_WellSanctuary` (scene actor),
  `PS_ViewController` and `PS_Camera` (CineCamera, 16:9 sensor).
- Panel at (16, 16): title, stats line (`N parts · X ms`, `· PREVIEW` while previewing), sliders for H, D, W
  and − / + buttons with step × 4. W is limited at once when D changes (`W ≤ floor(2·(D/2 − 28.4))`).
- Keys: `1` overview, `2` eye, `3` banner, `T` top, `P` free camera (mouse look), `V` auto preview on / off, `R` reset (one rebuild per press, not throttled),
  `N` thunderstorm on / off, `L` one lightning strike (needs the storm on).
  While previewing, keys 1/2/3/T/P/R and panel edits are ignored; `V`, `N` and `L` always work.
- Panel row under the sliders: `Storm: off/on` (accent colour while on) and `Lightning` (enabled while the storm is on).
- Console (PIE for `ps.Preview`, editor world for `ps.Bake` / `ps.Unbake`):
  - `ps.Preview [on|off|toggle|status|sim <seconds> [dt]|perf <seconds> [flight] [quit]]` — `perf` measures real frame / rebuild times of the preview (use with `-game ... -ExecCmds="ps.Preview perf 20 quit"`); without arguments it works like `V`; `sim` runs the script
    in virtual time and prints the steps (e.g. `ps.Preview sim` = 128 s, 1/60 s steps); the storm / strike steps are only logged there, the real storm is not touched.
  - `ps.Bake` / `ps.Unbake` — also available as buttons `Bake` / `Unbake` in the Details panel of the scene actor.
  - `ps.Storm [on|off|toggle|status|full|clear]` (without arguments = `N`; `full` / `clear` = at once, no easing) and `ps.Strike` (= `L`), PIE / game only; given in `-ExecCmds` before the level is loaded they wait for the storm actor.
  - Checks: `ps.Preview view <name>` (camera straight to a view), `ps.Delay <seconds> <command>` (runs the command later through the player controller, so `Shot` / `quit` work), e.g. `-ExecCmds="ps.Delay 2 ps.Storm full,ps.Delay 2.5 ps.Preview view storm,ps.Delay 8 Shot"`.

## Thunderstorm (T13)

`PS_Storm` (`APSStormActor`, `Weather/PSStorm.h`) is in the level next to the scene; a level made before T13 gets one spawned at game start. Built-in UE only (no Fab / Marketplace content).
- **Storm amount** eases like the web demo: `amount += (target − amount)·min(1, dt·0.6)` (≈ 2 s). Everything blends between the captured clear values (amount 0) and the full storm.
  As soon as the amount reaches 0 (~10 s after `N`) the sky is clear: sun, sky light, atmosphere, fog, clouds, rain are exactly the level values again; only `Wetness`
  keeps drying (~100 s), then the MPC is 0 too and the actor stops ticking until the next `SetStorm` / `Strike`. Clear weather looks as before.
- **Sky.** An overcast deck to the horizon (`UVolumetricCloudComponent` + `M_PS_StormClouds`): billows of the engine volume noise `VT_PerlinWorley_Balanced` (~45 m), rounded bottoms,
  coverage grows with the amount, Roblox kit colours (cloudTop / cloudMid / cloudBase), faded out 0.7–2 km from the scene (no edge), near the player camera and when the camera is above
  the deck (MPC `ViewPos`); the flash lights the deck from inside around the bolt (MPC `FlashPos`). Base at `H + 78` studs, 60 studs thick. While shown, the actor raises the cloud ray
  samples (`r.VolumetricCloud.SampleMinCount` 24, `DistanceToSampleMaxCount` 1 km; restored in clear weather) and gives the sun cloud shadows (restored too).
  Sun ×0.15, sky light ×0.8, darker sky luminance, height fog (0.03, falloff 0.3), a post process (exposure −0.8, saturation 0.75).
- **Rain.** `NS_PS_Rain` (lightweight Niagara, velocity-aligned streaks from the cloud, 130 studs/s) and `NS_PS_Splash` (flat rings lying on the courtyard floor, facing up, never in the well opening). The density follows the amount in the material
  (each particle has a random key; it is drawn only while key < StormAmount); both systems are off at amount 0.
- **Lightning.** A jagged bolt (10 segments + 1–2 branches, the Roblox kit `strike()`: top in the cloud, foot on the courtyard / forest floor, never in the well shaft) drawn as additive cylinders (`M_PS_Bolt`), a point light flash and a sky light flash
  (timeline 0.08 on, 0.15–0.4 on, fade to 0.8 s). Random strikes every 6–12 s while the storm is on; `L` / `ps.Strike` / the panel strike at once.
- **Wet surfaces.** `MPC_PS_Weather.Wetness` follows the amount slower (wets at rate 0.35, dries at 0.06: the stones stay wet ~1.5 min after the rain). `M_PS_Base` (all `MI_PS_*`, the ground ring and Bake output) gets darker albedo, lower roughness and puddles on faces
  that look up (world normal Z > 0.78 + world noise), only under the cloud disc. Neon and the beam are not affected. Wetness 0 gives exactly the dry values.
- **Preview.** The `toggle storm` / `strike` steps of the script are executed; leaving the preview puts the storm back as it was before.

| Where | What (category) | Default | Meaning |
| --- | --- | --- | --- |
| `APSStormActor` | `StormEaseRate`, `WetRate`, `DryRate` (PS\|Storm\|Easing) | 0.6 / 0.35 / 0.06 | How fast the storm comes / the stones get wet / dry |
| `APSStormActor` | `bAutoStrikes`, `StrikeIntervalMin/Max`, `bStrikeNeedsStorm` (PS\|Storm) | true / 6 / 12 s / true | Automatic strikes |
| `APSStormActor` | `BoltColor`, `BoltBrightness`, `BoltGlowScale`, `BoltGlowBrightness`, `FlashIntensity`, `FlashRadiusStuds`, `SkyFlashBoost` (PS\|Storm\|Lightning) | 225,236,255 / 60 / 5 / 0.08 / 400000 / 320 / 3 | Bolt and flash look |
| `APSStormActor` | `CloudLift`, `CloudSpread`, `CloudThickness`, `SunScale`, `SkyLightScale`, `StormSkyLuminance`, `FogDensity`, `FogHeightFalloff`, `FogColor`, `FogStartStuds`, `ExposureBias`, `Saturation` (PS\|Storm\|Sky) | 78 / 40 / 60 / 0.15 / 0.8 / … / 0.03 / 0.3 / … / 20 / −0.8 / 0.75 | Sky darkening and the cloud layer |
| `APSStormActor` | `CloudViewSampleScale`, `CloudShadowSampleScale`, `CloudReflectionSampleScale`, `CloudTraceMaxKm`, `CloudSampleMinCount`, `CloudDistanceToSampleMaxKm`, `CloudBottomOcclusion`, `bCloudShadowsOnScene`, `CloudShadowOnSurface`, `CloudShadowExtentKm` (PS\|Storm\|Clouds) | 1 / 1 / 0.5 / 2.5 km / 24 / 1 km / 0.3 / true / 0.85 / 1 km | Cloud smoothness vs cost (more samples = smoother, slower; `CloudSampleMinCount` 0 / `CloudDistanceToSampleMaxKm` 0 = leave the engine values), shadow of the deck on the scene |
| `PSWeatherAssets.cpp` | `kCloud*`: `kCloudShapeCm` (billow size, 1/4500 cm), `kCloudDetailCm`, `kCloudCoverageMin/Max` (0.30 / 0.80), `kCloudBottomRound` / `kCloudTopRound` (3 / 1.4), `kCloudTop/Mid/Base` (kit colours), `kCloudDriftCmPerS` (90), `kCloudNear*` / `kCloudAboveFadeCm`, `kCloudFlashRadiusCm` (2200); material parameters `CloudExtinction` 0.15, `CloudAmbient` 0.35, `CloudErosion` 0.55, `CloudFadeStart` / `CloudFadeEnd` (700 m / 2 km), `FlashGlow` 1.5, `FlashLocal` 40 (override in a material instance) | see file | Cloud look (subjective) |
| `PSWeatherAssets.cpp` | `kRain*`, `kSplash*` (rate, size, opacity, colour, life) | 4200/s, 6×95 cm, 0.32 / 950/s | Rain density (subjective) |
| `PSWeatherAssets.cpp` | `kWetDarken`, `kWetRoughness`, `kPuddle*`, `kWetLooks` (per material) | 0.62 / 0.32 / … | Wetness strength and puddles (subjective) |

Material parameters (`CloudExtinction`, `FlashGlow`, `RainOpacity`, `RainColor`, `SplashOpacity`, `WetDarken`, `PuddleAmount`, …) can also be overridden in a material instance without regenerating.
- Bake replaces the procedural parts with StaticMeshActors in `ParametricScene/<Group>` (labels `<Group>_<NNNN>`),
  lights / beam / ground in `ParametricScene/FX`. The scene actor is hidden and stops auto-rebuilding. One transaction (Ctrl+Z).
  Unbake restores the ISM scene and always rebuilds it (also with `bAutoRebuild` off). While the scene is baked, `Rebuild()`, `R`, `V` / `ps.Preview` are refused with a warning and the panel is inactive (sliders and buttons disabled, `BAKED` in the stats line).

## Coordinates

Roblox: right-handed, Y up, stud. Unreal: left-handed, Z up, centimetre. One stud = `K = 28` cm.

```
UE.X = −Rbx.Z · 28      UE.Y = Rbx.X · 28      UE.Z = Rbx.Y · 28
```

Details (rotation columns, cylinder axis, template winding, camera sensor) are in `docs/ue-port/spec.md` §3.
All conversion code is in `Adapter/PSConvert.h/.cpp`.

## What can be tuned by hand

Scene parameters and adapter settings are `UPROPERTY`. Numbers of the scene itself (`PSWellSanctuary`) are `constexpr`
and changing them breaks parity.

| Where (class) | Property (category) | Default | Meaning |
| --- | --- | --- | --- |
| `APSSceneActor` | `H`, `D`, `W` (PS\|Params) | 44 / 120 / 22 | Scene size, clamped to 36–64 / 90–180 / 12–36 |
| `APSSceneActor` | `KSpot`, `KPoint` (PS\|Lights) | 5000 / 2000 | Light intensity (cd) per Roblox Brightness unit; calibrate by eye |
| `APSSceneActor` | `bShowLights`, `bShowBeam`, `bShowGround` (PS\|Show) | true | Show / hide groups of extra actors |
| `APSSceneActor` | `bAddFixups` (PS\|Show) | true | Adds the support parts of `PSFixups` (8 at the defaults); false = exactly the Roblox scene |
| `PSFixups` | constants in `PSFixups.cpp` (`kBarThick`, `kCleatLength`, `kTieWidth`, `kTieMaxLen`, ...), `kSeatTol` | see file | Sizes of the support parts and detector limits |
| `APSSceneActor` | `bReplacePatches` (PS\|Show) | true | Replaces the generator forest-floor patches (flattened ellipsoids) by rocks and grass tufts of `PSPatches`; false = the original ellipsoids |
| `PSPatches` | `kRockDepthMin/Max`, `kRockHeightMin/Max` and the template / asset names in `PSPatches.h`; constants at the top of `PSPatches.cpp` (`kRocksMin/Max`, `kRockMainMin/Max`, `kRockSink`, `kRockStyles`, `kTuftsMin/Max`, `kTuftAreaPer`, `kInsideEllipse`, ...), mesh tables `kRockRings` / `kTuftBladesTable` | see file | Count, size, sinking and colour of the rocks / tufts; placement limits; shape of `SM_PS_Rock` / `SM_PS_Rock2` / `SM_PS_Tuft` (rerun `make_assets.ps1`) |
| `APSSceneActor` | `GroundColor`, `ShadowMinSize` (PS\|Show) | 106,127,63 / 2.5 | Ground colour; shadow threshold (studs) |
| `APSSceneActor` | `bAutoRebuild` (PS\| `PSConvert` | `kGroundSinkCm` | 11.2 | How far the grass ring is sunk below ground.Y (anti z-fighting, at least 4.2) |
| `PSLayers` | `kMinGapCm`, `kLayerStepCm` | 1.0 / 4.2 | Visible top faces closer than 1 cm are separated to 4.2 cm (higher part grows up) |
|Show) | true | Rebuild on property change |
| `APSViewController` | `DefaultFlyDuration`, `StartView`, `StartFlyDuration` (PS\|View) | 1.0 / overview / 0.01 | Flight time and start view |
| `APSViewController` | `FreeCameraFov`, `FreePawnClass`, `bTickInEditor` (PS\|View) | 70 / – / false | Free camera (P) |
| `APSViewController` | `PreviewRoundStep`, `PreviewRebuildInterval`, `PreviewExitView` (PS\|Preview) | 1 / 0.12 s / overview | Rounding on exit, rebuild throttle, view after exit |
| `UPSPanelWidget` | `RebuildInterval`, `ButtonStepFactor`, `PanelWidth`, `PanelPosition`, colours (PS\|Panel) | 0.12 s / 4 / 300 / (16,16) | Rebuild throttle, − / + step factor, layout |
| `APSPlayerController` | `PanelClass`, `bShowPanel` (PS\|Panel) | – / true | Soft panel class (fallback) and visibility |
| `APSViewController` | `PanelWidgetClass` (PS\|Panel) | WBP_PS_Panel | Hard reference that packs the panel Blueprint into a build; filled only when empty |\|Panel) | – / true | Panel class and visibility |

`PSConvert::K`, `kUnitMeshCm`, sensor size (36 × 20.25 mm) are `constexpr`; changing them breaks parity and the asset bounds.

## Tests

25 automation tests (`ParametricScenes.*`):

| Module | Tests |
| --- | --- |
| Runtime | `Parity.Checksum`, `Parity.Groups`, `Parity.Views`, `Parity.Rng`, `Parity.CFrame`, `Parity.Convert`, `Actor`, `View`, `Preview`, `Panel`, `BakedGuard`, `ZFight`, `Incremental`, `BeamTail`, `Ends`, `Touch`, `Fixups`, `Patches`, `StormEasing`, `StormWorld`, `StormPreview` |
| Editor | `Assets`, `Bake`, `BakeLevel`, `ActorLevel` |

Run with the editor open: Window → Developer Tools → Session Frontend → Automation, filter `ParametricScenes`, Run.
The unreal-mcp `AutomationTestToolset` runs the same tests. `Assets` needs `make_assets.ps1` first.
`BakeLevel` runs in the open `L_WellSanctuary` and is skipped with a warning if another level has unsaved changes.
Command-line run (verified, editor closed): `UnrealEditor-Cmd.exe <uproject> -ExecCmds="Automation RunTests ParametricScenes; Quit" -unattended -nopause -nosplash -nullrhi -abslog=<file>`; results are the `Test Completed. Result=` lines of the log. `ActorLevel` re-saves `L_WellSanctuary`.

Reference dump (rewrites `test/expected.json`, Node 22.6+ required):

```bash
node --experimental-strip-types adapters/unreal/test/dump_expected.ts
```

The current `expected.json` was generated by running the same TypeScript logic as plain JS in a browser (`_source: browser-js`),
because Node was not installed. The checksum lines match `adapters/roblox/README.md`.

## Known limitations

- **Letterbox.** The camera keeps a 16:9 sensor, so a window that is not 16:9 shows bars. Roblox widens the frame horizontally instead.
- **Bake and non-uniform scale.** Bake works on a source with non-uniform scale, but writes a warning: one `FTransform` cannot hold the skew of a rotated part. Rotation and uniform scale are tested.
- **Not checked in PIE.** Mouse clicks on the panel, the `V` key in PIE (only `ps.Preview sim` is verified), the colour of baked parts in the rendered view.
- **Lights are not calibrated.** `KSpot` / `KPoint` are starting values.
- **Collision.** An ellipsoid part is a scaled sphere in UE and a block (SpecialMesh) in Roblox. Only decor is affected.
- **Preview.** `storm` and `strike` steps are executed (the Roblox sample skips them). Exit rounds values to step 1 (`PreviewRoundStep`), so D can become odd.
- **Storm.** Rain streaks and splashes are depth-tested sprites: they do not stop at roofs (a drop under a gate roof is hidden only where the roof covers it), there are no splashes on raised surfaces (only on the courtyard floor). The clouds are a small volumetric layer, so very low or very high cameras see its edge.
  The wet look costs a few material instructions on every lit part also in clear weather (one 3D-texture noise lookup).
- **Constrain timing.** W is limited at once when edited in the panel (Roblox limits it on rebuild). The result is the same.
- **Level.** `ParametricScenes.ActorLevel` saves `L_WellSanctuary`. `make_assets.ps1 -ForceLevel` recreates it.
- **Bake leftovers.** After Unbake, empty `ParametricScene/...` folders stay in the Outliner until the level is saved.
- **Panel.** `WBP_PS_Panel` is an empty child Blueprint; the UI is built in C++ (`BuildUI`) with the exact Roblox layout (all numbers in `PSPanelStyle`, `UPSPanelWidget.h`). Differences: Roboto instead of Gotham, font sizes converted px -> points (x 0.75), a thin slider under every row (not in Roblox). Texts are clipped, so a long label never overlaps the value.
- **Beam.** In Roblox the beam is a plane that always faces the camera (`FaceCamera`); in UE it is a fixed cone mesh (`SM_PS_BeamCone`). Substitutes: the cone is 10 % longer than the Roblox beam past its end (`APSSceneActor::kBeamExtendFraction`; the end ring would otherwise hang in the air above the floor; 10 % is the largest value for which the tail axis stays inside the well or above a floor over the parameter grid, test `BeamTail`), the opacity ramp of `M_PS_Beam` is the Roblox one (0 / 0.2 / 0.26 / 0.08 at the Roblox end, then a tail fading to 0), and the silhouette fades by `|normal . view|^EdgeFadePower` (soft edge)|normal . view|^EdgeFadePower` (soft edge). Deliberate difference.
- **Ground ring is lower than Roblox terrain.** The Roblox ground is Terrain; in UE it is the mesh `SM_PS_GroundRing`, and every second forest slab (`altTop = 0`) lies exactly in the plane of its top, which flickered from a distance (z-fighting). The ring is sunk by `PSConvert::kGroundSinkCm` = 11.2 cm (0.4 stud, at least one floor-layer step of 4.2 cm; clear of the gate-tunnel faces at ground.Y - 0.25 and - 0.55 stud). A second, generic guard (`PSLayers`, `Adapter/PSLayers.h`) lifts the higher top of a visible pair of horizontal faces closer than 1 cm (one wall part at D=120) by up to 4.2 cm, bottom fixed; `ToUETransforms` feeds both the ISM buckets and Bake. The Roblox-space output (and the checksums) is untouched. Test: `ParametricScenes.ZFight`; reasoning and numbers: `docs/ue-port/spec.md` section 10. Not checked by eye in PIE.
- **Ground colour is an assumption.** The scene has no ground colour; `GroundColor` (106, 127, 63) is a guess of the default Roblox Terrain grass colour. Check against Studio and change `GroundColor` if it differs.
- **Standalone game.** The scene is built in `OnConstruction` and, as a safety net, in `BeginPlay` (a placed actor does not run `OnConstruction` in a packaged game and the ISM components are transient). The panel Blueprint is packaged through the hard reference `APSViewController::PanelWidgetClass` (filled by `make_assets.ps1`); without it the native `UPSPanelWidget` is used with a warning.
- **Deliberate.** `R` rebuilds once per press without the 0.12 s throttle; the spot lights cast shadows as the scene says (`Shadows`).

## Preview performance

Rebuilds (every 0.12 s while previewing) update the existing ISM buckets in place (`UpdateBucketInPlace`: only changed instances are touched, the render state is not recreated; test `Incremental`).
Measured with `ps.Preview perf 20` (`-game`, 1280x720, 2720 instances): frame avg 9.4 -> 6.0 ms, max 55 -> 26 ms, frames over 33 ms 48 -> 0, rebuild avg 23.6 -> 11.6 ms; flight without rebuilds: 4.9 ms.
The camera controller ticks before the player controller (tick prerequisite), so the camera never lags a frame behind.
- **Support parts (not in Roblox).** The generator leaves free ends hanging: the two Hoist rods and the two inclined Walkway planks (see `docs/ue-port/parity.md`). `PSFixups` (`Adapter/PSFixups.h`) finds such beams by features (group, shape, wood material, size, tilt 20-76 degrees; an end farther than 0.01 stud from every other part), never by index, and appends short wooden parts of the same group: a bar to the post and a clamp plate on the beam for each rod, a tie beam to the wall and a foot plate for each plank (8 parts at the defaults). They are added after `Build`, before conversion, so ISM and Bake show the same parts, and the stats line / `LastPartCount` includes them (`LastFixupCount` is separate). `bAddFixups = false` gives exactly the Roblox scene. `Parity.*` only sees the generator. Test: `ParametricScenes.Fixups` (30 parameter sets: every end touches its support within 0.01 stud, no new coplanar faces, nothing in the court centre or the gate lanes); details: `docs/ue-port/spec.md` section 12.
- **Rocks and grass tufts instead of the floor patches (not in Roblox).** The generator scatters up to 220 flattened ellipsoids (`Patch`) on the forest floor; in UE they read as eggs and got mirror puddles in the storm. `PSPatches` (`Adapter/PSPatches.h`) removes them after `Build` (before `PSFixups`, conversion and layers, so ISM and Bake match) and puts in their place: for an earth patch 2-4 faceted rocks (`SM_PS_Rock` / `SM_PS_Rock2`, stone palette colours, `MI_PS_Stone`, a third sunk into the floor, every face steeper than the puddle threshold), for a grass patch 3-6 matte tufts (`SM_PS_Tuft`, the patch colour, `MI_PS_Leafy`). Placement is deterministic per patch (seeded by its size; every part draws its size, colour and all 8 candidate positions up front, so H / D / W only decide which candidate is taken: a part may move to another candidate, appear or disappear, the others stay), inside the patch ellipse, with floor under every bottom vertex of the mesh, and a part is dropped if its box would cut any other part. Defaults: 175 patches -> 177 rocks + 388 tufts, 3118 instances; the panel counter / `LastPartCount` include them (`LastPatchesRemoved`, `LastPatchPartCount` are separate). `bReplacePatches = false` gives the original ellipsoids; `Parity.*` only sees the generator. Test: `ParametricScenes.Patches`; details: `docs/ue-port/spec.md` section 14.

## Packaging (Win64 Development, verified)

Project settings required in the UE project (`<project>\Config`, not in this repository):

```ini
; DefaultEngine.ini
[/Script/EngineSettings.GameMapsSettings]
GameDefaultMap=/ParametricScenes/Maps/L_WellSanctuary.L_WellSanctuary
EditorStartupMap=/ParametricScenes/Maps/L_WellSanctuary.L_WellSanctuary
GlobalDefaultGameMode=/Script/ParametricScenesRuntime.PSGameMode

; DefaultGame.ini
[/Script/UnrealEd.ProjectPackagingSettings]
Build=IfProjectHasCode
BuildConfiguration=PPBC_Development
+MapsToCook=(FilePath="/ParametricScenes/Maps/L_WellSanctuary")
+DirectoriesToAlwaysCook=(Path="/ParametricScenes")

[/Script/Engine.AssetManagerSettings]
+PrimaryAssetTypesToScan=(PrimaryAssetType="GameFeatureData",AssetBaseClass="/Script/GameFeatures.GameFeatureData",bHasBlueprintClasses=False,bIsEditorOnly=False,Directories=((Path="/Game/Unused")),SpecificAssets=,Rules=(Priority=-1,ChunkId=-1,bApplyRecursively=True,CookRule=AlwaysCook))
```

The last block is needed: without it the cook reports "Asset Manager settings do not include an entry for assets of type GameFeatureData" (a game feature plugin of the editor toolsets) as an error and `BuildCookRun` fails with exit code 25.

Command (editor closed):

```powershell
& "<UE 5.8>\Engine\Build\BatchFiles\RunUAT.bat" BuildCookRun -project="<path>\ParametricScene.uproject" -noP4 -platform=Win64 -clientconfig=Development -build -cook -stage -pak -archive -archivedirectory="D:\Unreal Projects\Parametric\Packaged" -utf8output -unattended -NoHotReloadFromIDE
```

Takes ~5.5 min the first time (compiles the Game and Editor targets, cooks, shader compile), ~1.7 min afterwards. The package directory is kept outside the UE project (example path above: `D:\Unreal Projects\Parametric\Packaged`). Result: `<Packaged>\Windows\ParametricScene.exe` (about 1 GB in total, IoStore container).

Check without screenshots:

```powershell
ParametricScene.exe -log -windowed -ResX=1280 -ResY=720 -abslog=game.log -ExecCmds="ps.Preview status,ps.Preview sim,ps.Preview status"
```

Expected in the log: `PSScene: parts=3118 (fixups 8, patches 175 -> 565) buckets=37 instances=3118 ... finiteBounds=1`, `PSPlayerController: panel shown, class=WBP_PS_Panel_C, inViewport=1`, `ps.Preview sim: 128.00 s ... loops closed=1`, and no `Failed to load` / `LoadErrors` lines. Close the game through its window (not by killing it).

Storm check: `-ExecCmds="ps.Storm on,ps.Strike,ps.Storm status,ps.Preview perf 15 quit"`. Expected: `PSStorm: assets collection=MPC_PS_Weather rain=NS_PS_Rain splash=NS_PS_Splash clouds=M_PS_StormClouds bolt=M_PS_Bolt mesh=SM_PS_Cylinder`, `PSStorm: storm ON`, `PSStorm: strike 1, ...`, `PSStorm: Rain active (NS_PS_Rain)` / `Splash active (NS_PS_Splash)` once the storm passes 0.01, further strikes every 6–12 s, and no `Failed to load` lines.
