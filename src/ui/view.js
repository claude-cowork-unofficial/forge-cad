// 3D viewport: camera, navigation, body rendering, picking, gizmo, view cube, section, overlays.
import * as THREE from 'three';
import { OrbitControls } from 'three/examples/jsm/controls/OrbitControls.js';
import { TransformControls } from 'three/examples/jsm/controls/TransformControls.js';
import { LineSegments2 } from 'three/examples/jsm/lines/LineSegments2.js';
import { LineSegmentsGeometry } from 'three/examples/jsm/lines/LineSegmentsGeometry.js';
import { LineMaterial } from 'three/examples/jsm/lines/LineMaterial.js';
import { A, bodyColor, isHidden } from './app.js';

export const V = { dirty: true, anim: 0, onFrame: [] };
const geoCache = new Map();
const vis = new Map();
const ACCENT = new THREE.Color('#f28c28');

export function initView(container) {
  const renderer = new THREE.WebGLRenderer({ antialias: true, alpha: true });
  renderer.setPixelRatio(Math.min(2, window.devicePixelRatio || 1));
  renderer.localClippingEnabled = true;
  renderer.autoClear = false;
  container.prepend(renderer.domElement);
  renderer.domElement.tabIndex = 0;
  const scene = new THREE.Scene();
  const persp = new THREE.PerspectiveCamera(38, 1, 0.5, 50000);
  persp.up.set(0, 0, 1);
  persp.position.set(150, -230, 170);
  const ortho = new THREE.OrthographicCamera(-100, 100, 100, -100, -50000, 50000);
  ortho.up.set(0, 0, 1);
  Object.assign(V, { renderer, scene, persp, ortho, camera: persp, container, canvas: renderer.domElement });

  scene.add(new THREE.HemisphereLight(0xffffff, 0x8c99a8, 1.9));
  const key = new THREE.DirectionalLight(0xffffff, 1.9);
  key.position.set(0.4, -0.6, 1);
  const fill = new THREE.DirectionalLight(0xffffff, 0.6);
  fill.position.set(-0.6, 0.8, -0.3);
  V.lightRig = new THREE.Group();
  V.lightRig.add(key, fill);
  scene.add(V.lightRig);

  // build plate (Tinkercad-style)
  V.plate = new THREE.Group();
  const P = 300;
  const plane = new THREE.Mesh(new THREE.PlaneGeometry(P, P), new THREE.MeshBasicMaterial({ color: 0x9cc7f2, transparent: true, opacity: 0.28, depthWrite: false, side: THREE.DoubleSide }));
  plane.renderOrder = -2;
  V.plate.add(plane);
  const minor = [], major = [];
  for (let i = -P / 2; i <= P / 2; i += 5) {
    const arr = i % 50 === 0 ? major : minor;
    arr.push(-P / 2, i, 0, P / 2, i, 0, i, -P / 2, 0, i, P / 2, 0);
  }
  const lg = (arr, color, op) => {
    const g = new THREE.BufferGeometry();
    g.setAttribute('position', new THREE.Float32BufferAttribute(arr, 3));
    const l = new THREE.LineSegments(g, new THREE.LineBasicMaterial({ color, transparent: true, opacity: op, depthWrite: false }));
    l.renderOrder = -1;
    return l;
  };
  V.plate.add(lg(minor, 0x5d8fc4, 0.35), lg(major, 0x2f6aa8, 0.7));
  V.plate.add(lg([0, 0, 0.01, 40, 0, 0.01], 0xe5484d, 1), lg([0, 0, 0.01, 0, 40, 0.01], 0x30a46c, 1));
  scene.add(V.plate);

  V.bodies = new THREE.Group(); scene.add(V.bodies);
  V.overlay = new THREE.Group(); scene.add(V.overlay);
  V.sketchGroup = new THREE.Group(); scene.add(V.sketchGroup);
  V.hl = new THREE.Group(); scene.add(V.hl);

  const controls = new OrbitControls(persp, renderer.domElement);
  controls.mouseButtons = { LEFT: THREE.MOUSE.ROTATE, MIDDLE: THREE.MOUSE.PAN, RIGHT: THREE.MOUSE.PAN };
  controls.zoomToCursor = true;
  controls.screenSpacePanning = true;
  controls.addEventListener('change', () => { V.dirty = true; });
  V.controls = controls;

  V.pivot = new THREE.Object3D();
  scene.add(V.pivot);
  const gizmo = new TransformControls(persp, renderer.domElement);
  gizmo.setSize(0.95);
  scene.add(gizmo.getHelper());
  gizmo.addEventListener('dragging-changed', (e) => {
    controls.enabled = !e.value;
    if (e.value) { V.pivotStart = V.pivot.matrixWorld.clone(); }
    else if (V.pivotStart) {
      const delta = V.pivot.matrixWorld.clone().multiply(V.pivotStart.clone().invert());
      V.pivotStart = null;
      if (V.onGizmoCommit) V.onGizmoCommit(delta);
    }
  });
  gizmo.addEventListener('objectChange', () => {
    if (!V.pivotStart) return;
    V.pivot.updateMatrixWorld();
    const delta = V.pivot.matrixWorld.clone().multiply(V.pivotStart.clone().invert());
    for (const id of A.sel) { const v = vis.get(id); if (v) { v.group.matrixAutoUpdate = false; v.group.matrix.copy(delta); v.group.matrixWorldNeedsUpdate = true; } }
    V.dirty = true;
  });
  gizmo.addEventListener('change', () => { V.dirty = true; });
  V.gizmo = gizmo;

  initViewCube();
  const ro = new ResizeObserver(resize);
  ro.observe(container);
  resize();
  const loop = () => {
    requestAnimationFrame(loop);
    for (const fn of V.onFrame) fn();
    if (V.camAnim) stepCamAnim();
    if (!V.dirty && !V.anim) return;
    V.dirty = false;
    render();
  };
  requestAnimationFrame(loop);
}

