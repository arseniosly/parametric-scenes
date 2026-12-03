/**
 * Web adapter (three.js): turns the scene's primitive list into instanced meshes,
 * and adds the same editor panel, camera views, preview script and storm as the Roblox kit.
 */
import * as THREE from "three";
import scene, { Gate } from "../../../packages/scene-well/src/index.ts";
import { defaults, type Primitive, type SceneOutput, type PreviewStep } from "../../../packages/core/src/scene.ts";
import { Rng } from "../../../packages/core/src/rng.ts";
import { edgeWave } from "./ground.ts";

// ---------------------------------------------------------------- renderer, scene, light
const canvas = document.getElementById("c") as HTMLCanvasElement;
const renderer = new THREE.WebGLRenderer({ canvas, antialias: true });
renderer.setPixelRatio(Math.min(devicePixelRatio, 2));
renderer.shadowMap.enabled = true;
renderer.shadowMap.type = THREE.PCFShadowMap;
renderer.toneMapping = THREE.ACESFilmicToneMapping;
renderer.toneMappingExposure = 1.05;

const world = new THREE.Scene();
const SKY = new THREE.Color("#8fc6ec"), SKY_STORM = new THREE.Color("#7b8794");
world.background = SKY.clone();
world.fog = new THREE.Fog(SKY.clone(), 350, 1100);

const hemi = new THREE.HemisphereLight(0xdff1ff, 0x5a6b45, 1.25);
world.add(hemi);
const sun = new THREE.DirectionalLight(0xfff4e0, 2.4);
sun.position.set(180, 320, 140);
sun.castShadow = true;
sun.shadow.mapSize.set(2048, 2048);
Object.assign(sun.shadow.camera, { left: -260, right: 260, top: 260, bottom: -260, near: 10, far: 900 });
sun.shadow.bias = -0.0006;
world.add(sun);

const camera = new THREE.PerspectiveCamera(45, 1, 0.5, 4000);

// ---------------------------------------------------------------- materials and shapes
const MAT: Record<string, THREE.MeshStandardMaterialParameters> = {
  stone: { roughness: 0.92 }, wood: { roughness: 0.8 }, grass: { roughness: 0.95 }, leafy: { roughness: 0.9 },
  ground: { roughness: 1 }, metal: { roughness: 0.45, metalness: 0.6 }, fabric: { roughness: 0.9 }, plastic: { roughness: 0.5 },
  neon: { roughness: 0.3, emissive: new THREE.Color("#0b5a52"), emissiveIntensity: 1.4 },
};
const materials = new Map<string, THREE.MeshStandardMaterial>();
function material(name: string): THREE.MeshStandardMaterial {
  let m = materials.get(name);
  if (!m) {
    m = new THREE.MeshStandardMaterial({ color: 0xffffff, ...(MAT[name] ?? {}) });
    materials.set(name, m);
  }
  return m;
}

const GEO = {
  block: new THREE.BoxGeometry(1, 1, 1),
  cylinder: new THREE.CylinderGeometry(0.5, 0.5, 1, 20).rotateZ(-Math.PI / 2), // Roblox: axis along X
  ball: new THREE.SphereGeometry(0.5, 20, 14),
  "arch-block": archBlockGeometry(),
  transom: transomGeometry(),
};

/** Arched upper block of a gate, in the gate frame (X along the wall, Y up, Z outward). */
function archBlockGeometry(): THREE.BufferGeometry {
  const { GATE_W, SPRING, ARCH_R, GATE_H, GD } = Gate;
  const hw = GATE_W / 2;
  const s = new THREE.Shape();
  s.moveTo(-hw, SPRING);
  s.lineTo(-ARCH_R, SPRING);
  s.absarc(0, SPRING, ARCH_R, Math.PI, 0, true);
  s.lineTo(hw, SPRING);
  s.lineTo(hw, GATE_H);
  s.lineTo(-hw, GATE_H);
  s.closePath();
  return new THREE.ExtrudeGeometry(s, { depth: GD, bevelEnabled: false, curveSegments: 24 });
}

/** Timber half-disc filling the arch above the doors. */
function transomGeometry(): THREE.BufferGeometry {
  const { SPRING, ARCH_R, ZC } = Gate;
  const s = new THREE.Shape();
  s.moveTo(-(ARCH_R - 0.06), SPRING);
  s.absarc(0, SPRING, ARCH_R - 0.06, Math.PI, 0, true);
  s.closePath();
  const g = new THREE.ExtrudeGeometry(s, { depth: 0.6, bevelEnabled: false, curveSegments: 20 });
  g.translate(0, 0, ZC - 0.3);
  return g;
}

