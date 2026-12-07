// CAD kernel: evaluates the feature timeline with OpenCascade (via replicad),
// returns render meshes and writes true B-rep STEP files.
import * as R from 'replicad';
import { buildProfiles } from './sketchgeom.js';
import { compose, eulerMat } from './mat.js';
import { ConvexHull } from 'three/examples/jsm/math/ConvexHull.js';
import { Vector3 } from 'three';

let oc = null;
export function setOC(o) { oc = o; R.setOC(o); }

// ---------- helpers ----------
const v3 = (v) => (Array.isArray(v) ? v : [v.x, v.y, v.z]);
const sub = (a, b) => [a[0] - b[0], a[1] - b[1], a[2] - b[2]];
const len = (a) => Math.hypot(a[0], a[1], a[2]);
const dot = (a, b) => a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
const cross = (a, b) => [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]];
const norm = (a) => { const l = len(a) || 1; return [a[0] / l, a[1] / l, a[2] / l]; };

function trsfFromMat(m) {
  const t = new oc.gp_Trsf();
  t.SetValues(m[0], m[4], m[8], m[12], m[1], m[5], m[9], m[13], m[2], m[6], m[10], m[14]);
  return t;
}
function applyTrsf(shape, t) {
  const b = new oc.BRepBuilderAPI_Transform(shape.wrapped, t, true, false);
  const out = R.cast(b.ModifiedShape(shape.wrapped));
  b.delete();
  return out;
}
function xf(shape, m) { const t = trsfFromMat(m); try { return applyTrsf(shape, t); } finally { t.delete(); } }
function translated(shape, v) { const m = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, v[0], v[1], v[2], 1]; return xf(shape, m); }
function rotatedAbout(shape, deg, center, axis) {
  const t = new oc.gp_Trsf();
  const ax = new oc.gp_Ax1(R.asPnt(center), R.asDir(axis));
  t.SetRotation(ax, deg * Math.PI / 180);
  try { return applyTrsf(shape, t); } finally { t.delete(); ax.delete(); }
}
function scaledAbout(shape, s, center) {
  const t = new oc.gp_Trsf();
  t.SetScale(R.asPnt(center), s);
  try { return applyTrsf(shape, t); } finally { t.delete(); }
}
function bbox(shape) {
  const b = shape.boundingBox.bounds;
  return [b[0], b[1]];
}
function bboxOverlap(a, b, tol = 1e-6) {
  return a[0][0] <= b[1][0] + tol && a[1][0] >= b[0][0] - tol && a[0][1] <= b[1][1] + tol && a[1][1] >= b[0][1] - tol && a[0][2] <= b[1][2] + tol && a[1][2] >= b[0][2] - tol;
}
const AXES = { X: [1, 0, 0], Y: [0, 1, 0], Z: [0, 0, 1] };

