# Unreal adapter (UE 5.8)

A hand-made C++ port of the Well Sanctuary generator. `packages/core` and `packages/scene-well` are ported
line by line: the same names, the same order of RNG calls, the same primitives. The scene is built at runtime
and drawn with instanced meshes. The `packages/` sources stay the only source of truth. Coordinates are converted
once, on output (`PSConvert`), so the generator code does not know about Unreal axes.

Parity with the Roblox adapter is checked against `test/expected.json` (see `docs/ue-port/parity.md`).

| File | What it does |
| --- | --- |
| `Plugins/ParametricScenes/ParametricScenes.uplugin` | Plugin descriptor: modules `ParametricScenesRuntime` and `ParametricScenesEditor`, depends on EnhancedInput |
| `Source/ParametricScenesRuntime/Public\|Private/Core/` | `PSCFrame`, `PSRng`, `PSEmitter`, `PSScene` — port of `packages/core` |
| `Source/ParametricScenesRuntime/Public\|Private/Scenes/` | `PSWellSanctuary` — port of `packages/scene-well` (build, views, preview, constrain) |
| `Source/ParametricScenesRuntime/Public\|Private/Adapter/` | `PSConvert` (Roblox → UE), `APSSceneActor` (ISM buckets, lights, beam, ground ring), `PSSceneActorChecks.h` (actor checks shared by the Runtime and Editor tests) |
| `Source/ParametricScenesRuntime/Public\|Private/View/` | `APSViewController` (views, fly, spin, free camera, preview, keys), `FPSPreviewPlayer`, `APSGameMode` |
| `Source/ParametricScenesRuntime/Public\|Private/UI/` | `UPSPanelWidget` (title, stats, sliders, − / +), `FPSRebuildThrottle` |
| `Source/ParametricScenesRuntime/Public/Tests/` | `PSTestUtil.h` — finds and parses `expected.json` (used by the tests of both modules) |
| `Source/ParametricScenesRuntime/Private/Tests/` | Runtime tests: `Parity.*`, `Actor`, `View`, `Preview`, `Panel`, `BakedGuard` |
| `Source/ParametricScenesEditor/Private/Commandlets/` | `PSMakeAssets` — meshes, materials, `WBP_PS_Panel`, the level |
| `Source/ParametricScenesEditor/Private/Bake/` | Bake / Unbake: current scene → StaticMeshActors |
| `Source/ParametricScenesEditor/Private/Tests/` | Editor tests: `Assets`, `Bake`, `BakeLevel`, `ActorLevel` |
| `Plugins/ParametricScenes/Content/` | `SM_PS_*` meshes, `M_PS_*` / `MI_PS_*` materials, `WBP_PS_Panel`, `IA_PS_*` / `IMC_PS` inputs, `Maps/L_WellSanctuary`, `ps_assets.stamp` |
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
- Keys: `1` overview, `2` eye, `3` banner, `T` top, `P` free camera (mouse look), `V` auto preview on / off, `R` reset (one rebuild per press, not throttled).
  While previewing, keys 1/2/3/T/P/R and panel edits are ignored; `V` always works.
- Console (PIE for `ps.Preview`, editor world for `ps.Bake` / `ps.Unbake`):
  - `ps.Preview [on|off|toggle|status|sim <seconds> [dt]|perf <seconds> [flight] [quit]]` — `perf` measures real frame / rebuild times of the preview (use with `-game ... -ExecCmds="ps.Preview perf 20 quit"`); without arguments it works like `V`; `sim` runs the script
    in virtual time and prints the steps (e.g. `ps.Preview sim` = 128 s, 1/60 s steps).
  - `ps.Bake` / `ps.Unbake` — also available as buttons `Bake` / `Unbake` in the Details panel of the scene actor.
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

21 automation tests (`ParametricScenes.*`):

| Module | Tests |
| --- | --- |
| Runtime | `Parity.Checksum`, `Parity.Groups`, `Parity.Views`, `Parity.Rng`, `Parity.CFrame`, `Parity.Convert`, `Actor`, `View`, `Preview`, `Panel`, `BakedGuard`, `ZFight`, `Incremental`, `BeamTail`, `Ends`, `Touch`, `Fixups` |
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
- **Preview.** `storm` and `strike` steps are skipped, as in the Roblox sample. Exit rounds values to step 1 (`PreviewRoundStep`), so D can become odd.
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
& "<UE 5.8>\Engine\Build\BatchFiles\RunUAT.bat" BuildCookRun -project="<path>\ParametricScene.uproject" -noP4 -platform=Win64 -clientconfig=Development -build -cook -stage -pak -archive -archivedirectory="<path>\Packaged" -utf8output -unattended -NoHotReloadFromIDE
```

Takes ~5.5 min the first time (compiles the Game and Editor targets, cooks, shader compile), ~1.7 min afterwards. Result: `<Packaged>\Windows\ParametricScene.exe` (about 1 GB in total, IoStore container).

Check without screenshots:

```powershell
ParametricScene.exe -log -windowed -ResX=1280 -ResY=720 -abslog=game.log -ExecCmds="ps.Preview status,ps.Preview sim,ps.Preview status"
```

Expected in the log: `PSScene: parts=2728 (fixups 8) buckets=36 instances=2728 ... finiteBounds=1`, `PSPlayerController: panel shown, class=WBP_PS_Panel_C, inViewport=1`, `ps.Preview sim: 128.00 s ... loops closed=1`, and no `Failed to load` / `LoadErrors` lines. Close the game through its window (not by killing it).
