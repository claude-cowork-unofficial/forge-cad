// Sketch mode: draw 2D lines, rectangles, circles, arcs, polygons and slots on a plane.
import { A, addFeature, replaceFeature, uid, featureById } from './app.js';
import { V, THREE, planeHit, toScreen, fatLines, clearGroup, lookFrom, sceneScale } from './view.js';
import { buildProfiles, entSegments, segPoly, distToEnt, snapPoints, tessArc } from '../sketchgeom.js';
import { evalExpr } from '../expr.js';

export const SK = { active: false };
const BLUE = 0x1d6fe0, GRAY = 0x8b96a3, ORANGE = 0xf28c28;

const add3 = (o, x, y, a, b) => [o[0] + x[0] * a + y[0] * b, o[1] + x[1] * a + y[1] * b, o[2] + x[2] * a + y[2] * b];
const crs = (a, b) => [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]];
const nrm = (a) => { const l = Math.hypot(a[0], a[1], a[2]) || 1; return [a[0] / l, a[1] / l, a[2] / l]; };

export function planeFrame(pl) {
  const n = nrm(pl.n), x = nrm(pl.x);
  return { o: pl.o, n, x, y: crs(n, x) };
}
export function to3(P, p) { return add3(P.o, P.x, P.y, p[0], p[1]); }
export function to2(P, v) { const d = [v.x - P.o[0], v.y - P.o[1], v.z - P.o[2]]; return [d[0] * P.x[0] + d[1] * P.x[1] + d[2] * P.x[2], d[0] * P.y[0] + d[1] * P.y[1] + d[2] * P.y[2]]; }

export function standardPlane(name, off = 0) {
  if (name === 'XZ') return { o: [0, off, 0], x: [1, 0, 0], n: [0, -1, 0] };
  if (name === 'YZ') return { o: [off, 0, 0], x: [0, 1, 0], n: [1, 0, 0] };
  return { o: [0, 0, off], x: [1, 0, 0], n: [0, 0, 1] };
}
export function facePlane(faceInfo) {
  const n = nrm(faceInfo.n);
  let x = Math.abs(n[2]) > 0.9 ? [1, 0, 0] : nrm(crs([0, 0, 1], n));
  if (Math.abs(n[2]) > 0.9 && n[2] < 0) x = [1, 0, 0];
  const c = faceInfo.c;
  const d = c[0] * n[0] + c[1] * n[1] + c[2] * n[2];
  return { o: [n[0] * d, n[1] * d, n[2] * d], x, n };
}

// draw a sketch's curves into a group (used for active and passive display)
export function sketchObjects(pl, ents, opts = {}) {
  const P = planeFrame(pl);
  const g = new THREE.Group();
  const groups = { n: [], c: [], s: [] };
  ents.forEach((e, i) => {
    const pts = [];
    for (const s of entSegments(e).segs) {
      const poly = s.t === 'C' ? segPoly([s]).concat([segPoly([s])[0]]) : s.t === 'L' ? [s.a, s.b] : tessArc(s.a, s.m, s.b, 4);
      for (let k = 0; k < poly.length - 1; k++) pts.push(...to3(P, poly[k]), ...to3(P, poly[k + 1]));
    }
    const key = opts.sel === i ? 's' : e.cons ? 'c' : 'n';
    groups[key].push(...pts);
  });
  const w = opts.passive ? 1.6 : 2.4;
  if (groups.n.length) g.add(fatLines(groups.n, opts.passive ? 0x3b82d6 : BLUE, w, { depthTest: !!opts.passive }));
  if (groups.c.length) { const l = fatLines(groups.c, GRAY, w, { dashed: true, dashSize: 2, gapSize: 1.5, depthTest: !!opts.passive }); l.computeLineDistances(); g.add(l); }
  if (groups.s.length) g.add(fatLines(groups.s, ORANGE, w + 1.2, { depthTest: false }));
  g.traverse((o) => { o.renderOrder = 8; });
  return g;
}
export function profileMeshes(pl, ents, chosen, color = 0x3a9bff) {
  const P = planeFrame(pl);
  const { loops, profiles } = buildProfiles(ents);
  const g = new THREE.Group();
  profiles.forEach((p, i) => {
    const sh = new THREE.Shape(loops[p.outer].poly.map((q) => new THREE.Vector2(q[0], q[1])));
    for (const hI of p.holes) sh.holes.push(new THREE.Path(loops[hI].poly.map((q) => new THREE.Vector2(q[0], q[1]))));
    const geo = new THREE.ShapeGeometry(sh);
    const pos = geo.attributes.position;
    for (let k = 0; k < pos.count; k++) { const w = to3(P, [pos.getX(k), pos.getY(k)]); pos.setXYZ(k, w[0], w[1], w[2]); }
    const on = !chosen || !chosen.length || chosen.includes(i);
    const m = new THREE.Mesh(geo, new THREE.MeshBasicMaterial({ color: on ? color : 0x8b96a3, transparent: true, opacity: on ? 0.32 : 0.12, side: THREE.DoubleSide, depthWrite: false, polygonOffset: true, polygonOffsetFactor: -3, polygonOffsetUnits: -3 }));
    m.userData.profile = i;
    m.renderOrder = 7;
    g.add(m);
  });
  return { group: g, count: profiles.length };
}

