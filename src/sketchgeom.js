// 2D sketch geometry: entity -> segments, loop chaining, profile (region) detection.
// Shared by the UI (live preview) and the CAD kernel worker (exact geometry).

export const EPS = 1e-6;
const key = (p) => p[0].toFixed(4) + ',' + p[1].toFixed(4);
const same = (a, b) => Math.abs(a[0] - b[0]) < 1e-4 && Math.abs(a[1] - b[1]) < 1e-4;

export function arcCenter(a, m, b) {
  const ax = a[0], ay = a[1], bx = m[0], by = m[1], cx = b[0], cy = b[1];
  const d = 2 * (ax * (by - cy) + bx * (cy - ay) + cx * (ay - by));
  if (Math.abs(d) < 1e-12) return null;
  const ux = ((ax * ax + ay * ay) * (by - cy) + (bx * bx + by * by) * (cy - ay) + (cx * cx + cy * cy) * (ay - by)) / d;
  const uy = ((ax * ax + ay * ay) * (cx - bx) + (bx * bx + by * by) * (ax - cx) + (cx * cx + cy * cy) * (bx - ax)) / d;
  return [ux, uy];
}

// Tessellate 3-point arc a -> (through m) -> b
export function tessArc(a, m, b, maxStepDeg = 6) {
  const c = arcCenter(a, m, b);
  if (!c) return [a, b];
  const r = Math.hypot(a[0] - c[0], a[1] - c[1]);
  const a0 = Math.atan2(a[1] - c[1], a[0] - c[0]);
  let am = Math.atan2(m[1] - c[1], m[0] - c[0]);
  let a1 = Math.atan2(b[1] - c[1], b[0] - c[0]);
  // decide direction: ccw from a0 to a1 must pass am
  const norm = (x) => { while (x < 0) x += 2 * Math.PI; while (x >= 2 * Math.PI) x -= 2 * Math.PI; return x; };
  const sweepCCW = norm(a1 - a0), midCCW = norm(am - a0);
  let sweep = midCCW < sweepCCW ? sweepCCW : sweepCCW - 2 * Math.PI;
  const n = Math.max(2, Math.ceil(Math.abs(sweep) * 180 / Math.PI / maxStepDeg));
  const pts = [];
  for (let i = 0; i <= n; i++) {
    const t = a0 + sweep * i / n;
    pts.push([c[0] + r * Math.cos(t), c[1] + r * Math.sin(t)]);
  }
  pts[0] = a.slice(); pts[n] = b.slice();
  return pts;
}

export function circlePts(c, r, n = 64) {
  const pts = [];
  for (let i = 0; i < n; i++) {
    const t = 2 * Math.PI * i / n;
    pts.push([c[0] + r * Math.cos(t), c[1] + r * Math.sin(t)]);
  }
  return pts;
}

export function polyVerts(e) {
  const out = [];
  const n = Math.max(3, Math.round(e.n || 6));
  const rot = (e.rot || 0) * Math.PI / 180;
  for (let i = 0; i < n; i++) {
    const t = rot + 2 * Math.PI * i / n;
    out.push([e.c[0] + e.r * Math.cos(t), e.c[1] + e.r * Math.sin(t)]);
  }
  return out;
}

