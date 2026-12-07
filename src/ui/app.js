// Core application state, document operations, undo/redo, kernel communication, autosave.
import { evalParams, resolveDeep } from '../expr.js';

export const PALETTE = ['#e0483a', '#ffa53a', '#f2c94c', '#7ad36b', '#2fbf9b', '#3a9bff', '#5b6cff', '#9b6bff', '#ff5fa8', '#8d6e63', '#78909c', '#eceff1', '#37474f'];
export const KIND_NAMES = { box: 'Box', cylinder: 'Cylinder', sphere: 'Sphere', hemisphere: 'Half sphere', cone: 'Cone', torus: 'Torus', tube: 'Tube', wedge: 'Wedge', pyramid: 'Pyramid', polygon: 'Polygon' };
export const FEATURE_NAMES = { prim: 'Shape', sketch: 'Sketch', extrude: 'Extrude', revolve: 'Revolve', fillet: 'Fillet', chamfer: 'Chamfer', shell: 'Shell', draft: 'Draft', mirror: 'Mirror', pattern: 'Pattern', combine: 'Combine', group: 'Group', move: 'Move', copy: 'Copy', scale: 'Scale', del: 'Delete', import: 'Import', hull: 'Hull' };

export function newDoc() {
  return { format: 'forgecad', version: 1, name: 'Untitled', features: [], look: {}, params: [], cursor: null, nextId: 1, settings: { snap: 1 } };
}

export const A = {
  doc: newDoc(),
  stepFiles: {},
  bodies: [],
  bodyById: new Map(),
  status: new Map(),
  sel: new Set(),
  selFeature: null,
  undoStack: [],
  redoStack: [],
  preview: null,
  ready: false,
  params: {},
  paramErrors: {},
  rebuildMs: 0,
};

const listeners = {};
export function on(ev, fn) { (listeners[ev] = listeners[ev] || []).push(fn); }
export function emit(ev, ...args) { for (const fn of listeners[ev] || []) { try { fn(...args); } catch (e) { console.error(e); } } }

export function uid(prefix = 'f') { return prefix + (A.doc.nextId++); }

// ---------- undo / redo ----------
export function pushUndo() {
  A.undoStack.push(JSON.stringify(A.doc));
  if (A.undoStack.length > 120) A.undoStack.shift();
  A.redoStack = [];
  emit('undo');
}
export function undo() {
  if (!A.undoStack.length) return;
  A.redoStack.push(JSON.stringify(A.doc));
  A.doc = JSON.parse(A.undoStack.pop());
  A.preview = null;
  changed(true);
  emit('undo');
}
export function redo() {
  if (!A.redoStack.length) return;
  A.undoStack.push(JSON.stringify(A.doc));
  A.doc = JSON.parse(A.redoStack.pop());
  A.preview = null;
  changed(true);
  emit('undo');
}

// ---------- document helpers ----------
export function cursorIndex() {
  const n = A.doc.features.length;
  return A.doc.cursor == null ? n : Math.max(0, Math.min(n, A.doc.cursor));
}
export function addFeature(f, look) {
  pushUndo();
  const at = cursorIndex();
  A.doc.features.splice(at, 0, f);
  if (A.doc.cursor != null) A.doc.cursor = at + 1;
  if (look) for (const [id, l] of Object.entries(look)) A.doc.look[id] = { ...(A.doc.look[id] || {}), ...l };
  changed();
  return f;
}
export function updateFeature(id, patch, undoable = true) {
  const i = A.doc.features.findIndex((f) => f.id === id);
  if (i < 0) return;
  if (undoable) pushUndo();
  A.doc.features[i] = { ...A.doc.features[i], ...patch };
  changed();
}
export function replaceFeature(f) {
  const i = A.doc.features.findIndex((x) => x.id === f.id);
  if (i < 0) return;
  pushUndo();
  A.doc.features[i] = f;
  changed();
}
export function deleteFeature(id) {
  const i = A.doc.features.findIndex((f) => f.id === id);
  if (i < 0) return;
  pushUndo();
  A.doc.features.splice(i, 1);
  if (A.doc.cursor != null && A.doc.cursor > i) A.doc.cursor--;
  if (A.selFeature === id) A.selFeature = null;
  changed();
}
export function setLook(id, patch, undoable = true) {
  if (undoable) pushUndo();
  A.doc.look[id] = { ...(A.doc.look[id] || {}), ...patch };
  changed();
}
export function featureById(id) { return A.doc.features.find((f) => f.id === id); }