function resize() {
  const w = V.container.clientWidth, h = V.container.clientHeight;
  V.renderer.setSize(w, h, false);
  V.persp.aspect = w / Math.max(1, h);
  V.persp.updateProjectionMatrix();
  updateOrtho();
  for (const m of LINE_MATS) m.resolution.set(w, h);
  V.dirty = true;
}
function updateOrtho() {
  const w = V.container.clientWidth, h = V.container.clientHeight;
  const d = V.persp.position.distanceTo(V.controls.target);
  const hh = d * Math.tan(THREE.MathUtils.degToRad(V.persp.fov / 2));
  V.ortho.left = -hh * w / h; V.ortho.right = hh * w / h; V.ortho.top = hh; V.ortho.bottom = -hh;
  V.ortho.updateProjectionMatrix();
}

export function setOrtho(on) {
  const target = V.controls.target.clone();
  if (on) {
    updateOrtho();
    V.ortho.position.copy(V.persp.position);
    V.ortho.quaternion.copy(V.persp.quaternion);
    V.ortho.zoom = 1;
    V.ortho.updateProjectionMatrix();
    V.camera = V.ortho;
  } else {
    V.persp.position.copy(V.ortho.position);
    const dir = V.persp.position.clone().sub(target).normalize();
    const dist = (V.ortho.top - V.ortho.bottom) / V.ortho.zoom / 2 / Math.tan(THREE.MathUtils.degToRad(V.persp.fov / 2));
    V.persp.position.copy(target).addScaledVector(dir, dist);
    V.camera = V.persp;
  }
  V.controls.object = V.camera;
  V.gizmo.camera = V.camera;
  V.controls.target.copy(target);
  V.controls.update();
  V.dirty = true;
}

function render() {
  const r = V.renderer;
  V.lightRig.quaternion.copy(V.camera.quaternion);
  V.lightRig.position.copy(V.camera.position);
  r.setScissorTest(false);
  r.clear();
  const w = V.container.clientWidth, h = V.container.clientHeight;
  r.setViewport(0, 0, w, h);
  r.render(V.scene, V.camera);
  // view cube
  const s = 104;
  r.clearDepth();
  r.setScissorTest(true);
  r.setScissor(w - s - 10, h - s - 10, s, s);
  r.setViewport(w - s - 10, h - s - 10, s, s);
  const dir = V.camera.position.clone().sub(V.controls.target).normalize();
  V.cubeCam.position.copy(dir.multiplyScalar(5));
  V.cubeCam.up.copy(V.camera.up);
  V.cubeCam.lookAt(0, 0, 0);
  r.render(V.cubeScene, V.cubeCam);
  r.setScissorTest(false);
  r.setViewport(0, 0, w, h);
}
export function requestRender() { V.dirty = true; }