// ---------- primitives (local frame: bounding box centred on origin) ----------
export function makePrim(kind, d) {
  const pos = (x, name) => { if (!(x > 0)) throw new Error(name + ' must be greater than 0'); return x; };
  switch (kind) {
    case 'box': {
      const w = pos(d.w, 'Width'), dd = pos(d.d, 'Depth'), h = pos(d.h, 'Height');
      let s = R.makeBaseBox(w, dd, h).translate([0, 0, -h / 2]);
      const r = Math.min(d.r || 0, Math.min(w, dd, h) / 2 - 1e-3);
      if (r > 1e-4) s = s.fillet(r);
      return s;
    }
    case 'cylinder': {
      const r = pos(d.dia, 'Diameter') / 2, h = pos(d.h, 'Height');
      return R.makeCylinder(r, h, [0, 0, -h / 2]);
    }
    case 'sphere': return R.makeSphere(pos(d.dia, 'Diameter') / 2);
    case 'hemisphere': {
      const r = pos(d.dia, 'Diameter') / 2;
      const s = R.makeSphere(r).cut(R.makeBaseBox(4 * r, 4 * r, 2 * r).translate([0, 0, -2 * r]));
      return s.translate([0, 0, -r / 2]);
    }
    case 'cone': {
      const r1 = pos(d.dia1, 'Bottom diameter') / 2, r2 = Math.max(0, d.dia2 || 0) / 2, h = pos(d.h, 'Height');
      let dr = R.draw([0, -h / 2]).hLine(r1);
      dr = r2 > 1e-4 ? dr.lineTo([r2, h / 2]).lineTo([0, h / 2]) : dr.lineTo([0, h / 2]);
      return dr.close().sketchOnPlane('XZ').revolve([0, 0, 1]);
    }
    case 'torus': {
      const R0 = pos(d.dia, 'Diameter') / 2, t = pos(d.tube, 'Tube') / 2;
      if (t >= R0) throw new Error('Tube must be smaller than the ring diameter');
      return R.drawCircle(t).translate([R0, 0]).sketchOnPlane('XZ').revolve([0, 0, 1]);
    }
    case 'tube': {
      const ro = pos(d.od, 'Outer diameter') / 2, ri = pos(d.id, 'Inner diameter') / 2, h = pos(d.h, 'Height');
      if (ri >= ro) throw new Error('Inner diameter must be smaller than outer');
      return R.makeCylinder(ro, h, [0, 0, -h / 2]).cut(R.makeCylinder(ri, h + 2, [0, 0, -h / 2 - 1]));
    }
    case 'wedge': {
      const w = pos(d.w, 'Width'), dd = pos(d.d, 'Depth'), h = pos(d.h, 'Height');
      const s = R.draw([-w / 2, -h / 2]).hLine(w).lineTo([-w / 2, h / 2]).close().sketchOnPlane('XZ').extrude(dd);
      return s.translate([0, dd / 2, 0]);
    }
    case 'pyramid': {
      const w = pos(d.w, 'Width') / 2, dd = pos(d.d, 'Depth') / 2, h = pos(d.h, 'Height');
      const b = [[-w, -dd, -h / 2], [w, -dd, -h / 2], [w, dd, -h / 2], [-w, dd, -h / 2]];
      const apex = [0, 0, h / 2];
      const faces = [R.makePolygon([b[3], b[2], b[1], b[0]])];
      for (let i = 0; i < 4; i++) faces.push(R.makePolygon([b[i], b[(i + 1) % 4], apex]));
      return R.makeSolid(faces);
    }
    case 'polygon': {
      const n = Math.max(3, Math.round(d.n || 6)), r = pos(d.dia, 'Diameter') / 2, h = pos(d.h, 'Height');
      return R.drawPolysides(r, n).sketchOnPlane('XY', -h / 2).extrude(h);
    }
    default: throw new Error('Unknown shape ' + kind);
  }
}

// ---------- sketches ----------
function loopDrawing(loop) {
  const s = loop.segs;
  if (s.length === 1 && s[0].t === 'C') return R.drawCircle(s[0].r).translate(s[0].c[0], s[0].c[1]);
  let d = R.draw(s[0].a);
  for (const g of s) d = g.t === 'L' ? d.lineTo(g.b) : d.threePointsArcTo(g.b, g.m);
  return d.close();
}
function skPlane(pl) { return new R.Plane(pl.o, pl.x, pl.n); }
function profileDrawings(sk, which) {
  const { loops, profiles } = buildProfiles(sk.ents);
  if (!profiles.length) throw new Error('The sketch has no closed profile');
  const idx = which && which.length ? which.filter((i) => i < profiles.length) : profiles.map((_, i) => i);
  if (!idx.length) throw new Error('No profile selected');
  return idx.map((i) => {
    const p = profiles[i];
    let d = loopDrawing(loops[p.outer]);
    for (const h of p.holes) d = d.cut(loopDrawing(loops[h]));
    return d;
  });
}
function fuseAll(list) {
  let s = list[0];
  for (let i = 1; i < list.length; i++) s = s.fuse(list[i]);
  return s;
}
function plane3(pl) {
  const n = norm(pl.n), x = norm(pl.x);
  return { o: pl.o, n, x, y: cross(n, x) };
}