// ---------- active sketch editing ----------
export function enterSketch(plane, featureId, ents, onDone, focus) {
  Object.assign(SK, { active: true, plane, P: planeFrame(plane), featureId: featureId || null, ents: JSON.parse(JSON.stringify(ents || [])), tool: 'line', clicks: [], cursor: null, sel: -1, cons: false, polyN: 6, onDone, undo: [] });
  SK.tplane = new THREE.Plane(new THREE.Vector3(...SK.P.n), 0).translate(new THREE.Vector3(...SK.P.o));
  const P = SK.P;
  SK.savedCam = { pos: V.camera.position.clone(), target: V.controls.target.clone() };
  let c = new THREE.Vector3(...P.o);
  if (focus) c = new THREE.Vector3(...focus);
  else if (SK.ents.length) { const pts = SK.ents.flatMap((e) => snapPoints(e)); const m = pts.reduce((a, p) => [a[0] + p[0] / pts.length, a[1] + p[1] / pts.length], [0, 0]); c = new THREE.Vector3(...to3(P, m)); }
  const scale = sceneScale();
  lookFrom(new THREE.Vector3(...P.n), c, Math.max(90, Math.min(scale * 1.4, 600)));
  buildGrid();
  redraw();
}
function buildGrid() {
  const E = Math.max(100, sceneScale() * 1.2);
  const base = Math.pow(10, Math.floor(Math.log10(E / 15)));
  const minor = [], major = [];
  const n = Math.ceil(E / base);
  for (let i = -n; i <= n; i++) {
    const arr = i % 5 === 0 ? major : minor;
    arr.push(...to3(SK.P, [-n * base, i * base]), ...to3(SK.P, [n * base, i * base]), ...to3(SK.P, [i * base, -n * base]), ...to3(SK.P, [i * base, n * base]));
  }
  const mk = (arr, color, op) => { const geo = new THREE.BufferGeometry(); geo.setAttribute('position', new THREE.Float32BufferAttribute(arr, 3)); const l = new THREE.LineSegments(geo, new THREE.LineBasicMaterial({ color, transparent: true, opacity: op, depthWrite: false })); l.renderOrder = 3; return l; };
  SK.grid = new THREE.Group();
  SK.grid.add(mk(minor, 0x6b8fb8, 0.25), mk(major, 0x3f6d9e, 0.5));
  SK.grid.add(fatLines([...to3(SK.P, [0, 0]), ...to3(SK.P, [E / 6, 0])], 0xe5484d, 2.2), fatLines([...to3(SK.P, [0, 0]), ...to3(SK.P, [0, E / 6])], 0x30a46c, 2.2));
}
export function exitSketch(commit) {
  if (!SK.active) return;
  let fid = SK.featureId;
  if (commit) {
    const ents = SK.ents;
    if (fid) { const f = featureById(fid); if (f) replaceFeature({ ...f, ents }); }
    else if (ents.length) { fid = uid(); addFeature({ id: fid, type: 'sketch', plane: SK.plane, ents }); }
  }
  SK.active = false;
  clearGroup(V.sketchGroup);
  hideDim();
  if (SK.savedCam) {
    const d = SK.savedCam.pos.clone().sub(SK.savedCam.target);
    lookFrom(d, SK.savedCam.target, d.length());
    SK.savedCam = null;
  }
  const cb = SK.onDone;
  SK.onDone = null;
  if (cb) cb(commit ? fid : null);
}