// ---------- view cube ----------
function labelTex(text) {
  const c = document.createElement('canvas');
  c.width = c.height = 128;
  const g = c.getContext('2d');
  g.fillStyle = '#e9eef4'; g.fillRect(0, 0, 128, 128);
  g.strokeStyle = '#8b96a3'; g.lineWidth = 4; g.strokeRect(2, 2, 124, 124);
  g.fillStyle = '#2b3036'; g.font = 'bold 26px Segoe UI, sans-serif'; g.textAlign = 'center'; g.textBaseline = 'middle';
  g.fillText(text, 64, 66);
  const t = new THREE.CanvasTexture(c);
  t.colorSpace = THREE.SRGBColorSpace;
  return t;
}
function initViewCube() {
  V.cubeScene = new THREE.Scene();
  V.cubeCam = new THREE.OrthographicCamera(-1.6, 1.6, 1.6, -1.6, 0.1, 20);
  const cube = new THREE.Mesh(new THREE.BoxGeometry(1.9, 1.9, 1.9), new THREE.MeshBasicMaterial({ color: 0xe9eef4 }));
  V.cube = cube;
  V.cubeScene.add(cube);
  const faces = [['RIGHT', [1, 0, 0], [0, 0, 1]], ['LEFT', [-1, 0, 0], [0, 0, 1]], ['BACK', [0, 1, 0], [0, 0, 1]], ['FRONT', [0, -1, 0], [0, 0, 1]], ['TOP', [0, 0, 1], [0, 1, 0]], ['BOTTOM', [0, 0, -1], [0, -1, 0]]];
  for (const [name, n, up] of faces) {
    const z = new THREE.Vector3(...n), y = new THREE.Vector3(...up), x = new THREE.Vector3().crossVectors(y, z);
    const pl = new THREE.Mesh(new THREE.PlaneGeometry(1.9, 1.9), new THREE.MeshBasicMaterial({ map: labelTex(name) }));
    pl.matrixAutoUpdate = false;
    pl.matrix.makeBasis(x, y, z).setPosition(z.clone().multiplyScalar(0.951));
    V.cubeScene.add(pl);
  }
  const edges = new THREE.LineSegments(new THREE.EdgesGeometry(cube.geometry), new THREE.LineBasicMaterial({ color: 0x5d6873 }));
  V.cubeScene.add(edges);
}
export function cubeHit(ev) {
  const rect = V.canvas.getBoundingClientRect();
  const s = 104, x = ev.clientX - rect.left, y = ev.clientY - rect.top;
  const x0 = rect.width - s - 10, y0 = 10;
  if (x < x0 || x > x0 + s || y < y0 || y > y0 + s) return null;
  const ndc = new THREE.Vector2(((x - x0) / s) * 2 - 1, -((y - y0) / s) * 2 + 1);
  const rc = new THREE.Raycaster();
  rc.setFromCamera(ndc, V.cubeCam);
  const hit = rc.intersectObject(V.cube)[0];
  if (!hit) return 'none';
  // snap to face, edge or corner by hit position
  const p = hit.point;
  const d = new THREE.Vector3(Math.abs(p.x) > 0.62 ? Math.sign(p.x) : 0, Math.abs(p.y) > 0.62 ? Math.sign(p.y) : 0, Math.abs(p.z) > 0.62 ? Math.sign(p.z) : 0);
  if (d.lengthSq() === 0) d.copy(hit.face.normal);
  return d.normalize();
}

