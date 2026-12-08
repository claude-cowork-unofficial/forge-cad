// Modeling tools (dialogs + viewport picking) and property panels.
import { A, addFeature, replaceFeature, updateFeature, deleteFeature, setLook, featureById, refsOf, uid, pushUndo, changed, cursorIndex,
  setPreview, clearPreview, bodyName, bodyColor, featureName, PALETTE, KIND_NAMES, on, emit } from './app.js';
import { V, THREE, pickBody, pickEdge, geoOf, faceMesh, edgeLine, fatLines, clearGroup, marker, setSection, styleBodies, sceneBox, fitView, visOf } from './view.js';
import { h, panel, num, trio, sel, seg, check, pick, actions, note, fmt, toast } from './dom.js';
import { enterSketch, SK, standardPlane, facePlane, profileMeshes, planeFrame, sketchObjects } from './sketcher.js';
import { compose, mul, matEuler } from '../mat.js';
import { icon } from './icons.js';
import { H, arrowHandle, addHandles, clearHandles } from './handles.js';
import { buildProfiles } from '../sketchgeom.js';

export const T = { active: null };
const r4 = (v) => Math.round(v * 10000) / 10000;
const clone = (o) => JSON.parse(JSON.stringify(o));

export const PRIM_DEFAULTS = {
  box: { w: 20, d: 20, h: 20, r: 0 }, cylinder: { dia: 20, h: 20 }, sphere: { dia: 20 }, hemisphere: { dia: 20 },
  cone: { dia1: 20, dia2: 0, h: 20 }, torus: { dia: 20, tube: 5 }, tube: { od: 20, id: 14, h: 20 },
  wedge: { w: 20, d: 20, h: 20 }, pyramid: { w: 20, d: 20, h: 20 }, polygon: { n: 6, dia: 20, h: 20 },
};
const PRIM_FIELDS = {
  box: [['w', 'Width'], ['d', 'Depth'], ['h', 'Height'], ['r', 'Edge radius']],
  cylinder: [['dia', 'Diameter'], ['h', 'Height']], sphere: [['dia', 'Diameter']], hemisphere: [['dia', 'Diameter']],
  cone: [['dia1', 'Bottom dia.'], ['dia2', 'Top dia.'], ['h', 'Height']], torus: [['dia', 'Ring dia.'], ['tube', 'Tube dia.']],
  tube: [['od', 'Outer dia.'], ['id', 'Inner dia.'], ['h', 'Height']], wedge: [['w', 'Width'], ['d', 'Depth'], ['h', 'Height']],
  pyramid: [['w', 'Width'], ['d', 'Depth'], ['h', 'Height']], polygon: [['n', 'Sides', ''], ['dia', 'Diameter'], ['h', 'Height']],
};
function halfHeight(kind, d) {
  const n = (v) => (typeof v === 'number' ? v : 20);
  if (kind === 'sphere') return n(d.dia) / 2;
  if (kind === 'hemisphere') return n(d.dia) / 4;
  if (kind === 'torus') return n(d.tube) / 2;
  return n(d.h) / 2;
}

// ---------- tool lifecycle ----------
export function cancelTool(silent) {
  const t = T.active;
  T.active = null;
  clearHandles('tool');
  if (t && t.cleanup) t.cleanup();
  clearGroup(V.overlay);
  clearGroup(V.hl);
  V.ghostOthers = false;
  V.hideIds = null;
  if (A.preview) clearPreview();
  styleBodies();
  if (!silent) emit('panel');
}
function begin(tool) {
  cancelTool(true);
  T.active = tool;
  emit('tool');
}

// ---------- transforms (Tinkercad drag, gizmo, align, nudge) ----------
function referencedLater(fid, id) {
  const feats = A.doc.features;
  const i = feats.findIndex((f) => f.id === fid);
  for (let k = i + 1; k < feats.length; k++) if (refsOf(feats[k]).has(id)) return true;
  return false;
}
export function commitTransform(ids, M) {
  const m = Array.from(M.elements || M);
  if (m.every((v, i) => Math.abs(v - [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1][i]) < 1e-9)) { emit('panel'); return; }
  pushUndo();
  const rest = [];
  const lim = cursorIndex();
  for (const id of ids) {
    const fi = A.doc.features.findIndex((f) => f.id === id);
    const f = A.doc.features[fi];
    if (f && f.type === 'prim' && fi < lim && !referencedLater(id, id)) {
      const pos = f.pos.map((v) => (typeof v === 'number' ? v : 0));
      const rot = f.rot.map((v) => (typeof v === 'number' ? v : 0));
      const nm = mul(m, compose(pos, rot));
      A.doc.features[fi] = { ...f, pos: [r4(nm[12]), r4(nm[13]), r4(nm[14])], rot: matEuler(nm).map(r4) };
    } else rest.push(id);
  }
  if (rest.length) {
    const at = lim;
    const last = A.doc.features[at - 1];
    if (last && last.type === 'move' && last.bodies.length === rest.length && rest.every((x) => last.bodies.includes(x))) {
      A.doc.features[at - 1] = { ...last, m: mul(m, last.m).map((v) => Math.abs(v) < 1e-12 ? 0 : v) };
    } else {
      A.doc.features.splice(at, 0, { id: uid(), type: 'move', bodies: rest, m });
      if (A.doc.cursor != null) A.doc.cursor = at + 1;
    }
  }
  changed();
}
export function translationMatrix(d) { return [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, d[0], d[1], d[2], 1]; }
export function selectionBox(ids) { return sceneBox(ids || [...A.sel]); }

// ---------- primitive placement (Tinkercad shapes) ----------
function ghostGeo(kind, d) {
  switch (kind) {
    case 'box': return new THREE.BoxGeometry(d.w, d.d, d.h);
    case 'cylinder': return new THREE.CylinderGeometry(d.dia / 2, d.dia / 2, d.h, 40).rotateX(Math.PI / 2);
    case 'tube': return new THREE.CylinderGeometry(d.od / 2, d.od / 2, d.h, 40, 1, true).rotateX(Math.PI / 2);
    case 'sphere': return new THREE.SphereGeometry(d.dia / 2, 32, 16);
    case 'hemisphere': return new THREE.SphereGeometry(d.dia / 2, 32, 8, 0, Math.PI * 2, 0, Math.PI / 2).rotateX(Math.PI / 2).translate(0, 0, -d.dia / 4);
    case 'cone': return new THREE.CylinderGeometry(d.dia2 / 2, d.dia1 / 2, d.h, 40).rotateX(Math.PI / 2);
    case 'torus': return new THREE.TorusGeometry(d.dia / 2, d.tube / 2, 16, 48);
    case 'pyramid': return new THREE.ConeGeometry(d.w / Math.SQRT2, d.h, 4).rotateY(Math.PI / 4).rotateX(Math.PI / 2);
    case 'polygon': return new THREE.CylinderGeometry(d.dia / 2, d.dia / 2, d.h, d.n).rotateX(Math.PI / 2);
    case 'wedge': { const s = new THREE.Shape([new THREE.Vector2(-d.w / 2, -d.h / 2), new THREE.Vector2(d.w / 2, -d.h / 2), new THREE.Vector2(-d.w / 2, d.h / 2)]); return new THREE.ExtrudeGeometry(s, { depth: d.d, bevelEnabled: false }).rotateX(Math.PI / 2).translate(0, d.d / 2, 0); }
    default: return new THREE.BoxGeometry(20, 20, 20);
  }
}
export function startPlace(kind, hole) {
  const dims = { ...PRIM_DEFAULTS[kind] };
  const color = hole ? null : PALETTE[Math.floor(Math.random() * 9)];
  const ghost = new THREE.Mesh(ghostGeo(kind, dims), new THREE.MeshStandardMaterial({ color: hole ? 0xa6b0bb : color, transparent: true, opacity: 0.55, depthWrite: false }));
  ghost.visible = false;
  V.overlay.add(ghost);
  const tool = {
    kind: 'place', hint: 'Click on the build plate or on top of a part to drop the ' + KIND_NAMES[kind].toLowerCase() + '. Esc cancels.',
    hover(ev) {
      const p = placePoint(ev, kind, dims);
      if (!p) { ghost.visible = false; return; }
      ghost.visible = true; ghost.position.set(...p); V.dirty = true;
    },
    click(ev) {
      const p = placePoint(ev, kind, dims);
      if (!p) return;
      const id = uid();
      cancelTool(true);
      addFeature({ id, type: 'prim', kind, dims, pos: p.map(r4), rot: [0, 0, 0], hole: !!hole }, { [id]: hole ? { hole: true } : { color } });
      A.sel.clear(); A.sel.add(id);
      emit('select');
    },
  };
  begin(tool);
}
function placePoint(ev, kind, dims) {
  const s = A.doc.settings.snap || 1;
  const hit = pickBody(ev, { skipHoles: true });
  let p, z = 0;
  if (hit && hit.normal.z > 0.6) { p = hit.point; z = hit.point.z; }
  else {
    const ray = new THREE.Raycaster();
    const r = V.canvas.getBoundingClientRect();
    ray.setFromCamera(new THREE.Vector2(((ev.clientX - r.left) / r.width) * 2 - 1, -((ev.clientY - r.top) / r.height) * 2 + 1), V.camera);
    const q = new THREE.Vector3();
    if (!ray.ray.intersectPlane(new THREE.Plane(new THREE.Vector3(0, 0, 1), 0), q)) return null;
    p = q;
  }
  return [Math.round(p.x / s) * s, Math.round(p.y / s) * s, z + halfHeight(kind, dims)];
}

