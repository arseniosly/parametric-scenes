# Well Sanctuary — Roblox kit

A parametric Roblox map: a ruined round courtyard with a well, arched gates, roots, plants and a forest around it. It rebuilds live while the game runs: drag a slider and the walls, floor rings, pillars, paths, decor and terrain are recomputed for the new size. Random details are seeded per item, so they stay in place when the size changes.

![Preview mode](media/preview.gif)

[Full preview video (25 s, MP4)](media/well-sanctuary-preview.mp4) · [Web demo](https://arseniosly.github.io/parametric-scenes/) · [Engine-agnostic version (`main` branch)](https://github.com/arseniosly/parametric-scenes)

## Download

From [Releases](https://github.com/arseniosly/parametric-scenes/releases):

- **WellSanctuary.rbxl** — a ready place. Open it in Roblox Studio and press Play.
- **WellSanctuaryKit.rbxm** — just the kit, to add to your own place (see below).

## Add the kit to your place

1. Drag `WellSanctuaryKit.rbxm` into Studio. It inserts a folder with three items.
2. Move `SanctuaryBuilder` (ModuleScript) and `SanctuaryAssets` (Folder) into **ReplicatedStorage**.
3. Move `SanctuaryEditor` (LocalScript) into **StarterPlayer → StarterPlayerScripts**.
4. Press Play. The map is built on the client around the origin, with the editor panel on the left.

## Editor controls

| Key | Action |
| --- | --- |
| 1 / 2 / 3 / T | Camera: overview, eye level, 4:1 banner, top-down |
| P | Back to the player camera |
| V | Preview mode: the camera flies around and the sizes change by themselves |
| R | Reset sizes |
| F / B | Toggle figures / warm light beam |
| N / L | Storm on/off / lightning strike |
| H | Hide the UI |

Sliders: wall height 36–64, courtyard diameter 90–180, well diameter 12–36 studs.

## Use the builder from your own code

```lua
local Builder = require(game.ReplicatedStorage.SanctuaryBuilder)
local assets = game.ReplicatedStorage.SanctuaryAssets

local model, info = Builder.build({ H = 50, D = 150, W = 24 }, assets)
model.Parent = workspace
-- info: radii, ground height, part count

-- terrain around the courtyard (grass ring with a wavy edge)
Builder.paintTerrain(info, workspace.Terrain)
```

`Builder.Defaults` and `Builder.Limits` hold the default sizes and the allowed range of each parameter.

## Project layout (Rojo)

```
src/shared/SanctuaryBuilder.luau        → ReplicatedStorage.SanctuaryBuilder
src/client/SanctuaryEditor.client.luau  → StarterPlayerScripts.SanctuaryEditor
assets/SanctuaryAssets.rbxm             → ReplicatedStorage.SanctuaryAssets (CSG arch templates)
assets/lighting/*.rbxm                  → Lighting (sky, atmosphere, bloom, color grade)
```

Build it yourself with [Rojo](https://rojo.space):

```bash
rojo build default.project.json -o WellSanctuary.rbxl
rojo build kit.project.json -o WellSanctuaryKit.rbxm
```

Code comments are in Russian; names and the UI are in English.

## How it was made

The map was ported from an HTML blockout into Roblox Studio with Claude over the Roblox Studio MCP server, then the live editor and preview mode were added the same way. The pipeline is described as a Claude skill in [`skills/parametric-scene-builder`](https://github.com/arseniosly/parametric-scenes/tree/main/skills/parametric-scene-builder) on the `main` branch.

## License

MIT
