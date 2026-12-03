---
name: parametric-scene-builder
description: Build a parametric 3D scene (a map that rebuilds live from a few sliders) with Claude, either in Roblox Studio over MCP or in this repo's engine-agnostic TypeScript core. Use when asked to port a blockout into a game engine, add a live size editor, make a showcase/preview mode, or add a new scene to parametric-scenes.
---

# Parametric scene builder

A parametric scene is a **pure function**: `build(params) → list of primitives`.
Everything else (engine, editor UI, preview video) is an adapter around it.
This skill describes the pipeline used to make the *Well Sanctuary* scene.

## 1. Design the parameters first

- Pick 2–4 sliders that change the *shape* of the place (diameter, wall height, well size). Give each a min, max, step and unit.
- Write `constrain(params)` for the rules between them (the well must fit in the courtyard, the path must stay walkable).
- Everything else is derived: radii, counts, offsets. No magic numbers outside one constants block.

## 2. Write the generator

- One function per section (floor, walls, gates, forest, well, decor…). Each section only emits primitives: `block | cylinder | ball | template` with a frame, size, color, logical material and group.
- **Determinism:** reseed the RNG per section and per item (`reseed("Tree", i)`), never once for the whole scene. Otherwise changing one slider reshuffles every rock and plant.
- Counts that depend on size (stones on a ring, pillars on a wall) are computed from the circumference, so the look stays the same at any size.
- Keep heavy shapes (arches, curved trims) as **templates**: built once in the engine (CSG / mesh), placed by frame.
- Test at min, default and max: part count, build time, no NaN in frames.

## 3. Engine adapter

- **Roblox:** a `ModuleScript` builder in `ServerStorage` (or `ReplicatedStorage` for a client editor). Reuse parts by key between rebuilds instead of destroying them; set `CastShadow`, `Anchored`, materials explicitly. Terrain: write only changed tiles with `WriteVoxels`, and keep terrain *outside* the zone that changes with the sliders.
- **Web (three.js):** one `InstancedMesh` per shape × material; rebuild at ~15 Hz while a slider moves.
- **Other engines:** map the primitive list to instanced static meshes; the generator itself does not change.

## 4. Live editor and preview mode

- Panel: camera views, display toggles, one slider per parameter, a stats card (part count, rebuild ms).
- Camera views are functions of the params (`get(p) → eye, target, fov`), so they follow the scene when it grows.
- Camera safety: compute the lowest allowed height at the camera's distance from the centre (court floor, wall top, forest floor) and lift the eye smoothly; never let a fly-through pass under the ground.
- Preview mode = a list of steps (`view`, `param` tween, `toggle`, `strike`, `wait`). Run the same list in every engine; hide everything but the display and dimension sections so the values visibly change by themselves. Tween sizes slowly (4–6 s).

## 5. Working with Claude over Roblox Studio MCP

1. `list_roblox_studios` → pick the place by name.
2. Read the current builder with `script_read` before editing; edit with `multi_edit` on unique strings.
3. Run checks with `execute_luau` after every change: overlapping coplanar faces (z-fighting), floating decor, parts under the ground.
4. The user playtests; Claude does not start play mode on its own.
5. Save copies of the builder and editor scripts outside Studio (this repo, `roblox-kit` branch).

## 6. Showcase video

Record the preview mode, then cut it in an editor (DaVinci Resolve has a scripting API reachable over MCP): 15–25 s, speed ramps on the slow parts, crop away the engine UI, keep the in-game panel.