// ---------- right panel when nothing is selected: Tinkercad-style shape library ----------
export function shapesPanel() {
  const kinds = Object.keys(KIND_NAMES);
  const grid = h('div', { style: { display: 'grid', gridTemplateColumns: 'repeat(3,minmax(0,1fr))', gap: '6px' } },
    ...kinds.map((k) => h('button', { class: 'btn', type: 'button', 'data-shape': k, title: 'Click then click the plate, or drag it onto the plate', style: { display: 'flex', flexDirection: 'column', alignItems: 'center', gap: '3px', fontWeight: '500', padding: '8px 2px' }, onclick: () => startPlace(k, false) },
      h('span', { html: icon(k), style: { width: '34px', height: '34px', display: 'block' } }), KIND_NAMES[k])));
  const holeGrid = h('div', { style: { display: 'grid', gridTemplateColumns: 'repeat(3,minmax(0,1fr))', gap: '6px' } },
    ...['box', 'cylinder', 'cone'].map((k) => h('button', { class: 'btn', type: 'button', 'data-shape': k, 'data-hole': '1', style: { display: 'flex', flexDirection: 'column', alignItems: 'center', gap: '3px', fontWeight: '500', padding: '8px 2px' }, onclick: () => startPlace(k, true) },
      h('span', { html: icon('hole'), style: { width: '30px', height: '30px', display: 'block', color: '#8b96a3' } }), KIND_NAMES[k] + ' hole')));
  panel('box', 'Shapes', note('Drag a shape onto the plate (or click it, then click the plate). Drag parts to move them; drop them on the bin to delete. Pull the white knobs to resize, the black cone to lift, the blue ring to turn.'),
    grid, h('h4', { text: 'Holes' }), holeGrid,
    h('div', { class: 'hr' }), h('h4', { text: 'Snap grid' }),
    seg(null, [[0, 'Off'], [0.1, '0.1'], [0.5, '0.5'], [1, '1'], [2, '2'], [5, '5']], A.doc.settings.snap, (v) => { A.doc.settings.snap = Number(v); emit('doc'); }),
    note('Mouse: left-drag empty space to orbit, right-drag to pan, wheel to zoom. Keys: W move, E rotate, Del delete, Ctrl+D duplicate, Ctrl+G group, F fit.'));
}

// ---------- selection properties ----------
export function selectionPanel() {
  const ids = [...A.sel];
  if (!ids.length) return shapesPanel();
  if (ids.length > 1) return multiPanel(ids);
  const id = ids[0];
  const f = featureById(id);
  if (f && f.type === 'prim') return primPanel(f);
  return bodyPanel(id);
}
function lookRows(id) {
  const b = A.bodyById.get(id);
  const nameIn = h('input', { type: 'text', value: bodyName(id), 'aria-label': 'Name', onchange: () => setLook(id, { name: nameIn.value.trim() || undefined }) });
  nameIn.addEventListener('keydown', (e) => e.stopPropagation());
  const sw = h('div', { class: 'colors' }, ...PALETTE.map((c) => h('button', { type: 'button', title: c, 'aria-pressed': String(bodyColor(id) === c), style: { background: c }, onclick: () => setLook(id, { color: c }) })));
  return [
    h('div', { class: 'row' }, h('label', { text: 'Name' }), nameIn),
    seg('Type', [['solid', 'Solid'], ['hole', 'Hole']], b && b.hole ? 'hole' : 'solid', (v) => setLook(id, { hole: v === 'hole' })),
    b && !b.hole ? h('div', { class: 'row' }, h('label', { text: 'Color' }), sw) : null,
  ];
}
function propsStats(ids) {
  let vol = 0, area = 0;
  for (const id of ids) { const b = A.bodyById.get(id); if (b && !b.hole) { vol += b.volume || 0; area += b.area || 0; } }
  const box = sceneBox(ids);
  const s = box.isEmpty() ? [0, 0, 0] : box.getSize(new THREE.Vector3()).toArray();
  return h('div', { class: 'stats' },
    h('div', { text: 'Size (X, Y, Z)' }), h('div', { text: s.map((v) => fmt(v, 2)).join(' x ') + ' mm' }),
    h('div', { text: 'Volume' }), h('div', { text: fmt(vol / 1000, 3) + ' cm³' }),
    h('div', { text: 'Surface area' }), h('div', { text: fmt(area / 100, 2) + ' cm²' }),
    h('div', { text: 'Weight in PLA' }), h('div', { text: fmt(vol * 1.24 / 1000, 1) + ' g' }));
}
function primPanel(f) {
  const id = f.id;
  const live = (patch) => setPreview({ replaceId: id, feature: { ...featureById(id), ...patch } });
  const commit = (patch) => { A.preview = null; updateFeature(id, patch); };
  const dimRow = ([k, label, unit]) => num(label, f.dims[k], (v, isLive) => {
    const cur = featureById(id);
    const dims = { ...cur.dims, [k]: v };
    const patch = { dims };
    // keep the base on the same height when the height changes (like Tinkercad)
    const oldH = halfHeight(cur.kind, cur.dims), newH = halfHeight(cur.kind, dims);
    if (typeof cur.pos[2] === 'number' && typeof v === 'number' && Math.abs(newH - oldH) > 1e-9 && Number(cur.rot[0]) === 0 && Number(cur.rot[1]) === 0) patch.pos = [cur.pos[0], cur.pos[1], r4(cur.pos[2] + newH - oldH)];
    if (isLive) live(patch); else commit(patch);
  }, unit === undefined ? 'mm' : unit, { min: 0 });
  panel(f.kind, KIND_NAMES[f.kind] || 'Shape',
    ...lookRows(id),
    h('h4', { text: 'Size' }), ...PRIM_FIELDS[f.kind].map(dimRow),
    h('h4', { text: 'Placement' }),
    trio('Center (mm)', f.pos, (v, isLive) => (isLive ? live({ pos: v }) : commit({ pos: v }))),
    trio('Rotate (deg)', f.rot, (v, isLive) => (isLive ? live({ rot: v }) : commit({ rot: v }))),
    h('div', { class: 'acts' },
      h('button', { class: 'btn', type: 'button', onclick: () => dropToPlate([id]) }, 'Drop to plate'),
      h('button', { class: 'btn', type: 'button', onclick: () => deleteSelection() }, 'Delete')),
    propsStats([id]),
    statusNote(id));
}
function statusNote(fid) {
  const s = A.status.get(fid);
  return s && !s.ok ? note(s.err, true) : null;
}
function bodyPanel(id) {
  const b = A.bodyById.get(id);
  const src = b ? featureById(b.src) : null;
  panel('solid', bodyName(id), ...lookRows(id),
    src ? note('Made by: ' + featureName(src)) : null,
    propsStats([id]),
    h('div', { class: 'acts' },
      h('button', { class: 'btn', type: 'button', onclick: () => dropToPlate([id]) }, 'Drop to plate'),
      h('button', { class: 'btn', type: 'button', onclick: () => deleteSelection() }, 'Delete')),
    moveRows([id]));
}
function multiPanel(ids) {
  panel('group', ids.length + ' bodies selected',
    h('div', { class: 'acts' },
      h('button', { class: 'btn pri', type: 'button', onclick: () => groupSelection() }, 'Group'),
      h('button', { class: 'btn', type: 'button', onclick: () => alignTool() }, 'Align')),
    h('div', { class: 'acts' },
      h('button', { class: 'btn', type: 'button', onclick: () => hullTool() }, 'Hull'),
      h('button', { class: 'btn', type: 'button', onclick: () => combineTool() }, 'Combine')),
    propsStats(ids), moveRows(ids));
}
function moveRows(ids) {
  let d = [0, 0, 0], r = [0, 0, 0];
  return h('div', {},
    h('h4', { text: 'Move by' }),
    trio('Distance (mm)', d, (v) => { d = v; }),
    trio('Rotate (deg)', r, (v) => { r = v; }),
    h('div', { class: 'acts' }, h('button', { class: 'btn', type: 'button', onclick: () => {
      const nums = [...d, ...r].map((v) => (typeof v === 'number' ? v : NaN));
      if (nums.some((v) => !isFinite(v))) { toast('Use plain numbers here', true); return; }
      const c = selectionBox(ids).getCenter(new THREE.Vector3());
      const R = new THREE.Matrix4().makeRotationFromEuler(new THREE.Euler(nums[3] * Math.PI / 180, nums[4] * Math.PI / 180, nums[5] * Math.PI / 180, 'XYZ'));
      const M = new THREE.Matrix4().makeTranslation(c.x + nums[0], c.y + nums[1], c.z + nums[2]).multiply(R).multiply(new THREE.Matrix4().makeTranslation(-c.x, -c.y, -c.z));
      commitTransform(ids, M);
    } }, 'Apply')));
}
export function dropToPlate(ids) {
  const box = selectionBox(ids);
  if (box.isEmpty()) return;
  commitTransform(ids, translationMatrix([0, 0, -box.min.z]));
}

