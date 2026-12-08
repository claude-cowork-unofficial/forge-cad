// Draggable 3D handles: screen-size-constant knobs and arrows the mouse can grab.
import { V, THREE, ndcOf } from './view.js';

export const H = { items: [], drag: null, hover: null };
let group = null;

export function initHandles() {
  group = new THREE.Group();
  group.renderOrder = 20;
  V.scene.add(group);
  V.onFrame.push(scaleHandles);
}
function scaleHandles() {
  if (!group || !group.children.length) return;
  for (const it of H.items) {
    if (!it.obj.visible) continue;
    const d = V.camera.isOrthographicCamera ? (V.ortho.top - V.ortho.bottom) / V.ortho.zoom * 1.3 : V.camera.position.distanceTo(it.anchor || it.obj.position);
    const s = d * 0.011 * (it.size || 1);
    if (it.knob) it.knob.scale.setScalar(s);
    if (it.rescale) it.rescale(s);
  }
}
const mat = (color, op = 1) => new THREE.MeshBasicMaterial({ color, depthTest: false, transparent: true, opacity: op });

// set the full list of handles; each item: {obj, knob, kind, start(ev), move(ev), end(ev), cursor}
export function setHandles(items) {
  clearHandles();
  for (const it of items) { group.add(it.obj); H.items.push(it); }
  scaleHandles();
  V.dirty = true;
}
export function addHandles(items) {
  for (const it of items) { group.add(it.obj); H.items.push(it); }
  scaleHandles();
  V.dirty = true;
}
export function clearHandles(tag) {
  for (const it of [...H.items]) {
    if (tag && it.tag !== tag) continue;
    group.remove(it.obj);
    H.items.splice(H.items.indexOf(it), 1);
  }
  V.dirty = true;
}
export function pickHandle(ev) {
  if (!H.items.length) return null;
  const rc = new THREE.Raycaster();
  rc.setFromCamera(ndcOf(ev), V.camera);
  const hitObjs = [];
  for (const it of H.items) if (it.obj.visible) it.obj.traverse((o) => { if (o.isMesh) { o.userData.item = it; hitObjs.push(o); } });
  const hits = rc.intersectObjects(hitObjs, false);
  return hits.length ? hits[0].object.userData.item : null;
}
export function hoverHandle(ev) {
  const it = pickHandle(ev);
  if (H.hover !== it) {
    if (H.hover && H.hover.setHot) H.hover.setHot(false);
    H.hover = it;
    if (it && it.setHot) it.setHot(true);
    V.canvas.style.cursor = it ? it.cursor || 'grab' : '';
    V.dirty = true;
  }
  return it;
}

// a small knob (cube or sphere) at a point
export function knob(pos, color, shape = 'cube', size = 1) {
  const g = shape === 'sphere' ? new THREE.SphereGeometry(0.75, 16, 12) : shape === 'cone' ? new THREE.ConeGeometry(0.7, 1.6, 20) : new THREE.BoxGeometry(1.1, 1.1, 1.1);
  const m = new THREE.Mesh(g, mat(color));
  m.renderOrder = 21;
  const outline = new THREE.Mesh(g, new THREE.MeshBasicMaterial({ color: 0x1b2026, depthTest: false, side: THREE.BackSide }));
  outline.scale.setScalar(1.25);
  outline.renderOrder = 20;
  const k = new THREE.Group();
  k.add(outline, m);
  k.position.copy(pos);
  return { obj: k, knob: k, size, anchor: k.position, setHot(on) { m.material.color.set(on ? 0xf28c28 : color); } };
}