// ---------------------------------------------------------------- scene state and rebuild
const P: Record<string, number> = defaults(scene);
const state = { figures: true, beam: true, storm: false };
let out: SceneOutput;
const sceneRoot = new THREE.Group();
world.add(sceneRoot);
const figureMeshes: THREE.Object3D[] = [];
let buildMs = 0;

const m4 = new THREE.Matrix4(), col = new THREE.Color(), scl = new THREE.Matrix4();

/** Matrix of a primitive: its frame times its size. */
function primMatrix(p: Primitive, target: THREE.Matrix4): THREE.Matrix4 {
  const c = p.cf;
  target.set(c[3], c[4], c[5], c[0], c[6], c[7], c[8], c[1], c[9], c[10], c[11], c[2], 0, 0, 0, 1);
  if (p.shape !== "template") target.multiply(scl.makeScale(p.size[0], p.size[1], p.size[2]));
  return target;
}

/** Rebuild everything from the current params (instanced: one mesh per shape × material). */
function rebuild(): void {
  const t0 = performance.now();
  scene.constrain?.(P);
  out = scene.build(P);
  for (const ch of [...sceneRoot.children]) {
    sceneRoot.remove(ch);
    if (ch instanceof THREE.InstancedMesh) ch.dispose();
  }
  figureMeshes.length = 0;
  const buckets = new Map<string, Primitive[]>();
  for (const p of out.prims) {
    const key = [p.shape === "template" ? p.template : p.shape, p.material, p.group === "Figures" ? "fig" : "", p.decor ? "d" : ""].join("|");
    let b = buckets.get(key);
    if (!b) buckets.set(key, (b = []));
    b.push(p);
  }
  for (const [key, list] of buckets) {
    const [shape, mat, fig, decor] = key.split("|");
    const mesh = new THREE.InstancedMesh(GEO[shape as keyof typeof GEO], material(mat), list.length);
    list.forEach((p, i) => {
      mesh.setMatrixAt(i, primMatrix(p, m4));
      mesh.setColorAt(i, col.setRGB(p.color[0], p.color[1], p.color[2], THREE.SRGBColorSpace));
    });
    mesh.castShadow = !decor && mat !== "neon";
    mesh.receiveShadow = true;
    mesh.frustumCulled = false;
    if (fig) {
      figureMeshes.push(mesh);
      mesh.visible = state.figures;
    }
    sceneRoot.add(mesh);
  }
  placeLights();
  updateGrass();
  buildMs = performance.now() - t0;
  refreshUI();
}

// ---------------------------------------------------------------- warm beam, spot and teal glow
const spot = new THREE.SpotLight(0xffc482, 900, 70, 0.4, 0.6, 1.6);
spot.castShadow = false;
world.add(spot, spot.target);
const teal = new THREE.PointLight(0x28dcc3, 400, 34, 1.6);
world.add(teal);
const beamMat = new THREE.MeshBasicMaterial({ color: 0xffcd8c, transparent: true, opacity: 0.11, blending: THREE.AdditiveBlending, depthWrite: false, side: THREE.DoubleSide });
const beam = new THREE.Mesh(new THREE.CylinderGeometry(1, 1, 1, 32, 1, true), beamMat);
world.add(beam);

function placeLights(): void {
  const s = out.lights.find((l) => l.name === "WarmSpot")!;
  spot.position.set(...s.pos);
  spot.target.position.set(s.pos[0] + s.dir![0] * 50, s.pos[1] + s.dir![1] * 50, s.pos[2] + s.dir![2] * 50);
  spot.angle = THREE.MathUtils.degToRad((s.angle ?? 30) / 2);
  const t = out.lights.find((l) => l.name === "TealGlow")!;
  teal.position.set(...t.pos);
  const b = out.beams[0];
  const from = new THREE.Vector3(...b.from), to = new THREE.Vector3(...b.to);
  const len = from.distanceTo(to);
  beam.geometry.dispose();
  beam.geometry = new THREE.CylinderGeometry(b.w0 / 2, b.w1 / 2, len, 32, 1, true);
  beam.position.copy(from).add(to).multiplyScalar(0.5);
  beam.quaternion.setFromUnitVectors(new THREE.Vector3(0, 1, 0), from.clone().sub(to).normalize());
  spot.visible = beam.visible = state.beam;
}