// ---------- quick actions ----------
export function deleteSelection() {
  const ids = [...A.sel];
  if (!ids.length) return;
  pushUndo();
  const rest = [];
  for (const id of ids) {
    const fi = A.doc.features.findIndex((f) => f.id === id);
    if (fi >= 0 && A.doc.features[fi].type === 'prim' && !referencedLater(id, id)) { A.doc.features.splice(fi, 1); if (A.doc.cursor != null && A.doc.cursor > fi) A.doc.cursor--; }
    else rest.push(id);
  }
  if (rest.length) {
    const at = cursorIndex();
    A.doc.features.splice(at, 0, { id: uid(), type: 'del', bodies: rest });
    if (A.doc.cursor != null) A.doc.cursor = at + 1;
  }
  A.sel.clear();
  changed();
  emit('select');
}
export function duplicateSelection() {
  const ids = [...A.sel];
  if (!ids.length) return;
  const fid = uid();
  const look = {};
  ids.forEach((id, i) => { look[fid + '.' + i] = { color: bodyColor(id), hole: A.bodyById.get(id)?.hole || undefined }; });
  addFeature({ id: fid, type: 'copy', bodies: ids, t: [0, 0, 0] }, look);
  A.sel.clear();
  ids.forEach((_, i) => A.sel.add(fid + '.' + i));
  emit('select');
  toast('Copied in place. Drag it to move it.');
}
export function groupSelection() {
  const ids = [...A.sel];
  if (ids.length < 2) { toast('Select two or more shapes to group (Shift+click to add).', true); return; }
  const id = uid();
  const firstSolid = ids.find((x) => !A.bodyById.get(x)?.hole);
  addFeature({ id, type: 'group', bodies: ids }, { [id]: { color: firstSolid ? bodyColor(firstSolid) : undefined } });
  A.sel.clear(); A.sel.add(id);
  emit('select');
}
export function toggleHole() {
  const ids = [...A.sel];
  if (!ids.length) return;
  pushUndo();
  const anySolid = ids.some((id) => !A.bodyById.get(id)?.hole);
  for (const id of ids) A.doc.look[id] = { ...(A.doc.look[id] || {}), hole: anySolid };
  changed();
}

// ---------- generic feature dialog with live preview ----------
function featureDialog({ iconKey, title, feature, editId, build, validate, onOk, picks, cleanup, afterRebuild, arrows }) {
  let f = feature;
  const refreshArrows = () => {
    if (!arrows || H.drag) return;
    clearHandles('tool');
    const list = arrows(f, tool).filter(Boolean);
    for (const a of list) a.tag = 'tool';
    if (list.length) addHandles(list);
  };
  const tool = {
    kind: 'feature', f,
    hint: '',
    set(patch, rerender = true) { f = { ...f, ...patch }; tool.f = f; preview(); if (rerender) render(); refreshArrows(); },
    refreshArrows: () => refreshArrows(),
    render() { render(); },
    cleanup,
  };
  const preview = () => {
    const bad = validate && validate(f);
    if (bad) { if (A.preview) clearPreview(); }
    else setPreview(editId ? { replaceId: editId, feature: f } : { feature: f });
    if (afterRebuild) afterRebuild(f);
  };
  const ok = () => {
    const bad = validate && validate(f);
    if (bad) { toast(bad, true); return; }
    const st = A.status.get(f.id);
    A.preview = null;
    if (editId) replaceFeature(f); else onOk ? onOk(f) : addFeature(f);
    cancelTool(true);
    emit('panel');
    if (st && !st.ok) toast('Saved, but this step has a problem: ' + st.err, true);
  };
  function render() {
    const bad = validate && validate(f);
    const st = A.status.get(f.id);
    panel(iconKey, (editId ? 'Edit ' : '') + title, ...build(f, tool),
      bad ? note(bad) : (st && !st.ok ? note(st.err, true) : null),
      actions('OK', ok, () => cancelTool()));
  }
  tool.ok = ok;
  tool.picks = picks;
  setTimeout(() => refreshArrows(), 0);
  tool.onRebuilt = () => { if (T.active === tool) { const st = A.status.get(f.id); const n = document.querySelector('#panel .note.bad'); if (st && !st.ok && !n) render(); else if ((!st || st.ok) && n) render(); if (tool.redrawOverlay) tool.redrawOverlay(); } };
  begin(tool);
  preview();
  render();
  return tool;
}

function sketchesBefore(editId) {
  const lim = editId ? A.doc.features.findIndex((f) => f.id === editId) : cursorIndex();
  return A.doc.features.slice(0, lim < 0 ? cursorIndex() : lim).filter((f) => f.type === 'sketch' && !f.suppressed);
}
function bodyOptions(withAuto) {
  const out = withAuto ? [['', 'Auto: bodies it touches']] : [];
  for (const b of A.bodies) if (!b.hole) out.push([b.id, bodyName(b.id)]);
  return out;
}

