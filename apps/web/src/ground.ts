/** Wavy edge of the grass ring: how far (0..~17 studs) the edge steps outward at angle a. Same formula as the Roblox kit. */
export function edgeWave(a: number): number {
  const w = 7 + 5 * Math.sin(3 * a + 1.3) + 4 * Math.sin(7 * a + 0.4) + 2.5 * Math.sin(13 * a + 2.1);
  return Math.max(0, w);
}
