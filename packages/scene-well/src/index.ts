/**
 * Well Sanctuary — a sunken courtyard with a well, ruined walls, three gates, roots,
 * a broken timber walkway and a forest around it. 1 unit = 1 Roblox stud.
 *
 * Parameters: H (wall height), D (courtyard diameter), W (well diameter).
 * Pure function: params in, primitives out (see packages/core/src/scene.ts).
 */
import { CF, v3, type Vec3 } from "../../core/src/cframe.ts";
import { Emitter, hex, polar, adiff, ang, TAU, D2R, type Style } from "../../core/src/emitter.ts";
import type { Scene, SceneOutput, PreviewStep, ViewDef } from "../../core/src/scene.ts";

// ---- fixed gate dimensions (do not depend on the sliders)
const OPEN_W = 14, SPRING = 15, ARCH_R = 7; // gate opening width, arch springing height, arch radius
const APEX = SPRING + ARCH_R;
const GATE_W = 24, T = 5; // gate block width, wall thickness
const GATE_H = APEX + 5;
const GD = 1.5 + T; // gate block depth (sticks 1.5 into the courtyard)
const ZC = GD - 1.5; // door plane
const GATE_DEG = [90, 210, 330]; // main entrance faces +Z

export const Gate = { OPEN_W, SPRING, ARCH_R, APEX, GATE_W, GATE_H, GD, ZC, T };

export const Limits = {
  H: { min: 36, max: 64 },
  D: { min: 90, max: 180 },
  W: { min: 12, max: 36 },
};

// ---- palette (sRGB) and materials
const HEX: Record<string, [string, Style["m"]]> = {
  stone: ["#a9b3a6", "stone"], stoneWarm: ["#c2b196", "stone"], stoneDamp: ["#6f8a72", "stone"],
  coping: ["#cfd2c0", "stone"], plinth: ["#7f9479", "stone"], floor: ["#a3a99a", "stone"], path: ["#d6c7a4", "stone"],
  floorMoss: ["#6fa93d", "stone"], floorDamp: ["#7a8f80", "stone"], rubble: ["#b1b6a8", "stone"], tunnel: ["#3e4440", "stone"],
  moss: ["#5fae2f", "grass"], mossLight: ["#93d23c", "grass"], fern: ["#4fc23a", "grass"], fern2: ["#36a32c", "grass"],
  grass: ["#5fbf3a", "leafy"], grass2: ["#7ccf45", "leafy"], canopy: ["#3cae46", "leafy"], canopy2: ["#66c94a", "leafy"],
  earth: ["#76603a", "ground"],
  wood: ["#9a6236", "wood"], woodDark: ["#6b4124", "wood"], woodGrey: ["#a8876a", "wood"], trunk: ["#6a4a32", "wood"],
  root: ["#6a4a30", "wood"], root2: ["#573c27", "wood"],
  iron: ["#3a3f45", "metal"], rope: ["#e0b36a", "fabric"],
  fig: ["#d4683b", "plastic"], figLeg: ["#3b4b6b", "plastic"], figHead: ["#e3c39b", "plastic"], void: ["#050606", "plastic"],
};
const PALETTE: Record<string, Style> = {};
for (const k in HEX) PALETTE[k] = { c: hex(HEX[k][0]), m: HEX[k][1] };

/** Height of the forest floor outside for wall height H (the courtyard is sunken below it). */
export function groundHeight(H: number): number {
  return Math.max(H - Math.max(9, H * 0.26), GATE_H + 1);
}