// body ids that a feature reads
export function refsOf(f) {
  const out = new Set();
  for (const k of ['bodies', 'tools', 'targets']) if (Array.isArray(f[k])) f[k].forEach((x) => out.add(x));
  for (const k of ['body', 'target']) if (f[k]) out.add(f[k]);
  return out;
}

export function bodyName(id) {
  const l = A.doc.look[id];
  if (l && l.name) return l.name;
  const base = id.split('.')[0];
  const f = featureById(base);
  const num = id.replace(/^f/, '');
  if (f && f.type === 'prim' && base === id) return (KIND_NAMES[f.kind] || 'Shape') + ' ' + num;
  if (f && f.type === 'group' && base === id) return 'Group ' + num;
  if (f && f.type === 'import') return (f.name || 'Imported') + (id === base ? '' : ' ' + id.split('.').slice(1).join('.'));
  if (f && f.type === 'hull' && base === id) return 'Hull ' + num;
  return 'Body ' + num;
}
export function bodyColor(id) {
  const l = A.doc.look[id];
  if (l && l.color) return l.color;
  let src = id.split('.')[0];
  const f = featureById(src);
  if (f && f.type === 'copy') {
    const i = Number(id.split('.')[1] || 0);
    const from = f.bodies && f.bodies[i];
    if (from && A.doc.look[from] && A.doc.look[from].color) return A.doc.look[from].color;
  }
  let h = 0;
  for (const c of id) h = (h * 31 + c.charCodeAt(0)) >>> 0;
  return PALETTE[h % 10];
}
export function isHoleBody(id) { const b = A.bodyById.get(id); return !!(b && b.hole); }
export function isHidden(id) { return !!(A.doc.look[id] && A.doc.look[id].hidden); }
export function featureName(f) {
  if (f.name) return f.name;
  if (f.type === 'prim') return (f.hole ? 'Hole ' : '') + (KIND_NAMES[f.kind] || 'Shape');
  if (f.type === 'extrude' || f.type === 'revolve') return FEATURE_NAMES[f.type] + (f.op && f.op !== 'new' ? ' (' + f.op + ')' : '');
  return FEATURE_NAMES[f.type] || f.type;
}

// ---------- kernel communication ----------
let worker = null;
let reqN = 0;
const pending = new Map();
let busy = false, again = false;

function call(cmd, data = {}, transfer = []) {
  return new Promise((resolve, reject) => {
    const req = ++reqN;
    pending.set(req, { resolve, reject });
    worker.postMessage({ cmd, req, ...data }, transfer);
  });
}

export function startKernel(onProgress) {
  return new Promise((resolve, reject) => {
    const base = new URL('.', location.href).href;
    worker = new Worker(new URL('kernel.js', base));
    worker.onmessage = (ev) => {
      const m = ev.data;
      if (m.type === 'progress') { onProgress && onProgress(m); return; }
      if (m.type === 'ready') { A.ready = true; resolve(); return; }
      if (m.type === 'error' && m.cmd === 'init') { reject(new Error(m.message)); return; }
      const p = pending.get(m.req);
      if (!p) return;
      pending.delete(m.req);
      if (m.type === 'error') p.reject(new Error(m.message)); else p.resolve(m);
    };
    worker.onerror = (e) => reject(new Error(e.message || 'The CAD engine failed to start'));
    worker.postMessage({ cmd: 'init', base });
  });
}

// Features sent to the kernel: up to the cursor, with the live preview applied.
export function effectiveFeatures() {
  const feats = A.doc.features.slice(0, cursorIndex());
  const pv = A.preview;
  if (pv) {
    if (pv.replaceId) {
      const i = feats.findIndex((f) => f.id === pv.replaceId);
      if (i >= 0) feats[i] = pv.feature;
    } else feats.push(pv.feature);
  }
  return feats;
}

export function resolvedDoc() {
  const { values, errors } = evalParams(A.doc.params);
  A.params = values; A.paramErrors = errors;
  const feats = [];
  const resolveErr = new Map();
  for (const f of effectiveFeatures()) {
    try { feats.push(resolveDeep(f, values)); } catch (e) {
      resolveErr.set(f.id, 'Bad value: ' + e.message);
      feats.push({ id: f.id, type: f.type, suppressed: true });
    }
  }
  return { doc: { features: feats, look: A.doc.look }, resolveErr };
}