// ---------- reference matching (edges / faces stored by position) ----------
function edgeMid(e) { return v3(e.pointAt(0.5)); }
function matchEdges(shape, refs) {
  // refs: [x,y,z] midpoints (optionally {mid, type}); greedy one-to-one nearest match,
  // tolerant of moderate shifts so edits to earlier steps keep the selection.
  const edges = shape.edges;
  const em = edges.map((e) => { let t = 'LINE'; try { t = e.geomType; } catch (x) { /* ignore */ } return { p: edgeMid(e), t }; });
  const bb = bbox(shape);
  const diag = len(sub(bb[1], bb[0])) || 1;
  const used = new Set();
  const out = [];
  const pairs = [];
  refs.forEach((r, ri) => {
    const m = Array.isArray(r) ? r : r.mid;
    const ty = Array.isArray(r) ? null : r.type;
    em.forEach((e, i) => { const d = len(sub(e.p, m)) + (ty && ty !== e.t ? diag : 0); pairs.push([d, ri, i]); });
  });
  pairs.sort((a, b) => a[0] - b[0]);
  const done = new Set();
  for (const [d, ri, i] of pairs) {
    if (done.has(ri) || used.has(i)) continue;
    if (d > Math.max(0.05, diag * 0.2)) continue;
    done.add(ri); used.add(i); out.push(edges[i]);
  }
  if (done.size < refs.length) throw new Error('An edge picked for this step no longer exists. Edit the step and pick the edges again.');
  return out;
}
const meshCache = new WeakMap();
function meshOf(shape) {
  let m = meshCache.get(shape);
  if (m) return m;
  const bb = bbox(shape);
  const diag = len(sub(bb[1], bb[0])) || 1;
  const tol = Math.max(0.004, Math.min(0.2, diag * 0.0006));
  const mesh = shape.mesh({ tolerance: tol, angularTolerance: 0.25 });
  const edges = shape.meshEdges({ tolerance: tol, angularTolerance: 0.25 });
  const faceList = shape.faces;
  const V = Float32Array.from(mesh.vertices), T = Uint32Array.from(mesh.triangles);
  const NN = Float32Array.from(mesh.normals), LL = Float32Array.from(edges.lines);
  const faces = mesh.faceGroups.map((g, fi) => {
    let ax = 0, ay = 0, az = 0, A = 0, nx = 0, ny = 0, nz = 0;
    for (let t = g.start; t < g.start + g.count; t += 3) {
      const i = T[t], j = T[t + 1], k = T[t + 2];
      const p = [V[3 * i], V[3 * i + 1], V[3 * i + 2]], q = [V[3 * j], V[3 * j + 1], V[3 * j + 2]], r = [V[3 * k], V[3 * k + 1], V[3 * k + 2]];
      const c = cross(sub(q, p), sub(r, p));
      const a = len(c) / 2;
      A += a; nx += c[0] / 2; ny += c[1] / 2; nz += c[2] / 2;
      ax += a * (p[0] + q[0] + r[0]) / 3; ay += a * (p[1] + q[1] + r[1]) / 3; az += a * (p[2] + q[2] + r[2]) / 3;
    }
    const c = A > 0 ? [ax / A, ay / A, az / A] : [0, 0, 0];
    let type = 'OTHER';
    try { type = faceList[fi] ? faceList[fi].geomType : 'OTHER'; } catch (e) { /* ignore */ }
    return { start: g.start, count: g.count, c, n: norm([nx, ny, nz]), area: A, type };
  });
  const edgeList = shape.edges;
  const eds = edges.edgeGroups.map((g, i) => {
    let mid = null, type = 'LINE';
    try { mid = edgeMid(edgeList[i]); type = edgeList[i].geomType; } catch (e) { /* ignore */ }
    if (!mid) { const k = g.start + Math.floor(g.count / 2); mid = [LL[3 * k], LL[3 * k + 1], LL[3 * k + 2]]; }
    return { start: g.start, count: g.count, mid, type };
  });
  let volume = 0, area = 0, com = [0, 0, 0];
  try {
    const vp = R.measureShapeVolumeProperties(shape); volume = vp.volume; com = v3(vp.centerOfMass); vp.delete && vp.delete();
  } catch (e) { try { volume = R.measureVolume(shape); } catch (e2) { /* ignore */ } }
  try { area = R.measureArea(shape); } catch (e) { /* ignore */ }
  m = { vertices: V, normals: NN, triangles: T, faces, lines: LL, edges: eds, bbox: bb, volume, area, com };
  meshCache.set(shape, m);
  return m;
}
function matchFaces(shape, refs) {
  const m = meshOf(shape);
  const faces = shape.faces;
  const bb = bbox(shape);
  const diag = len(sub(bb[1], bb[0]));
  return refs.map((ref) => {
    let best = -1, bd = Infinity;
    m.faces.forEach((f, i) => {
      const d = len(sub(f.c, ref.c)) + (ref.n ? (1 - dot(f.n, ref.n)) * diag * 0.2 : 0);
      if (d < bd) { bd = d; best = i; }
    });
    if (best < 0 || bd > Math.max(0.05, diag * 0.25)) throw new Error('A face picked for this step no longer exists. Edit the step and pick the faces again.');
    return faces[best];
  });
}


