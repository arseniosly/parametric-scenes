/**
 * Deterministic random numbers that give the same values in every engine.
 *
 * The key idea of the project: every scene item draws from its own stream, seeded by stable keys
 * (section name, item index...). When a size parameter changes, the number of floor slabs or wall
 * modules changes too, but trees, roots, rubble and decor keep their own random values, so they
 * slide with the walls instead of reshuffling.
 */

/** Hash any keys into a 32-bit seed (same algorithm as the Roblox kit's `reseed`). */
export function hashKeys(...keys: (string | number)[]): number {
  let h = 20261126;
  for (const k of keys) {
    const s = String(k);
    for (let i = 0; i < s.length; i++) h = (h * 31 + s.charCodeAt(i)) % 2147483647;
    h = (h * 31 + 7) % 2147483647;
  }
  return h >>> 0;
}

/** Small fast PRNG (sfc32). Works with plain 32-bit integer math, so ports to Luau exactly. */
export class Rng {
  private a: number;
  private b: number;
  private c: number;
  private d: number;

  constructor(seed: number) {
    this.a = 0x9e3779b9;
    this.b = 0x243f6a88;
    this.c = 0xb7e15162;
    this.d = seed >>> 0;
    for (let i = 0; i < 12; i++) this.next();
  }

  /** Stream seeded by keys, e.g. `Rng.of("Tree", 12)`. */
  static of(...keys: (string | number)[]): Rng {
    return new Rng(hashKeys(...keys));
  }

  /** Uniform number in [0, 1). */
  next(): number {
    const t = (((this.a + this.b) >>> 0) + this.d) >>> 0;
    this.d = (this.d + 1) >>> 0;
    this.a = (this.b ^ (this.b >>> 9)) >>> 0;
    this.b = (this.c + (this.c << 3)) >>> 0;
    this.c = ((this.c << 21) | (this.c >>> 11)) >>> 0;
    this.c = (this.c + t) >>> 0;
    return t / 4294967296;
  }

  /** Uniform number in [a, b). */
  range(a: number, b: number): number {
    return a + (b - a) * this.next();
  }

  /** True with probability p. */
  chance(p: number): boolean {
    return this.next() < p;
  }
}