// ---------------------------------------------------------------- grass blades beyond the wall
const bladeGeo = (() => {
  const g = new THREE.BufferGeometry();
  const v: number[] = [];
  for (let k = 0; k < 3; k++) {
    const a = (k / 3) * Math.PI, c = Math.cos(a) * 0.5, s = Math.sin(a) * 0.5;
    v.push(-c, 0, -s, c, 0, s, 0, 1, 0);
  }
  g.setAttribute("position", new THREE.Float32BufferAttribute(v, 3));
  g.computeVertexNormals();
  return g;
})();
const grassMat = new THREE.MeshStandardMaterial({ color: 0xffffff, roughness: 0.9, side: THREE.DoubleSide });
let grass: THREE.InstancedMesh | null = null;
let grassKey = "";

/** Tufts of grass on the forest floor: sparse islands near the edge, dense further out (stable layout). */
function updateGrass(): void {
  const g = out.ground!;
  const key = g.y.toFixed(1);
  if (key === grassKey) return;
  grassKey = key;
  if (grass) {
    world.remove(grass);
    grass.dispose();
  }
  const rng = new Rng(4242);
  const N = 16000;
  grass = new THREE.InstancedMesh(bladeGeo, grassMat, N);
  let n = 0;
  for (let i = 0; i < N * 3 && n < N; i++) {
    const a = rng.next() * Math.PI * 2;
    const r = g.inner + Math.sqrt(rng.next()) * (g.outer - g.inner);
    const solid = g.inner + 40 + edgeWave(a);
    const t = (r - g.inner) / (solid - g.inner);
    const islands = 0.5 + 0.5 * Math.sin(a * 23 + r * 0.21) * Math.sin(a * 11 - r * 0.13);
    if (r < solid && islands < 1 - Math.min(1, t * 1.15)) continue;
    const h = 1.6 + rng.next() * 1.8;
    m4.compose(new THREE.Vector3(r * Math.cos(a), g.y + 0.2, r * Math.sin(a)), new THREE.Quaternion().setFromEuler(new THREE.Euler(0, rng.next() * 6.28, 0)), new THREE.Vector3(1.2 + rng.next(), h, 1.2 + rng.next()));
    grass.setMatrixAt(n, m4);
    grass.setColorAt(n, col.setHSL(0.27 + rng.next() * 0.04, 0.62, 0.38 + rng.next() * 0.12, THREE.SRGBColorSpace));
    n++;
  }
  grass.count = n;
  grass.receiveShadow = true;
  world.add(grass);
}

// ---------------------------------------------------------------- storm: clouds, rain, lightning
const storm = new THREE.Group();
world.add(storm);
const cloudTex = (() => {
  const c = document.createElement("canvas");
  c.width = c.height = 128;
  const x = c.getContext("2d")!;
  const gr = x.createRadialGradient(64, 64, 6, 64, 64, 64);
  gr.addColorStop(0, "rgba(255,255,255,0.95)");
  gr.addColorStop(1, "rgba(255,255,255,0)");
  x.fillStyle = gr;
  x.fillRect(0, 0, 128, 128);
  return new THREE.CanvasTexture(c);
})();
const clouds: THREE.Sprite[] = [];
{
  const rng = new Rng(777);
  for (let i = 0; i < 70; i++) {
    const m = new THREE.SpriteMaterial({ map: cloudTex, color: new THREE.Color().setHSL(0.6, 0.08, 0.35 + rng.next() * 0.3), transparent: true, opacity: 0, depthWrite: false, fog: false });
    const s = new THREE.Sprite(m);
    const a = rng.next() * Math.PI * 2, r = Math.sqrt(rng.next()) * 1.15;
    s.userData = { nx: Math.cos(a) * r, nz: Math.sin(a) * r, dy: rng.next() * 18, sz: 50 + rng.next() * 50 };
    storm.add(s);
    clouds.push(s);
  }
}
const RAIN = 4000;
const rainGeo = new THREE.BufferGeometry();
rainGeo.setAttribute("position", new THREE.Float32BufferAttribute(new Float32Array(RAIN * 6), 3));
const rainMat = new THREE.LineBasicMaterial({ color: 0xcddcf0, transparent: true, opacity: 0 });
const rain = new THREE.LineSegments(rainGeo, rainMat);
rain.frustumCulled = false;
storm.add(rain);
const rainSeed = new Float32Array(RAIN * 3).map(() => Math.random());
const flash = new THREE.PointLight(0xe1ecff, 0, 0, 0);
world.add(flash);
let stormAmt = 0; // 0..1, eases toward state.storm