// ---------- convex hull (planar B-rep faces; coplanar facets merged) ----------
function hullSolid(shapes, smooth) {
  const pts = [];
  const seen = new Set();
  const ang = { coarse: 20, normal: 12, fine: 7 }[smooth] || 12;
  for (const sh of shapes) {
    const bb = bbox(sh);
    const diag = len(sub(bb[1], bb[0])) || 1;
    const V = sh.mesh({ tolerance: Math.max(0.01, diag * 0.002), angularTolerance: ang * Math.PI / 180 }).vertices;
    for (let i = 0; i < V.length; i += 3) {
      const k = V[i].toFixed(4) + ',' + V[i + 1].toFixed(4) + ',' + V[i + 2].toFixed(4);
      if (seen.has(k)) continue;
      seen.add(k);
      pts.push(new Vector3(V[i], V[i + 1], V[i + 2]));
    }
  }
  if (pts.length < 4) throw new Error('Not enough points to make a hull');
  const hull = new ConvexHull().setFromPoints(pts);
  let scale = 0;
  for (const p of pts) scale = Math.max(scale, Math.abs(p.x), Math.abs(p.y), Math.abs(p.z));
  const groups = [];
  for (const f of hull.faces) {
    const vs = [];
    let e = f.edge;
    do { vs.push(e.head().point); e = e.next; } while (e !== f.edge);
    const n = f.normal, c = f.constant;
    let g = groups.find((q) => q.n.dot(n) > 1 - 1e-9 && Math.abs(q.c - c) < 1e-6 * Math.max(1, scale));
    if (!g) { g = { n: n.clone(), c, pts: [] }; groups.push(g); }
    g.pts.push(...vs);
  }
  const faces = [];
  for (const g of groups) {
    // 2D convex hull of the group's points in its plane, ordered CCW about the outward normal
    const n = g.n;
    const u = Math.abs(n.x) < 0.9 ? new Vector3(1, 0, 0) : new Vector3(0, 1, 0);
    u.sub(n.clone().multiplyScalar(u.dot(n))).normalize();
    const v = n.clone().cross(u);
    const uniq = [];
    const ks = new Set();
    for (const p of g.pts) { const k = p.x.toFixed(5) + ',' + p.y.toFixed(5) + ',' + p.z.toFixed(5); if (!ks.has(k)) { ks.add(k); uniq.push(p); } }
    const P = uniq.map((p) => ({ p, x: p.dot(u), y: p.dot(v) })).sort((a, b) => a.x - b.x || a.y - b.y);
    const crossZ = (o, a, b) => (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x);
    const lower = [], upper = [];
    for (const q of P) { while (lower.length >= 2 && crossZ(lower[lower.length - 2], lower[lower.length - 1], q) <= 1e-12) lower.pop(); lower.push(q); }
    for (let i = P.length - 1; i >= 0; i--) { const q = P[i]; while (upper.length >= 2 && crossZ(upper[upper.length - 2], upper[upper.length - 1], q) <= 1e-12) upper.pop(); upper.push(q); }
    const ring = lower.slice(0, -1).concat(upper.slice(0, -1));
    if (ring.length < 3) continue;
    faces.push(R.makePolygon(ring.map((q) => [q.p.x, q.p.y, q.p.z])));
  }
  return R.makeSolid(faces);
}
function hullSolidSafe(shapes, smooth) {
  try {
    const s = hullSolid(shapes, smooth);
    if (checkValid(s) && R.measureVolume(s) > 0) return s;
  } catch (e) { /* fall back below */ }
  // fallback: one planar face per hull triangle, then merge coplanar faces exactly
  const pts = [];
  const ang = { coarse: 20, normal: 12, fine: 7 }[smooth] || 12;
  for (const sh of shapes) {
    const bb = bbox(sh);
    const diag = len(sub(bb[1], bb[0])) || 1;
    const V = sh.mesh({ tolerance: Math.max(0.01, diag * 0.002), angularTolerance: ang * Math.PI / 180 }).vertices;
    for (let i = 0; i < V.length; i += 3) pts.push(new Vector3(V[i], V[i + 1], V[i + 2]));
  }
  const hull = new ConvexHull().setFromPoints(pts);
  const faces = [];
  for (const f of hull.faces) {
    const vs = [];
    let e = f.edge;
    do { vs.push(e.head().point); e = e.next; } while (e !== f.edge);
    if (vs.length < 3) continue;
    const a = vs[0], b = vs[1], c = vs[2];
    const area = b.clone().sub(a).cross(c.clone().sub(a)).length();
    if (area < 1e-10) continue;
    try { faces.push(R.makePolygon(vs.map((q) => [q.x, q.y, q.z]))); } catch (err) { /* skip sliver */ }
  }
  let s = R.makeSolid(faces);
  try { s = s.simplify(); } catch (e) { /* keep unsimplified */ }
  return s;
}