// ---------- camera animation ----------
export function lookFrom(dir, target, dist) {
  const t = target ? target.clone() : V.controls.target.clone();
  const d = dist || V.camera.position.distanceTo(V.controls.target);
  const n = dir.clone().normalize();
  if (Math.abs(n.z) > 0.9995) n.set(0, -0.002, Math.sign(n.z)).normalize();
  const end = t.clone().addScaledVector(n, d);
  V.camAnim = { t0: performance.now(), from: V.camera.position.clone(), to: end, tfrom: V.controls.target.clone(), tto: t, upFrom: V.camera.up.clone(), upTo: new THREE.Vector3(0, 0, 1) };
}
function stepCamAnim() {
  const a = V.camAnim;
  let k = Math.min(1, (performance.now() - a.t0) / 380);
  if (window.matchMedia && window.matchMedia('(prefers-reduced-motion: reduce)').matches) k = 1;
  const e = k < 0.5 ? 2 * k * k : 1 - Math.pow(-2 * k + 2, 2) / 2;
  const tgt = a.tfrom.clone().lerp(a.tto, e);
  // slerp direction to avoid passing through the target
  const d0 = a.from.clone().sub(a.tfrom), d1 = a.to.clone().sub(a.tto);
  const l = THREE.MathUtils.lerp(d0.length(), d1.length(), e);
  const q = new THREE.Quaternion().setFromUnitVectors(d0.clone().normalize(), d1.clone().normalize());
  const qi = new THREE.Quaternion().slerp(q, e);
  const dir = d0.clone().normalize().applyQuaternion(qi).multiplyScalar(l);
  V.camera.position.copy(tgt).add(dir);
  V.camera.up.copy(a.upFrom.clone().lerp(a.upTo, e).normalize());
  V.controls.target.copy(tgt);
  V.camera.lookAt(tgt);
  if (k >= 1) { V.camAnim = null; V.camera.up.copy(a.upTo); V.controls.update(); }
  if (V.camera === V.ortho) updateOrthoKeepZoom();
  V.dirty = true;
}
function updateOrthoKeepZoom() { V.ortho.updateProjectionMatrix(); }

export function sceneBox(ids) {
  const box = new THREE.Box3();
  for (const b of A.bodies) {
    if (ids && !ids.includes(b.id)) continue;
    if (isHidden(b.id) || !b.bbox) continue;
    box.expandByPoint(new THREE.Vector3(...b.bbox[0]));
    box.expandByPoint(new THREE.Vector3(...b.bbox[1]));
  }
  return box;
}
export function fitView(ids, dir) {
  let box = sceneBox(ids);
  if (box.isEmpty()) box = new THREE.Box3(new THREE.Vector3(-60, -60, 0), new THREE.Vector3(60, 60, 30));
  const c = box.getCenter(new THREE.Vector3());
  const r = Math.max(10, box.getSize(new THREE.Vector3()).length() / 2);
  const dist = r / Math.sin(THREE.MathUtils.degToRad(V.persp.fov / 2)) * 1.1;
  const d = dir || V.camera.position.clone().sub(V.controls.target).normalize();
  lookFrom(d, c, dist);
  if (V.camera === V.ortho) { V.ortho.zoom = 1; const hh = r * 1.15; const asp = V.container.clientWidth / V.container.clientHeight; V.ortho.top = hh; V.ortho.bottom = -hh; V.ortho.left = -hh * asp; V.ortho.right = hh * asp; V.ortho.updateProjectionMatrix(); }
}

// ---------- bodies ----------
function buildGeo(b) {
  const m = b.mesh;
  const geom = new THREE.BufferGeometry();
  geom.setAttribute('position', new THREE.BufferAttribute(m.vertices, 3));
  geom.setAttribute('normal', new THREE.BufferAttribute(m.normals, 3));
  geom.setIndex(new THREE.BufferAttribute(m.triangles, 1));
  geom.computeBoundingSphere(); geom.computeBoundingBox();
  const lineGeom = new THREE.BufferGeometry();
  lineGeom.setAttribute('position', new THREE.BufferAttribute(m.lines, 3));
  return { geom, lineGeom, faces: m.faces, edges: m.edges, lines: m.lines, vertices: m.vertices, triangles: m.triangles, faceGeo: new Map() };
}
export function geoOf(id) { const b = A.bodyById.get(id); return b ? geoCache.get(b.serial) : null; }