/** One lightning strike: jagged bolt from a cloud to the ground + a flash. */
function strike(): void {
  if (!out) return;
  const R = P.D / 2;
  const a = Math.random() * Math.PI * 2, r = R * (0.2 + Math.random() * 1.6);
  const top = new THREE.Vector3(Math.cos(a) * r * 0.8, P.H + 78, Math.sin(a) * r * 0.8);
  const groundY = r > R + 5 ? out.ground!.y : 0.2;
  const bottom = new THREE.Vector3(Math.cos(a) * r, groundY, Math.sin(a) * r);
  const pts: THREE.Vector3[] = [top];
  for (let i = 1; i < 10; i++) {
    const p = top.clone().lerp(bottom, i / 10);
    const j = 6 * (1 - (i / 10) * 0.6);
    p.x += (Math.random() * 2 - 1) * j;
    p.z += (Math.random() * 2 - 1) * j;
    pts.push(p);
  }
  pts.push(bottom);
  const bolt = new THREE.Line(new THREE.BufferGeometry().setFromPoints(pts), new THREE.LineBasicMaterial({ color: 0xe1ecff, transparent: true }));
  world.add(bolt);
  flash.position.copy(top.clone().lerp(bottom, 0.3));
  const t0 = performance.now();
  const step = () => {
    const t = (performance.now() - t0) / 1000;
    const on = t < 0.08 || (t > 0.15 && t < 0.4);
    flash.intensity = on ? 60000 : Math.max(0, 60000 * (1 - (t - 0.4) / 0.4));
    (bolt.material as THREE.LineBasicMaterial).opacity = t < 0.4 ? (on ? 1 : 0) : Math.max(0, 1 - (t - 0.4) / 0.4);
    renderer.toneMappingExposure = 1.05 + (on ? 0.5 : 0);
    if (t < 0.85) requestAnimationFrame(step);
    else {
      world.remove(bolt);
      flash.intensity = 0;
      renderer.toneMappingExposure = 1.05;
    }
  };
  step();
}

function updateStorm(dt: number, time: number): void {
  stormAmt += ((state.storm ? 1 : 0) - stormAmt) * Math.min(1, dt * 0.6);
  storm.visible = stormAmt > 0.01;
  (world.background as THREE.Color).copy(SKY).lerp(SKY_STORM, stormAmt);
  (world.fog as THREE.Fog).color.copy(world.background as THREE.Color);
  sun.intensity = 2.4 - stormAmt * 1.2;
  if (!storm.visible) return;
  const R = P.D / 2, Rc = R + 40, baseY = P.H + 78;
  const ang = time * 0.012;
  for (const s of clouds) {
    const u = s.userData;
    const x = (u.nx * Math.cos(ang) - u.nz * Math.sin(ang)) * Rc, z = (u.nx * Math.sin(ang) + u.nz * Math.cos(ang)) * Rc;
    s.position.set(x, baseY + u.dy, z);
    s.scale.setScalar(u.sz * (R + 40) / 100);
    (s.material as THREE.SpriteMaterial).opacity = 0.85 * stormAmt;
  }
  const pos = rainGeo.attributes.position as THREE.BufferAttribute;
  const span = baseY;
  for (let i = 0; i < RAIN; i++) {
    const a = rainSeed[i * 3] * Math.PI * 2, r = Math.sqrt(rainSeed[i * 3 + 1]) * Rc;
    const y = span - ((rainSeed[i * 3 + 2] * span + time * 130) % span);
    const x = Math.cos(a) * r, z = Math.sin(a) * r;
    pos.setXYZ(i * 2, x, y, z);
    pos.setXYZ(i * 2 + 1, x, y - 2.6, z);
  }
  pos.needsUpdate = true;
  rainMat.opacity = 0.55 * stormAmt;
}

// ---------------------------------------------------------------- camera: orbit, views, fly, ground safety
type Orbit = { target: THREE.Vector3; yaw: number; pitch: number; dist: number; fov: number };
const cam: Orbit = { target: new THREE.Vector3(0, 4, 0), yaw: 0.6, pitch: 0.8, dist: 300, fov: 45 };
let anim: { from: Orbit; to: Orbit; t0: number; dur: number } | null = null;
let spin = 0, spinCur = 0;