// Returns {closed, segs}; segs are {t:'L',a,b} | {t:'A',a,m,b} | {t:'C',c,r}
export function entSegments(e) {
  switch (e.t) {
    case 'line': return { closed: false, segs: [{ t: 'L', a: e.a, b: e.b }] };
    case 'arc': return { closed: false, segs: [{ t: 'A', a: e.a, m: e.m, b: e.b }] };
    case 'circle': return { closed: true, segs: [{ t: 'C', c: e.c, r: e.r }] };
    case 'rect': {
      const [x0, y0] = e.a, [x1, y1] = e.b;
      const p = [[x0, y0], [x1, y0], [x1, y1], [x0, y1]];
      return { closed: true, segs: p.map((q, i) => ({ t: 'L', a: q, b: p[(i + 1) % 4] })) };
    }
    case 'poly': {
      const p = polyVerts(e);
      return { closed: true, segs: p.map((q, i) => ({ t: 'L', a: q, b: p[(i + 1) % p.length] })) };
    }
    case 'slot': {
      const [ax, ay] = e.a, [bx, by] = e.b;
      const L = Math.hypot(bx - ax, by - ay) || 1e-9;
      const ux = (bx - ax) / L, uy = (by - ay) / L, nx = -uy, ny = ux, r = e.w / 2;
      const a1 = [ax + nx * r, ay + ny * r], a2 = [ax - nx * r, ay - ny * r];
      const b1 = [bx + nx * r, by + ny * r], b2 = [bx - nx * r, by - ny * r];
      return {
        closed: true, segs: [
          { t: 'L', a: a2, b: b2 },
          { t: 'A', a: b2, m: [bx + ux * r, by + uy * r], b: b1 },
          { t: 'L', a: b1, b: a1 },
          { t: 'A', a: a1, m: [ax - ux * r, ay - uy * r], b: a2 },
        ],
      };
    }
    default: return { closed: false, segs: [] };
  }
}

function revSeg(s) {
  if (s.t === 'L') return { t: 'L', a: s.b, b: s.a };
  if (s.t === 'A') return { t: 'A', a: s.b, m: s.m, b: s.a };
  return s;
}

export function segPoly(segs) {
  const pts = [];
  for (const s of segs) {
    if (s.t === 'C') return circlePts(s.c, s.r);
    const p = s.t === 'L' ? [s.a, s.b] : tessArc(s.a, s.m, s.b);
    for (let i = 0; i < p.length - 1; i++) pts.push(p[i]);
  }
  return pts;
}

export function polyArea(pts) {
  let a = 0;
  for (let i = 0; i < pts.length; i++) {
    const p = pts[i], q = pts[(i + 1) % pts.length];
    a += p[0] * q[1] - q[0] * p[1];
  }
  return a / 2;
}

export function pointInPoly(pt, poly) {
  let inside = false;
  for (let i = 0, j = poly.length - 1; i < poly.length; j = i++) {
    const xi = poly[i][0], yi = poly[i][1], xj = poly[j][0], yj = poly[j][1];
    if (((yi > pt[1]) !== (yj > pt[1])) && (pt[0] < (xj - xi) * (pt[1] - yi) / (yj - yi) + xi)) inside = !inside;
  }
  return inside;
}