export function build(params: Record<string, number>): SceneOutput {
  const H = params.H, Dm = params.D;
  let W = params.W;
  W = Math.min(W, Math.floor(2 * (Dm / 2 - 28.4)));

  const e = new Emitter(PALETTE, { stone: 0.92 });
  const { S } = bindStyle(e);
  const rr = (a: number, b: number) => e.rr(a, b);
  const chance = () => e.chance();

  const R = Dm / 2;
  const wr = W / 2, rimW = 2.4;
  const rWO = wr + rimW;
  const Ht = groundHeight(H);
  const gates = GATE_DEG.map((d) => d * D2R);
  const hwG = Math.atan(GATE_W / 2 / (R - 1.5));
  const haT = OPEN_W / 2 / (R + T);
  const ringIn = rWO + 1.4, ringOut = rWO + 12;

  /** Is (r, a) on a path: the ring around the well or a radial path to a gate. */
  const onPath = (r: number, a: number): boolean => {
    if (r >= ringIn && r <= ringOut) return true;
    for (const gt of gates) {
      const d = adiff(a, gt);
      if (Math.cos(d) > 0 && Math.abs(r * Math.sin(d)) < 5.2 && r > rWO) return true;
    }
    return false;
  };

  /** Top of slab j in ring i of n: neighbours differ, so overlapping chords never z-fight. */
  const altTop = (i: number, j: number, n: number): number => {
    const odd = i % 2 === 1;
    if (j === n - 1 && n % 2 === 1) return odd ? 0.3 : -0.12;
    return (j % 2 === 0 ? 0.12 : 0) + (odd ? 0.06 : 0);
  };

  // ---------------- Courtyard floor: rings of slabs (paths / moss / damp)
  e.use("Floor");
  {
    const nr = Math.max(3, Math.floor((R - rWO) / 4.2 + 0.5));
    const dr = (R - rWO) / nr;
    for (let i = 0; i < nr; i++) {
      const r0 = rWO + i * dr, r1 = r0 + dr, rm = (r0 + r1) / 2;
      const n = Math.max(10, Math.floor((TAU * rm) / 4.6 + 0.5));
      e.reseed("Floor", i);
      const off = (chance() * TAU) / n;
      for (let j = 0; j < n; j++) {
        const a0 = off + (j / n) * TAU, a1 = off + ((j + 1) / n) * TAU, am = (a0 + a1) / 2;
        let st: Style;
        if (onPath(rm, am)) st = S("path", 0.06);
        else if (r1 > R - 6 && chance() < 0.55) st = e.mix(S("floor"), "floorMoss", rr(0.35, 0.8));
        else if (r0 < rWO + 3.5) st = S("floorDamp");
        else st = chance() < 0.12 ? e.mix(S("floor"), "floorMoss", 0.4) : S("floor", 0.09);
        e.sector(r0, r1, a0, a1, -0.6, altTop(i, j, n), st);
      }
    }
  }

  // ---------------- Perimeter wall (modules, some ruined)
  e.use("Walls");
  const segs: { a0: number; a1: number; top: number }[] = [];
  const damageAt = [240, 252, 228, 300, 140, 48].map((d) => d * D2R);
  let copeAlt = 0;
  /** Coping stone over a module; neighbours differ slightly in height (no flicker). */
  const coping = (a0: number, a1: number, y: number, mossy: boolean, extra = 0): number => {
    copeAlt++;
    const st = mossy ? e.mix(S("coping"), "moss", 0.45) : S("coping");
    const h = 1.4 + (copeAlt % 2 === 0 ? 0.1 : 0) + extra;
    e.sector(R - 0.6, R + T + 0.6, a0, a1, y, y + h, st);
    return y + h;
  };
  for (let i = 0; i < 3; i++) {
    const s = gates[i] + hwG;
    const en = gates[(i + 1) % 3] - hwG + (i === 2 ? TAU : 0);
    const n = Math.max(2, Math.floor(((en - s) * R) / 8 + 0.5));
    const da = (en - s) / n;
    for (let j = 0; j < n; j++) {
      const a0 = s + j * da, a1 = a0 + da, am = (a0 + a1) / 2;
      e.reseed("Wall", i + 1, j);
      e.sector(R, R + T, a0, a1, 0, 6, S("stoneDamp"));
      e.sector(R - 0.8, R, a0, a1, 0, 2.2 + (j % 2 === 0 ? 0.08 : 0), S("plinth"));
      const forced = damageAt.some((d) => Math.abs(adiff(am, d)) < da * 0.7);
      if (forced || chance() < 0.22) {
        // ruined module: two halves of different height + a loose stone
        const split = a0 + da * rr(0.35, 0.65);
        const hMin = Ht + 3;
        const h1 = Math.max(hMin, H - rr(3, 11));
        let h2 = Math.max(hMin, H - rr(2, 8));
        if (Math.abs(h1 - h2) < 0.3) h2 += 0.6;
        e.sector(R, R + T, a0, split, 6, h1, S("stone"));
        e.sector(R, R + T, split, a1, 6, h2, S("stoneWarm"));
        if (chance() < 0.7) {
          const [l0, l1, ly] = h1 < h2 ? [a0, split, h1] : [split, a1, h2];
          const w = (l1 - l0) * 0.4;
          const b = l0 + (l1 - l0) * rr(0.1, 0.5);
          e.sector(R + 0.6, R + T - 0.7, b, b + w, ly - 0.3, ly + rr(1, 2.2), S("stone"));
        }
        segs.push({ a0, a1: split, top: h1 }, { a0: split, a1, top: h2 });
      } else {
        e.sector(R, R + T, a0, a1, 6, H, S("stone"));
        segs.push({ a0, a1, top: coping(a0, a1, H, chance() < 0.3) });
      }
      // pilaster on every second module joint
      if (j > 0 && j % 2 === 0) {
        const last = segs[segs.length - 1], prev = segs[segs.length - 2] ?? last;
        const ph = Math.min(last.top, prev.top) - 4;
        if (ph > 10) {
          const w = 1.5 / R, w2 = 2 / R;
          e.sector(R - 1.6, R, a0 - w, a0 + w, 0, ph, S("stone"));
          e.sector(R - 2.1, R, a0 - w2, a0 + w2, ph, ph + 0.9, S("coping"));
        }
      }
    }
  }

  // ---------------- Gates: piers, arch (template), archivolt, doors, transom, tunnel
  e.use("Gates");
  /** Gate frame: X along the wall, Y up, Z outward. */
  const gateFrame = (th: number) => {
    const r = R - 1.5;
    return CF.fromMatrix([r * Math.cos(th), 0, r * Math.sin(th)], [Math.sin(th), 0, -Math.cos(th)], [0, 1, 0], [Math.cos(th), 0, Math.sin(th)]);
  };
  /** Door leaf: 5 boards + 3 iron straps + ring handle. dir = 1 (left) / -1 (right). */
  const leaf = (mh: CF, dir: number) => {
    const bw = OPEN_W / 2 / 5;
    for (let b = 0; b < 5; b++) {
      const odd = b % 2 === 1;
      e.box(mh.mul(CF.at(dir * (bw * (b + 0.5)), (SPRING - 0.3) / 2 + 0.01, odd ? 0.04 : 0)), bw, SPRING - 0.3, odd ? 0.72 : 0.8, S(odd ? "wood" : "woodDark", 0.08));
    }
    for (const y of [2.4, 7.5, 12.6]) e.box(mh.mul(CF.at((dir * OPEN_W) / 4, y, -0.47)), OPEN_W / 2 - 0.5, 0.6, 0.14, S("iron", 0.02));
    e.box(mh.mul(CF.at(dir * (OPEN_W / 2 - 1.0), 7.5, -0.62)), 0.7, 0.9, 0.16, S("iron", 0.02));
    e.seg(mh.point([dir * (OPEN_W / 2 - 1.0), 7.0, -0.82]), mh.point([dir * (OPEN_W / 2 - 1.0), 5.8, -0.9]), 0.14, 0.14, S("iron"), 0, true);
  };
  gates.forEach((th, gi) => {
    e.reseed("Gate", gi + 1);
    const m = gateFrame(th);
    const sc = S("stone", 0.04);
    const pw = (GATE_W - OPEN_W) / 2;
    for (const sx of [-1, 1]) e.box(m.mul(CF.at(sx * (OPEN_W / 2 + pw / 2), SPRING / 2, GD / 2)), pw, SPRING, GD, sc);
    e.template("arch-block", m, sc);
    // archivolt: 9 voussoirs + keystone on the courtyard face
    const mv = m.mul(CF.fromMatrix([0, SPRING, 0], [1, 0, 0], [0, 0, -1], [0, 1, 0]));
    for (let k = 0; k < 9; k++) {
      const a0 = Math.PI - (k * Math.PI) / 9 - 0.012;
      const a1 = Math.PI - ((k + 1) * Math.PI) / 9 + 0.012;
      const key = k === 4;
      e.sector(ARCH_R, ARCH_R + (key ? 2.5 : 1.6), a0, a1, 0, key ? 0.8 : k % 2 === 0 ? 0.45 : 0.6, S("coping", 0.05), mv);
    }
    for (const sx of [-1, 1]) e.box(m.mul(CF.at(sx * (OPEN_W / 2 + pw / 2 - 0.15), SPRING - 0.4, GD / 2 - 0.35)), pw + 0.7, 0.8, GD + 0.3, S("coping"));
    // doors: main (one leaf open), closed, broken (one leaf fell into the court)
    const L0 = CF.at(-OPEN_W / 2, 0, ZC), R0 = CF.at(OPEN_W / 2, 0, ZC);
    if (gi === 0) {
      leaf(m.mul(L0).mul(CF.angles(0, -75 * D2R, 0)), 1);
      leaf(m.mul(R0), -1);
    } else if (gi === 1) {
      leaf(m.mul(L0), 1);
      leaf(m.mul(R0), -1);
    } else {
      leaf(m.mul(CF.at(-2.6, 0.42, -3.2)).mul(CF.angles(0, 0.22, 0)).mul(CF.angles(-Math.PI / 2 + 0.05, 0, 0)).mul(CF.at(-OPEN_W / 4, -SPRING / 2, 0)), 1);
      leaf(m.mul(R0).mul(CF.angles(0, 22 * D2R, 0)).mul(CF.angles(0, 0, -2.2 * D2R)), -1);
    }
    e.template("transom", m, S("woodDark"));
    // iron bars of different thickness (faces never coincide)
    [45, 90, 135].forEach((f, bi) => {
      const th2 = 0.1 + (bi + 1) * 0.1;
      e.box(m.mul(CF.at(0, SPRING, ZC - 0.3 - th2 / 2)).mul(CF.angles(0, 0, f * D2R)).mul(CF.at(ARCH_R / 2 - 0.1, 0, 0)), ARCH_R - 0.4, 0.35, th2, S("iron", 0.02), true);
    });
    e.box(m.mul(CF.at(0, SPRING + 0.2, ZC - 0.3 - 0.25)), OPEN_W - 0.3, 0.4, 0.5, S("iron", 0.02), true);
    // tunnel behind the gate: floor, roof (+ mossy earth cap), dark end
    const haF = (OPEN_W / 2 + 0.6) / R;
    e.sector(R, R + 25, th - haF, th + haF, -0.6, -0.05, S("tunnel"));
    const ceilTop = Math.max(Ht, APEX + 1.2) - 0.25;
    e.sector(R + T, R + 25, th - haT, th + haT, APEX, ceilTop, S("tunnel"));
    e.sector(R + T + 0.1, R + 24.9, th - haT * 0.99, th + haT * 0.99, ceilTop - 0.3, Math.max(ceilTop + 0.15, Ht + 0.45), e.mix(S("earth"), "moss", 0.45));
    e.sector(R + 24.1, R + 24.6, th - haT * 1.05, th + haT * 1.05, -0.5, APEX + 0.5, S("void", 0));
    // wall above the gate
    const a0 = th - hwG, a1 = th + hwG;
    e.sector(R, R + T, a0, th, GATE_H - 0.5, H, S("stone"));
    e.sector(R, R + T, th, a1, GATE_H - 0.5, H, S("stoneWarm"));
    segs.push({ a0, a1: th, top: coping(a0, th, H, false, 0.25) });
    segs.push({ a0: th, a1, top: coping(th, a1, H, chance() < 0.4, 0.25) });
  });

  /** Wall top height at angle a (for roots). */
  const wallTopAt = (a: number): number => {
    a = ang(a);
    for (const sg of segs) {
      const d = ang(a - ang(sg.a0));
      if (d <= sg.a1 - sg.a0) return sg.top;
    }
    return H + 1.4;
  };

  // ---------------- Forest floor outside (the courtyard is sunken below it)
  e.use("Forest");
  {
    const radii = [R + T, R + 13, R + 25, R + 45, R + 80, R + 170];
    const gs = [...gates].sort((a, b) => a - b);
    for (let k = 0; k < radii.length - 1; k++) {
      e.reseed("Forest", k + 1);
      const r0 = radii[k], r1 = radii[k + 1];
      const inner = r1 <= R + 25.01, deep = r0 <= R + 25.01;
      const y0 = deep ? -0.6 : Ht - 6;
      let ivs: [number, number][] = [[0, TAU]];
      if (inner) ivs = [0, 1, 2].map((i) => [gs[i] + haT, gs[(i + 1) % 3] - haT + (i === 2 ? TAU : 0)]);
      for (const [s, en] of ivs) {
        const n = Math.max(3, Math.floor(((en - s) * (r0 + r1)) / 2 / 10 + 0.5));
        for (let j = 0; j < n; j++) {
          const a0 = s + ((en - s) * j) / n, a1 = s + ((en - s) * (j + 1)) / n;
          // one even colour (the tiling does not show); variety comes from the oval patches below
          const st = e.mix(S("grass", 0.015), "grass2", 0.35);
          e.sector(r0, r1, a0, a1, y0, Ht + altTop(k + 1, j, n), st);
        }
      }
    }
  }
  // Oval patches on the forest floor: earth, dark and light grass (flattened spheres sunk into the ground)
  {
    const kinds: { w: number; f: () => Style }[] = [
      { w: 0.4, f: () => ({ ...e.mix(S("earth"), "moss", rr(0.05, 0.3)), m: "ground" }) },
      { w: 0.35, f: () => ({ ...e.mix(S("grass", 0.03), "earth", rr(0.15, 0.3)), m: "leafy" }) },
      { w: 0.25, f: () => ({ ...e.mix(S("grass2", 0.03), "mossLight", rr(0.2, 0.45)), m: "leafy" }) },
    ];
    const reach = Limits.D.max / 2 + T + 46;
    for (let i = 1; i <= 220; i++) {
      e.reseed("Patch", i);
      const a = rr(0, TAU);
      const off = 2 + Math.pow(rr(0, 1), 1.3) * (reach - (Limits.D.min / 2 + T));
      const r = R + T + off;
      let pick = kinds[0], acc = 0;
      const roll = chance();
      for (const kd of kinds) {
        acc += kd.w;
        if (roll <= acc) {
          pick = kd;
          break;
        }
      }
      const sx = rr(9, 20), sz = rr(5, 11);
      const yaw = rr(0, Math.PI);
      const st = pick.f();
      const nearGate = gates.some((gt) => Math.abs(adiff(a, gt)) < haT * 1.6 + 10 / r && off - Math.max(sx, sz) / 2 < 22);
      if (!nearGate && off - Math.max(sx, sz) / 2 > 0.6) {
        const h = rr(1.4, 2.0);
        const p = e.part(new CF(polar(a, r, Ht + 0.62 - h / 2)).mul(CF.angles(0, yaw, 0)), [sx, h, sz], st, "ball", true, "Patch");
        p.size = [sx, h, sz]; // flattened ellipsoid
      }
    }
  }

  // ---------------- Well: shaft, rim, cap stones, carved band, step, water
  e.use("Well");
  {
    const n = 24, SH = -52;
    const courses: [number, number][] = [[SH, -36], [-36, -24], [-24, -14], [-14, -6], [-6, 0]];
    for (let i = 0; i < n; i++) {
      const a0 = (i / n) * TAU, a1 = ((i + 1) / n) * TAU;
      courses.forEach(([y0, y1], ci) => e.sector(wr, rWO, a0, a1, y0, y1, e.dim(S("stoneDamp"), 0.55 + ci * 0.11)));
      e.sector(wr, rWO, a0, a1, 0, 3.2 + (i % 2 === 0 ? 0.12 : 0), S("stone"));
      if (i % 2 === 0) e.sector(rWO, rWO + 0.3, a0 + 0.03, a1 - 0.03, 1.2, 2.3, S("coping", 0.03));
      e.sector(rWO, rWO + 1.4, a0, a1, -0.6, 0.5 + (i % 2 === 0 ? 0.07 : 0), S("plinth"));
    }
    const nc = 18;
    for (let i = 0; i < nc; i++) {
      const a0 = (i / nc) * TAU + 0.012, a1 = ((i + 1) / nc) * TAU - 0.012;
      const top = 3.95 + (i % 2 === 0 ? 0.12 : 0) + rr(-0.03, 0.03);
      e.sector(wr - 0.35, rWO + 0.35, a0, a1, 3.2, top, i % 5 === 2 ? e.mix(S("coping"), "moss", 0.5) : S("coping"));
    }
    const water = e.cyl(CF.at(0, SH - 1, 0), wr + 0.01, wr + 0.01, 1.2, { c: [5 / 255, 26 / 255, 24 / 255], m: "neon" }, true);
    water.name = "Water";
  }

  // ---------------- Wooden hoist (left of the well, seen from the main gate)
  e.use("Hoist");
  {
    const hx = -(rWO + 4.5), bx = -(wr - 2.5), top = 17, py = 16.8;
    for (const z of [-2.6, 2.6]) {
      e.box(CF.at(hx, top / 2, z), 1.1, top, 1.1, S("wood"));
      e.box(CF.at(hx - 0.2, 0.15, z), 5, 0.9, 1.0, S("woodDark"));
      e.seg([hx - 2.4, 0.4, z], [hx, 7, z], 0.35, 0.35, S("wood"), 0.2);
    }
    e.box(CF.at(hx, top + 0.55, 0), 1.1, 1.1, 7, S("woodDark"));
    e.box(CF.at((hx - 2 + bx + 0.6) / 2, top + 1.6, 0), bx + 0.6 - (hx - 2), 1.0, 1.0, S("wood"));
    for (const z of [-0.8, 0.8]) e.seg([hx, 11, z], [hx + 5, top + 1.1, z], 0.3, 0.3, S("woodDark"), 0.2);
    e.box(CF.at(bx, py + 0.2, 0.55), 0.6, 2.2, 0.2, S("iron"));
    e.box(CF.at(bx, py + 0.2, -0.55), 0.6, 2.2, 0.2, S("iron"));
    e.seg([bx, py, -0.3], [bx, py, 0.3], 1.0, 1.0, S("woodDark"));
    e.seg([bx + 1.0, py, 0], [bx + 1.0, 7.1, 0], 0.16, 0.16, S("rope"), 0, true);
    e.seg([bx - 1.0, py, 0], [hx + 0.2, 5.3, 0], 0.16, 0.16, S("rope"), 0, true);
    e.seg([hx, 4.5, -2.05], [hx, 4.5, 2.05], 0.8, 0.8, S("woodGrey"));
    e.box(CF.at(hx, 4.5, 3.35), 0.4, 2.6, 0.4, S("iron"));
    e.seg([hx, 3.3, 3.35], [hx - 1.4, 3.3, 3.35], 0.18, 0.18, S("wood"));
    const bxC = bx + 1.0; // bucket over the shaft
    e.cyl(CF.at(bxC, 4.6, 0), 0.95, 1.2, 1.7, S("woodGrey"));
    e.cyl(CF.at(bxC, 4.85, 0), 1.16, 1.16, 0.25, S("iron"), true);
    e.cyl(CF.at(bxC, 5.9, 0), 1.24, 1.24, 0.22, S("iron"), true);
    e.seg([bxC - 1.1, 6.3, 0], [bxC, 7.1, 0], 0.08, 0.08, S("iron"), 0, true);
    e.seg([bxC + 1.1, 6.3, 0], [bxC, 7.1, 0], 0.08, 0.08, S("iron"), 0, true);
  }

  // ---------------- Broken timber walkway along the east wall
  e.use("Walkway");
  {
    const deck = 14, a0 = -15 * D2R, a1 = 60 * D2R;
    const b0 = 14 * D2R, b1 = 31 * D2R;
    const inBrk = (a: number) => a > b0 && a < b1;
    const yawCF = (p: Vec3, a: number) => new CF(p).mul(CF.angles(0, -a, 0));
    const nPost = Math.floor(((a1 - a0) * (R - 6.5)) / 9 + 0.5);
    for (let i = 0; i <= nPost; i++) {
      const a = a0 + ((a1 - a0) * i) / nPost;
      const p = polar(a, R - 6.5, 0);
      if (inBrk(a)) {
        e.box(yawCF([p[0], 3, p[2]], a), 1.2, 6, 1.2, S("wood"));
        e.box(yawCF([p[0], 6.4, p[2]], a).mul(CF.angles(0, 0, 0.5)), 1.0, 1.4, 1.0, S("woodGrey"));
      } else {
        e.box(yawCF([p[0], (deck - 0.4) / 2, p[2]], a), 1.2, deck - 0.4, 1.2, S("wood"));
        e.seg(polar(a, R - 6.3, deck - 5), polar(a, R - 0.2, deck - 0.8), 0.3, 0.3, S("woodDark"), 0.1);
        if (i % 2 === 0) e.box(yawCF(polar(a, R - 6.6, deck + 2.1), a), 0.6, 3.4, 0.6, S("wood"));
      }
    }
    const nj = nPost * 2;
    for (let i = 0; i < nj; i++) {
      const c0 = a0 + ((a1 - a0) * i) / nj, c1 = a0 + ((a1 - a0) * (i + 1)) / nj, cm = (c0 + c1) / 2;
      if (inBrk(cm)) continue;
      const rad = i % 2 === 0 ? 0.4 : 0.43;
      for (const [r, y] of [[R - 6.2, deck - 0.72], [R - 1.8, deck - 0.72]]) e.seg(polar(c0, r, y), polar(c1, r, y), rad, rad, S("woodDark"), 0.15);
      const rr2 = i % 2 === 0 ? 0.22 : 0.25;
      e.seg(polar(c0, R - 6.6, deck + 3.6), polar(c1, R - 6.6, deck + 3.6), rr2, rr2, S("wood"), 0.1);
    }
    const nP = Math.floor(((a1 - a0) * (R - 3.4)) / 1.45 + 0.5);
    for (let i = 0; i < nP; i++) {
      const a = a0 + ((a1 - a0) * (i + 0.5)) / nP;
      if (inBrk(a) || Math.abs(a - b0) < 0.03 || Math.abs(a - b1) < 0.03) continue;
      const p = polar(a, R - 3.2, deck - 0.2 + ((i * 7) % 3) * 0.02);
      e.box(yawCF(p, a), 7.0, 0.35, 1.2, S(i % 3 !== 0 ? "wood" : "woodGrey", 0.1));
    }
    for (const a of [b0 - 0.012, b1 + 0.012]) {
      e.box(yawCF(polar(a, R - 0.3, deck - 0.2), a).mul(CF.angles(0, 0, -1.05)).mul(CF.at(-3.4, 0, 0)), 6.8, 0.35, 1.2, S("woodGrey"));
    }
    e.reseed("WalkwayDebris");
    for (let i = 0; i < 6; i++) {
      const a = rr(b0, b1), r = rr(R - 11, R - 3), yaw = rr(0, 3.14), tilt = rr(-0.08, 0.08);
      const len = rr(5, 7);
      e.box(new CF(polar(a, r, 0.2 + i * 0.12)).mul(CF.angles(0, yaw, 0)).mul(CF.angles(0, 0, tilt)), len, 0.35, 1.2, S("woodGrey"));
    }
    e.box(new CF(polar(22 * D2R, R - 8, 0.5)).mul(CF.angles(0, 1.1, 0)).mul(CF.angles(0, 0, 0.12)), 9, 0.8, 0.8, S("woodDark"));
  }

  // ---------------- Rubble (sunk into the floor: never floating, no coplanar faces)
  e.use("Rubble");
  const rubble = (ad: number, r0: number, cnt: number) => {
    e.reseed("Rubble", ad);
    const a = ad * D2R;
    for (let k = 0; k < cnt; k++) {
      const ai = a + (rr(-5, 5) / R) * 1.6;
      const ri = r0 + rr(-3, 3.5);
      const sx = rr(2, 4.5), sy = rr(1.3, 2.6), sz = rr(1.8, 3.6);
      const yaw = rr(0, 3.14), rx = rr(-0.18, 0.18), rz = rr(-0.18, 0.18);
      e.box(new CF(polar(ai, ri, sy / 2 - 0.45)).mul(CF.angles(0, yaw, 0)).mul(CF.angles(rx, 0, 0)).mul(CF.angles(0, 0, rz)), sx, sy, sz, S(chance() < 0.3 ? "stoneWarm" : "rubble", 0.08));
    }
    e.box(new CF(polar(a + 2 / R, r0 + 1, 0.5)).mul(CF.angles(0, -a + 0.5, 0)).mul(CF.angles(0, 0, 0.16)), 6.2, 1.4, 5.2, S("coping"));
  };
  rubble(250, R - 6, 7);
  rubble(300, R - 5.5, 5);
  rubble(140, R - 6, 6);

  // ---------------- Roots coming over the wall from the forest
  e.use("Roots");
  const tube = (ps: Vec3[], r0: number, r1: number) => {
    const n = ps.length;
    for (let i = 0; i < n - 1; i++) {
      const ra = r0 + ((r1 - r0) * i) / (n - 1), rb = r0 + ((r1 - r0) * (i + 1)) / (n - 1);
      e.seg(ps[i], ps[i + 1], ra, rb, S((i + 1) % 2 === 0 ? "root" : "root2", 0.05), ra * 0.5, true);
    }
  };
  const root = (ad: number, rad: number): number => {
    e.reseed("Root", ad);
    let a = ad * D2R;
    const top = wallTopAt(a);
    const pts: Vec3[] = [polar(a + 0.02, R + 14, Ht + 0.1), polar(a + 0.01, R + 9, Ht + 0.4), polar(a, R + T + 0.6, Ht + 1.4)];
    for (let y = Ht + 4; y < top - 1; y += 3) pts.push(polar(a + rr(-0.6, 0.6) / R, R + T + 0.6, y));
    pts.push(polar(a, R + T - 0.5, top + 0.6), polar(a, R + 1.2, top + 0.6), polar(a, R - 0.9, top - 0.6));
    const down: [number, number][] = [];
    for (let y = top - 3; y > 1.2; y -= 2.8) {
      a += rr(-1.3, 1.3) / R;
      pts.push(polar(a, y < 2.8 ? R - 1.25 : R - 0.55, y));
      down.push([a, y]);
    }
    pts.push(polar(a, R - 2.6, 0.3), polar(a + rr(-1, 1) / R, R - 5, 0.15));
    tube(pts, rad, rad * 0.3);
    for (let b = 0; b < 2; b++) {
      const d = down[Math.floor(down.length * rr(0.15, 0.55))];
      if (!d) continue;
      let [ba] = d;
      const by = d[1];
      const bp: Vec3[] = [polar(ba, R - 0.55, by)];
      const sgn = b === 1 ? 1 : -1;
      for (let yy = by - 2.5; yy > 0.8; yy -= 2.5) {
        ba += (sgn * rr(0.8, 2)) / R;
        bp.push(polar(ba, yy < 2.8 ? R - 1.2 : R - 0.5, yy));
      }
      bp.push(polar(ba, R - 2.5, 0.2));
      tube(bp, rad * 0.55, rad * 0.2);
    }
    return a;
  };
  const rootA: number[] = [];
  for (const d of [235, 272, 160, 110]) {
    e.reseed("RootSize", d);
    rootA.push(root(d, rr(0.75, 0.95) * 1.3));
  }

  // ---------------- Ferns and moss (damp edges, cracks, root bases)
  e.use("Plants");
  let fernNo = 0;
  const fern = (x: number, z: number, s: number) => {
    s *= 1.6;
    fernNo++;
    const y0 = 0.1 + (fernNo % 5) * 0.09;
    const n = 7 + Math.floor(chance() * 3);
    const base = rr(0, 6.28);
    const st = S(chance() < 0.5 ? "fern" : "fern2", 0.1);
    for (let i = 0; i < n; i++) {
      const yaw = base + (i / n) * TAU + rr(-0.2, 0.2);
      const Lf = rr(2.1, 3.2) * s;
      const pitch = rr(0.45, 0.85);
      const m1 = CF.at(x, y0 + i * 0.05, z).mul(CF.angles(0, yaw, 0)).mul(CF.angles(0, 0, pitch));
      e.box(m1.mul(CF.at(Lf * 0.28, 0, 0)), Lf * 0.56, 0.18 + i * 0.015, 0.75 * s, st, true);
      const m2 = m1.mul(CF.at(Lf * 0.54, 0, 0)).mul(CF.angles(0, 0, -pitch * 1.15));
      e.box(m2.mul(CF.at(Lf * 0.24, 0.02 + i * 0.05, 0)), Lf * 0.5, 0.15 + i * 0.015, 0.6 * s, st, true);
    }
  };
  const mossPatch = (x: number, z: number, s: number) => {
    for (let i = 0; i < 4; i++) {
      const ox = rr(-1.5, 1.5) * s, oz = rr(-1.5, 1.5) * s, yaw = rr(0, 3);
      const sx = rr(2, 3.6) * s, sz = rr(1.6, 3) * s;
      e.box(CF.at(x + ox, 0.2 + i * 0.06, z + oz).mul(CF.angles(0, yaw, 0)), sx, 0.5, sz, S(i % 2 === 1 ? "moss" : "mossLight", 0.08), true);
    }
  };
  const fernGroup = (ad: number, r: number, cnt: number, key?: string) => {
    e.reseed("Fern", key ?? Math.floor(ad * 100 + 0.5), cnt);
    for (let k = 0; k < cnt; k++) {
      const a = ad * D2R + rr(-3, 3) / r;
      const r2 = r + rr(-1.2, 1.2);
      const p = polar(a, r2, 0);
      const sc = rr(0.9, 1.25);
      if (!onPath(r2, a)) fern(p[0], p[2], sc);
    }
    const p = polar(ad * D2R, r, 0);
    if (!onPath(r, ad * D2R)) mossPatch(p[0], p[2], 1);
  };
  rootA.forEach((a, i) => fernGroup(a / D2R, R - 3.2, 3, "root" + (i + 1)));
  fernGroup(258, R - 11, 2);
  fernGroup(150, R - 3, 3);
  fernGroup(305, R - 3.4, 2);
  fernGroup(175, R - 3, 2);
  fernGroup(10, R - 3, 2);
  fernGroup(40, rWO + 2.6, 3);
  fernGroup(298, rWO + 2.6, 2);
  fernGroup(232, rWO + 2.6, 2);

  // ---------------- Trees beyond the wall
  e.use("Trees");
  {
    const spotA = 240 * D2R;
    const sight = Math.atan2(1.95, 1.55);
    /** Leaf style: dark → light by t. */
    const leafSt = (t: number): Style => ({ ...e.mix(S("canopy", 0.08), "canopy2", Math.min(1, Math.max(0, t))), m: "leafy" });
    /** Broadleaf: tapered trunk, 2–3 branches, crown of one big ball + 6 around + a light top. */
    const broadleaf = (p: Vec3, h: number) => {
      const c = v3.add(p, [0, h * 0.68, 0]);
      e.seg(p, c, rr(1.3, 1.7), 0.8, S("trunk"));
      const nb = 2 + Math.floor(chance() * 2);
      const ba = rr(0, TAU);
      for (let b = 1; b <= nb; b++) {
        const aa = ba + (b / nb) * TAU + rr(-0.4, 0.4);
        const from = v3.add(p, [0, h * rr(0.42, 0.52), 0]);
        const to = v3.add(c, [Math.cos(aa) * h * 0.2, h * rr(-0.02, 0.06), Math.sin(aa) * h * 0.2]);
        e.seg(from, to, 0.55, 0.35, S("trunk"), 0.3);
      }
      const d0 = h * rr(0.4, 0.46);
      e.ball(c, d0, leafSt(0.35));
      const ka = rr(0, TAU);
      for (let k = 1; k <= 6; k++) {
        const aa = ka + (k / 6) * TAU + rr(-0.3, 0.3);
        const up = k % 2 === 0 ? rr(0.05, 0.18) : rr(-0.12, 0.02);
        const o = v3.add(c, [Math.cos(aa) * h * 0.2, h * up, Math.sin(aa) * h * 0.2]);
        const d = d0 * rr(0.55, 0.75);
        e.ball(o, d, leafSt(0.15 + up * 3));
      }
      const dt = d0 * rr(0.55, 0.65);
      e.ball(v3.add(c, [rr(-1, 1), d0 * 0.42, rr(-1, 1)]), dt, leafSt(0.9));
    };
    /** Conifer: trunk to the tip and 7 thin tiers with gaps, lighter toward the top. */
    const conifer = (p: Vec3, h: number, maxRad: number) => {
      e.seg(p, v3.add(p, [0, h * 0.97, 0]), rr(1.1, 1.4), 0.5, S("trunk"));
      const n = 7;
      const base = Math.min(rr(6.5, 8.5), maxRad - 0.9);
      const step = (h * 0.68) / n;
      const yaw = rr(0, TAU);
      for (let k = 0; k < n; k++) {
        const t = k / (n - 1);
        const rad = base * (1 - t * 0.82) + 0.5;
        const y = p[1] + h * 0.24 + k * step;
        const o = rr(0, 0.35);
        e.cyl(CF.at(p[0] + Math.cos(yaw + k * 2.1) * o, y, p[2] + Math.sin(yaw + k * 2.1) * o), rad, rad, step * 0.78, leafSt(0.05 + t * 0.85));
      }
      const tip = base * 0.22 + 0.6;
      e.ball([p[0], p[1] + h * 0.24 + n * step + tip * 0.2, p[2]], tip * 2, leafSt(1));
    };
    let placed = 0, guard = 0;
    while (placed < 34 && guard < 400) {
      guard++;
      e.reseed("Tree", guard);
      const a = rr(0, TAU), r = rr(R + 12, R + 95);
      let skip = (Math.abs(adiff(a, spotA)) < 0.3 && r < R + 110) || (Math.abs(adiff(a, sight)) < 0.55 && r < R + 85);
      for (const gt of gates) if (Math.abs(adiff(a, gt)) < haT * 1.4 && r < R + 27) skip = true;
      if (skip) continue;
      const p = polar(a, r, Ht - 0.3);
      const h = rr(26, 46);
      if (chance() < 0.55) conifer(p, h, r - (R + T) - 1.5);
      else broadleaf(p, h * 0.85);
      placed++;
    }
  }

  // ---------------- Scale figures (R15 size, 5.25 studs)
  e.use("Figures");
  {
    const leg = PALETTE.figLeg, body = PALETTE.fig, head = PALETTE.figHead;
    const figure = (x: number, y0: number, z: number, yaw: number) => {
      const m = CF.at(x, y0, z).mul(CF.angles(0, yaw, 0));
      for (const s of [-1, 1]) {
        e.box(m.mul(CF.at(s * 0.5, 1.0, 0)), 0.95, 2, 1, leg, true);
        e.box(m.mul(CF.at(s * 1.5, 3.0, 0)), 1, 2, 1, body, true);
      }
      e.box(m.mul(CF.at(0, 3.0, 0)), 2, 2, 1, body, true);
      e.cyl(m.mul(CF.at(0, 4.05, 0)), 0.6, 0.6, 1.2, head, true);
    };
    figure(-11, 0, R - 15, 0.5);
    let p = polar(65 * D2R, rWO + 4, 0);
    figure(p[0], 0, p[2], 2.4);
    p = polar(-2 * D2R, R - 3.6, 13.975);
    figure(p[0], p[1], p[2], -1.6);
    p = polar(205 * D2R, R - 6, 0);
    figure(p[0], 0, p[2], 0.9);
  }

  // ---------------- Warm beam (spotlight + visible shaft) and teal glow from the shaft
  const sa = 240 * D2R;
  const sDist = R * 1.75, sH = 1.9 * (H + 2) + 22;
  const spotPos: Vec3 = [sDist * Math.cos(sa), sH, sDist * Math.sin(sa)];
  const spotT: Vec3 = [0, 0.5, 0];
  const sd = v3.unit(v3.sub(spotT, spotPos));
  const slen = v3.len(v3.sub(spotT, spotPos));
  const out: SceneOutput = {
    prims: e.prims,
    lights: [
      { kind: "spot", pos: v3.sub(spotT, v3.mul(sd, 58)), dir: sd, color: hex("#ffc482"), brightness: 6, range: 60, angle: (2 * Math.atan((wr + 6) / 58)) / D2R, shadows: true, group: "Light", name: "WarmSpot" },
      { kind: "point", pos: [0, -40, 0], color: hex("#28dcc3"), brightness: 1.6, range: 30, group: "Light", name: "TealGlow" },
    ],
    beams: [{ from: v3.add(spotPos, v3.mul(sd, slen * 0.3)), to: spotT, w0: (wr + 5) * 2 * 0.3, w1: (wr + 5) * 2 * 0.92, color: hex("#ffcd8c"), name: "WarmBeam" }],
    ground: { y: Ht, inner: Math.max(R, Limits.D.max / 2) + T + 2.5, outer: Limits.D.max / 2 + 168 },
    info: { parts: e.prims.length, R, H, D: Dm, W, Ht, ringW: ringOut - ringIn },
  };
  return out;
}