function fromEye(eye: number[], target: number[], fov: number): Orbit {
  const v = new THREE.Vector3(eye[0] - target[0], eye[1] - target[1], eye[2] - target[2]);
  const d = v.length();
  return { target: new THREE.Vector3(...(target as [number, number, number])), yaw: Math.atan2(v.x, v.z), pitch: Math.asin(THREE.MathUtils.clamp(v.y / d, -1, 1)), dist: d, fov };
}
function eyeOf(c: Orbit): THREE.Vector3 {
  const cp = Math.cos(c.pitch);
  return c.target.clone().add(new THREE.Vector3(cp * Math.sin(c.yaw), Math.sin(c.pitch), cp * Math.cos(c.yaw)).multiplyScalar(c.dist));
}
let currentView = "overview";
function flyTo(viewId: string, dur = 0.9): void {
  const v = scene.views.find((x) => x.id === viewId)!;
  const g = v.get(P);
  const to = fromEye(g.eye, g.target, g.fov);
  const from = { ...cam, target: cam.target.clone() };
  let dy = to.yaw - from.yaw;
  while (dy > Math.PI) dy -= Math.PI * 2;
  while (dy < -Math.PI) dy += Math.PI * 2;
  to.yaw = from.yaw + dy;
  anim = { from, to, t0: performance.now(), dur: dur * 1000 };
  currentView = viewId;
  refreshUI();
}
/** Lowest allowed camera height at distance r: above the court floor, the wall top, or the forest floor. */
function groundAt(r: number): number {
  if (!out) return -1e9;
  const R = out.info.R, wallY = out.info.H + 4, forestY = out.info.Ht + 8;
  if (r <= R - 3) return 2;
  if (r <= R) return 2 + (wallY - 2) * ((r - (R - 3)) / 3);
  if (r <= R + 7) return wallY;
  return wallY + (forestY - wallY) * Math.min(1, (r - (R + 7)) / 6);
}
let lift = 0;
function updateCamera(dt: number): void {
  if (anim) {
    const t = Math.min(1, (performance.now() - anim.t0) / anim.dur);
    const e = t < 0.5 ? 4 * t * t * t : 1 - Math.pow(-2 * t + 2, 3) / 2;
    const f = anim.from, to = anim.to;
    cam.target.copy(f.target).lerp(to.target, e);
    cam.yaw = f.yaw + (to.yaw - f.yaw) * e;
    cam.pitch = f.pitch + (to.pitch - f.pitch) * e;
    cam.dist = Math.exp(Math.log(f.dist) + (Math.log(to.dist) - Math.log(f.dist)) * e);
    cam.fov = f.fov + (to.fov - f.fov) * e;
    if (t >= 1) anim = null;
  }
  spinCur += ((anim ? 0 : spin) - spinCur) * Math.min(1, dt * 1.2);
  if (!anim) cam.yaw += spinCur * dt;
  const eye = eyeOf(cam);
  const need = Math.max(0, groundAt(Math.hypot(eye.x, eye.z)) - eye.y);
  lift = need > lift ? need : lift + (need - lift) * Math.min(1, dt * 1.5);
  eye.y += lift;
  camera.position.copy(eye);
  camera.up.set(0, 1, 0);
  if (cam.pitch > 1.5) camera.up.set(-Math.sin(cam.yaw), 0, -Math.cos(cam.yaw));
  camera.lookAt(cam.target);
  camera.fov = cam.fov;
  camera.updateProjectionMatrix();
}

