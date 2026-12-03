// Prints the same checksum as adapters/roblox/test/parity.luau, to check the Luau build gives identical output.
import scene from "../../scene-well/src/index.ts";

const cases: Record<string, number>[] = [{}, { D: 90, H: 36, W: 12 }, { D: 180, H: 64, W: 36 }];
for (const over of cases) {
  const p: Record<string, number> = { H: 44, D: 120, W: 22, ...over };
  scene.constrain?.(p);
  const out = scene.build(p);
  let sum = 0;
  out.prims.forEach((pr, i0) => {
    const i = i0 + 1;
    pr.cf.forEach((v, j0) => (sum += v * (((i + j0 + 1) % 7) + 1)));
    pr.size.forEach((v, j0) => (sum += v * (j0 + 2)));
    pr.color.forEach((v) => (sum += v));
  });
  console.log(`D=${p.D} H=${p.H} W=${p.W} parts=${out.prims.length} sum=${sum.toFixed(6)}`);
}