// a draggable arrow that edits one numeric value of the feature being made
function valueArrow(tool, key, origin, dir, value, opts = {}) {
  if (typeof value !== 'number') return null;
  const scale = opts.scale || 1;
  return arrowHandle({
    origin, dir, len: value * scale, color: opts.color || 0x2f80ed, min: (opts.min ?? -Infinity) * scale, max: (opts.max ?? Infinity) * scale,
    snap: (opts.snap || Math.max(0.1, A.doc.settings.snap || 0.5)) * scale,
    label: (L) => (opts.label || key) + ' ' + fmt(L / scale, 2) + (opts.unit === '' ? '' : ' ' + (opts.unit || 'mm')),
    onMove: (L) => tool.set({ [key]: r4(L / scale) }, false),
    onEnd: () => tool.render(),
  });
}

// ---------- extrude / revolve ----------
export function extrudeTool(editF, revolve) {
  const sks = sketchesBefore(editF && editF.id);
  if (!sks.length) { toast('Draw a sketch first (Create > Sketch).', true); return; }
  const lastSk = (A.selFeature && sks.find((s) => s.id === A.selFeature)) || sks[sks.length - 1];
  const f0 = editF ? clone(editF) : revolve
    ? { id: uid(), type: 'revolve', sketch: lastSk.id, prof: [], axis: 'y', angle: 360, op: 'new', targets: [] }
    : { id: uid(), type: 'extrude', sketch: lastSk.id, prof: [], dist: 10, mode: 'one', dist2: 10, op: 'new', targets: [] };
  let tool, profGroup = null;
  const drawProfiles = (f) => {
    clearGroup(V.overlay);
    const sk = sks.find((s) => s.id === f.sketch);
    if (!sk) return;
    const pm = profileMeshes(sk.plane, sk.ents, f.prof);
    V.overlay.add(pm.group);
    V.overlay.add(sketchObjects(sk.plane, sk.ents, { passive: true }));
    profGroup = pm.group;
  };
  tool = featureDialog({
    iconKey: revolve ? 'revolve' : 'extrude', title: revolve ? 'Revolve' : 'Extrude', feature: f0, editId: editF && editF.id,
    validate: (f) => {
      const sk = sks.find((s) => s.id === f.sketch);
      if (!sk) return 'Pick a sketch';
      if (!buildProfiles(sk.ents).profiles.length) return 'This sketch has no closed shape to ' + (revolve ? 'revolve' : 'extrude') + '.';
      return null;
    },
    onOk: (f) => {
      const look = { [f.sketch]: { ...(A.doc.look[f.sketch] || {}), hidden: true } };
      if (f.op === 'new') look[f.id] = { color: PALETTE[Math.floor(Math.random() * 9)] };
      addFeature(f, look);
    },
    afterRebuild: (f) => drawProfiles(f),
    arrows: (f, t) => {
      if (revolve) return [];
      const sk = sks.find((s) => s.id === f.sketch);
      if (!sk) return [];
      const { loops, profiles } = buildProfiles(sk.ents);
      const pi = f.prof && f.prof.length ? f.prof[0] : 0;
      if (!profiles[pi]) return [];
      const poly = loops[profiles[pi].outer].poly;
      const c2 = poly.reduce((a, p) => [a[0] + p[0] / poly.length, a[1] + p[1] / poly.length], [0, 0]);
      const P = planeFrame(sk.plane);
      const o = [P.o[0] + P.x[0] * c2[0] + P.y[0] * c2[1], P.o[1] + P.x[1] * c2[0] + P.y[1] * c2[1], P.o[2] + P.x[2] * c2[0] + P.y[2] * c2[1]];
      const out = [valueArrow(t, 'dist', o, P.n, f.dist, { label: 'Distance', min: -1e5 })];
      if (f.mode === 'two') out.push(valueArrow(t, 'dist2', o, P.n.map((v) => -v), f.dist2, { label: 'Distance 2', min: 0 }));
      return out;
    },
    build: (f, t) => {
      const sk = sks.find((s) => s.id === f.sketch);
      const nprof = sk ? buildProfiles(sk.ents).profiles.length : 0;
      const ents = sk ? sk.ents : [];
      const axisOpts = [['x', 'Sketch X axis (red)'], ['y', 'Sketch Y axis (green)'], ...ents.map((e, i) => (e.t === 'line' ? [String(i), 'Line ' + (i + 1) + (e.cons ? ' (construction)' : '')] : null)).filter(Boolean)];
      return [
        sel('Sketch', sks.map((s) => [s.id, featureName(s) + ' ' + s.id.slice(1)]), f.sketch, (v) => t.set({ sketch: v, prof: [] })),
        h('div', { class: 'row' }, h('label', { text: 'Profiles' }), h('div', { class: 'note', style: { margin: 0 } }, (f.prof && f.prof.length ? f.prof.length + ' of ' + nprof : 'All ' + nprof) + ' picked. Click shapes in the view to choose.')),
        revolve ? sel('Axis', axisOpts, f.axis, (v) => t.set({ axis: v })) : null,
        revolve ? num('Angle', f.angle, (v) => t.set({ angle: v }, false), 'deg') : num('Distance', f.dist, (v) => t.set({ dist: v }, false)),
        revolve ? null : seg('Direction', [['one', 'One side'], ['sym', 'Both equal'], ['two', 'Two sides']], f.mode, (v) => t.set({ mode: v })),
        !revolve && f.mode === 'two' ? num('Distance 2', f.dist2, (v) => t.set({ dist2: v }, false)) : null,
        !revolve ? h('div', { class: 'acts', style: { marginTop: '4px' } }, h('button', { class: 'btn', type: 'button', onclick: () => t.set({ dist: typeof f.dist === 'number' ? -f.dist : '=-(' + String(f.dist).slice(1) + ')' }) }, 'Flip direction')) : null,
        seg('Result', [['new', 'New body'], ['join', 'Join'], ['cut', 'Cut'], ['intersect', 'Intersect']], f.op, (v) => t.set({ op: v })),
        f.op !== 'new' ? sel('Target', bodyOptions(true), (f.targets && f.targets[0]) || '', (v) => t.set({ targets: v ? [v] : [] })) : null,
      ];
    },
  });
  tool.pickMode = 'profile';
  tool.hint = 'Click profiles to choose what to ' + (revolve ? 'revolve' : 'extrude') + '. Enter = OK, Esc = cancel.';
  tool.click = (ev) => {
    if (!profGroup) return;
    const rc = new THREE.Raycaster();
    const r = V.canvas.getBoundingClientRect();
    rc.setFromCamera(new THREE.Vector2(((ev.clientX - r.left) / r.width) * 2 - 1, -((ev.clientY - r.top) / r.height) * 2 + 1), V.camera);
    const hit = rc.intersectObjects(profGroup.children, false)[0];
    if (!hit) return;
    const i = hit.object.userData.profile;
    const sk = sks.find((s) => s.id === tool.f.sketch);
    const n = buildProfiles(sk.ents).profiles.length;
    let prof = tool.f.prof && tool.f.prof.length ? [...tool.f.prof] : [];
    if (!prof.length) prof = [i];
    else if (prof.includes(i)) prof = prof.filter((x) => x !== i);
    else prof.push(i);
    if (prof.length === n) prof = [];
    tool.set({ prof });
  };
  drawProfiles(tool.f);
}