function snap(v) {
  const s = A.doc.settings.snap || 0;
  return s > 0 ? Math.round(v / s) * s : v;
}
function cursorPoint(ev, dragging) {
  const hit = planeHit(ev, SK.tplane);
  if (!hit) return null;
  let p = to2(SK.P, hit);
  const r = V.canvas.getBoundingClientRect();
  const mx = ev.clientX - r.left, my = ev.clientY - r.top;
  // snap to existing points
  let best = null, bd = 11;
  const cands = [[0, 0]];
  SK.ents.forEach((e, i) => { if (!dragging || i !== dragging.i) cands.push(...snapPoints(e)); });
  for (const c of SK.clicks) cands.push(c);
  for (const c of cands) {
    const s = toScreen(to3(SK.P, c));
    const d = Math.hypot(s[0] - mx, s[1] - my);
    if (d < bd) { bd = d; best = c; }
  }
  if (best) return { p: best.slice(), snapped: true };
  p = [snap(p[0]), snap(p[1])];
  // horizontal / vertical inference for lines
  if (SK.tool === 'line' && SK.clicks.length) {
    const a = SK.clicks[SK.clicks.length - 1];
    const dx = p[0] - a[0], dy = p[1] - a[1];
    const ang = Math.abs(Math.atan2(dy, dx) * 180 / Math.PI);
    if (Math.abs(dy) > 0 && (ang < 3 || ang > 177)) p[1] = a[1];
    else if (Math.abs(dx) > 0 && Math.abs(ang - 90) < 3) p[0] = a[0];
  }
  return { p, snapped: false };
}

function draftEnts() {
  const c = SK.clicks, q = SK.cursor;
  if (!q) return [];
  switch (SK.tool) {
    case 'line': return c.length ? [{ t: 'line', a: c[c.length - 1], b: q, cons: SK.cons }] : [];
    case 'rect': return c.length === 1 ? [{ t: 'rect', a: c[0], b: q, cons: SK.cons }] : [];
    case 'crect': if (c.length === 1) { const dx = q[0] - c[0][0], dy = q[1] - c[0][1]; return [{ t: 'rect', a: [c[0][0] - dx, c[0][1] - dy], b: [c[0][0] + dx, c[0][1] + dy], cons: SK.cons }]; } return [];
    case 'circle': return c.length === 1 ? [{ t: 'circle', c: c[0], r: Math.hypot(q[0] - c[0][0], q[1] - c[0][1]), cons: SK.cons }] : [];
    case 'arc': if (c.length === 1) return [{ t: 'line', a: c[0], b: q, cons: true }]; if (c.length === 2) return [{ t: 'arc', a: c[0], b: c[1], m: q, cons: SK.cons }]; return [];
    case 'poly': return c.length === 1 ? [{ t: 'poly', c: c[0], r: Math.hypot(q[0] - c[0][0], q[1] - c[0][1]), n: SK.polyN, rot: Math.atan2(q[1] - c[0][1], q[0] - c[0][0]) * 180 / Math.PI, cons: SK.cons }] : [];
    case 'slot': if (c.length === 1) return [{ t: 'line', a: c[0], b: q, cons: true }]; if (c.length === 2) { const w = 2 * distLine(q, c[0], c[1]); return w > 1e-6 ? [{ t: 'slot', a: c[0], b: c[1], w, cons: SK.cons }] : []; } return [];
    default: return [];
  }
}
function distLine(p, a, b) {
  const dx = b[0] - a[0], dy = b[1] - a[1], L = Math.hypot(dx, dy) || 1;
  return Math.abs((p[0] - a[0]) * dy - (p[1] - a[1]) * dx) / L;
}

export function redraw() {
  clearGroup(V.sketchGroup);
  if (!SK.active) return;
  V.sketchGroup.add(SK.grid);
  const pm = profileMeshes(SK.plane, SK.ents, null, 0x6fb0ff);
  V.sketchGroup.add(pm.group);
  SK.profileCount = pm.count;
  V.sketchGroup.add(sketchObjects(SK.plane, SK.ents, { sel: SK.sel }));
  const d = draftEnts();
  if (d.length) {
    const g = sketchObjects(SK.plane, d.map((e) => ({ ...e, cons: false })), { sel: 0 });
    V.sketchGroup.add(g);
  }
  // points
  const pts = [];
  SK.ents.forEach((e) => { if (SK.tool === 'select') { for (const [, q] of entHandles(e)) pts.push(...to3(SK.P, q)); } else if (e.t === 'line' || e.t === 'arc') pts.push(...to3(SK.P, e.a), ...to3(SK.P, e.b)); else if (e.t === 'circle' || e.t === 'poly') pts.push(...to3(SK.P, e.c)); });
  for (const c of SK.clicks) pts.push(...to3(SK.P, c));
  if (SK.cursor) pts.push(...to3(SK.P, SK.cursor));
  if (pts.length) {
    const geo = new THREE.BufferGeometry();
    geo.setAttribute('position', new THREE.Float32BufferAttribute(pts, 3));
    const p = new THREE.Points(geo, new THREE.PointsMaterial({ color: SK.tool === 'select' ? 0xf28c28 : 0x1b2026, size: SK.tool === 'select' ? 9 : 6, sizeAttenuation: false, depthTest: false }));
    p.renderOrder = 9;
    V.sketchGroup.add(p);
  }
  V.dirty = true;
  if (SK.onChange) SK.onChange();
}

