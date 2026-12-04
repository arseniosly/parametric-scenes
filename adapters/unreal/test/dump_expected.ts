// Dumps reference data for the Unreal parity tests (ParametricScenes.Parity.*) from the TypeScript core.
// Prints the same checksum lines as packages/core/test/checksum.ts, and writes expected.json next to this file.
// Run from the repo root (Node 22.6+ with type stripping):
//   node --experimental-strip-types adapters/unreal/test/dump_expected.ts
import { writeFileSync } from "node:fs";
import scene from "../../../packages/scene-well/src/index.ts";
import { defaults, type Primitive } from "../../../packages/core/src/scene.ts";
import { CF, Emitter, Rng, hashKeys } from "../../../packages/core/src/index.ts";

const BASE: Record<string, number> = { H: 44, D: 120, W: 22 };
const overs: Record<string, number>[] = [{}, { D: 90, H: 36, W: 12 }, { D: 180, H: 64, W: 36 }];

// Groups summed into partialSum.FloorWallsGates (Unreal test ParametricScenes.Parity.GroupsPartial).
const PARTIAL_GROUPS = new Set(["Floor", "Walls", "Gates"]);

// Keys for the hashKeys map; the map key is the keys joined with "," (e.g. "Floor,0,Stone").
const HASH_KEYS: (string | number)[][] = [["Tree", 12], ["Walls"], ["Floor", 0, "Stone"]];

// Primitive fields the Unreal side compares (names as in the core contract).
function primOut(p: Primitive) {
  return { cf: p.cf, size: p.size, color: p.color, shape: p.shape, material: p.material, decor: !!p.decor };
}

// One primitive's checksum term, same formula as checksum.ts; i is the 1-based index over all prims.
function primChecksum(pr: Primitive, i: number): number {
  let s = 0;
  pr.cf.forEach((v, j0) => (s += v * (((i + j0 + 1) % 7) + 1)));
  pr.size.forEach((v, j0) => (s += v * (j0 + 2)));
  pr.color.forEach((v) => (s += v));
  return s;
}

const cases = overs.map((over) => {
  const p: Record<string, number> = { ...BASE, ...over };
  scene.constrain?.(p);
  const out = scene.build(p);

  // Same checksum formula as checksum.ts.
  let sum = 0;
  out.prims.forEach((pr, i0) => {
    const i = i0 + 1;
    pr.cf.forEach((v, j0) => (sum += v * (((i + j0 + 1) % 7) + 1)));
    pr.size.forEach((v, j0) => (sum += v * (j0 + 2)));
    pr.color.forEach((v) => (sum += v));
  });
  console.log(`D=${p.D} H=${p.H} W=${p.W} parts=${out.prims.length} sum=${sum.toFixed(6)}`);

  // Partial checksum over Floor, Walls, Gates only; the index stays global across all prims.
  let partial = 0;
  out.prims.forEach((pr, i0) => {
    if (PARTIAL_GROUPS.has(pr.group)) partial += primChecksum(pr, i0 + 1);
  });

  const groups: Record<string, number> = {};
  const firstPrims: Record<string, ReturnType<typeof primOut>[]> = {};
  for (const pr of out.prims) {
    groups[pr.group] = (groups[pr.group] ?? 0) + 1;
    const list = (firstPrims[pr.group] ??= []);
    if (list.length < 5) list.push(primOut(pr));
  }

  return {
    params: p,
    parts: out.prims.length,
    sum: Number(sum.toFixed(6)),
    partialSum: { FloorWallsGates: Number(partial.toFixed(6)) },
    groups,
    info: out.info,
    lights: out.lights,
    beams: out.beams,
    ground: out.ground ?? null,
    firstPrims,
  };
});

// Core pieces: hash, PRNG stream, CFrame helpers, sectors (plain and with a parent frame).
const rng = Rng.of("Tree", 12);
const treeRng = Array.from({ length: 8 }, () => rng.next());
const sectorEm = new Emitter({});
const style = { c: [1, 1, 1] as [number, number, number], m: "stone" as const };
const sec = sectorEm.sector(10, 14, 0.2, 0.6, 0, 3, style);
// Parent frame: position (5,6,7), rotation CF.angles(0.3,-1.1,2.0).
const secFrame = sectorEm.sector(10, 14, 0.2, 0.6, 0, 3, style, new CF([5, 6, 7], CF.angles(0.3, -1.1, 2.0).r));

const core = {
  _source: "node dump_expected.ts",
  hashKeys: Object.fromEntries(HASH_KEYS.map((keys) => [keys.join(","), hashKeys(...keys)])),
  rngTree12: treeRng,
  // Raw uint32 of each value: the C++ test compares static_cast<uint32>(v * 2^32).
  rngTree12Raw: treeRng.map((v) => Math.floor(v * 4294967296)),
  anglesCf: CF.angles(0.3, -1.1, 2.0).toArray(),
  lookAtCf: CF.lookAt([1, 2, 3], [4, 0, -2]).toArray(),
  lookAtUpCf: CF.lookAt([0, 5, 0], [0, 0, 0], [0, 0, -1]).toArray(),
  sector: { args: [10, 14, 0.2, 0.6, 0, 3], cf: sec.cf, size: sec.size },
  sectorFrame: { frame: "p=[5,6,7], r=CF.angles(0.3,-1.1,2.0).r", cf: secFrame.cf, size: secFrame.size },
};

// Camera views at default parameters.
const dp = defaults(scene);
const views = scene.views.map((v) => {
  const r = v.get(dp);
  return { id: v.id, eye: r.eye, target: r.target, fov: r.fov };
});

const expected = {
  _source: "node dump_expected.ts",
  core,
  cases,
  views,
  preview: scene.preview,
};

writeFileSync(new URL("./expected.json", import.meta.url), JSON.stringify(expected, null, 1) + "\n");
console.log("wrote adapters/unreal/test/expected.json");
