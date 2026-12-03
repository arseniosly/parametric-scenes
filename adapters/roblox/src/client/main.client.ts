// Demo client: builds the scene from the shared TypeScript generator and shows a small size panel.
// Keys: 1/2/3/T camera views, P player camera, V preview mode, R reset sizes.

import { Players, ReplicatedStorage, RunService, UserInputService, Workspace } from "@rbxts/services";
import scene from "../shared/scene-well";
import { defaults } from "../shared/core/scene";
import type { PreviewStep, SceneOutput } from "../shared/core/scene";
import { buildModel, paintGround } from "../shared/adapter";

const templates = ReplicatedStorage.WaitForChild("SanctuaryAssets");
const camera = Workspace.CurrentCamera!;
const P = defaults(scene);

// ---------------------------------------------------------------- rebuild (throttled)
let current: Model | undefined;
let out: SceneOutput | undefined;
let dirty = true;
let lastBuild = 0;
let buildMs = 0;

/** Rebuilds the scene from P and swaps the model in one step (no empty frame). */
function rebuild() {
	const t0 = os.clock();
	scene.constrain?.(P);
	out = scene.build(P);
	const model = buildModel(out, templates);
	model.Name = "ParametricScene";
	model.Parent = Workspace;
	current?.Destroy();
	current = model;
	paintGround(out, Workspace.Terrain);
	buildMs = (os.clock() - t0) * 1000;
	refreshPanel();
}

// ---------------------------------------------------------------- camera: views and smooth fly
type Shot = { cf: CFrame; fov: number };
let fly: { from: Shot; to: Shot; t0: number; dur: number } | undefined;
let spin = 0;
let spinAngle = 0;
let scripted = false;

function shotOf(viewId: string): Shot | undefined {
	const v = scene.views.find((x) => x.id === viewId);
	if (!v) return undefined;
	const g = v.get(P);
	const eye = new Vector3(g.eye[0], g.eye[1], g.eye[2]);
	const target = new Vector3(g.target[0], g.target[1], g.target[2]);
	const dir = target.sub(eye);
	// lookAt breaks on a strictly vertical direction: nudge the up vector for the top-down view
	const up = math.abs(dir.Unit.Y) > 0.99 ? new Vector3(0, 0, -1) : new Vector3(0, 1, 0);
	return { cf: CFrame.lookAt(eye, target, up), fov: g.fov };
}

/** Flies the camera to a named view over `dur` seconds. */
function flyTo(viewId: string, dur = 1) {
	const to = shotOf(viewId);
	if (!to) return;
	scripted = true;
	camera.CameraType = Enum.CameraType.Scriptable;
	fly = { from: { cf: camera.CFrame, fov: camera.FieldOfView }, to, t0: os.clock(), dur: math.max(dur, 0.01) };
	spinAngle = 0;
}

function playerCamera() {
	scripted = false;
	fly = undefined;
	spin = 0;
	camera.CameraType = Enum.CameraType.Custom;
	camera.FieldOfView = 70;
}

const ease = (t: number) => (t < 0.5 ? 4 * t * t * t : 1 - (-2 * t + 2) ** 3 / 2);

RunService.RenderStepped.Connect((dt) => {
	for (const [k, f] of tweens) if (f()) tweens.delete(k);
	if (dirty && os.clock() - lastBuild > 0.12) {
		dirty = false;
		lastBuild = os.clock();
		rebuild();
	}
	if (!scripted) return;
	if (fly) {
		const t = math.clamp((os.clock() - fly.t0) / fly.dur, 0, 1);
		const e = ease(t);
		camera.CFrame = fly.from.cf.Lerp(fly.to.cf, e);
		camera.FieldOfView = fly.from.fov + (fly.to.fov - fly.from.fov) * e;
		if (t >= 1) fly = undefined;
	} else if (spin !== 0) {
		spinAngle += spin * dt;
		const base = camera.CFrame;
		camera.CFrame = CFrame.Angles(0, spin * dt, 0).mul(base);
	}
});

// ---------------------------------------------------------------- preview mode: runs scene.preview
const tweens = new Map<string, () => boolean>();
let previewToken = 0;

function tweenParam(key: string, to: number, dur: number) {
	const from = P[key];
	const t0 = os.clock();
	tweens.set(key, () => {
		const t = math.clamp((os.clock() - t0) / dur, 0, 1);
		P[key] = from + (to - from) * ease(t);
		dirty = true;
		return t >= 1;
	});
}