const dimEl = () => document.getElementById('dimbox');
function dimInfo() {
  const c = SK.clicks;
  if (SK.tool === 'line' && c.length) return 'Length';
  if ((SK.tool === 'rect' || SK.tool === 'crect') && c.length === 1) return 'Width, height';
  if (SK.tool === 'circle' && c.length === 1) return 'Diameter';
  if (SK.tool === 'poly' && c.length === 1) return 'Diameter';
  if (SK.tool === 'slot' && c.length === 1) return 'Length';
  if (SK.tool === 'slot' && c.length === 2) return 'Width';
  return null;
}
function showDim(ev) {
  const label = dimInfo();
  const box = dimEl();
  if (!label) { hideDim(); return; }
  document.getElementById('dimlabel').textContent = label;
  const r = V.container.getBoundingClientRect();
  box.style.display = 'flex';
  box.style.left = Math.min(r.width - 220, ev.clientX - r.left + 18) + 'px';
  box.style.top = Math.min(r.height - 40, ev.clientY - r.top + 18) + 'px';
}
export function hideDim() { const b = dimEl(); if (b) { b.style.display = 'none'; document.getElementById('diminput').value = ''; } }

function entHandles(e) {
  switch (e.t) {
    case 'line': return [['a', e.a], ['b', e.b]];
    case 'arc': return [['a', e.a], ['b', e.b], ['m', e.m]];
    case 'circle': return [['c', e.c], ['r', [e.c[0] + e.r, e.c[1]]]];
    case 'rect': return [['00', [e.a[0], e.a[1]]], ['10', [e.b[0], e.a[1]]], ['11', [e.b[0], e.b[1]]], ['01', [e.a[0], e.b[1]]]];
    case 'poly': { const t = (e.rot || 0) * Math.PI / 180; return [['c', e.c], ['v', [e.c[0] + e.r * Math.cos(t), e.c[1] + e.r * Math.sin(t)]]]; }
    case 'slot': return [['a', e.a], ['b', e.b]];
    default: return [];
  }
}
function applyHandle(e, key, p) {
  const n = { ...e };
  switch (e.t) {
    case 'line': case 'arc': case 'slot': n[key] = p; break;
    case 'circle': if (key === 'c') n.c = p; else n.r = Math.max(0.01, Math.hypot(p[0] - e.c[0], p[1] - e.c[1])); break;
    case 'rect': { const a = e.a.slice(), b = e.b.slice(); if (key[0] === '0') a[0] = p[0]; else b[0] = p[0]; if (key[1] === '0') a[1] = p[1]; else b[1] = p[1]; n.a = a; n.b = b; break; }
    case 'poly': if (key === 'c') n.c = p; else { n.r = Math.max(0.01, Math.hypot(p[0] - e.c[0], p[1] - e.c[1])); n.rot = Math.round(Math.atan2(p[1] - e.c[1], p[0] - e.c[0]) * 180 / Math.PI * 100) / 100; } break;
  }
  return n;
}
function moveEnt(e, d) {
  const m = (q) => [q[0] + d[0], q[1] + d[1]];
  const n = { ...e };
  for (const k of ['a', 'b', 'm', 'c']) if (n[k]) n[k] = m(n[k]);
  return n;
}
function screenPick(ev) {
  const r = V.canvas.getBoundingClientRect();
  const mx = ev.clientX - r.left, my = ev.clientY - r.top;
  let best = null, bd = 10;
  SK.ents.forEach((e, i) => {
    for (const [key, p] of entHandles(e)) {
      const s = toScreen(to3(SK.P, p));
      const d = Math.hypot(s[0] - mx, s[1] - my);
      if (d < bd) { bd = d; best = { i, key }; }
    }
  });
  return best;
}
function entUnder(ev) {
  const r = V.canvas.getBoundingClientRect();
  const mx = ev.clientX - r.left, my = ev.clientY - r.top;
  let best = -1, bd = 8;
  SK.ents.forEach((e, i) => {
    for (const s of entSegments(e).segs) {
      const poly = s.t === 'C' ? segPoly([s]) : s.t === 'L' ? [s.a, s.b] : tessArc(s.a, s.m, s.b, 4);
      for (let k = 0; k < poly.length - (s.t === 'C' ? 0 : 1); k++) {
        const a = toScreen(to3(SK.P, poly[k])), b = toScreen(to3(SK.P, poly[(k + 1) % poly.length]));
        const dx = b[0] - a[0], dy = b[1] - a[1], l2 = dx * dx + dy * dy;
        let t = l2 ? ((mx - a[0]) * dx + (my - a[1]) * dy) / l2 : 0; t = Math.max(0, Math.min(1, t));
        const d = Math.hypot(mx - a[0] - t * dx, my - a[1] - t * dy);
        if (d < bd) { bd = d; best = i; }
      }
    }
  });
  return best;
}
export function skHover(ev) {
  if (SK.drag || SK.clicks.length) return;
  const hp = SK.tool === 'select' ? screenPick(ev) : null;
  V.canvas.style.cursor = hp ? 'grab' : (SK.tool === 'select' && entUnder(ev) >= 0 ? 'move' : '');
}
export function skMove(ev) {
  if (SK.drag) {
    const hit = planeHit(ev, SK.tplane);
    if (!hit) return;
    const dr = SK.drag;
    if (dr.key) {
      const cp = cursorPoint(ev, dr);
      if (!cp) return;
      SK.ents[dr.i] = applyHandle(dr.orig, dr.key, cp.p);
    } else {
      const p = to2(SK.P, hit);
      const d = [snap(p[0] - dr.p0[0]), snap(p[1] - dr.p0[1])];
      SK.ents[dr.i] = moveEnt(dr.orig, d);
    }
    redraw();
    return;
  }
  skHover(ev);
  const cp = cursorPoint(ev);
  if (!cp) return;
  SK.cursor = cp.p;
  showDim(ev);
  redraw();
}
export function skUp() {
  if (!SK.drag) return;
  SK.drag = null;
  V.canvas.style.cursor = '';
  redraw();
}
function pushEnt(e) { SK.undo.push(JSON.stringify(SK.ents)); SK.ents.push(e); }
export function skDown(ev) {
  if (ev.button !== 0) { endChain(); return; }
  if (SK.tool === 'select') {
    const hp = screenPick(ev);
    if (hp) { SK.undo.push(JSON.stringify(SK.ents)); SK.sel = hp.i; SK.drag = { i: hp.i, key: hp.key, orig: JSON.parse(JSON.stringify(SK.ents[hp.i])) }; redraw(); return true; }
    const ei = entUnder(ev);
    if (ei >= 0) { const hit = planeHit(ev, SK.tplane); if (hit) { SK.undo.push(JSON.stringify(SK.ents)); SK.sel = ei; SK.drag = { i: ei, p0: to2(SK.P, hit), orig: JSON.parse(JSON.stringify(SK.ents[ei])) }; redraw(); return true; } }
    const r = V.canvas.getBoundingClientRect();
    const mx = ev.clientX - r.left, my = ev.clientY - r.top;
    let best = -1, bd = 9;
    SK.ents.forEach((e, i) => {
      // screen distance by sampling the entity
      const { segs } = entSegments(e);
      for (const s of segs) {
        const poly = s.t === 'C' ? segPoly([s]) : s.t === 'L' ? [s.a, s.b] : tessArc(s.a, s.m, s.b, 4);
        for (let k = 0; k < poly.length - (s.t === 'C' ? 0 : 1); k++) {
          const a = toScreen(to3(SK.P, poly[k])), b = toScreen(to3(SK.P, poly[(k + 1) % poly.length]));
          const dx = b[0] - a[0], dy = b[1] - a[1], l2 = dx * dx + dy * dy;
          let t = l2 ? ((mx - a[0]) * dx + (my - a[1]) * dy) / l2 : 0; t = Math.max(0, Math.min(1, t));
          const d = Math.hypot(mx - a[0] - t * dx, my - a[1] - t * dy);
          if (d < bd) { bd = d; best = i; }
        }
      }
    });
    SK.sel = best;
    redraw();
    return;
  }
  const cp = cursorPoint(ev);
  if (!cp) return;
  place(cp.p);
}
function place(p) {
  const c = SK.clicks;
  switch (SK.tool) {
    case 'line':
      if (!c.length) { c.push(p); break; }
      if (Math.hypot(p[0] - c[c.length - 1][0], p[1] - c[c.length - 1][1]) < 1e-9) { endChain(); break; }
      pushEnt({ t: 'line', a: c[c.length - 1], b: p, cons: SK.cons || undefined });
      if (Math.hypot(p[0] - c[0][0], p[1] - c[0][1]) < 1e-9) { SK.clicks = []; break; }
      c.push(p);
      break;
    case 'rect': case 'circle': case 'poly': case 'crect':
      if (!c.length) { c.push(p); break; }
      SK.cursor = p;
      pushEnt(draftEnts()[0]);
      SK.clicks = [];
      break;
    case 'arc': case 'slot':
      if (c.length < 2) { c.push(p); break; }
      SK.cursor = p;
      { const d = draftEnts()[0]; if (d) pushEnt(d); }
      SK.clicks = [];
      break;
  }
  redraw();
}
export function endChain() { SK.clicks = []; hideDim(); redraw(); }