// ---------- edge / face based tools (fillet, chamfer, shell) ----------
function basePickTool({ iconKey, title, type, editF, faces }) {
  const sizeKey = type === 'fillet' ? 'r' : type === 'chamfer' ? 'd' : 't';
  const sizeLabel = type === 'fillet' ? 'Radius' : type === 'chamfer' ? 'Distance' : 'Thickness';
  let f0 = editF ? clone(editF) : { id: uid(), type, body: [...A.sel].find((id) => !A.bodyById.get(id)?.hole) || null, [faces ? 'faces' : 'edges']: [], [sizeKey]: type === 'shell' ? 2 : 2 };
  const base = { id: null, g: null, mesh: null };
  const pinBase = () => {
    const g = geoOf(f0.body);
    if (!g) return;
    base.id = f0.body; base.g = g; base.mesh = new THREE.Mesh(g.geom);
    V.pinned = V.pinned || new Set();
    V.pinned.add(A.bodyById.get(f0.body).serial);
  };
  let tool = null;
  const list = () => (tool ? (faces ? tool.f.faces : tool.f.edges) : (faces ? f0.faces : f0.edges)) || [];
  const redraw = () => {
    clearGroup(V.hl);
    if (!base.g) return;
    if (faces) {
      for (const r of list()) { const fi = nearestFace(base.g, r); if (fi >= 0) { const m = faceMesh(base.id, fi, 0xf28c28, 0.55); if (m) { m.geometry = faceSubGeo(base.g, fi); V.hl.add(m); } } }
    } else {
      for (const r of list()) { const ei = nearestEdge(base.g, r.mid || r); if (ei >= 0) { const l = edgeLineFrom(base.g, ei, 0xf28c28, 5); if (l) V.hl.add(l); } }
    }
    V.dirty = true;
  };
  tool = featureDialog({
    iconKey, title, feature: f0, editId: editF && editF.id,
    validate: (f) => {
      if (!f.body) return 'Click ' + (faces ? 'a face' : 'an edge') + ' of a body.';
      if (!((faces ? f.faces : f.edges) || []).length) return faces ? 'Click the faces to leave open.' : 'Click the edges to ' + (type === 'fillet' ? 'round' : 'bevel') + '.';
      return null;
    },
    build: (f, t) => [
      pick('Body', f.body ? bodyName(f.body) : 'None yet', false, () => {}, null),
      pick(faces ? 'Open faces' : 'Edges', ((faces ? f.faces : f.edges) || []).length + (faces ? ' face' : ' edge') + (((faces ? f.faces : f.edges) || []).length === 1 ? '' : 's') + ' picked', true, () => {}, () => { t.set({ [faces ? 'faces' : 'edges']: [] }); redraw(); }),
      num(sizeLabel, f[sizeKey], (v) => t.set({ [sizeKey]: v }, false), 'mm', { min: 0 }),
      faces ? note('Walls are built inward from the outside surface.') : null,
    ],
    cleanup: () => { if (base.id && V.pinned) V.pinned.clear(); },
    arrows: (f, t) => {
      const g = base.g;
      const b = A.bodyById.get(f.body);
      if (!g || !b) return [];
      const c = [(b.bbox[0][0] + b.bbox[1][0]) / 2, (b.bbox[0][1] + b.bbox[1][1]) / 2, (b.bbox[0][2] + b.bbox[1][2]) / 2];
      if (faces) {
        const r = (f.faces || [])[0];
        if (!r) return [];
        return [valueArrow(t, sizeKey, r.c, r.n.map((v) => -v), f[sizeKey], { label: 'Wall', min: 0.05, snap: 0.1 })];
      }
      const e = (f.edges || [])[0];
      if (!e) return [];
      const m = e.mid || e;
      let d = [m[0] - c[0], m[1] - c[1], m[2] - c[2]];
      const l = Math.hypot(...d) || 1; d = d.map((v) => v / l);
      return [valueArrow(t, sizeKey, m, d, f[sizeKey], { label: sizeLabel, min: 0.05, snap: 0.1, scale: 3 })];
    },
  });
  tool.redrawOverlay = redraw;
  tool.hint = faces ? 'Click faces to open (toggle). Enter = OK.' : 'Click edges to pick (click again to remove). Enter = OK.';
  if (editF) {
    // show the body as it was before this step while picking
    tool.needBase = true;
    setPreview({ replaceId: editF.id, feature: { ...editF, suppressed: true } });
    const dialogRebuilt = tool.onRebuilt;
    tool.onRebuilt = () => {
      dialogRebuilt();
      if (tool.needBase && A.builtPreview && A.builtPreview.feature && A.builtPreview.feature.suppressed) {
        tool.needBase = false;
        pinBase();
        setPreview({ replaceId: editF.id, feature: tool.f });
        redraw();
      }
    };
  } else if (f0.body) pinBase();
  tool.hover = (ev) => {
    clearGroup(V.overlay);
    if (faces) {
      const hit = base.mesh ? rayMesh(ev, base.mesh) : pickBody(ev, { skipHoles: true });
      if (hit) {
        const g = base.g || geoOf(hit.id);
        const fi = base.mesh ? faceOfTriG(g, hit.faceIndex) : hit.face;
        if (fi >= 0) { const m = new THREE.Mesh(faceSubGeo(g, fi), new THREE.MeshBasicMaterial({ color: 0xf28c28, transparent: true, opacity: 0.3, depthTest: false, side: THREE.DoubleSide })); m.renderOrder = 6; V.overlay.add(m); }
      }
    } else {
      const e = base.g ? pickEdgeGeo(ev, base.g, base.mesh) : pickEdge(ev, A.bodies.filter((b) => !b.hole).map((b) => b.id));
      if (e) { const l = base.g ? edgeLineFrom(base.g, e.edge, 0x2f80ed, 4) : edgeLine(e.id, e.edge, 0x2f80ed, 4); if (l) V.overlay.add(l); }
    }
    V.dirty = true;
  };
  tool.click = (ev) => {
    if (faces) {
      let id = base.id, g = base.g, fi = -1;
      if (base.mesh) { const hit = rayMesh(ev, base.mesh); if (hit) fi = faceOfTriG(g, hit.faceIndex); }
      else { const hit = pickBody(ev, { skipHoles: true }); if (hit) { id = hit.id; tool.set({ body: id, faces: [] }, false); f0 = tool.f; pinBase(); g = base.g; fi = hit.face; } }
      if (fi < 0 || !g) return;
      const ref = { c: g.faces[fi].c, n: g.faces[fi].n };
      const cur = list();
      const ex = cur.findIndex((r) => nearestFace(g, r) === fi);
      tool.set({ faces: ex >= 0 ? cur.filter((_, i) => i !== ex) : [...cur, ref] });
    } else {
      let e;
      if (base.g) e = pickEdgeGeo(ev, base.g, base.mesh);
      else { e = pickEdge(ev, A.bodies.filter((b) => !b.hole).map((b) => b.id)); if (e) { tool.set({ body: e.id, edges: [] }, false); f0 = tool.f; pinBase(); } }
      if (!e || !base.g) return;
      const info = base.g.edges[e.edge];
      const cur = list();
      const ex = cur.findIndex((r) => nearestEdge(base.g, r.mid || r) === e.edge);
      tool.set({ edges: ex >= 0 ? cur.filter((_, i) => i !== ex) : [...cur, { mid: info.mid, type: info.type }] });
    }
    redraw();
  };
  redraw();
}
export const filletTool = (e) => basePickTool({ iconKey: 'fillet', title: 'Fillet', type: 'fillet', editF: e });
export const chamferTool = (e) => basePickTool({ iconKey: 'chamfer', title: 'Chamfer', type: 'chamfer', editF: e });
export const shellTool = (e) => basePickTool({ iconKey: 'shell', title: 'Shell', type: 'shell', editF: e, faces: true });

