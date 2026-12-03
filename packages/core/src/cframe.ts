/**
 * Minimal coordinate frame (position + 3x3 rotation), matching Roblox CFrame conventions:
 * columns of the rotation are Right (X), Up (Y) and Back (Z); LookVector = -Back.
 * Units are studs (1 unit = 1 Roblox stud). Y is up.
 */

export type Vec3 = [number, number, number];

export const v3 = {
  add: (a: Vec3, b: Vec3): Vec3 => [a[0] + b[0], a[1] + b[1], a[2] + b[2]],
  sub: (a: Vec3, b: Vec3): Vec3 => [a[0] - b[0], a[1] - b[1], a[2] - b[2]],
  mul: (a: Vec3, s: number): Vec3 => [a[0] * s, a[1] * s, a[2] * s],
  dot: (a: Vec3, b: Vec3): number => a[0] * b[0] + a[1] * b[1] + a[2] * b[2],
  cross: (a: Vec3, b: Vec3): Vec3 => [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]],
  len: (a: Vec3): number => Math.hypot(a[0], a[1], a[2]),
  unit: (a: Vec3): Vec3 => {
    const l = Math.hypot(a[0], a[1], a[2]) || 1;
    return [a[0] / l, a[1] / l, a[2] / l];
  },
  lerp: (a: Vec3, b: Vec3, t: number): Vec3 => [a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t],
};

/** Rotation stored row-major: r[row * 3 + col]. */
export class CF {
  readonly p: Vec3;
  readonly r: readonly number[];

  constructor(p: Vec3, r: readonly number[] = [1, 0, 0, 0, 1, 0, 0, 0, 1]) {
    this.p = p;
    this.r = r;
  }

  static identity = new CF([0, 0, 0]);

  /** Pure translation. */
  static at(x: number, y: number, z: number): CF {
    return new CF([x, y, z]);
  }

  /** Frame from position and basis vectors (right, up, optional back). Same as Roblox CFrame.fromMatrix. */
  static fromMatrix(p: Vec3, vx: Vec3, vy: Vec3, vz?: Vec3): CF {
    const z = vz ?? v3.cross(vx, vy);
    return new CF(p, [vx[0], vy[0], z[0], vx[1], vy[1], z[1], vx[2], vy[2], z[2]]);
  }

  /** Same as Roblox CFrame.Angles(rx, ry, rz): R = Rx * Ry * Rz. */
  static angles(rx: number, ry: number, rz: number): CF {
    const cx = Math.cos(rx), sx = Math.sin(rx);
    const cy = Math.cos(ry), sy = Math.sin(ry);
    const cz = Math.cos(rz), sz = Math.sin(rz);
    const X = [1, 0, 0, 0, cx, -sx, 0, sx, cx];
    const Y = [cy, 0, sy, 0, 1, 0, -sy, 0, cy];
    const Z = [cz, -sz, 0, sz, cz, 0, 0, 0, 1];
    return new CF([0, 0, 0], mul3(mul3(X, Y), Z));
  }

  /** Frame at `eye` looking at `target` (Roblox CFrame.lookAt). */
  static lookAt(eye: Vec3, target: Vec3, up: Vec3 = [0, 1, 0]): CF {
    const look = v3.unit(v3.sub(target, eye));
    let right = v3.cross(look, up);
    if (v3.len(right) < 1e-6) right = v3.cross(look, [1, 0, 0]);
    right = v3.unit(right);
    const u = v3.cross(right, look);
    return CF.fromMatrix(eye, right, u, v3.mul(look, -1));
  }

  /** this * other (apply other in this frame's local space). */
  mul(o: CF): CF {
    const p = v3.add(this.p, this.vec(o.p));
    return new CF(p, mul3(this.r as number[], o.r as number[]));
  }

  /** Rotate a local direction into world space. */
  vec(d: Vec3): Vec3 {
    const r = this.r;
    return [r[0] * d[0] + r[1] * d[1] + r[2] * d[2], r[3] * d[0] + r[4] * d[1] + r[5] * d[2], r[6] * d[0] + r[7] * d[1] + r[8] * d[2]];
  }

  /** Local point -> world point. */
  point(d: Vec3): Vec3 {
    return v3.add(this.p, this.vec(d));
  }

  /** Translate in local space. */
  offset(x: number, y: number, z: number): CF {
    return this.mul(CF.at(x, y, z));
  }

  rightVector(): Vec3 {
    return [this.r[0], this.r[3], this.r[6]];
  }
  upVector(): Vec3 {
    return [this.r[1], this.r[4], this.r[7]];
  }
  backVector(): Vec3 {
    return [this.r[2], this.r[5], this.r[8]];
  }

  /** 12 numbers in Roblox CFrame.new(x, y, z, R00..R22) order. */
  toArray(): number[] {
    return [this.p[0], this.p[1], this.p[2], ...this.r];
  }
}

function mul3(a: number[], b: number[]): number[] {
  const o: number[] = [0, 0, 0, 0, 0, 0, 0, 0, 0];
  for (let i = 0; i < 3; i++)
    for (let j = 0; j < 3; j++) o[i * 3 + j] = a[i * 3] * b[j] + a[i * 3 + 1] * b[3 + j] + a[i * 3 + 2] * b[6 + j];
  return o;
}