function runPreview(token: number) {
	task.spawn(() => {
		while (token === previewToken) {
			for (const st of scene.preview as PreviewStep[]) {
				if (token !== previewToken) return;
				if (st.do === "view") {
					flyTo(st.view, st.dur);
					spin = st.spin ?? 0;
				} else if (st.do === "param") tweenParam(st.key, st.to, st.dur);
				else if (st.do === "wait") task.wait(st.dur);
				// "toggle" (storm) and "strike" (lightning) are effects of the full kit; this demo skips them.
			}
		}
	});
}

let previewing = false;
function togglePreview() {
	previewing = !previewing;
	previewToken++;
	tweens.clear();
	spin = 0;
	if (previewing) {
		for (const [k, v] of pairs(defaults(scene))) P[k] = v;
		dirty = true;
		runPreview(previewToken);
	} else {
		for (const [k, v] of pairs(P)) P[k] = math.round(v);
		dirty = true;
		flyTo("overview");
	}
	refreshPanel();
}

// ---------------------------------------------------------------- panel: one row per parameter with − / +
const gui = new Instance("ScreenGui");
gui.Name = "ParametricPanel";
gui.ResetOnSpawn = false;
const panel = new Instance("Frame");
panel.Position = new UDim2(0, 16, 0, 16);
panel.Size = new UDim2(0, 300, 0, 64 + scene.params.size() * 44);
panel.BackgroundColor3 = Color3.fromRGB(23, 27, 28);
panel.BackgroundTransparency = 0.08;
panel.Parent = gui;
new Instance("UICorner").Parent = panel;

function label(text: string, pos: UDim2, size: UDim2, parent: Instance, bold = false): TextLabel {
	const l = new Instance("TextLabel");
	l.BackgroundTransparency = 1;
	l.Text = text;
	l.Font = bold ? Enum.Font.GothamBold : Enum.Font.Gotham;
	l.TextSize = bold ? 18 : 15;
	l.TextColor3 = Color3.fromRGB(232, 238, 236);
	l.TextXAlignment = Enum.TextXAlignment.Left;
	l.Position = pos;
	l.Size = size;
	l.Parent = parent;
	return l;
}
label(scene.title.upper(), new UDim2(0, 14, 0, 8), new UDim2(1, -28, 0, 24), panel, true);
const stats = label("", new UDim2(0, 14, 0, 32), new UDim2(1, -28, 0, 20), panel);
stats.TextColor3 = Color3.fromRGB(150, 164, 160);
stats.TextSize = 13;

const valueLabels = new Map<string, TextLabel>();
scene.params.forEach((d, i) => {
	const y = 60 + i * 44;
	label(d.label, new UDim2(0, 14, 0, y), new UDim2(0, 150, 0, 32), panel);
	valueLabels.set(d.key, label("", new UDim2(0, 166, 0, y), new UDim2(0, 50, 0, 32), panel, true));
	for (const [sign, x] of [[-1, 218], [1, 256]] as const) {
		const b = new Instance("TextButton");
		b.Text = sign < 0 ? "−" : "+";
		b.Font = Enum.Font.GothamBold;
		b.TextSize = 20;
		b.TextColor3 = Color3.fromRGB(232, 238, 236);
		b.BackgroundColor3 = Color3.fromRGB(42, 52, 52);
		b.Position = new UDim2(0, x, 0, y);
		b.Size = new UDim2(0, 32, 0, 32);
		new Instance("UICorner").Parent = b;
		b.Parent = panel;
		b.MouseButton1Click.Connect(() => {
			if (previewing) return;
			P[d.key] = math.clamp(P[d.key] + sign * d.step * 4, d.min, d.max);
			dirty = true;
		});
	}
});

function refreshPanel() {
	for (const d of scene.params) valueLabels.get(d.key)!.Text = tostring(math.round(P[d.key]));
	stats.Text = `${out?.prims.size() ?? 0} parts · ${math.round(buildMs)} ms${previewing ? " · PREVIEW" : ""}`;
}
gui.Parent = Players.LocalPlayer.WaitForChild("PlayerGui");

// ---------------------------------------------------------------- keys
UserInputService.InputBegan.Connect((input, processed) => {
	if (processed) return;
	const k = input.KeyCode;
	if (k === Enum.KeyCode.V) togglePreview();
	else if (previewing) return;
	else if (k === Enum.KeyCode.One) flyTo("overview");
	else if (k === Enum.KeyCode.Two) flyTo("eye");
	else if (k === Enum.KeyCode.Three) flyTo("banner");
	else if (k === Enum.KeyCode.T) flyTo("top");
	else if (k === Enum.KeyCode.P) playerCamera();
	else if (k === Enum.KeyCode.R) {
		for (const [key, v] of pairs(defaults(scene))) P[key] = v;
		dirty = true;
	}
});

rebuild();
flyTo("overview", 0.01);