// ---------- feature evaluation ----------
function need(bodies, id) {
  const b = bodies.get(id);
  if (!b) throw new Error('The body this step uses is gone (it was deleted or merged earlier).');
  return b;
}
function autoTargets(bodies, tool, look, exclude) {
  const tb = bbox(tool);
  const out = [];
  for (const [id, b] of bodies) {
    if (exclude && exclude.includes(id)) continue;
    if (look?.[id]?.hole ?? b.hole) continue;
    if (bboxOverlap(bbox(b.shape), tb)) out.push(id);
  }
  return out;
}
function applyOp(bodies, f, tool, look) {
  const op = f.op || 'new';
  if (op === 'new') { bodies.set(f.id, { shape: tool, src: f.id }); return; }
  let targets = (f.targets && f.targets.length) ? f.targets.filter((t) => bodies.has(t)) : autoTargets(bodies, tool, look);
  if (!targets.length) {
    if (op === 'join') { bodies.set(f.id, { shape: tool, src: f.id }); return; }
    throw new Error('Nothing to ' + op + ': the shape does not touch any body.');
  }
  if (op === 'join') {
    let s = bodies.get(targets[0]).shape.fuse(tool);
    for (let i = 1; i < targets.length; i++) { s = s.fuse(bodies.get(targets[i]).shape); bodies.delete(targets[i]); }
    bodies.set(targets[0], { ...bodies.get(targets[0]), shape: s });
  } else {
    for (const t of targets) {
      const b = bodies.get(t);
      const s = op === 'cut' ? b.shape.cut(tool) : b.shape.intersect(tool);
      bodies.set(t, { ...b, shape: s });
    }
  }
}