function bindStyle(e: Emitter) {
  return { S: (name: string, j?: number) => e.S(name, j) };
}

// ---------------- Camera views and the preview script (same numbers in every engine)
const views: ViewDef[] = [
  { id: "overview", label: "Overview", get: (p) => { const R = p.D / 2, H = p.H; return { eye: [R * 1.55, R * 1.75 + H * 0.6, R * 1.95], target: [0, 2, -R * 0.06], fov: 42 }; } },
  { id: "eye", label: "Eye level", get: (p) => { const R = p.D / 2; return { eye: [-3, 4.6, R - 9], target: [1.5, 7.2, -R * 0.55], fov: 62 }; } },
  { id: "banner", label: "Banner 4:1", get: (p) => { const R = p.D / 2, H = p.H; return { eye: [-R * 0.18, H * 0.62, R * 0.93], target: [R * 0.03, H * 0.16, -R * 0.32], fov: 42 }; } },
  { id: "top", label: "Top-down", get: (p) => { const R = p.D / 2; return { eye: [0, 1100, 0.01], target: [0, 0, 0], fov: (2 * Math.atan((R + 14) / 1100)) / D2R }; } },
  { id: "court", label: "Courtyard", get: (p) => { const R = p.D / 2, H = p.H, a = 150 * D2R; return { eye: [Math.cos(a) * R * 0.78, 7, Math.sin(a) * R * 0.78], target: [0, H * 0.32, 0], fov: 72 }; } },
  { id: "well", label: "Well", get: () => ({ eye: [34, 28, 44], target: [0, 0, 0], fov: 48 }) },
  { id: "wellLow", label: "Well, low", get: (p) => { const R = p.D / 2, H = p.H; return { eye: [-6, 4.5, p.W / 2 + 7], target: [0, H * 0.55, -R], fov: 70 }; } },
  { id: "walkway", label: "Walkway", get: (p) => { const R = p.D / 2, a = 40 * D2R; return { eye: [Math.cos(a) * (R - 5), 20, Math.sin(a) * (R - 5)], target: [-R * 0.15, 3, -R * 0.1], fov: 62 }; } },
  { id: "storm", label: "Storm", get: (p) => { const R = p.D / 2, H = p.H; return { eye: [R * 2.4, H * 1.6 + 20, R * 2.2], target: [0, H + 20, 0], fov: 58 }; } },
];