// mouse: left = orbit, right / middle = pan, wheel = zoom
let drag: null | "orbit" | "pan" = null;
canvas.addEventListener("contextmenu", (e) => e.preventDefault());
canvas.addEventListener("pointerdown", (e) => {
  if (previewing) return;
  drag = e.button === 0 && !e.shiftKey ? "orbit" : "pan";
  anim = null;
  canvas.setPointerCapture(e.pointerId);
});
canvas.addEventListener("pointerup", () => (drag = null));
canvas.addEventListener("pointermove", (e) => {
  if (!drag) return;
  if (drag === "orbit") {
    cam.yaw -= e.movementX * 0.005;
    cam.pitch = THREE.MathUtils.clamp(cam.pitch + e.movementY * 0.005, -0.35, 1.553);
  } else {
    const s = (2 * cam.dist * Math.tan(THREE.MathUtils.degToRad(cam.fov / 2))) / canvas.clientHeight;
    const right = new THREE.Vector3().setFromMatrixColumn(camera.matrixWorld, 0);
    const up = new THREE.Vector3().setFromMatrixColumn(camera.matrixWorld, 1);
    cam.target.add(right.multiplyScalar(-e.movementX * s)).add(up.multiplyScalar(e.movementY * s));
  }
});
canvas.addEventListener("wheel", (e) => {
  e.preventDefault();
  if (previewing) return;
  anim = null;
  cam.dist = THREE.MathUtils.clamp(cam.dist * Math.exp(e.deltaY * 0.0012), 1.5, 1500);
}, { passive: false });

// ---------------------------------------------------------------- panel UI (same look as the Roblox kit)
const $ = (id: string) => document.getElementById(id)!;
const viewKeys: Record<string, string> = { overview: "1", eye: "2", banner: "3", top: "T" };
const viewBtns = new Map<string, HTMLElement>();
for (const v of scene.views.filter((v) => v.id in viewKeys)) {
  const b = button(viewKeys[v.id], v.label, () => flyTo(v.id));
  viewBtns.set(v.id, b);
  $("views").append(b);
}
const resetBtn = button("R", "Reset sizes", () => resetDims());
const previewBtn = button("V", "Preview mode", () => togglePreview());
$("views").append(resetBtn, previewBtn);

const toggleEls: Record<string, HTMLElement> = {};
toggleEls.figures = toggle("F", "Figures", "#86d6a0", () => { state.figures = !state.figures; figureMeshes.forEach((m) => (m.visible = state.figures)); refreshUI(); });
toggleEls.beam = toggle("B", "Light beam", "#f2b872", () => { state.beam = !state.beam; spot.visible = beam.visible = state.beam; refreshUI(); });
toggleEls.storm = toggle("N", "Storm", "#78beff", () => { state.storm = !state.storm; refreshUI(); });
$("toggles").append(toggleEls.figures, toggleEls.beam, toggleEls.storm, button("L", "Lightning", () => strike()));

const sliderEls: Record<string, { input: HTMLInputElement; val: HTMLElement }> = {};
for (const d of scene.params) {
  const wrap = document.createElement("div");
  wrap.className = "slider";
  wrap.innerHTML = `<div class="row"><span>${d.label}</span><span class="val"></span></div><input type="range" min="${d.min}" max="${d.max}" step="${d.step}">`;
  const input = wrap.querySelector("input")!;
  input.addEventListener("input", () => {
    P[d.key] = +input.value;
    dirty = true;
  });
  sliderEls[d.key] = { input, val: wrap.querySelector(".val")! };
  $("sliders").append(wrap);
}
$("collapse").addEventListener("click", () => {
  const b = $("body");
  b.style.display = b.style.display === "none" ? "" : "none";
});

function button(key: string, label: string, onClick: () => void): HTMLElement {
  const b = document.createElement("button");
  b.className = "btn";
  b.innerHTML = `<span class="key">${key}</span><span class="lbl">${label}</span>`;
  b.addEventListener("click", onClick);
  return b;
}
function toggle(key: string, label: string, color: string, onClick: () => void): HTMLElement {
  const b = button(key, label, onClick);
  const pill = document.createElement("span");
  pill.className = "pill";
  pill.dataset.color = color;
  b.append(pill);
  return b;
}

function refreshUI(): void {
  for (const [id, b] of viewBtns) b.classList.toggle("on", id === currentView);
  previewBtn.classList.toggle("on", previewing);
  for (const k of ["figures", "beam", "storm"] as const) {
    const pill = toggleEls[k].querySelector(".pill") as HTMLElement;
    pill.classList.toggle("on", state[k]);
    pill.style.background = state[k] ? pill.dataset.color! : "";
  }
  for (const d of scene.params) {
    const s = sliderEls[d.key];
    if (document.activeElement !== s.input) s.input.value = String(P[d.key]);
    const pct = ((P[d.key] - d.min) / (d.max - d.min)) * 100;
    s.input.style.setProperty("--p", pct + "%");
    s.val.innerHTML = `${Math.round(P[d.key])} <small>${d.unit ?? ""}</small>`;
  }
  if (out) {
    const i = out.info;
    $("stats").innerHTML = [
      ["Courtyard", "Ø" + Math.round(P.D)], ["Walls", Math.round(P.H) + " +1.4"], ["Sunken", Math.round(i.Ht) + " studs"], ["Well", "Ø" + i.W],
      ["Ring path", Math.round(i.ringW) + " wide"], ["Arches", "14 × 22"], ["Parts", String(i.parts)], ["Rebuild", Math.round(buildMs) + " ms"],
    ].map(([a, b]) => `<div><span>${a}</span> ${b}</div>`).join("");
  }
  $("hint").innerHTML = "<b>LMB</b> orbit &nbsp; <b>RMB</b> pan &nbsp; <b>Wheel</b> zoom &nbsp; <b>V</b> preview &nbsp; <b>H</b> hide UI";
}