export function rebuild() {
  if (!A.ready) return;
  if (busy) { again = true; return; }
  busy = true;
  emit('busy', true);
  const { doc, resolveErr } = resolvedDoc();
  const pv = A.preview;
  call('rebuild', { doc }).then((r) => {
    A.builtPreview = pv;
    A.status = new Map(r.status.map((s) => [s.id, s]));
    for (const [id, err] of resolveErr) A.status.set(id, { id, ok: false, err });
    A.bodies = r.bodies;
    A.bodyById = new Map(r.bodies.map((b) => [b.id, b]));
    A.rebuildMs = r.ms;
    for (const id of [...A.sel]) if (!A.bodyById.has(id)) A.sel.delete(id);
    emit('rebuilt', r);
  }).catch((e) => emit('error', e)).finally(() => {
    busy = false;
    emit('busy', false);
    if (again) { again = false; rebuild(); }
  });
}
export function forgetMeshes() { return call('forget'); }
export function kernelCall(cmd, data) { return call(cmd, data); }

let saveTimer = null;
export function changed(skipUndoEmit) {
  rebuild();
  emit('doc');
  clearTimeout(saveTimer);
  saveTimer = setTimeout(autosave, 1200);
  void skipUndoEmit;
}

export function setPreview(pv) { A.preview = pv; rebuild(); }
export function clearPreview() { if (A.preview) { A.preview = null; rebuild(); } }

// ---------- project files ----------
export function projectJSON() {
  const used = new Set(A.doc.features.filter((f) => f.type === 'import').map((f) => f.key));
  const steps = {};
  for (const k of used) if (A.stepFiles[k]) steps[k] = A.stepFiles[k];
  return JSON.stringify({ ...A.doc, stepFiles: steps });
}
export async function loadProject(text, silent) {
  const data = JSON.parse(text);
  if (!data || !Array.isArray(data.features)) throw new Error('This is not a Forge CAD project file.');
  const steps = data.stepFiles || {};
  delete data.stepFiles;
  const doc = { ...newDoc(), ...data };
  for (const [k, t] of Object.entries(steps)) {
    A.stepFiles[k] = t;
    await call('addStep', { key: k, text: t });
  }
  if (!silent) pushUndo();
  A.doc = doc;
  A.sel.clear(); A.selFeature = null; A.preview = null;
  changed();
  emit('loaded');
}
export function newProject() {
  pushUndo();
  A.doc = newDoc();
  A.sel.clear(); A.selFeature = null; A.preview = null;
  changed();
  emit('loaded');
}
export async function importStep(name, text) {
  const key = 'k' + Date.now().toString(36) + Math.random().toString(36).slice(2, 6);
  A.stepFiles[key] = text;
  const r = await call('addStep', { key, text });
  const f = { id: uid(), type: 'import', key, name: name.replace(/\.(step|stp)$/i, '') };
  addFeature(f);
  return r.count;
}
export async function exportStep(ids) {
  const names = {}, colors = {};
  for (const id of ids) { names[id] = bodyName(id); colors[id] = bodyColor(id); }
  return call('step', { ids, names, colors });
}

// ---------- autosave (IndexedDB) ----------
function idb() {
  return new Promise((resolve, reject) => {
    const r = indexedDB.open('forgecad', 1);
    r.onupgradeneeded = () => r.result.createObjectStore('kv');
    r.onsuccess = () => resolve(r.result);
    r.onerror = () => reject(r.error);
  });
}
export async function autosave() {
  try {
    const db = await idb();
    const tx = db.transaction('kv', 'readwrite');
    tx.objectStore('kv').put(projectJSON(), 'autosave');
  } catch (e) { /* storage unavailable: autosave quietly off */ }
}
export async function loadAutosave() {
  try {
    const db = await idb();
    const txt = await new Promise((resolve) => {
      const g = db.transaction('kv').objectStore('kv').get('autosave');
      g.onsuccess = () => resolve(g.result);
      g.onerror = () => resolve(null);
    });
    if (txt) { await loadProject(txt, true); A.undoStack = []; return true; }
  } catch (e) { /* ignore */ }
  return false;
}