function faceSubGeo(g, fi) {
  let geo = g.faceGeo.get(fi);
  if (!geo) {
    const f = g.faces[fi];
    geo = new THREE.BufferGeometry();
    geo.setAttribute('position', g.geom.attributes.position);
    geo.setIndex(new THREE.BufferAttribute(g.triangles.slice(f.start, f.start + f.count), 1));
    g.faceGeo.set(fi, geo);
  }
  return geo;
}
function faceOfTriG(g, tri) { const idx = tri * 3; return g.faces.findIndex((f) => idx >= f.start && idx < f.start + f.count); }
function rayOfEv(ev) {
  const rc = new THREE.Raycaster();
  const r = V.canvas.getBoundingClientRect();
  rc.setFromCamera(new THREE.Vector2(((ev.clientX - r.left) / r.width) * 2 - 1, -((ev.clientY - r.top) / r.height) * 2 + 1), V.camera);
  return rc.ray.clone();
}
function rayMesh(ev, mesh) {
  const rc = new THREE.Raycaster();
  const r = V.canvas.getBoundingClientRect();
  rc.setFromCamera(new THREE.Vector2(((ev.clientX - r.left) / r.width) * 2 - 1, -((ev.clientY - r.top) / r.height) * 2 + 1), V.camera);
  return rc.intersectObject(mesh, false)[0] || null;
}
function nearestFace(g, ref) {
  let best = -1, bd = Infinity;
  g.faces.forEach((f, i) => { const d = Math.hypot(f.c[0] - ref.c[0], f.c[1] - ref.c[1], f.c[2] - ref.c[2]) + (1 - (f.n[0] * ref.n[0] + f.n[1] * ref.n[1] + f.n[2] * ref.n[2])) * 5; if (d < bd) { bd = d; best = i; } });
  return bd < 1 ? best : -1;
}
function nearestEdge(g, mid) {
  let best = -1, bd = Infinity;
  g.edges.forEach((e, i) => { const d = Math.hypot(e.mid[0] - mid[0], e.mid[1] - mid[1], e.mid[2] - mid[2]); if (d < bd) { bd = d; best = i; } });
  return bd < 0.5 ? best : -1;
}
function edgeLineFrom(g, ei, color, w) {
  const e = g.edges[ei];
  const pts = Array.from(g.lines.subarray(e.start * 3, (e.start + e.count) * 3));
  return pts.length >= 6 ? fatLines(pts, color, w, { depthTest: false }) : null;
}
function pickEdgeGeo(ev, g, mesh) {
  const r = V.canvas.getBoundingClientRect();
  const mx = ev.clientX - r.left, my = ev.clientY - r.top;
  const hit = rayMesh(ev, mesh);
  const cam = V.camera;
  const ray = rayOfEv(ev);
  const onSeg = new THREE.Vector3();
  let best = null;
  const a = new THREE.Vector3(), b = new THREE.Vector3();
  const toS = (p) => { const q = p.clone().project(cam); return [(q.x + 1) / 2 * r.width, (1 - q.y) / 2 * r.height, q.z]; };
  const L = g.lines;
  g.edges.forEach((e, ei) => {
    for (let k = e.start; k < e.start + e.count - 1; k += 2) {
      a.set(L[3 * k], L[3 * k + 1], L[3 * k + 2]); b.set(L[3 * k + 3], L[3 * k + 4], L[3 * k + 5]);
      const sa = toS(a), sb = toS(b);
      const dx = sb[0] - sa[0], dy = sb[1] - sa[1], l2 = dx * dx + dy * dy;
      let t = l2 ? ((mx - sa[0]) * dx + (my - sa[1]) * dy) / l2 : 0; t = Math.max(0, Math.min(1, t));
      const d = Math.hypot(mx - sa[0] - t * dx, my - sa[1] - t * dy);
      if (d > 8) continue;
      ray.distanceSqToSegment(a, b, null, onSeg);
      const depth = onSeg.distanceTo(ray.origin);
      if (hit && depth > hit.distance + Math.max(0.05, hit.distance * 0.004)) continue;
      if (!best || d < best.px) best = { edge: ei, px: d };
    }
  });
  return best;
}