function evalFeature(f, st, ctx) {
  const { bodies, sketches } = st;
  switch (f.type) {
    case 'prim': {
      let s = makePrim(f.kind, f.dims || {});
      s = xf(s, compose(f.pos || [0, 0, 0], f.rot || [0, 0, 0]));
      bodies.set(f.id, { shape: s, src: f.id, hole: !!f.hole });
      break;
    }
    case 'sketch': sketches.set(f.id, { plane: f.plane, ents: f.ents || [] }); break;
    case 'extrude': {
      const sk = sketches.get(f.sketch);
      if (!sk) throw new Error('The sketch for this extrude is missing.');
      const P = plane3(sk.plane);
      const d1 = Number(f.dist) || 0;
      if (Math.abs(d1) < 1e-6) throw new Error('Distance cannot be 0');
      const solids = [];
      for (const dr of profileDrawings(sk, f.prof)) {
        if (f.mode === 'sym') {
          const o = [P.o[0] - P.n[0] * d1 / 2, P.o[1] - P.n[1] * d1 / 2, P.o[2] - P.n[2] * d1 / 2];
          solids.push(dr.sketchOnPlane(new R.Plane(o, P.x, P.n)).extrude(Math.abs(d1)));
        } else {
          solids.push(dr.clone().sketchOnPlane(skPlane(sk.plane)).extrude(d1));
          if (f.mode === 'two' && Math.abs(Number(f.dist2) || 0) > 1e-6) solids.push(dr.sketchOnPlane(skPlane(sk.plane)).extrude(-Math.abs(f.dist2) * Math.sign(d1)));
        }
      }
      applyOp(bodies, f, fuseAll(solids), ctx.look);
      break;
    }
    case 'revolve': {
      const sk = sketches.get(f.sketch);
      if (!sk) throw new Error('The sketch for this revolve is missing.');
      const P = plane3(sk.plane);
      let dir, org = P.o;
      if (f.axis === 'x') dir = P.x;
      else if (f.axis === 'y') dir = P.y;
      else {
        const e = sk.ents[Number(f.axis)];
        if (!e || e.t !== 'line') throw new Error('Pick a sketch line as the axis');
        const to3 = (p) => [P.o[0] + P.x[0] * p[0] + P.y[0] * p[1], P.o[1] + P.x[1] * p[0] + P.y[1] * p[1], P.o[2] + P.x[2] * p[0] + P.y[2] * p[1]];
        org = to3(e.a); dir = norm(sub(to3(e.b), org));
      }
      const ang = Math.max(-360, Math.min(360, Number(f.angle) || 360));
      const solids = profileDrawings(sk, f.prof).map((dr) => dr.sketchOnPlane(skPlane(sk.plane)).revolve(dir, { origin: org, angle: ang }));
      applyOp(bodies, f, fuseAll(solids), ctx.look);
      break;
    }
    case 'fillet':
    case 'chamfer': {
      const b = need(bodies, f.body);
      if (!f.edges || !f.edges.length) throw new Error('Pick at least one edge');
      const r = Number(f.type === 'fillet' ? f.r : f.d);
      if (!(r > 0)) throw new Error('Size must be greater than 0');
      const targets = matchEdges(b.shape, f.edges);
      const pick = (e) => (targets.some((t) => t.isSame(e)) ? r : null);
      const s = f.type === 'fillet' ? b.shape.fillet(pick) : b.shape.chamfer(pick);
      bodies.set(f.body, { ...b, shape: s });
      break;
    }
    case 'shell': {
      const b = need(bodies, f.body);
      if (!f.faces || !f.faces.length) throw new Error('Pick at least one face to open');
      const t = Number(f.t);
      if (!(t > 0)) throw new Error('Thickness must be greater than 0');
      const targets = matchFaces(b.shape, f.faces);
      const s = b.shape.shell(t, (ff) => ff.when(({ element }) => targets.some((x) => x.isSame(element))));
      let v0 = 0, v1 = 0;
      try { v0 = R.measureVolume(b.shape); v1 = R.measureVolume(s); } catch (e) { /* ignore */ }
      let shells = 0;
      try { const ex = new oc.TopExp_Explorer(s.wrapped, oc.TopAbs_ShapeEnum.TopAbs_SHELL, oc.TopAbs_ShapeEnum.TopAbs_SHAPE); while (ex.More()) { shells++; ex.Next(); } ex.delete(); } catch (e) { /* ignore */ }
      if (!(v1 > 0) || Math.abs(v1 - v0) < Math.max(1e-6, v0 * 1e-6) || shells > 1) throw new Error('The shell could not be made here. Tip: shell first and round the edges after, or try a thinner wall.');
      bodies.set(f.body, { ...b, shape: s });
      break;
    }
    case 'draft': {
      const b = need(bodies, f.body);
      const targets = matchFaces(b.shape, f.faces || []);
      if (!targets.length) throw new Error('Pick at least one face');
      const pl = new R.Plane([0, 0, Number(f.z) || 0], [1, 0, 0], [0, 0, 1]);
      const s = b.shape.draft(Number(f.angle) || 0, (ff) => ff.when(({ element }) => targets.some((x) => x.isSame(element))), pl);
      bodies.set(f.body, { ...b, shape: s });
      break;
    }
    case 'mirror': {
      const nrm = f.plane === 'YZ' ? [1, 0, 0] : f.plane === 'XZ' ? [0, 1, 0] : f.plane === 'XY' ? [0, 0, 1] : norm(f.normal || [1, 0, 0]);
      const o = f.origin || [nrm[0] * (f.off || 0), nrm[1] * (f.off || 0), nrm[2] * (f.off || 0)];
      (f.bodies || []).forEach((id, i) => {
        const b = need(bodies, id);
        const m = R.cast(R.mirror(b.shape.wrapped, nrm, o));
        if (f.keep === false) bodies.set(id, { ...b, shape: m });
        else if (f.join) bodies.set(id, { ...b, shape: b.shape.fuse(m) });
        else bodies.set(f.id + '.' + i, { shape: m, src: f.id, hole: b.hole });
      });
      break;
    }
    case 'pattern': {
      const count = Math.max(2, Math.min(200, Math.round(Number(f.count) || 2)));
      (f.bodies || []).forEach((id, bi) => {
        const b = need(bodies, id);
        const copies = [];
        for (let k = 1; k < count; k++) {
          if (f.kind === 'circ') {
            const total = Number(f.angle) || 360;
            const step = Math.abs(total) >= 359.999 ? total / count : total / (count - 1);
            copies.push(rotatedAbout(b.shape, step * k, f.center || [0, 0, 0], AXES[f.axis] || AXES.Z));
          } else {
            const dir = AXES[f.axis] || AXES.X;
            const s = (Number(f.step) || 10) * k;
            copies.push(translated(b.shape, [dir[0] * s, dir[1] * s, dir[2] * s]));
            if (f.axis2 && f.count2 > 1) { /* handled below */ }
          }
        }
        if (f.kind !== 'circ' && f.axis2 && Number(f.count2) > 1) {
          const dir2 = AXES[f.axis2] || AXES.Y;
          const base = [b.shape, ...copies];
          for (let j = 1; j < Math.round(f.count2); j++) {
            const s2 = (Number(f.step2) || 10) * j;
            for (const sh of base) copies.push(translated(sh, [dir2[0] * s2, dir2[1] * s2, dir2[2] * s2]));
          }
        }
        if (f.join) bodies.set(id, { ...b, shape: fuseAll([b.shape, ...copies]) });
        else copies.forEach((c, k) => bodies.set(f.id + '.' + bi + '.' + (k + 1), { shape: c, src: f.id, hole: b.hole }));
      });
      break;
    }
    case 'combine': {
      const t = need(bodies, f.target);
      const tools = (f.tools || []).filter((x) => x !== f.target).map((x) => need(bodies, x));
      if (!tools.length) throw new Error('Pick at least one tool body');
      let s = t.shape;
      for (const tb of tools) s = f.op === 'cut' ? s.cut(tb.shape) : f.op === 'intersect' ? s.intersect(tb.shape) : s.fuse(tb.shape);
      bodies.set(f.target, { ...t, shape: s });
      if (!f.keep) for (const x of f.tools) if (x !== f.target) bodies.delete(x);
      break;
    }
    case 'group': {
      const ids = (f.bodies || []).filter((id) => bodies.has(id));
      if (ids.length < 2) throw new Error('A group needs at least two shapes');
      const isHole = (id) => (ctx.look?.[id]?.hole ?? bodies.get(id).hole) ? true : false;
      const solids = ids.filter((id) => !isHole(id)).map((id) => bodies.get(id).shape);
      const holes = ids.filter(isHole).map((id) => bodies.get(id).shape);
      let s, hole = false;
      if (solids.length) { s = fuseAll(solids); for (const h of holes) s = s.cut(h); }
      else { s = fuseAll(holes); hole = true; }
      for (const id of ids) bodies.delete(id);
      bodies.set(f.id, { shape: s, src: f.id, hole });
      break;
    }
    case 'move': {
      for (const id of f.bodies || []) { const b = need(bodies, id); bodies.set(id, { ...b, shape: xf(b.shape, f.m) }); }
      break;
    }
    case 'copy': {
      (f.bodies || []).forEach((id, i) => {
        const b = need(bodies, id);
        const t = f.t || [0, 0, 0];
        bodies.set(f.id + '.' + i, { shape: translated(b.shape, t), src: f.id, hole: b.hole, from: id });
      });
      break;
    }
    case 'scale': {
      const s = Number(f.s);
      if (!(s > 0)) throw new Error('Scale must be greater than 0');
      for (const id of f.bodies || []) { const b = need(bodies, id); bodies.set(id, { ...b, shape: scaledAbout(b.shape, s, f.center || [0, 0, 0]) }); }
      break;
    }
    case 'del': for (const id of f.bodies || []) bodies.delete(id); break;
    case 'hull': {
      const ids = (f.bodies || []).filter((id) => bodies.has(id));
      if (!ids.length) throw new Error('Pick at least one body');
      const s = hullSolidSafe(ids.map((id) => bodies.get(id).shape), f.smooth);
      if (!f.keep) for (const id of ids) bodies.delete(id);
      bodies.set(f.id, { shape: s, src: f.id });
      break;
    }
    case 'import': {
      const shp = ctx.imports.get(f.key);
      if (!shp) throw new Error('The imported STEP data is missing from this project.');
      shp.forEach((s, i) => bodies.set(i === 0 ? f.id : f.id + '.' + i, { shape: s, src: f.id }));
      break;
    }
    default: throw new Error('Unknown step type ' + f.type);
  }
}

