# Roblox adapter (roblox-ts)

The same TypeScript generator as the web demo, compiled to Luau with [roblox-ts](https://roblox-ts.com).
`scripts/sync.mjs` copies `packages/core` and `packages/scene-well` into `src/shared/` and rewrites the few
browser-only spots (`Math`, `.length`, string APIs, sort comparators). The originals in `packages/` stay the only source.

| File | What it does |
| --- | --- |
| `src/shared/platform.ts` | `Math`, `charCodeAt` and hex parsing for Luau |
| `src/shared/adapter.ts` | `buildModel(out)` — primitives → Parts (one Folder per group), lights, beam; `paintGround(out)` — terrain ring |
| `src/client/main.client.ts` | Demo: size panel, camera views (1/2/3/T, P), preview mode (V), reset (R) |
| `test/parity.luau` | Runs the compiled Luau in [Lune](https://lune-org.github.io/docs) and prints a checksum |

The checksum matches `packages/core/test/checksum.ts` in Node exactly, so Roblox gets the same geometry as the browser:

```
D=120 H=44 W=22 parts=2720 sum=295610.598353
D=90  H=36 W=12 parts=2316 sum=248598.766116
D=180 H=64 W=36 parts=3778 sum=427865.105837
```

## Build

```bash
cd adapters/roblox
npm install
npm run build          # sync + rbxtsc → out/
rojo build -o build/ParametricScenes.rbxl
npm run parity         # needs lune
```

Open `build/ParametricScenes.rbxl` in Roblox Studio and press Play. The arch templates come from
`assets/SanctuaryAssets.rbxm` (the same CSG unions as the `roblox-kit` branch).

The hand-written `roblox-kit` has more polish (terrain feathering, storm, safe camera, full editor panel);
this adapter shows that the engine-agnostic generator runs in Roblox unchanged.