// Find closed loops in the sketch and group them into profiles (outer + holes).
export function buildProfiles(ents) {
  const loops = [];
  const open = [];
  (ents || []).forEach((e, ei) => {
    if (e.cons) return; // construction geometry is ignored
    const { closed, segs } = entSegments(e);
    if (!segs.length) return;
    if (closed) loops.push({ segs, ents: [ei] });
    else for (const s of segs) {
      if (s.t === 'L' && same(s.a, s.b)) continue;
      open.push({ s, ei });
    }
  });
  // chain open segments
  const used = new Array(open.length).fill(false);
  const byKey = new Map();
  open.forEach((o, i) => {
    for (const p of [o.s.a, o.s.b]) {
      const k = key(p);
      if (!byKey.has(k)) byKey.set(k, []);
      byKey.get(k).push(i);
    }
  });
  for (let i = 0; i < open.length; i++) {
    if (used[i]) continue;
    used[i] = true;
    const chain = [open[i].s];
    const chainEnts = [open[i].ei];
    const start = open[i].s.a;
    let end = open[i].s.b;
    let closed = false;
    for (let guard = 0; guard < open.length + 1; guard++) {
      if (same(end, start)) { closed = true; break; }
      const cand = (byKey.get(key(end)) || []).filter((j) => !used[j]);
      if (!cand.length) break;
      const j = cand[0];
      used[j] = true;
      let s = open[j].s;
      if (!same(s.a, end)) s = revSeg(s);
      chain.push(s);
      chainEnts.push(open[j].ei);
      end = s.b;
    }
    if (closed && chain.length >= 2) loops.push({ segs: chain, ents: chainEnts });
    else if (closed && chain.length === 1 && chain[0].t === 'A') loops.push({ segs: chain, ents: chainEnts });
  }
  for (const L of loops) {
    L.poly = segPoly(L.segs);
    L.area = Math.abs(polyArea(L.poly));
  }
  // nesting depth
  const n = loops.length;
  const parent = new Array(n).fill(-1);
  const depth = new Array(n).fill(0);
  for (let i = 0; i < n; i++) {
    const probe = loops[i].poly[0];
    let best = -1;
    for (let j = 0; j < n; j++) {
      if (i === j || loops[j].area <= loops[i].area) continue;
      // use a few probe points to be robust
      let inside = 0, tests = 0;
      const P = loops[i].poly;
      for (let k = 0; k < P.length; k += Math.max(1, Math.floor(P.length / 5))) { tests++; if (pointInPoly(P[k], loops[j].poly)) inside++; }
      if (inside > tests / 2) {
        depth[i]++;
        if (best === -1 || loops[j].area < loops[best].area) best = j;
      }
    }
    parent[i] = best;
    void probe;
  }
  const profiles = [];
  for (let i = 0; i < n; i++) {
    if (depth[i] % 2 !== 0) continue;
    const holes = [];
    for (let j = 0; j < n; j++) if (parent[j] === i && depth[j] === depth[i] + 1) holes.push(j);
    const area = loops[i].area - holes.reduce((s, h) => s + loops[h].area, 0);
    profiles.push({ outer: i, holes, area });
  }
  return { loops, profiles };
}

// Distance from point to a segment list (for picking in sketch editor)
export function distToEnt(e, p) {
  const { segs } = entSegments(e);
  let best = Infinity;
  for (const s of segs) {
    let pts;
    if (s.t === 'C') { best = Math.min(best, Math.abs(Math.hypot(p[0] - s.c[0], p[1] - s.c[1]) - s.r)); continue; }
    pts = s.t === 'L' ? [s.a, s.b] : tessArc(s.a, s.m, s.b, 3);
    for (let i = 0; i < pts.length - 1; i++) best = Math.min(best, distPtSeg(p, pts[i], pts[i + 1]));
  }
  return best;
}
export function distPtSeg(p, a, b) {
  const dx = b[0] - a[0], dy = b[1] - a[1];
  const L2 = dx * dx + dy * dy;
  let t = L2 ? ((p[0] - a[0]) * dx + (p[1] - a[1]) * dy) / L2 : 0;
  t = Math.max(0, Math.min(1, t));
  return Math.hypot(p[0] - a[0] - t * dx, p[1] - a[1] - t * dy);
}

// Snap points of an entity (endpoints, centers, midpoints)
export function snapPoints(e) {
  const out = [];
  switch (e.t) {
    case 'line': out.push(e.a, e.b, [(e.a[0] + e.b[0]) / 2, (e.a[1] + e.b[1]) / 2]); break;
    case 'arc': { out.push(e.a, e.b, e.m); const c = arcCenter(e.a, e.m, e.b); if (c) out.push(c); break; }
    case 'circle': out.push(e.c, [e.c[0] + e.r, e.c[1]], [e.c[0] - e.r, e.c[1]], [e.c[0], e.c[1] + e.r], [e.c[0], e.c[1] - e.r]); break;
    case 'rect': { const [x0, y0] = e.a, [x1, y1] = e.b; out.push([x0, y0], [x1, y0], [x1, y1], [x0, y1], [(x0 + x1) / 2, (y0 + y1) / 2]); break; }
    case 'poly': out.push(e.c, ...polyVerts(e)); break;
    case 'slot': out.push(e.a, e.b); break;
  }
  return out;
}