// single-solid compounds (from fillets, booleans) become plain solids so later steps
// match faces and edges reliably and STEP gets one clean solid per body
const unwrapCache = new WeakMap();
function unwrap(shape) {
  if (unwrapCache.has(shape)) return unwrapCache.get(shape);
  let out = shape;
  try {
    if (shape.wrapped.ShapeType() === oc.TopAbs_ShapeEnum.TopAbs_COMPOUND) {
      const ex = new oc.TopExp_Explorer(shape.wrapped, oc.TopAbs_ShapeEnum.TopAbs_SOLID, oc.TopAbs_ShapeEnum.TopAbs_SHAPE);
      const found = [];
      while (ex.More() && found.length < 2) { found.push(ex.Current()); ex.Next(); }
      ex.delete();
      if (found.length === 1) out = R.cast(R.downcast(found[0]));
    }
  } catch (e) { out = shape; }
  unwrapCache.set(shape, out);
  unwrapCache.set(out, out);
  return out;
}

// ---------- rebuild with prefix caching ----------
let cache = []; // [{key, bodies, sketches, status}]
const imports = new Map(); // key -> [Shape]
const stepTexts = new Map();
const serials = new WeakMap();
let serialNext = 1;
const sentSerials = new Set();

export async function addStep(key, text) {
  if (imports.has(key)) return imports.get(key).length;
  stepTexts.set(key, text);
  const blob = new Blob([text]);
  const shp = await R.importSTEP(blob);
  const solids = [];
  try {
    const ex = new oc.TopExp_Explorer(shp.wrapped, oc.TopAbs_ShapeEnum.TopAbs_SOLID, oc.TopAbs_ShapeEnum.TopAbs_SHAPE);
    while (ex.More()) { solids.push(R.cast(R.downcast(ex.Current()))); ex.Next(); }
    ex.delete();
  } catch (e) { /* fall through */ }
  imports.set(key, solids.length ? solids : [shp]);
  return imports.get(key).length;
}

function featureKey(f, look) {
  let k = JSON.stringify(f);
  if (f.type === 'group') k += JSON.stringify((f.bodies || []).map((id) => !!look?.[id]?.hole));
  if (f.type === 'extrude' || f.type === 'revolve') k += JSON.stringify(look ? Object.keys(look).filter((id) => look[id].hole).sort() : []);
  return k;
}