// arrow along dir from origin, length len; dragging its head changes the length
export function arrowHandle({ origin, dir, len, color = 0x2f80ed, min = -Infinity, max = Infinity, snap = 0.5, tag, onMove, onEnd, label, headShape }) {
  const o = new THREE.Vector3(...origin), d = new THREE.Vector3(...dir).normalize();
  const g = new THREE.Group();
  const shaft = new THREE.Mesh(new THREE.CylinderGeometry(1, 1, 1, 10), mat(color, 0.9));
  shaft.renderOrder = 21;
  const head = new THREE.Group();
  const cone = new THREE.Mesh(headShape === 'sphere' ? new THREE.SphereGeometry(0.85, 16, 12) : new THREE.ConeGeometry(0.75, 1.8, 20), mat(color));
  cone.renderOrder = 22;
  const hit = new THREE.Mesh(new THREE.SphereGeometry(1.6, 8, 6), new THREE.MeshBasicMaterial({ visible: false }));
  head.add(cone, hit);
  g.add(shaft, head);
  const q = new THREE.Quaternion().setFromUnitVectors(new THREE.Vector3(0, 1, 0), d);
  let cur = len, s = 1;
  const place = () => {
    const L = cur;
    const tip = o.clone().addScaledVector(d, L);
    head.position.copy(tip);
    head.quaternion.copy(L >= 0 ? q : new THREE.Quaternion().setFromUnitVectors(new THREE.Vector3(0, 1, 0), d.clone().negate()));
    head.scale.setScalar(s);
    shaft.position.copy(o.clone().addScaledVector(d, L / 2));
    shaft.quaternion.copy(q);
    shaft.scale.set(s * 0.18, Math.abs(L) || 0.0001, s * 0.18);
  };
  place();
  let startLen = 0, sx = 0, sy = 0, ppu = 1, ax = [0, 1];
  // drag in screen space along the arrow's on-screen direction (robust when it points at the camera)
  const scr = (p) => { const q = p.clone().project(V.camera); const r = V.canvas.getBoundingClientRect(); return [(q.x + 1) / 2 * r.width, (1 - q.y) / 2 * r.height]; };
  const axisT = (ev) => {
    const r = V.canvas.getBoundingClientRect();
    const mx = ev.clientX - r.left - sx, my = ev.clientY - r.top - sy;
    return (mx * ax[0] + my * ax[1]) / ppu;
  };
  const item = {
    obj: g, tag, anchor: head.position, cursor: 'grab',
    rescale(sc) { s = sc; place(); },
    setHot(on) { cone.material.color.set(on ? 0xf28c28 : color); },
    start(ev) {
      const r = V.canvas.getBoundingClientRect();
      sx = ev.clientX - r.left; sy = ev.clientY - r.top; startLen = cur;
      const tip = o.clone().addScaledVector(d, cur);
      const unit = Math.max(1e-3, V.camera.isOrthographicCamera ? (V.ortho.top - V.ortho.bottom) / V.ortho.zoom * 0.05 : V.camera.position.distanceTo(tip) * 0.05);
      const a = scr(tip), b = scr(tip.clone().addScaledVector(d, unit));
      let vx = b[0] - a[0], vy = b[1] - a[1];
      let l = Math.hypot(vx, vy);
      if (l < 3) { // pointing almost straight at the camera: use up/down on screen
        const up = scr(tip.clone().add(new THREE.Vector3(0, 0, unit)));
        vx = 0; vy = -1; l = Math.max(3, Math.hypot(up[0] - a[0], up[1] - a[1]));
        ax = [0, -1]; ppu = l / unit;
      } else { ax = [vx / l, vy / l]; ppu = l / unit; }
    },
    move(ev) {
      const t = axisT(ev);
      let L = startLen + t;
      if (snap) L = Math.round(L / snap) * snap;
      L = Math.max(min, Math.min(max, L));
      if (L === cur) return;
      cur = L; place();
      if (onMove) onMove(L, ev);
      if (label) showTag(ev, label(L));
      V.dirty = true;
    },
    end() { hideTag(); if (onEnd) onEnd(cur); },
    set(L) { cur = L; place(); },
  };
  return item;
}

// floating size tag next to the mouse
export function showTag(ev, text) {
  const t = document.getElementById('dimtag');
  if (!t) return;
  const r = V.container.getBoundingClientRect();
  t.textContent = text;
  t.style.display = 'block';
  t.style.left = Math.min(r.width - 180, ev.clientX - r.left + 16) + 'px';
  t.style.top = Math.max(4, ev.clientY - r.top - 34) + 'px';
}
export function hideTag() { const t = document.getElementById('dimtag'); if (t) t.style.display = 'none'; }