export function typedDim(text) {
  const c = SK.clicks;
  const q = SK.cursor || [0, 0];
  let vals;
  try { vals = String(text).split(/[,x;]/i).map((s) => evalExpr(s.trim(), A.params)); } catch (e) { return false; }
  if (!vals.length || vals.some((v) => !isFinite(v))) return false;
  const a = c[c.length - 1];
  if (SK.tool === 'line' && c.length) {
    let dx = q[0] - a[0], dy = q[1] - a[1];
    let L = Math.hypot(dx, dy);
    if (L < 1e-9) { dx = 1; dy = 0; L = 1; }
    const p = [a[0] + dx / L * vals[0], a[1] + dy / L * vals[0]];
    if (vals.length > 1) { const ang = vals[1] * Math.PI / 180; p[0] = a[0] + Math.cos(ang) * vals[0]; p[1] = a[1] + Math.sin(ang) * vals[0]; }
    place(p);
  } else if ((SK.tool === 'rect' || SK.tool === 'crect') && c.length === 1) {
    const w = vals[0], hh = vals.length > 1 ? vals[1] : vals[0];
    const sx = Math.sign(q[0] - a[0]) || 1, sy = Math.sign(q[1] - a[1]) || 1;
    SK.cursor = SK.tool === 'rect' ? [a[0] + sx * w, a[1] + sy * hh] : [a[0] + w / 2, a[1] + hh / 2];
    place(SK.cursor);
  } else if ((SK.tool === 'circle' || SK.tool === 'poly') && c.length === 1) {
    const dx = q[0] - a[0], dy = q[1] - a[1];
    const ang = (dx || dy) ? Math.atan2(dy, dx) : 0;
    const r = vals[0] / 2;
    place([a[0] + Math.cos(ang) * r, a[1] + Math.sin(ang) * r]);
  } else if (SK.tool === 'slot' && c.length === 1) {
    let dx = q[0] - a[0], dy = q[1] - a[1], L = Math.hypot(dx, dy);
    if (L < 1e-9) { dx = 1; dy = 0; L = 1; }
    place([a[0] + dx / L * vals[0], a[1] + dy / L * vals[0]]);
  } else if (SK.tool === 'slot' && c.length === 2) {
    const [p0, p1] = c;
    const dx = p1[0] - p0[0], dy = p1[1] - p0[1], L = Math.hypot(dx, dy) || 1;
    place([p1[0] - dy / L * vals[0] / 2, p1[1] + dx / L * vals[0] / 2]);
  } else return false;
  hideDim();
  return true;
}

export function setTool(t) { SK.tool = t; SK.clicks = []; SK.sel = -1; hideDim(); redraw(); }
export function deleteSelected() {
  if (SK.sel < 0) return false;
  SK.undo.push(JSON.stringify(SK.ents));
  SK.ents.splice(SK.sel, 1);
  SK.sel = -1;
  redraw();
  return true;
}
export function undoSketch() { if (SK.undo.length) { SK.ents = JSON.parse(SK.undo.pop()); SK.sel = -1; redraw(); } }
export function updateEnt(i, e) { SK.undo.push(JSON.stringify(SK.ents)); SK.ents[i] = e; redraw(); }
export function nearestEnt(p2) { let best = -1, bd = Infinity; SK.ents.forEach((e, i) => { const d = distToEnt(e, p2); if (d < bd) { bd = d; best = i; } }); return best; }