function resetDims(): void {
  Object.assign(P, defaults(scene));
  dirty = true;
}

// ---------------------------------------------------------------- preview: runs scene.preview step by step
let previewing = false;
let previewToken = 0;
const tweens = new Map<string, (now: number) => boolean>();

function tweenParam(key: string, to: number, dur: number): void {
  const from = P[key], t0 = performance.now();
  tweens.set(key, (now) => {
    const t = Math.min(1, (now - t0) / (dur * 1000));
    const e = t < 0.5 ? 4 * t * t * t : 1 - Math.pow(-2 * t + 2, 3) / 2;
    P[key] = from + (to - from) * e;
    dirty = true;
    return t >= 1;
  });
}
const sleep = (s: number) => new Promise((r) => setTimeout(r, s * 1000));

async function runPreview(token: number): Promise<void> {
  while (token === previewToken) {
    for (const st of scene.preview as PreviewStep[]) {
      if (token !== previewToken) return;
      if (st.do === "view") { flyTo(st.view, st.dur); spin = st.spin ?? 0; }
      else if (st.do === "param") tweenParam(st.key, st.to, st.dur);
      else if (st.do === "toggle") { state.storm = st.on; refreshUI(); }
      else if (st.do === "strike") strike();
      else if (st.do === "wait") await sleep(st.dur);
    }
  }
}
function togglePreview(): void {
  previewing = !previewing;
  document.body.classList.toggle("preview", previewing);
  previewToken++;
  tweens.clear();
  spin = 0;
  if (previewing) {
    Object.assign(P, defaults(scene));
    state.storm = false;
    dirty = true;
    runPreview(previewToken);
  } else {
    for (const k in P) P[k] = Math.round(P[k]);
    dirty = true;
    flyTo("overview");
  }
  refreshUI();
}

addEventListener("keydown", (e) => {
  if (e.target instanceof HTMLInputElement) return;
  const k = e.key.toLowerCase();
  if (k === "v") return togglePreview();
  if (k === "h") { $("panel").style.display = $("panel").style.display === "none" ? "" : "none"; $("hint").style.display = $("panel").style.display; return; }
  if (previewing) return;
  const byKey: Record<string, string> = { "1": "overview", "2": "eye", "3": "banner", t: "top" };
  if (byKey[k]) flyTo(byKey[k]);
  else if (k === "f") toggleEls.figures.click();
  else if (k === "b") toggleEls.beam.click();
  else if (k === "n") toggleEls.storm.click();
  else if (k === "l") strike();
  else if (k === "r") resetDims();
});

// ---------------------------------------------------------------- main loop
let dirty = true, lastBuild = 0, last = performance.now();
function resize(): void {
  const w = canvas.clientWidth, h = canvas.clientHeight;
  if (canvas.width !== Math.round(w * renderer.getPixelRatio()) || canvas.height !== Math.round(h * renderer.getPixelRatio())) {
    renderer.setSize(w, h, false);
    camera.aspect = w / h;
  }
}
function frame(now: number): void {
  const dt = Math.min(0.1, (now - last) / 1000);
  last = now;
  for (const [k, f] of tweens) if (f(now)) tweens.delete(k);
  if (dirty && now - lastBuild > 60) {
    dirty = false;
    lastBuild = now;
    rebuild();
  }
  resize();
  updateCamera(dt);
  updateStorm(dt, now / 1000);
  renderer.render(world, camera);
  requestAnimationFrame(frame);
}
rebuild();
Object.assign(cam, fromEye(scene.views[0].get(P).eye, scene.views[0].get(P).target, 42));
flyTo("overview", 0.01);
requestAnimationFrame(frame);