// ---------- mirror / pattern / combine / hull / scale ----------
function needSel(min = 1, what = 'bodies') {
  const ids = [...A.sel];
  if (ids.length < min) { toast('Select ' + (min > 1 ? min + ' or more ' : '') + what + ' first (Shift+click to pick several).', true); return null; }
  return ids;
}
export function mirrorTool(editF) {
  const ids = editF ? editF.bodies : needSel();
  if (!ids) return;
  const c = selectionBox(ids).getCenter(new THREE.Vector3());
  const f0 = editF ? clone(editF) : { id: uid(), type: 'mirror', bodies: ids, plane: 'YZ', off: r4(c.x), keep: true, join: false };
  featureDialog({
    iconKey: 'mirror', title: 'Mirror', feature: f0, editId: editF && editF.id,
    build: (f, t) => [
      note(f.bodies.length + ' bod' + (f.bodies.length === 1 ? 'y' : 'ies') + ': ' + f.bodies.map(bodyName).join(', ')),
      seg('Mirror plane', [['YZ', 'Across X'], ['XZ', 'Across Y'], ['XY', 'Across Z']], f.plane, (v) => { const cc = selectionBox(f.bodies).getCenter(new THREE.Vector3()); t.set({ plane: v, off: r4(v === 'YZ' ? cc.x : v === 'XZ' ? cc.y : cc.z) }); }),
      num('Plane at', f.off, (v) => t.set({ off: v }, false)),
      seg('Result', [['copy', 'New copy'], ['join', 'Join'], ['move', 'Flip only']], f.keep === false ? 'move' : f.join ? 'join' : 'copy', (v) => t.set({ keep: v !== 'move', join: v === 'join' })),
    ],
  });
}
export function patternTool(editF) {
  const ids = editF ? editF.bodies : needSel();
  if (!ids) return;
  const c = selectionBox(ids).getCenter(new THREE.Vector3());
  const sz = selectionBox(ids).getSize(new THREE.Vector3());
  const f0 = editF ? clone(editF) : { id: uid(), type: 'pattern', bodies: ids, kind: 'lin', axis: 'X', count: 3, step: r4(Math.max(5, sz.x * 1.25)), axis2: '', count2: 2, step2: r4(Math.max(5, sz.y * 1.25)), center: [r4(c.x - sz.x * 1.5), r4(c.y), 0], angle: 360, join: false };
  featureDialog({
    iconKey: 'pattern', title: 'Pattern', feature: f0, editId: editF && editF.id,
    arrows: (f, t) => {
      if (f.kind !== 'lin') return [];
      const cc = selectionBox(f.bodies).getCenter(new THREE.Vector3()).toArray();
      const ax = { X: [1, 0, 0], Y: [0, 1, 0], Z: [0, 0, 1] };
      const out = [valueArrow(t, 'step', cc, ax[f.axis] || ax.X, f.step, { label: 'Spacing', min: 0.1 })];
      if (f.axis2) out.push(valueArrow(t, 'step2', cc, ax[f.axis2], f.step2, { label: 'Spacing 2', min: 0.1, color: 0x30a46c }));
      return out;
    },
    build: (f, t) => [
      seg('Type', [['lin', 'Rows'], ['circ', 'Circle']], f.kind, (v) => t.set({ kind: v })),
      f.kind === 'lin' ? seg('Direction', [['X', 'X'], ['Y', 'Y'], ['Z', 'Z']], f.axis, (v) => t.set({ axis: v })) : seg('Around axis', [['X', 'X'], ['Y', 'Y'], ['Z', 'Z']], f.axis, (v) => t.set({ axis: v })),
      num('Count', f.count, (v) => t.set({ count: v }, false), ''),
      f.kind === 'lin' ? num('Spacing', f.step, (v) => t.set({ step: v }, false)) : num('Total angle', f.angle, (v) => t.set({ angle: v }, false), 'deg'),
      f.kind === 'circ' ? trio('Center (mm)', f.center, (v) => t.set({ center: v }, false)) : null,
      f.kind === 'lin' ? seg('2nd direction', [['', 'None'], ['X', 'X'], ['Y', 'Y'], ['Z', 'Z']], f.axis2 || '', (v) => t.set({ axis2: v })) : null,
      f.kind === 'lin' && f.axis2 ? num('Count 2', f.count2, (v) => t.set({ count2: v }, false), '') : null,
      f.kind === 'lin' && f.axis2 ? num('Spacing 2', f.step2, (v) => t.set({ step2: v }, false)) : null,
      check('Join the copies into one body', f.join, (v) => t.set({ join: v })),
    ],
  });
}
export function combineTool(editF) {
  let ids = editF ? null : [...A.sel].filter((id) => A.bodyById.has(id));
  const f0 = editF ? clone(editF) : { id: uid(), type: 'combine', target: ids[0] || null, tools: ids.slice(1), op: 'join', keep: false };
  const tool = featureDialog({
    iconKey: 'combine', title: 'Combine', feature: f0, editId: editF && editF.id,
    validate: (f) => (!f.target ? 'Click the target body.' : !f.tools.length ? 'Click the tool bodies.' : null),
    build: (f, t) => [
      pick('Target', f.target ? bodyName(f.target) : 'Click a body', !f.target, () => t.set({ target: null })),
      pick('Tools', f.tools.length ? f.tools.map(bodyName).join(', ') : 'Click bodies', !!f.target, () => {}, () => t.set({ tools: [] })),
      seg('Operation', [['join', 'Join'], ['cut', 'Cut'], ['intersect', 'Intersect']], f.op, (v) => t.set({ op: v })),
      check('Keep the tool bodies', f.keep, (v) => t.set({ keep: v })),
    ],
  });
  tool.hint = 'Click the target body, then the tool bodies.';
  tool.click = (ev) => {
    const vis = [...A.bodies.map((b) => b.id)].filter((x) => x !== tool.f.target && !tool.f.tools.includes(x));
    const hit = pickBody(ev, { only: [...vis, tool.f.target, ...tool.f.tools].filter(Boolean) });
    if (!hit) return;
    if (!tool.f.target) tool.set({ target: hit.id });
    else if (hit.id === tool.f.target) return;
    else tool.set({ tools: tool.f.tools.includes(hit.id) ? tool.f.tools.filter((x) => x !== hit.id) : [...tool.f.tools, hit.id] });
  };
  V.hideIds = null;
}
export function hullTool(editF) {
  const ids = editF ? editF.bodies : needSel(1);
  if (!ids) return;
  const f0 = editF ? clone(editF) : { id: uid(), type: 'hull', bodies: ids, smooth: 'normal', keep: false };
  featureDialog({
    iconKey: 'hull', title: 'Hull', feature: f0, editId: editF && editF.id,
    onOk: (f) => { addFeature(f, { [f.id]: { color: bodyColor(f.bodies[0]) } }); A.sel.clear(); A.sel.add(f.id); },
    build: (f, t) => [
      note('Wraps the picked bodies in one tight outer skin, like shrink-wrap: ' + f.bodies.map(bodyName).join(', ')),
      seg('Smoothness', [['coarse', 'Coarse'], ['normal', 'Normal'], ['fine', 'Fine']], f.smooth, (v) => t.set({ smooth: v })),
      check('Keep the original bodies', f.keep, (v) => t.set({ keep: v })),
      note('Flat sides come out as exact flat faces. Curved areas become many small flat faces; Fine makes them smoother but slower.'),
    ],
  });
}
export function scaleTool(editF) {
  const ids = editF ? editF.bodies : needSel();
  if (!ids) return;
  const box = selectionBox(ids);
  const c = box.getCenter(new THREE.Vector3());
  const f0 = editF ? clone(editF) : { id: uid(), type: 'scale', bodies: ids, s: 2, center: [r4(c.x), r4(c.y), r4(box.min.z)] };
  featureDialog({
    iconKey: 'scale', title: 'Scale', feature: f0, editId: editF && editF.id,
    build: (f, t) => [num('Factor', f.s, (v) => t.set({ s: v }, false), 'x', { min: 0 }), trio('Around point', f.center, (v) => t.set({ center: v }, false)), note('Scales the same amount in every direction so curved faces stay exact.')],
  });
}
export function alignTool() {
  const ids = needSel(2);
  if (!ids) return;
  const tool = { kind: 'align' };
  begin(tool);
  const go = (axis, where) => {
    const all = selectionBox(ids);
    const k = 'xyz'.indexOf(axis);
    const target = where === 'min' ? all.min.getComponent(k) : where === 'max' ? all.max.getComponent(k) : all.getCenter(new THREE.Vector3()).getComponent(k);
    pushUndo();
    const undoLen = A.undoStack.length;
    for (const id of ids) {
      const b = sceneBox([id]);
      const cur = where === 'min' ? b.min.getComponent(k) : where === 'max' ? b.max.getComponent(k) : b.getCenter(new THREE.Vector3()).getComponent(k);
      const d = [0, 0, 0]; d[k] = target - cur;
      if (Math.abs(d[k]) > 1e-9) commitTransform([id], translationMatrix(d));
    }
    A.undoStack.length = undoLen;
  };
  panel('align', 'Align', note('Line up the selected bodies along an axis.'),
    ...['x', 'y', 'z'].map((ax) => h('div', { class: 'row' }, h('label', { text: ax.toUpperCase() }), h('div', { class: 'seg' },
      ...[['min', ax === 'z' ? 'Bottom' : 'Min'], ['center', 'Center'], ['max', ax === 'z' ? 'Top' : 'Max']].map(([w, t]) => h('button', { type: 'button', onclick: () => go(ax, w) }, t))))),
    actions('Done', () => cancelTool(), () => cancelTool()));
}

// ---------- sketch plane chooser ----------
export function sketchTool(editF, afterDone) {
  const done = (fid) => {
    emit('sketchEnd');
    if (fid) {
      A.selFeature = fid;
      const f = featureById(fid);
      if (f && buildProfiles(f.ents).profiles.length && !editF) {
        begin({ kind: 'prompt', hint: 'Sketch done. Extrude or Revolve it on the right.' });
        panel('sketch', 'Sketch finished', note('Turn it into 3D:'),
          h('div', { class: 'acts' }, h('button', { class: 'btn pri', type: 'button', onclick: () => extrudeTool() }, 'Extrude'), h('button', { class: 'btn', type: 'button', onclick: () => extrudeTool(null, true) }, 'Revolve')),
          h('div', { class: 'acts' }, h('button', { class: 'btn', type: 'button', onclick: () => cancelTool() }, 'Not now')));
        return;
      }
    }
    emit('panel');
    if (afterDone) afterDone(fid);
  };
  if (editF) { cancelTool(true); enterSketch(editF.plane, editF.id, editF.ents, done); emit('sketchStart'); return; }
  const tool = { kind: 'sketchplane', hint: 'Click a flat face of a part, or choose a standard plane on the right.' };
  let off = 0;
  const go = (pl, focus) => {
    cancelTool(true);
    if (!focus) {
      const box = sceneBox();
      if (!box.isEmpty()) { const c = box.getCenter(new THREE.Vector3()); const n = new THREE.Vector3(...pl.n).normalize(); const o = new THREE.Vector3(...pl.o); focus = c.clone().sub(n.multiplyScalar(c.clone().sub(o).dot(n))).toArray(); }
    }
    enterSketch(pl, null, [], done, focus);
    emit('sketchStart');
  };
  tool.hover = (ev) => {
    clearGroup(V.overlay);
    const hit = pickBody(ev);
    if (hit && hit.faceInfo && hit.faceInfo.type === 'PLANE') { const m = faceMesh(hit.id, hit.face, 0x2f80ed, 0.35); if (m) V.overlay.add(m); }
    V.dirty = true;
  };
  tool.click = (ev) => {
    const hit = pickBody(ev);
    if (hit && hit.faceInfo && hit.faceInfo.type === 'PLANE') go(facePlane(hit.faceInfo), hit.faceInfo.c);
    else if (hit) toast('That face is curved. Pick a flat face or a standard plane.', true);
  };
  begin(tool);
  panel('sketch', 'New sketch', note('Click a flat face of a part, or pick a plane:'),
    h('div', { class: 'acts' }, ...[['XY', 'Top (XY)'], ['XZ', 'Front (XZ)'], ['YZ', 'Right (YZ)']].map(([p, t]) => h('button', { class: 'btn', type: 'button', onclick: () => go(standardPlane(p, typeof off === 'number' ? off : 0)) }, t))),
    num('Plane offset', 0, (v) => { off = v; }),
    actions('Cancel', () => cancelTool(), () => cancelTool()));
}

