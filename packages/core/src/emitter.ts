/**
 * Emitter: the drawing kit a scene uses to produce primitives.
 * Same helpers as the Roblox kit's builder (box, cyl, seg, sector...), but it outputs plain data.
 */
import { CF, v3, type Vec3 } from "./cframe.ts";
import { Rng, hashKeys } from "./rng.ts";
import type { Material, Primitive, Shape } from "./scene.ts";

export interface Style {
  c: Vec3; // sRGB 0..1
  m: Material;
}

export function hex(h: string): Vec3 {
  const n = parseInt(h.slice(1), 16);
  return [((n >> 16) & 255) / 255, ((n >> 8) & 255) / 255, (n & 255) / 255];
}

export class Emitter {
  prims: Primitive[] = [];
  group = "Scene";
  rng: Rng = new Rng(1);

  /** Named palette: colour + material per style name. */
  private palette: Record<string, Style>;
  /** Some materials read lighter in engines; dim their colour by this factor. */
  private dimFor: Partial<Record<Material, number>>;

  constructor(palette: Record<string, Style>, dimFor: Partial<Record<Material, number>> = {}) {
    this.palette = palette;
    this.dimFor = dimFor;
  }

  /** Start a new group with its own random stream (decor stays stable when sizes change). */
  use(group: string): void {
    this.group = group;
    this.reseed(group);
  }

  /** Fresh random stream for a stable key (an item index, an angle...). */
  reseed(...keys: (string | number)[]): void {
    this.rng = new Rng(hashKeys(...keys));
  }

  rr(a: number, b: number): number {
    return this.rng.range(a, b);
  }

  chance(): number {
    return this.rng.next();
  }

  /** Palette style with a small random brightness jitter j. */
  S(name: string, j = 0.07): Style {
    const base = this.palette[name];
    if (!base) throw new Error("Unknown style " + name);
    j *= 0.6;
    let f = 1 + (this.rng.next() - 0.5) * 2 * j;
    f *= this.dimFor[base.m] ?? 1;
    return { c: base.c.map((x) => Math.min(1, Math.max(0, x * f))) as Vec3, m: base.m };
  }

  /** Blend a style's colour toward palette colour `name` by t (material stays). */
  mix(st: Style, name: string, t: number): Style {
    return { c: v3.lerp(st.c, this.palette[name].c, t), m: st.m };
  }

  /** Darken in linear space (f = linear multiplier). */
  dim(st: Style, f: number): Style {
    const g = Math.pow(f, 1 / 2.2);
    return { c: st.c.map((x) => x * g) as Vec3, m: st.m };
  }

  part(cf: CF, size: Vec3, st: Style, shape: Shape = "block", decor = false, name?: string): Primitive {
    const p: Primitive = {
      shape,
      cf: cf.toArray(),
      size: [Math.max(size[0], 0.05), Math.max(size[1], 0.05), Math.max(size[2], 0.05)],
      color: st.c,
      material: st.m,
      group: this.group,
    };
    if (decor) p.decor = true;
    if (name) p.name = name;
    this.prims.push(p);
    return p;
  }

  /** Block sx × sy × sz centred at cf. */
  box(cf: CF, sx: number, sy: number, sz: number, st: Style, decor = false): Primitive {
    return this.part(cf, [sx, sy, sz], st, "block", decor);
  }

  /** Vertical cylinder: base at cf, height h up, radius = mean of rb and rt. */
  cyl(cf: CF, rb: number, rt: number, h: number, st: Style, decor = false): Primitive {
    const r = (rb + rt) / 2;
    return this.part(cf.mul(CF.at(0, h / 2, 0)).mul(CF.angles(0, 0, Math.PI / 2)), [h, 2 * r, 2 * r], st, "cylinder", decor);
  }

  /** Sphere of diameter d centred at p. */
  ball(p: Vec3, d: number, st: Style, decor = false): Primitive {
    return this.part(new CF(p), [d, d, d], st, "ball", decor);
  }

  /** Cylinder from p to q (radius = mean of r0, r1), extended by ext at both ends. */
  seg(p: Vec3, q: Vec3, r0: number, r1: number, st: Style, ext = 0, decor = false): Primitive | undefined {
    const d = v3.sub(q, p);
    const L = v3.len(d);
    if (L < 1e-3) return undefined;
    const u = v3.mul(d, 1 / L);
    const mid = v3.mul(v3.add(p, q), 0.5);
    const up: Vec3 = Math.abs(u[1]) > 0.95 ? [1, 0, 0] : [0, 1, 0];
    const cf = CF.lookAt(mid, v3.add(mid, u), up).mul(CF.angles(0, Math.PI / 2, 0));
    const r = Math.max((r0 + r1) / 2, 0.12);
    return this.part(cf, [L + 2 * ext, 2 * r, 2 * r], st, "cylinder", decor);
  }

  /**
   * Piece of a ring (a wall module or a floor slab): radii r0..r1, angles a0..a1, heights y0..y1.
   * One block: width = chord at the outer radius. `frame` is an optional parent coordinate frame.
   */
  sector(r0: number, r1: number, a0: number, a1: number, y0: number, y1: number, st: Style, frame?: CF, decor = false): Primitive {
    if (a1 < a0) [a0, a1] = [a1, a0];
    if (y1 < y0) [y0, y1] = [y1, y0];
    const am = (a0 + a1) / 2, da = a1 - a0;
    const w = 2 * r1 * Math.sin(da / 2);
    const rm = (r0 + r1) / 2;
    const c = Math.cos(am), s = Math.sin(am);
    let cf = CF.fromMatrix([rm * c, (y0 + y1) / 2, rm * s], [-s, 0, c], [0, 1, 0]);
    if (frame) cf = frame.mul(cf);
    return this.part(cf, [w, y1 - y0, r1 - r0], st, "block", decor);
  }

  /** A mesh the adapter provides (e.g. a CSG arch), placed in frame cf. */
  template(id: string, cf: CF, st: Style): Primitive {
    const p = this.part(cf, [1, 1, 1], st, "template");
    p.template = id;
    return p;
  }
}

/** Point in polar coordinates: angle a (rad), radius r, height y. */
export function polar(a: number, r: number, y: number): Vec3 {
  return [r * Math.cos(a), y, r * Math.sin(a)];
}

export const TAU = Math.PI * 2;
export const D2R = Math.PI / 180;

/** Angle in [0, 2π). */
export function ang(a: number): number {
  return ((a % TAU) + TAU) % TAU;
}

/** Signed difference a - b in (-π, π]. */
export function adiff(a: number, b: number): number {
  let d = ang(a - b);
  if (d > Math.PI) d -= TAU;
  return d;
}