export function syncBodies() {
  const live = new Set();
  const missing = [];
  for (const b of A.bodies) {
    if (b.mesh && !geoCache.has(b.serial)) geoCache.set(b.serial, buildGeo(b));
    const g = geoCache.get(b.serial);
    if (!g) { if (!b.err) missing.push(b.id); continue; }
    live.add(b.id);
    let v = vis.get(b.id);
    if (!v || v.serial !== b.serial) {
      if (v) V.bodies.remove(v.group);
      const mat = new THREE.MeshStandardMaterial({ color: 0xffffff, metalness: 0.05, roughness: 0.6, polygonOffset: true, polygonOffsetFactor: 1, polygonOffsetUnits: 1 });
      const mesh = new THREE.Mesh(g.geom, mat);
      mesh.userData.bodyId = b.id;
      const edges = new THREE.LineSegments(g.lineGeom, new THREE.LineBasicMaterial({ color: 0x1b2026, transparent: true, opacity: 0.55 }));
      edges.userData.bodyId = b.id;
      const group = new THREE.Group();
      group.add(mesh, edges);
      group.userData.bodyId = b.id;
      V.bodies.add(group);
      v = { group, mesh, edges, serial: b.serial, mat };
      vis.set(b.id, v);
    }
    v.group.matrixAutoUpdate = true;
    v.group.position.set(0, 0, 0); v.group.rotation.set(0, 0, 0); v.group.scale.set(1, 1, 1);
    v.group.updateMatrix();
  }
  for (const [id, v] of vis) if (!live.has(id)) { V.bodies.remove(v.group); vis.delete(id); }
  // drop geometries no longer used
  const used = new Set(A.bodies.map((b) => b.serial));
  for (const [s, g] of geoCache) if (!used.has(s) && !(V.pinned && V.pinned.has(s))) { g.geom.dispose(); g.lineGeom.dispose(); geoCache.delete(s); }
  styleBodies();
  applySection();
  return missing;
}

export function styleBodies() {
  for (const [id, v] of vis) {
    const b = A.bodyById.get(id);
    if (!b) continue;
    const hidden = isHidden(id) || (V.hideIds && V.hideIds.has(id));
    v.group.visible = !hidden;
    if (v.custom) continue;
    const sel = A.sel.has(id);
    const m = v.mesh.material;
    if (b.hole) {
      m.color.set(0xa6b0bb); m.transparent = true; m.opacity = sel ? 0.5 : 0.32; m.depthWrite = false;
    } else {
      m.color.set(bodyColor(id)); m.transparent = !!V.ghostOthers && !sel; m.opacity = m.transparent ? 0.25 : 1; m.depthWrite = !m.transparent;
    }
    m.emissive.set(sel ? ACCENT : 0x000000);
    m.emissiveIntensity = sel ? 0.28 : 0;
    m.needsUpdate = true;
    v.edges.material.color.set(sel ? ACCENT : 0x1b2026);
    v.edges.material.opacity = sel ? 1 : (b.hole ? 0.35 : 0.55);
  }
  V.dirty = true;
}
export function visOf(id) { return vis.get(id); }

// custom vertex-colour display (stress / pressure results)
export function setBodyColors(id, colors, disp, dispScale, mesh) {
  const v = vis.get(id);
  if (!v) return;
  const g = geoOf(id);
  if (!colors) {
    if (v.custom) { if (v.mesh.geometry !== g.geom) v.mesh.geometry.dispose(); v.mesh.geometry = g.geom; v.mesh.material = v.mat; v.edges.visible = true; v.custom = false; v.customMesh = null; }
    styleBodies();
    return;
  }
  const src = mesh || { V: g.vertices, N: g.geom.attributes.normal.array, T: g.triangles };
  let geom = v.custom && v.customMesh === src ? v.mesh.geometry : null;
  if (!geom) {
    if (v.custom && v.mesh.geometry !== g.geom) v.mesh.geometry.dispose();
    geom = new THREE.BufferGeometry();
    geom.setAttribute('position', new THREE.BufferAttribute(new Float32Array(src.V), 3));
    geom.setAttribute('normal', new THREE.BufferAttribute(new Float32Array(src.N), 3));
    geom.setIndex(new THREE.BufferAttribute(src.T, 1));
    geom.setAttribute('color', new THREE.BufferAttribute(new Float32Array(src.V.length), 3));
    v.mesh.geometry = geom;
    if (!v.custom) v.mesh.material = new THREE.MeshStandardMaterial({ vertexColors: true, metalness: 0, roughness: 0.7, polygonOffset: true, polygonOffsetFactor: 1, polygonOffsetUnits: 1, clippingPlanes: v.mat.clippingPlanes });
    v.custom = true;
    v.customMesh = src;
    v.baseNormals = new Float32Array(src.N);
  }
  geom.attributes.color.array.set(colors);
  geom.attributes.color.needsUpdate = true;
  const pos = geom.attributes.position.array;
  const k = disp ? dispScale || 0 : 0;
  for (let i = 0; i < pos.length; i++) pos[i] = src.V[i] + (disp ? disp[i] * k : 0);
  geom.attributes.position.needsUpdate = true;
  if (k) geom.computeVertexNormals(); else { geom.attributes.normal.array.set(v.baseNormals); geom.attributes.normal.needsUpdate = true; }
  geom.computeBoundingSphere();
  v.edges.visible = !k;
  v.group.visible = true;
  V.dirty = true;
}