const preview: PreviewStep[] = [
  { do: "view", view: "overview", dur: 3, spin: 0.08 }, { do: "wait", dur: 4 },
  { do: "param", key: "D", to: 168, dur: 6 }, { do: "wait", dur: 7 },
  { do: "param", key: "D", to: 96, dur: 6.5 }, { do: "wait", dur: 7.5 },
  { do: "param", key: "D", to: 120, dur: 4.5 }, { do: "wait", dur: 5.5 },
  { do: "view", view: "court", dur: 3.5, spin: -0.06 }, { do: "wait", dur: 3.5 },
  { do: "param", key: "H", to: 62, dur: 5 }, { do: "wait", dur: 6 },
  { do: "param", key: "H", to: 38, dur: 5.5 }, { do: "wait", dur: 6.5 },
  { do: "param", key: "H", to: 44, dur: 4 }, { do: "wait", dur: 5 },
  { do: "view", view: "well", dur: 3.5, spin: 0.1 }, { do: "wait", dur: 3.5 },
  { do: "param", key: "W", to: 34, dur: 4.5 }, { do: "wait", dur: 5.5 },
  { do: "param", key: "W", to: 14, dur: 5 }, { do: "wait", dur: 6 },
  { do: "param", key: "W", to: 22, dur: 4 }, { do: "wait", dur: 5 },
  { do: "view", view: "wellLow", dur: 3, spin: 0 }, { do: "wait", dur: 5 },
  { do: "view", view: "top", dur: 4, spin: 0.06 }, { do: "wait", dur: 7 },
  { do: "view", view: "storm", dur: 4.5, spin: 0.045 }, { do: "toggle", key: "storm", on: true }, { do: "wait", dur: 8 },
  { do: "strike" }, { do: "wait", dur: 4 }, { do: "strike" }, { do: "wait", dur: 4 },
  { do: "view", view: "eye", dur: 4, spin: 0.015 }, { do: "wait", dur: 5 }, { do: "strike" }, { do: "wait", dur: 4 },
  { do: "view", view: "walkway", dur: 3.5, spin: 0 }, { do: "wait", dur: 4 }, { do: "strike" }, { do: "wait", dur: 3 },
  { do: "view", view: "banner", dur: 4, spin: 0.02 }, { do: "wait", dur: 4 }, { do: "strike" }, { do: "wait", dur: 4 },
  { do: "toggle", key: "storm", on: false }, { do: "view", view: "overview", dur: 5, spin: 0.07 }, { do: "wait", dur: 10 },
];

export const wellSanctuary: Scene = {
  id: "well-sanctuary",
  title: "Well Sanctuary",
  params: [
    { key: "H", label: "Wall height", min: 36, max: 64, step: 1, default: 44, unit: "studs" },
    { key: "D", label: "Courtyard diameter", min: 90, max: 180, step: 2, default: 120, unit: "studs" },
    { key: "W", label: "Well diameter", min: 12, max: 36, step: 1, default: 22, unit: "studs" },
  ],
  constrain: (p) => {
    const maxW = Math.floor(2 * (p.D / 2 - 28.4));
    if (p.W > maxW) p.W = maxW;
  },
  build,
  views,
  preview,
};

export default wellSanctuary;
