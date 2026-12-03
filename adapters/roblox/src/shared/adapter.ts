// Roblox adapter: turns the engine-agnostic SceneOutput into Parts, lights, a beam and terrain.
// The generator itself (core/, scene-well/) is compiled from packages/ by scripts/sync.mjs.

import type { Primitive, SceneOutput, Material } from "./core/scene";

/** Logical material → Roblox material (same choices as the hand-written roblox-kit). */
const MATERIALS: Record<Material, Enum.Material> = {
	stone: Enum.Material.Slate,
	wood: Enum.Material.Wood,
	grass: Enum.Material.Grass,
	leafy: Enum.Material.LeafyGrass,
	ground: Enum.Material.Ground,
	metal: Enum.Material.CorrodedMetal,
	fabric: Enum.Material.Fabric,
	plastic: Enum.Material.SmoothPlastic,
	neon: Enum.Material.Neon,
};

/** Primitive frame (Roblox CFrame component order) → CFrame. */
function toCFrame(cf: number[]): CFrame {
	return new CFrame(cf[0], cf[1], cf[2], cf[3], cf[4], cf[5], cf[6], cf[7], cf[8], cf[9], cf[10], cf[11]);
}

function rgb(c: number[]): Color3 {
	return new Color3(c[0], c[1], c[2]);
}

/** Makes one BasePart for a primitive. Templates are cloned from `templates` (CSG unions placed in the gate frame). */
function makePart(p: Primitive, templates?: Instance): BasePart | undefined {
	const cf = toCFrame(p.cf);
	let part: BasePart;
	if (p.shape === "template") {
		const tpl = templates?.FindFirstChild(p.template === "arch-block" ? "ArchBlock" : "Transom") as BasePart | undefined;
		if (!tpl) return undefined;
		part = tpl.Clone();
		(part as UnionOperation).UsePartColor = true;
		part.CFrame = cf.mul(tpl.CFrame);
	} else {
		const x = math.max(p.size[0], 0.05), y = math.max(p.size[1], 0.05), z = math.max(p.size[2], 0.05);
		const ellipsoid = p.shape === "ball" && (math.abs(x - y) > 0.01 || math.abs(y - z) > 0.01);
		const bp = new Instance("Part");
		bp.TopSurface = Enum.SurfaceType.Smooth;
		bp.BottomSurface = Enum.SurfaceType.Smooth;
		if (p.shape === "cylinder") bp.Shape = Enum.PartType.Cylinder;
		else if (p.shape === "ball" && !ellipsoid) bp.Shape = Enum.PartType.Ball;
		bp.Size = new Vector3(x, y, z);
		if (ellipsoid) {
			// Roblox balls are always round: an ellipsoid is a block with a sphere mesh stretched to its size.
			const mesh = new Instance("SpecialMesh");
			mesh.MeshType = Enum.MeshType.Sphere;
			mesh.Parent = bp;
		}
		bp.CFrame = cf;
		part = bp;
	}
	part.Anchored = true;
	part.Color = rgb(p.color);
	part.Material = MATERIALS[p.material] ?? Enum.Material.SmoothPlastic;
	part.CastShadow = !p.decor && math.max(p.size[0], p.size[1], p.size[2]) > 2.5;
	if (p.decor) {
		part.CanCollide = false;
		part.CanTouch = false;
	}
	return part;
}

/** Builds a Model with one Folder per group (Floor, Walls, Gates, ...), plus lights and the light beam. */
export function buildModel(out: SceneOutput, templates?: Instance): Model {
	const model = new Instance("Model");
	model.Name = "Scene";
	const folders = new Map<string, Folder>();
	const folderFor = (group: string) => {
		let f = folders.get(group);
		if (!f) {
			f = new Instance("Folder");
			f.Name = group;
			f.Parent = model;
			folders.set(group, f);
		}
		return f;
	};
	for (const p of out.prims) {
		const part = makePart(p, templates);
		if (part) part.Parent = folderFor(p.group);
	}

	// Lights: an invisible anchor part per light, facing along `dir`.
	for (const l of out.lights) {
		const pos = new Vector3(l.pos[0], l.pos[1], l.pos[2]);
		const anchor = new Instance("Part");
		anchor.Name = l.name ?? "Light";
		anchor.Anchored = true;
		anchor.CanCollide = false;
		anchor.CanQuery = false;
		anchor.CanTouch = false;
		anchor.Transparency = 1;
		anchor.Size = new Vector3(1, 1, 1);
		anchor.CastShadow = false;
		anchor.CFrame = l.dir ? CFrame.lookAt(pos, pos.add(new Vector3(l.dir[0], l.dir[1], l.dir[2]))) : new CFrame(pos);
		if (l.kind === "spot") {
			const s = new Instance("SpotLight");
			s.Face = Enum.NormalId.Front;
			s.Angle = l.angle ?? 45;
			s.Range = l.range ?? 60;
			s.Brightness = l.brightness;
			s.Color = rgb(l.color);
			s.Shadows = l.shadows ?? false;
			s.Parent = anchor;
		} else {
			const s = new Instance("PointLight");
			s.Range = l.range ?? 30;
			s.Brightness = l.brightness;
			s.Color = rgb(l.color);
			s.Parent = anchor;
		}
		anchor.Parent = folderFor("Light");
	}

	// Volumetric-looking beam: two attachments and a Beam that fades at both ends.
	for (const b of out.beams) {
		const holder = new Instance("Part");
		holder.Name = b.name ?? "Beam";
		holder.Anchored = true;
		holder.CanCollide = false;
		holder.CanQuery = false;
		holder.CanTouch = false;
		holder.Transparency = 1;
		holder.Size = new Vector3(1, 1, 1);
		holder.CFrame = new CFrame(b.from[0], b.from[1], b.from[2]);
		const a0 = new Instance("Attachment");
		const a1 = new Instance("Attachment");
		a0.Parent = holder;
		a1.Parent = holder;
		a1.WorldPosition = new Vector3(b.to[0], b.to[1], b.to[2]);
		const beam = new Instance("Beam");
		beam.Attachment0 = a0;
		beam.Attachment1 = a1;
		beam.Width0 = b.w0;
		beam.Width1 = b.w1;
		beam.FaceCamera = true;
		beam.LightEmission = 1;
		beam.LightInfluence = 0;
		beam.Segments = 1;
		beam.Color = new ColorSequence(rgb(b.color));
		beam.Transparency = new NumberSequence([
			new NumberSequenceKeypoint(0, 1),
			new NumberSequenceKeypoint(0.25, 0.8),
			new NumberSequenceKeypoint(0.85, 0.74),
			new NumberSequenceKeypoint(1, 0.92),
		]);
		beam.Parent = holder;
		holder.Parent = folderFor("Light");
	}
	return model;
}

let lastGround = "";

/** Grass ring of terrain around the courtyard (between ground.inner and ground.outer, top at ground.y). Only repaints when it changed. */
export function paintGround(out: SceneOutput, terrain: Terrain): void {
	const g = out.ground;
	if (!g) return;
	const key = `${g.y}|${g.inner}|${g.outer}`;
	if (key === lastGround) return;
	lastGround = key;
	const depth = 12;
	const cf = new CFrame(0, g.y - depth / 2, 0).mul(CFrame.Angles(0, 0, math.pi / 2));
	terrain.Clear();
	terrain.FillCylinder(cf, depth, g.outer, Enum.Material.Grass);
	terrain.FillCylinder(cf, depth + 2, g.inner, Enum.Material.Air);
}