// ---------- picking ----------
const rc = new THREE.Raycaster();
export function ndcOf(ev) {
  const r = V.canvas.getBoundingClientRect();
  return new THREE.Vector2(((ev.clientX - r.left) / r.width) * 2 - 1, -((ev.clientY - r.top) / r.height) * 2 + 1);
}
export function rayOf(ev) { rc.setFromCamera(ndcOf(ev), V.camera); return rc.ray.clone(); }
function faceOfTri(g, tri) {
  const idx = tri * 3;
  let lo = 0, hi = g.faces.length - 1;
  while (lo <= hi) {
    const mid = (lo + hi) >> 1, f = g.faces[mid];
    if (idx < f.start) hi = mid - 1; else if (idx >= f.start + f.count) lo = mid + 1; else return mid;
  }
  return -1;
}
export function pickBody(ev, opts = {}) {
  rc.setFromCamera(ndcOf(ev), V.camera);
  const meshes = [];
  for (const [id, v] of vis) {
    if (!v.group.visible) continue;
    if (opts.only && !opts.only.includes(id)) continue;
    if (opts.skipHoles && A.bodyById.get(id)?.hole) continue;
    meshes.push(v.mesh);
  }
  const clip = V.sectionPlane;
  const hits = rc.intersectObjects(meshes, false).filter((h) => !clip || clip.distanceToPoint(h.point) >= -1e-6);
  if (!hits.length) return null;
  const h = hits[0];
  const id = h.object.userData.bodyId;
  const g = geoOf(id);
  const fi = g ? faceOfTri(g, h.faceIndex) : -1;
  const f = fi >= 0 ? g.faces[fi] : null;
  return { id, face: fi, point: h.point.clone(), normal: f ? new THREE.Vector3(...f.n) : h.face.normal.clone(), faceInfo: f, distance: h.distance };
}
export function pickEdge(ev, ids, maxPx = 8) {
  const r = V.canvas.getBoundingClientRect();
  const mx = ev.clientX - r.left, my = ev.clientY - r.top;
  const hit = pickBody(ev, { only: ids });
  const cam = V.camera;
  rc.setFromCamera(ndcOf(ev), cam);
  const ray = rc.ray.clone();
  const onSeg = new THREE.Vector3();
  let best = null;
  const a = new THREE.Vector3(), b = new THREE.Vector3();
  const toS = (p) => { const q = p.clone().project(cam); return [(q.x + 1) / 2 * r.width, (1 - q.y) / 2 * r.height, q.z]; };
  for (const id of ids) {
    const g = geoOf(id);
    const v = vis.get(id);
    if (!g || !v || !v.group.visible) continue;
    const L = g.lines;
    g.edges.forEach((e, ei) => {
      for (let k = e.start; k < e.start + e.count - 1; k += 2) {
        a.set(L[3 * k], L[3 * k + 1], L[3 * k + 2]); b.set(L[3 * k + 3], L[3 * k + 4], L[3 * k + 5]);
        const sa = toS(a), sb = toS(b);
        if (sa[2] > 1 || sb[2] > 1) continue;
        const dx = sb[0] - sa[0], dy = sb[1] - sa[1];
        const l2 = dx * dx + dy * dy;
        let t = l2 ? ((mx - sa[0]) * dx + (my - sa[1]) * dy) / l2 : 0;
        t = Math.max(0, Math.min(1, t));
        const d = Math.hypot(mx - sa[0] - t * dx, my - sa[1] - t * dy);
        if (d > maxPx) continue;
        ray.distanceSqToSegment(a, b, null, onSeg);
        const wp = onSeg.clone();
        const depth = wp.distanceTo(ray.origin);
        if (hit && depth > hit.distance + Math.max(0.05, hit.distance * 0.004)) continue;
        if (!best || d < best.px - 0.5 || (Math.abs(d - best.px) <= 0.5 && depth < best.depth)) best = { id, edge: ei, px: d, depth, info: e, point: wp };
      }
    });
  }
  return best;
}
export function planeHit(ev, plane) {
  rc.setFromCamera(ndcOf(ev), V.camera);
  const p = new THREE.Vector3();
  return rc.ray.intersectPlane(plane, p) ? p : null;
}
export function toScreen(p) {
  const r = V.canvas.getBoundingClientRect();
  const q = new THREE.Vector3(...(Array.isArray(p) ? p : [p.x, p.y, p.z])).project(V.camera);
  return [(q.x + 1) / 2 * r.width, (1 - q.y) / 2 * r.height];
}