// ---------- measure ----------
export function measureTool() {
  const pts = [];
  const tool = { kind: 'measure', hint: 'Click two points on parts (corners snap). Esc to finish.' };
  const snapPt = (ev) => {
    const hit = pickBody(ev);
    if (!hit) return null;
    const g = geoOf(hit.id);
    let p = hit.point.clone();
    // snap to the nearest mesh vertex within ~10px
    const r = V.canvas.getBoundingClientRect();
    const mx = ev.clientX - r.left, my = ev.clientY - r.top;
    let bd = 10, best = null;
    const L = g.lines;
    for (let i = 0; i < L.length; i += 3) {
      const q = new THREE.Vector3(L[i], L[i + 1], L[i + 2]);
      if (q.distanceTo(hit.point) > hit.distance * 0.08) continue;
      const s = q.clone().project(V.camera);
      const d = Math.hypot((s.x + 1) / 2 * r.width - mx, (1 - s.y) / 2 * r.height - my);
      if (d < bd) { bd = d; best = q; }
    }
    if (best) p = best;
    return p;
  };
  const draw = () => {
    clearGroup(V.hl);
    const sz = Math.max(0.4, (V.camera.position.distanceTo(V.controls.target)) * 0.006);
    for (const p of pts) V.hl.add(marker(p, 0xf28c28, sz));
    if (pts.length === 2) V.hl.add(fatLines([...pts[0].toArray(), ...pts[1].toArray()], 0xf28c28, 3, { depthTest: false }));
    V.dirty = true;
  };
  const show = () => {
    const rows = [];
    if (pts.length === 2) {
      const d = pts[1].clone().sub(pts[0]);
      rows.push(h('div', { class: 'big', text: fmt(d.length(), 3) + ' mm' }),
        h('div', { class: 'stats' }, h('div', { text: 'Along X' }), h('div', { text: fmt(Math.abs(d.x), 3) + ' mm' }), h('div', { text: 'Along Y' }), h('div', { text: fmt(Math.abs(d.y), 3) + ' mm' }), h('div', { text: 'Along Z' }), h('div', { text: fmt(Math.abs(d.z), 3) + ' mm' })));
    } else rows.push(note(pts.length ? 'Click the second point.' : 'Click the first point.'));
    panel('measure', 'Measure', ...rows, actions('Done', () => cancelTool(), () => cancelTool()));
  };
  tool.click = (ev) => { const p = snapPt(ev); if (!p) return; if (pts.length === 2) pts.length = 0; pts.push(p); draw(); show(); };
  tool.hover = (ev) => { clearGroup(V.overlay); const p = snapPt(ev); if (p) V.overlay.add(marker(p, 0x2f80ed, Math.max(0.3, V.camera.position.distanceTo(V.controls.target) * 0.004))); V.dirty = true; };
  tool.cleanup = () => clearGroup(V.hl);
  begin(tool);
  show();
}

// ---------- section view ----------
export function sectionTool() {
  const box = sceneBox();
  const s = V.section || { axis: 'X', offset: box.isEmpty() ? 0 : r4(box.getCenter(new THREE.Vector3()).x), flip: false };
  const tool = { kind: 'section' };
  begin(tool);
  const render = () => {
    const k = 'XYZ'.indexOf(s.axis);
    const lo = box.isEmpty() ? -50 : box.min.getComponent(k), hi = box.isEmpty() ? 50 : box.max.getComponent(k);
    const range = h('input', { type: 'range', min: String(lo), max: String(hi), step: String((hi - lo) / 400 || 0.1), value: String(s.offset), style: { width: '100%' }, 'aria-label': 'Cut position', oninput: () => { s.offset = Number(range.value); setSection({ ...s }); } });
    panel('section', 'Section view', note('Cut the view open to see inside. This only changes the view, not the part.'),
      seg('Cut across', [['X', 'X'], ['Y', 'Y'], ['Z', 'Z']], s.axis, (v) => { s.axis = v; const kk = 'XYZ'.indexOf(v); s.offset = box.isEmpty() ? 0 : r4(box.getCenter(new THREE.Vector3()).getComponent(kk)); setSection({ ...s }); render(); }),
      h('div', { class: 'row' }, h('label', { text: 'Position' }), range),
      check('Flip side', s.flip, (v) => { s.flip = v; setSection({ ...s }); }),
      h('div', { class: 'acts' }, h('button', { class: 'btn', type: 'button', onclick: () => { setSection(null); cancelTool(); } }, 'Turn off'), h('button', { class: 'btn pri', type: 'button', onclick: () => cancelTool() }, 'Keep on')));
  };
  setSection({ ...s });
  render();
}

// ---------- feature edit dispatch ----------
export function editFeature(f) {
  switch (f.type) {
    case 'sketch': return sketchTool(f);
    case 'extrude': return extrudeTool(f);
    case 'revolve': return extrudeTool(f, true);
    case 'fillet': return filletTool(f);
    case 'chamfer': return chamferTool(f);
    case 'shell': return shellTool(f);
    case 'mirror': return mirrorTool(f);
    case 'pattern': return patternTool(f);
    case 'combine': return combineTool(f);
    case 'hull': return hullTool(f);
    case 'scale': return scaleTool(f);
    case 'prim': A.sel.clear(); A.sel.add(f.id); emit('select'); return null;
    case 'move': {
      const t = [f.m[12], f.m[13], f.m[14]].map(r4);
      const r = matEuler(f.m).map(r4);
      featureDialog({
        iconKey: 'move', title: 'Move', feature: clone(f), editId: f.id,
        build: (ff, tl) => [note(ff.bodies.map(bodyName).join(', ')),
          trio('Distance (mm)', t, (v) => { t.splice(0, 3, ...v); tl.set({ m: compose(t, r) }, false); }),
          trio('Rotate (deg)', r, (v) => { r.splice(0, 3, ...v); tl.set({ m: compose(t, r) }, false); }),
          note('Rotation is about the world origin here; use the gizmo to rotate about a part.')],
      });
      return null;
    }
    case 'copy': {
      featureDialog({ iconKey: 'copy', title: 'Copy', feature: clone(f), editId: f.id, build: (ff, tl) => [trio('Offset (mm)', ff.t, (v) => tl.set({ t: v }, false))] });
      return null;
    }
    default: toast('This step has no settings to edit.'); return null;
  }
}
on('rebuilt', () => { const t = T.active; if (t && t.onRebuilt) t.onRebuilt(); });
export { SK, planeFrame, visOf };
