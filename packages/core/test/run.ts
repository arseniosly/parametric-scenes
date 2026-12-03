// Smoke test: build the well scene at several sizes and print part counts per group.
import scene from "../../scene-well/src/index.ts";
import { defaults } from "../src/scene.ts";

const cases: Record<string, number>[] = [{}, { D: 90, H: 36, W: 12 }, { D: 180, H: 64, W: 36 }];
declare const process: { exit(code: number): never };
for (const over of cases) {
  const p: Record<string, number> = { ...defaults(scene), ...over };
  scene.constrain?.(p);
  const t0 = performance.now();
  const out = scene.build(p);
  const ms = performance.now() - t0;
  const g: Record<string, number> = {};
  for (const x of out.prims) g[x.group] = (g[x.group] ?? 0) + 1;
  const bad = out.prims.filter((x) => x.cf.some((v) => !Number.isFinite(v)) || x.size.some((v) => !Number.isFinite(v)));
  console.log(JSON.stringify(p), `parts ${out.prims.length} in ${ms.toFixed(1)} ms, NaN ${bad.length}`, JSON.stringify(g));
  if (bad.length) process.exit(1);
}