// ---------- highlight helpers ----------
const LINE_MATS = [];
export function lineMat(color, width = 4, opts = {}) {
  const m = new LineMaterial({ color, linewidth: width, worldUnits: false, transparent: true, depthTest: opts.depthTest !== false, ...opts });
  m.resolution.set(V.container.clientWidth, V.container.clientHeight);
  LINE_MATS.push(m);
  return m;
}
export function fatLines(points, color, width = 4, opts) {
  const g = new LineSegmentsGeometry();
  g.setPositions(points);
  const l = new LineSegments2(g, lineMat(color, width, opts));
  l.computeLineDistances();
  return l;
}
export function edgeLine(id, ei, color, width = 5) {
  const g = geoOf(id);
  if (!g) return null;
  const e = g.edges[ei];
  const pts = Array.from(g.lines.subarray(e.start * 3, (e.start + e.count) * 3));
  if (pts.length < 6) return null;
  return fatLines(pts, color, width, { depthTest: false });
}
export function faceMesh(id, fi, color, opacity = 0.55) {
  const g = geoOf(id);
  if (!g || fi < 0) return null;
  let geo = g.faceGeo.get(fi);
  if (!geo) {
    const f = g.faces[fi];
    geo = new THREE.BufferGeometry();
    geo.setAttribute('position', g.geom.attributes.position);
    geo.setAttribute('normal', g.geom.attributes.normal);
    geo.setIndex(new THREE.BufferAttribute(g.triangles.slice(f.start, f.start + f.count), 1));
    g.faceGeo.set(fi, geo);
  }
  const m = new THREE.Mesh(geo, new THREE.MeshBasicMaterial({ color, transparent: true, opacity, depthTest: true, polygonOffset: true, polygonOffsetFactor: -2, polygonOffsetUnits: -2, side: THREE.DoubleSide }));
  m.renderOrder = 5;
  return m;
}
export function clearGroup(g) {
  for (const c of [...g.children]) {
    g.remove(c);
    c.traverse?.((o) => { if (o.geometry && !o.geometry.userData?.shared && o.geometry !== o.parent?.geometry) { /* geometries from caches are shared; leave them */ } });
  }
  V.dirty = true;
}
export function marker(p, color = 0xf28c28, size = 1) {
  const m = new THREE.Mesh(new THREE.SphereGeometry(size, 16, 12), new THREE.MeshBasicMaterial({ color, depthTest: false }));
  m.position.set(...(Array.isArray(p) ? p : [p.x, p.y, p.z]));
  m.renderOrder = 10;
  return m;
}
export function arrow(from, dir, len, color) {
  const a = new THREE.ArrowHelper(new THREE.Vector3(...dir).normalize(), new THREE.Vector3(...from), len, color, len * 0.3, len * 0.18);
  a.traverse((o) => { if (o.material) { o.material.depthTest = false; o.material.transparent = true; } o.renderOrder = 11; });
  return a;
}
export function sceneScale() {
  const box = sceneBox();
  return box.isEmpty() ? 50 : Math.max(10, box.getSize(new THREE.Vector3()).length());
}

// ---------- section view ----------
export function setSection(s) {
  V.section = s;
  V.sectionPlane = s ? new THREE.Plane(new THREE.Vector3(...(s.axis === 'X' ? [-1, 0, 0] : s.axis === 'Y' ? [0, -1, 0] : [0, 0, -1])).multiplyScalar(s.flip ? -1 : 1), 0) : null;
  if (V.sectionPlane) V.sectionPlane.constant = s.flip ? -s.offset : s.offset;
  applySection();
}
function applySection() {
  const planes = V.sectionPlane ? [V.sectionPlane] : [];
  for (const [, v] of vis) {
    v.mat.clippingPlanes = planes; v.mat.side = planes.length ? THREE.DoubleSide : THREE.FrontSide; v.mat.needsUpdate = true;
    if (v.custom) { v.mesh.material.clippingPlanes = planes; v.mesh.material.needsUpdate = true; }
    v.edges.material.clippingPlanes = planes; v.edges.material.needsUpdate = true;
  }
  V.dirty = true;
}

export { THREE };