export function rebuild(doc) {
  const feats = doc.features || [];
  const look = doc.look || {};
  const keys = feats.map((f) => featureKey(f, look));
  let start = 0;
  while (start < keys.length && start < cache.length && cache[start].key === keys[start]) start++;
  cache.length = start;
  let st = start > 0
    ? { bodies: new Map(cache[start - 1].bodies), sketches: new Map(cache[start - 1].sketches) }
    : { bodies: new Map(), sketches: new Map() };
  const ctx = { look, imports };
  for (let i = start; i < feats.length; i++) {
    const f = feats[i];
    let status = { id: f.id, ok: true };
    if (!f.suppressed) {
      const before = { bodies: new Map(st.bodies), sketches: new Map(st.sketches) };
      try {
        evalFeature(f, st, ctx);
        for (const [id, b] of st.bodies) { const u = unwrap(b.shape); if (u !== b.shape) st.bodies.set(id, { ...b, shape: u }); }
      } catch (e) {
        status = { id: f.id, ok: false, err: String(e && e.message ? e.message : e) };
        st = before;
      }
    }
    cache.push({ key: keys[i], bodies: new Map(st.bodies), sketches: new Map(st.sketches), status });
  }
  const statuses = cache.map((c) => c.status);
  const out = [];
  const transfer = [];
  for (const [id, b] of st.bodies) {
    let ser = serials.get(b.shape);
    if (!ser) { ser = serialNext++; serials.set(b.shape, ser); }
    const hole = look[id]?.hole ?? !!b.hole;
    const rec = { id, serial: ser, hole, src: b.src };
    try {
      const m = meshOf(b.shape);
      rec.bbox = m.bbox; rec.volume = m.volume; rec.area = m.area; rec.com = m.com;
      if (!sentSerials.has(ser)) {
        rec.mesh = { vertices: m.vertices.slice(), normals: m.normals.slice(), triangles: m.triangles.slice(), lines: m.lines.slice(), faces: m.faces, edges: m.edges };
        transfer.push(rec.mesh.vertices.buffer, rec.mesh.normals.buffer, rec.mesh.triangles.buffer, rec.mesh.lines.buffer);
        sentSerials.add(ser);
      }
    } catch (e) {
      rec.err = 'Could not display this body: ' + (e.message || e);
    }
    out.push(rec);
  }
  return { bodies: out, status: statuses, transfer };
}

export function forgetSent() { sentSerials.clear(); }
export function resetCache() { cache = []; }

function currentBodies() { return cache.length ? cache[cache.length - 1].bodies : new Map(); }

export function checkValid(shape) {
  try {
    const an = new oc.BRepCheck_Analyzer(shape.wrapped, true, false);
    const ok = an.IsValid();
    an.delete();
    return ok;
  } catch (e) { return true; }
}

export async function exportStep(ids, names, colors) {
  const bodies = currentBodies();
  const list = [];
  const warnings = [];
  for (const id of ids) {
    const b = bodies.get(id);
    if (!b) continue;
    let shape = b.shape;
    if (!checkValid(shape)) {
      try {
        const fix = new oc.ShapeFix_Solid(shape.wrapped);
        fix.Perform();
        const fixed = R.cast(R.downcast(fix.Solid()));
        fix.delete();
        if (checkValid(fixed)) shape = fixed; else warnings.push((names[id] || id) + ' has geometry problems; check it in another CAD program.');
      } catch (e) { warnings.push((names[id] || id) + ' has geometry problems; check it in another CAD program.'); }
    }
    try {
      const counts = new Map();
      for (const fc of shape.faces) {
        const ex = new oc.TopExp_Explorer(fc.wrapped, oc.TopAbs_ShapeEnum.TopAbs_EDGE, oc.TopAbs_ShapeEnum.TopAbs_SHAPE);
        while (ex.More()) { const e = R.cast(R.downcast(ex.Current())); const k = e.hashCode; counts.set(k, (counts.get(k) || 0) + 1); ex.Next(); }
        ex.delete();
      }
      let nonManifold = 0, open = 0;
      for (const c of counts.values()) { if (c > 2) nonManifold++; else if (c === 1) open++; }
      if (nonManifold) warnings.push((names[id] || id) + ' has ' + nonManifold + ' non-manifold edge' + (nonManifold > 1 ? 's' : '') + ' (parts touching only along an edge). Move them apart a little or overlap them, then export again.');
      if (open) warnings.push((names[id] || id) + ' is not fully closed (' + open + ' open edge' + (open > 1 ? 's' : '') + ').');
    } catch (e) { /* check skipped */ }
    list.push({ shape, name: names[id] || id, color: colors[id] || '#888888' });
  }
  if (!list.length) throw new Error('Nothing to export');
  const blob = R.exportSTEP(list);
  const text = await blob.text();
  return { text, warnings };
}

export function bodyShape(id) { const b = currentBodies().get(id); return b ? b.shape : null; }
export { eulerMat };
