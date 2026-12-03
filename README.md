# parametric-scenes

Parametric 3D scenes that rebuild live from a few sliders. One generator, several engines.

**[Live web demo](https://arseniosly.github.io/parametric-scenes/)** · **[Roblox kit (`roblox-kit` branch)](https://github.com/arseniosly/parametric-scenes/tree/roblox-kit)** · **[Releases (.rbxm)](https://github.com/arseniosly/parametric-scenes/releases)**

The first scene is **Well Sanctuary**: a ruined round courtyard with a well, arched gates, roots, plants and a forest around it. Change the courtyard diameter, wall height or well size and the whole place rebuilds in a few milliseconds: stones, pillars, paths and decor are recomputed from the new size, and the random details stay where they were.

## What is inside

| Path | What it is |
| --- | --- |
| `packages/core` | Engine-agnostic core: CFrame math, seeded RNG, primitive emitter, scene types |
| `packages/scene-well` | The Well Sanctuary generator: `build(params) → primitives`, camera views, preview script |
| `apps/web` | three.js adapter and editor panel (the live demo) |
| `adapters/roblox` | The same generator compiled to Luau with roblox-ts; checksum-identical to the web build |
| `skills/parametric-scene-builder` | A Claude skill describing the pipeline (generator → engine adapter → editor → preview → video) |
| `roblox-kit` branch | The ready-to-use Roblox version (Rojo project, `.rbxm` in Releases) |

## How it works

```ts
import scene from "@parametric-scenes/scene-well";
import { defaults } from "@parametric-scenes/core";

const params = { ...defaults(scene), D: 160 };   // courtyard diameter, studs
scene.constrain?.(params);
const out = scene.build(params);                  // ~2700 primitives, a few ms
// out.prims: { shape, cf, size, color, material, group }[]
```

Each primitive has a shape (`block`, `cylinder`, `ball` or a named `template`), a frame in Roblox CFrame layout, a size, an sRGB color and a logical material. An engine adapter only has to place them. The random generator is reseeded per section and per item, so moving a slider never reshuffles the decor.

The generator gives identical output in every engine: `npm test` prints a checksum of all primitives, and `adapters/roblox/test/parity.luau` prints the same numbers from the compiled Luau.

The web demo has the same panel as the Roblox kit: camera views (1, 2, 3, T), display toggles (figures, light beam, storm, lightning), size sliders and a **Preview mode** (V) that flies the camera and changes the sizes by itself.

## Run locally

```bash
npm install
npm run dev      # web demo on http://localhost:5173/parametric-scenes/
npm test         # builds the scene at min / default / max and checks the output
npm run build    # static site in apps/web/dist
```

## Roadmap

- [x] Web adapter (three.js)
- [x] Roblox adapter compiled from the same TypeScript core (roblox-ts)
- [ ] Unreal Engine adapter (instanced static meshes)
- More scenes

## License

MIT
