/**
 * The engine-agnostic contract.
 *
 * A scene is a pure function: parameters in, a flat list of primitives out. It knows nothing
 * about Roblox Parts, three.js meshes or Unreal actors. Each engine adapter turns the list into
 * native objects. Because the output is plain data, the same scene looks the same everywhere.
 */
import type { Vec3 } from "./cframe.ts";

/** Logical surface type; adapters map it to their own materials. */
export type Material =
  | "stone" | "wood" | "grass" | "leafy" | "ground" | "metal" | "fabric" | "plastic" | "neon";

export type Shape = "block" | "cylinder" | "ball" | "template";

export interface Primitive {
  shape: Shape;
  /** 12 numbers: position + row-major 3x3 rotation (Roblox CFrame order). */
  cf: number[];
  /** Size in studs. Cylinders follow Roblox: the axis is local X, diameter = min(Y, Z). */
  size: Vec3;
  /** sRGB colour, 0..1. */
  color: Vec3;
  material: Material;
  /** Folder / layer the part belongs to (Walls, Floor, Trees...). */
  group: string;
  name?: string;
  /** Decor: no collision, no shadow. */
  decor?: boolean;
  /** For shape = "template": id of a mesh the adapter provides (e.g. "arch-block"). */
  template?: string;
  transparency?: number;
}

export interface Light {
  kind: "spot" | "point";
  /** Position; spot lights point along `dir`. */
  pos: Vec3;
  dir?: Vec3;
  color: Vec3;
  brightness: number;
  range: number;
  /** Full cone angle, degrees (spot only). */
  angle?: number;
  shadows?: boolean;
  group: string;
  name?: string;
}

/** Visible light shaft (a beam), from `from` to `to`, widening from w0 to w1. */
export interface Beam {
  from: Vec3;
  to: Vec3;
  w0: number;
  w1: number;
  color: Vec3;
  name?: string;
}

/** Ring of grass terrain around the scene (optional, engine decides how to draw it). */
export interface GroundRing {
  /** Height of the ground surface. */
  y: number;
  /** Grass starts here (wavy edge and island band are added by the adapter helper). */
  inner: number;
  outer: number;
}

export interface SceneOutput {
  prims: Primitive[];
  lights: Light[];
  beams: Beam[];
  ground?: GroundRing;
  /** Facts for the UI summary (part count, derived sizes...). */
  info: Record<string, number>;
}

export interface ParamDef {
  key: string;
  label: string;
  min: number;
  max: number;
  step: number;
  default: number;
  unit?: string;
}

/** One step of the auto preview ("showcase") script. */
export type PreviewStep =
  | { do: "view"; view: string; dur: number; spin?: number }
  | { do: "param"; key: string; to: number; dur: number }
  | { do: "toggle"; key: string; on: boolean }
  | { do: "strike" }
  | { do: "wait"; dur: number };

export interface ViewDef {
  id: string;
  label: string;
  /** Camera eye and target from current params. */
  get: (params: Record<string, number>) => { eye: Vec3; target: Vec3; fov: number };
}

export interface Scene {
  id: string;
  title: string;
  params: ParamDef[];
  /** Fix params that break each other (e.g. well too wide for the courtyard). */
  constrain?: (p: Record<string, number>) => void;
  build: (p: Record<string, number>) => SceneOutput;
  views: ViewDef[];
  preview: PreviewStep[];
}

export function defaults(scene: Scene): Record<string, number> {
  const p: Record<string, number> = {};
  for (const d of scene.params) p[d.key] = d.default;
  return p;
}
