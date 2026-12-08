// Simulation panels: stress test (FEA) and wind tunnel (GPU lattice-Boltzmann).
import { A, bodyName, on, emit } from './app.js';
import { V, THREE, pickBody, geoOf, faceMesh, clearGroup, marker, arrow, setBodyColors, styleBodies, fatLines } from './view.js';
import { h, panel, num, sel, seg, check, actions, note, fmt, toast, $, showMenu } from './dom.js';
import { arrowHandle, addHandles, clearHandles } from './handles.js';
import { T, cancelTool } from './tools.js';
import { WindTunnel } from '../aero.js';
import { subdivide } from '../subdiv.js';

export const MATERIALS = [
  ['pla', 'PLA (printed)', 3000, 0.36, 40, 1240],
  ['petg', 'PETG (printed)', 1900, 0.38, 35, 1270],
  ['abs', 'ABS (printed)', 1900, 0.35, 30, 1050],
  ['asa', 'ASA (printed)', 2000, 0.35, 33, 1070],
  ['tpu', 'TPU (flexible, rough)', 25, 0.45, 10, 1210],
  ['pa', 'Nylon (printed)', 2000, 0.39, 45, 1130],
  ['pc', 'Polycarbonate (printed)', 2200, 0.37, 50, 1200],
  ['al', 'Aluminum 6061-T6', 68900, 0.33, 276, 2700],
  ['steel', 'Steel (mild)', 205000, 0.29, 370, 7870],
  ['ss', 'Stainless 304', 193000, 0.29, 215, 8000],
  ['ti', 'Titanium Ti-6Al-4V', 113800, 0.34, 880, 4430],
  ['custom', 'Custom', 3000, 0.35, 40, 1200],
];
const QUALITY = { draft: 5000, normal: 15000, fine: 40000 };

const srgb = (r, g, b) => new THREE.Color().setRGB(r, g, b, THREE.SRGBColorSpace);
// green (strong / low stress) -> yellow -> red (weak / high stress)
const STRESS_STOPS = [[0, srgb(0.19, 0.64, 0.42)], [0.5, srgb(0.96, 0.8, 0.16)], [1, srgb(0.9, 0.22, 0.24)]];
const PRESS_STOPS = [[0, srgb(0.16, 0.36, 0.95)], [0.3, srgb(0.2, 0.75, 0.95)], [0.6, srgb(0.3, 0.75, 0.35)], [0.8, srgb(0.96, 0.8, 0.16)], [1, srgb(0.9, 0.22, 0.24)]];
function ramp(stops, t, out) {
  t = Math.max(0, Math.min(1, t));
  for (let i = 1; i < stops.length; i++) {
    if (t <= stops[i][0]) {
      const [t0, c0] = stops[i - 1], [t1, c1] = stops[i];
      const k = (t - t0) / (t1 - t0 || 1);
      out[0] = c0.r + (c1.r - c0.r) * k; out[1] = c0.g + (c1.g - c0.g) * k; out[2] = c0.b + (c1.b - c0.b) * k;
      return out;
    }
  }
  const c = stops[stops.length - 1][1];
  out[0] = c.r; out[1] = c.g; out[2] = c.b;
  return out;
}
const cssGrad = (stops) => 'linear-gradient(90deg,' + stops.map(([t, c]) => '#' + c.getHexString(THREE.SRGBColorSpace) + ' ' + t * 100 + '%').join(',') + ')';
function legend(html) { const l = $('#legend'); if (!html) { l.style.display = 'none'; l.innerHTML = ''; return; } l.innerHTML = html; l.style.display = 'block'; }

// ======================= STRESS TEST =======================
let feaWorker = null;
export function stressTool() {
  const solid = A.bodies.filter((b) => !b.hole);
  const id = [...A.sel].find((x) => solid.some((b) => b.id === x)) || (solid.length === 1 ? solid[0].id : null);
  if (!id) { toast(solid.length ? 'Select the part to test first.' : 'Make a part first.', true); return; }
  const m0 = MATERIALS[0];
  const st = { body: id, serial: A.bodyById.get(id).serial, mat: m0[0], E: m0[2], nu: m0[3], strength: m0[4], rho: m0[5], fixed: [], loads: [], target: 'fixed', gravity: false, quality: 'normal', running: false, result: null, scale: 'relative', bend: 'off', progress: 0, stage: '' };
  const tool = { kind: 'stress', st, hint: 'Click a face to hold it still or push on it. Drag the round knob on a load arrow to change the force.' };
  V.ghostOthers = true;
  styleBodies();
  const g = () => geoOf(st.body);
  const drawBC = () => {
    clearGroup(V.hl);
    const geo = g();
    if (!geo) return;
    const diag = Math.hypot(...[0, 1, 2].map((k) => A.bodyById.get(st.body).bbox[1][k] - A.bodyById.get(st.body).bbox[0][k]));
    const op = st.result ? 0.16 : 1;
    for (const fi of st.fixed) { const m = faceMesh(st.body, fi, 0x2f80ed, 0.6 * op); if (m) V.hl.add(m); }
    clearHandles('stress');
    const k = diag * 0.15 / 50;
    const hs = [];
    st.loads.forEach((L, li) => {
      for (const fi of L.faces) {
        const m = faceMesh(st.body, fi, 0xf28c28, 0.55 * op); if (m) V.hl.add(m);
        const f = geo.faces[fi];
        const d = loadDir(L, f.n);
        const cone = diag * 0.035;
        V.hl.add(arrow([f.c[0] - d[0] * cone, f.c[1] - d[1] * cone, f.c[2] - d[2] * cone], d, cone, 0xe5484d));
        if (L.faces[0] !== fi) continue;
        const a = arrowHandle({
          origin: f.c, dir: d.map((v) => -v), len: Math.max(0.1, Number(L.force) || 0) * k, color: 0xe5484d, min: 0.1 * k, snap: k, headShape: 'sphere',
          label: (len) => 'Load ' + (li + 1) + ': ' + fmt(len / k, 0) + ' N',
          onMove: (len) => { L.force = Math.round(len / k); if (st.result) { st.result = null; applyColors(); } },
          onEnd: () => { render(); drawBC(); },
        });
        a.tag = 'stress';
        hs.push(a);
      }
    });
    if (hs.length) addHandles(hs);
    if (st.result && st.showMax !== false) V.hl.add(marker(st.result.maxAt, 0xe5484d, Math.max(0.5, diag * 0.012)));
    V.dirty = true;
  };
  const loadDir = (L, n) => {
    const m = { push: [-n[0], -n[1], -n[2]], pull: n, '-Z': [0, 0, -1], '+Z': [0, 0, 1], '-X': [-1, 0, 0], '+X': [1, 0, 0], '-Y': [0, -1, 0], '+Y': [0, 1, 0] }[L.dir] || [0, 0, -1];
    const l = Math.hypot(...m) || 1;
    return m.map((v) => v / l);
  };
  const applyColors = () => {
    const r = st.result;
    if (!r) { setBodyColors(st.body, null); legend(null); return; }
    const n = r.vVM.length;
    const cols = new Float32Array(n * 3);
    const top = st.scale === 'relative' ? r.maxVM : st.strength;
    const c = [0, 0, 0];
    for (let i = 0; i < n; i++) { ramp(STRESS_STOPS, r.vVM[i] / (top || 1), c); cols[3 * i] = c[0]; cols[3 * i + 1] = c[1]; cols[3 * i + 2] = c[2]; }
    const bb = A.bodyById.get(st.body).bbox;
    const diag = Math.hypot(bb[1][0] - bb[0][0], bb[1][1] - bb[0][1], bb[1][2] - bb[0][2]);
    const k = st.bend === 'off' ? 0 : st.bend === 'true' ? 1 : (r.maxU > 0 ? diag * 0.06 / r.maxU : 0);
    setBodyColors(st.body, cols, r.vU, k, st.dmesh);
    legend('<b>Stress (von Mises)</b><div class="bar" style="background:' + cssGrad(STRESS_STOPS) + '"></div><div class="ends"><span>0 MPa, strong</span><span>' + fmt(top, 1) + ' MPa, ' + (st.scale === 'relative' ? 'weakest' : 'breaks') + '</span></div>');
  };
  const run = () => {
    const geo = g();
    if (!geo) return;
    if (!st.fixed.length) { toast('Click a face and choose Hold still, so the part is held somewhere.', true); return; }
    const tris = (fi) => { const f = geo.faces[fi]; const out = new Float32Array(f.count * 3); for (let t = 0; t < f.count; t++) { const i = geo.triangles[f.start + t]; out[3 * t] = geo.vertices[3 * i]; out[3 * t + 1] = geo.vertices[3 * i + 1]; out[3 * t + 2] = geo.vertices[3 * i + 2]; } return out; };
    const bcs = [];
    for (const fi of st.fixed) bcs.push({ kind: 'fixed', tris: tris(fi) });
    for (const L of st.loads) {
      if (!L.faces.length || !(Number(L.force) !== 0)) continue;
      // split the force over the load's faces by area
      const area = L.faces.reduce((s, fi) => s + geo.faces[fi].area, 0) || 1;
      for (const fi of L.faces) { const d = loadDir(L, geo.faces[fi].n); const F = Number(L.force) * geo.faces[fi].area / area; bcs.push({ kind: 'load', tris: tris(fi), vec: d.map((v) => v * F) }); }
    }
    if (!bcs.some((b) => b.kind === 'load') && !st.gravity) { toast('Add a load: click a face and choose Push, Pull or Press down (or turn on gravity).', true); return; }
    if (feaWorker) feaWorker.terminate();
    feaWorker = new Worker(new URL('fea.js', new URL('.', location.href)));
    st.running = true; st.progress = 0; st.stage = 'Starting'; st.result = null;
    applyColors();
    render();
    const t0 = performance.now();
    feaWorker.onmessage = (ev) => {
      const m = ev.data;
      if (m.type === 'progress') { st.progress = m.frac; st.stage = m.stage; const bar = document.querySelector('#stressprog i'); if (bar) bar.style.width = (m.frac * 100).toFixed(1) + '%'; const lab = document.querySelector('#stresslab'); if (lab) lab.textContent = m.stage + '... ' + Math.round((performance.now() - t0) / 1000) + ' s'; return; }
      st.running = false;
      feaWorker.terminate(); feaWorker = null;
      if (m.type === 'error') { toast(m.message, true); render(); return; }
      st.result = m.result;
      for (const w of m.result.warnings) toast(w);
      applyColors(); drawBC(); render();
    };
    const vol = A.bodyById.get(st.body).volume || 1;
    const hEst = Math.cbrt(vol / QUALITY[st.quality]);
    st.dmesh = subdivide(geo.vertices, geo.geom.attributes.normal.array, geo.triangles, Math.max(hEst * 1.2, 0.05), 300000);
    feaWorker.postMessage({ V: geo.vertices, T: geo.triangles, bcs, E: st.E, nu: st.nu, rho: st.rho, gravity: st.gravity, target: QUALITY[st.quality], VD: st.dmesh.V });
  };
  const render = () => {
    const r = st.result;
    const mass = (A.bodyById.get(st.body).volume || 0) * st.rho * 1e-6;
    const sf = r ? st.strength / (r.maxVM || 1e-9) : 0;
    const verdict = !r ? '' : sf < 1 ? 'Likely to break' : sf < 2 ? 'Marginal: add material or reduce the load' : 'Should hold';
    const verdictColor = !r ? '' : sf < 1 ? 'var(--bad)' : sf < 2 ? 'var(--warn)' : 'var(--good)';
    const dirOpts = [['push', 'Push into face'], ['pull', 'Pull away from face'], ['-Z', 'Down (-Z)'], ['+Z', 'Up (+Z)'], ['-X', '-X'], ['+X', '+X'], ['-Y', '-Y'], ['+Y', '+Y']];
    panel('stress', 'Stress test',
      note('Part: ' + bodyName(st.body) + '. Click any face of it to hold it still or put a load on it.'),
      h('div', { class: 'load' }, h('div', { class: 'lh' }, h('span', { style: { color: '#2f80ed' } }, 'Held still: ' + st.fixed.length + ' face' + (st.fixed.length === 1 ? '' : 's')),
        st.fixed.length ? h('button', { class: 'btn', type: 'button', style: { flex: 'none', minHeight: '26px', padding: '2px 10px' }, onclick: () => { st.fixed = []; st.result = null; applyColors(); render(); drawBC(); } }, 'Clear') : null)),
      ...st.loads.map((L, i) => h('div', { class: 'load' },
        h('div', { class: 'lh' }, h('span', { style: { color: '#e5484d' } }, 'Load ' + (i + 1) + ': ' + fmt(Number(L.force) || 0, 0) + ' N'), h('button', { class: 'ib', type: 'button', title: 'Remove this load', onclick: () => { st.loads.splice(i, 1); st.result = null; applyColors(); render(); drawBC(); }, html: '&times;' })),
        num('Force', L.force, (v) => { L.force = typeof v === 'number' ? v : Number(A.params[v]) || 0; drawBC(); }, 'N'),
        sel('Direction', dirOpts, L.dir, (v) => { L.dir = v; drawBC(); }))),
      st.loads.length ? note('Drag the round knob on a red arrow to change its force. 10 N is about the weight of 1 kg.') : null,
      check('Include the part\'s own weight (gravity)', st.gravity, (v) => { st.gravity = v; }),
      sel('Material', MATERIALS.map((m) => [m[0], m[1]]), st.mat, (v) => { const m = MATERIALS.find((x) => x[0] === v); Object.assign(st, { mat: v, E: m[2], nu: m[3], strength: m[4], rho: m[5] }); render(); if (st.result) applyColors(); }),
      st.mat === 'custom' ? num('Stiffness (E)', st.E, (v) => { st.E = Number(v) || st.E; }, 'MPa') : null,
      st.mat === 'custom' ? num('Strength', st.strength, (v) => { st.strength = Number(v) || st.strength; }, 'MPa') : null,
      st.mat === 'custom' ? num('Density', st.rho, (v) => { st.rho = Number(v) || st.rho; }, 'kg/m³') : null,
      seg('Detail', [['draft', 'Fast'], ['normal', 'Normal'], ['fine', 'Fine']], st.quality, (v) => { st.quality = v; }),
      st.running
        ? h('div', {}, h('div', { class: 'prog', id: 'stressprog' }, h('i', { style: { width: (st.progress * 100) + '%' } })), h('div', { class: 'note', id: 'stresslab', text: st.stage + '...' }), h('button', { class: 'btn', type: 'button', onclick: () => { if (feaWorker) feaWorker.terminate(); feaWorker = null; st.running = false; render(); } }, 'Stop'))
        : h('div', { class: 'acts' }, h('button', { class: 'btn', type: 'button', onclick: () => cancelTool() }, 'Close'), h('button', { class: 'btn pri', type: 'button', onclick: run }, r ? 'Run again' : 'Run stress test')),
      r ? h('div', {},
        h('div', { class: 'hr' }),
        h('div', { class: 'big', style: { color: verdictColor }, text: 'Safety factor ' + fmt(sf, 2) }),
        h('div', { class: 'note', style: { color: verdictColor, marginTop: 0 }, text: verdict }),
        h('div', { class: 'stats' },
          h('div', { text: 'Peak stress' }), h('div', { text: fmt(r.maxVM, 2) + ' MPa' }),
          h('div', { text: 'Material strength' }), h('div', { text: fmt(st.strength, 0) + ' MPa' }),
          h('div', { text: 'Most bending' }), h('div', { text: fmt(r.maxU, 4) + ' mm' }),
          h('div', { text: 'Part weight' }), h('div', { text: fmt(mass, 1) + ' g' }),
          h('div', { text: 'Mesh' }), h('div', { text: r.elements.toLocaleString() + ' bricks, ' + fmt(r.h, 2) + ' mm' }),
          h('div', { text: 'Solve time' }), h('div', { text: fmt(r.ms / 1000, 1) + ' s' })),
        seg('Colors', [['relative', 'Red = highest stress'], ['strength', 'Red = breaking point']], st.scale, (v) => { st.scale = v; applyColors(); }),
        seg('Show bending', [['off', 'Off'], ['true', 'True size'], ['big', 'Exaggerated']], st.bend, (v) => { st.bend = v; applyColors(); }),
        note('The red dot marks the weakest spot. Printed parts are weaker across layer lines, so leave extra margin. Sharp inside corners show high stress; rounding them helps.')) : null);
  };
  tool.click = (ev) => {
    if (st.running) return;
    const hit = pickBody(ev, { only: [st.body] });
    if (!hit || hit.face < 0) return;
    const fi = hit.face;
    const clear = () => { const k = st.fixed.indexOf(fi); if (k >= 0) st.fixed.splice(k, 1); st.loads = st.loads.filter((L) => !L.faces.includes(fi)); };
    const done = () => { st.result = null; applyColors(); drawBC(); render(); };
    const isFixed = st.fixed.includes(fi), li = st.loads.findIndex((L) => L.faces.includes(fi));
    const items = [
      { label: 'Hold still here (fixed)', fn: () => { clear(); st.fixed.push(fi); done(); } },
      { label: 'Push on this face', fn: () => { clear(); st.loads.push({ faces: [fi], force: 50, dir: 'push' }); done(); } },
      { label: 'Pull on this face', fn: () => { clear(); st.loads.push({ faces: [fi], force: 50, dir: 'pull' }); done(); } },
      { label: 'Press down here (-Z)', fn: () => { clear(); st.loads.push({ faces: [fi], force: 50, dir: '-Z' }); done(); } },
    ];
    if (st.loads.length && li < 0) items.push({ label: 'Add to Load ' + st.loads.length, fn: () => { clear(); st.loads[st.loads.length - 1].faces.push(fi); done(); } });
    if (isFixed || li >= 0) items.push('-', { label: isFixed ? 'Stop holding this face' : 'Remove this load', fn: () => { clear(); done(); } });
    showMenu(ev.clientX, ev.clientY, items);
  };
  tool.hover = (ev) => {
    clearGroup(V.overlay);
    const hit = pickBody(ev, { only: [st.body] });
    if (hit && hit.face >= 0) { const m = faceMesh(st.body, hit.face, 0xf28c28, 0.3); if (m) V.overlay.add(m); }
    V.dirty = true;
  };
  tool.onRebuilt = () => {
    const b = A.bodyById.get(st.body);
    if (!b) { cancelTool(); return; }
    if (b.serial !== st.serial) { st.serial = b.serial; st.fixed = []; st.loads = []; st.result = null; applyColors(); render(); drawBC(); toast('The part changed, so pick the faces again.'); }
  };
  tool.cleanup = () => { clearHandles('stress'); if (feaWorker) { feaWorker.terminate(); feaWorker = null; } setBodyColors(st.body, null); legend(null); clearGroup(V.hl); V.ghostOthers = false; styleBodies(); };
  cancelTool(true);
  T.active = tool;
  emit('tool');
  render(); drawBC();
}

// ======================= WIND TUNNEL =======================
let tunnel = null;
export function aeroTool() {
  const solid = A.bodies.filter((b) => !b.hole && !(A.doc.look[b.id] && A.doc.look[b.id].hidden));
  let ids = [...A.sel].filter((x) => solid.some((b) => b.id === x));
  if (!ids.length) ids = solid.map((b) => b.id);
  if (!ids.length) { toast('Make a part first.', true); return; }
  const st = { ids, ground: true, wind: '+X', speed: 10, quality: 'normal', running: false, flow: true, surface: true, slice: 'off', info: null, forces: null, frame: 0, stepsPerFrame: 8, error: null };
  const tool = { kind: 'aero', st, hint: 'Air flows along the arrow. Colors on the part: red = air pushing hard, blue = suction.' };
  let particles = null, sliceMesh = null, arrowObj = null;
  const P = { n: 1300, trail: 10, pos: null, hist: null, age: null };

  const mergedMesh = () => {
    let nv = 0, nt = 0;
    const gs = ids.map((id) => geoOf(id)).filter(Boolean);
    for (const g of gs) { nv += g.vertices.length; nt += g.triangles.length; }
    const Vv = new Float32Array(nv), Tt = new Uint32Array(nt);
    let ov = 0, ot = 0;
    for (const g of gs) { Vv.set(g.vertices, ov); for (let i = 0; i < g.triangles.length; i++) Tt[ot + i] = g.triangles[i] + ov / 3; ov += g.vertices.length; ot += g.triangles.length; }
    return { Vv, Tt };
  };
  const setup = () => {
    try {
      if (!tunnel) tunnel = new WindTunnel();
      const { Vv, Tt } = mergedMesh();
      let zmin = Infinity;
      for (let i = 2; i < Vv.length; i += 3) zmin = Math.min(zmin, Vv[i]);
      const onPlate = Math.abs(zmin) < 0.6 && st.ground && (st.wind[1] !== 'Z');
      let V2 = Vv, T2 = Tt;
      if (onPlate) {
        // the ground acts like a mirror: add the part's reflection below the plate
        const n = Vv.length / 3;
        V2 = new Float32Array(Vv.length * 2); V2.set(Vv);
        for (let i = 0; i < n; i++) { V2[3 * (n + i)] = Vv[3 * i]; V2[3 * (n + i) + 1] = Vv[3 * i + 1]; V2[3 * (n + i) + 2] = 2 * zmin - Vv[3 * i + 2]; }
        T2 = new Uint32Array(Tt.length * 2); T2.set(Tt);
        for (let i = 0; i < Tt.length; i += 3) { T2[Tt.length + i] = Tt[i] + n; T2[Tt.length + i + 1] = Tt[i + 2] + n; T2[Tt.length + i + 2] = Tt[i + 1] + n; }
      }
      st.info = tunnel.setup(V2, T2, { wind: st.wind, quality: st.quality, speed: st.speed, mirrorZ: onPlate ? zmin : null });
      st.ground0 = onPlate ? zmin : null;
      st.error = null;
      resetParticles();
      st.forces = null;
      drawArrow();
    } catch (e) { st.error = e.message; st.running = false; }
  };
  const drawArrow = () => {
    if (arrowObj) V.overlay.remove(arrowObj);
    const t = tunnel;
    const N = t.N;
    let zc = N[2] / 2;
    if (isFinite(t.zCut)) zc = t.zCut + (N[2] - t.zCut) * 0.3;
    const from = t.toWorld([1.5, N[1] / 2, zc]);
    arrowObj = arrow(from, t.ex, N[0] * t.dx * 0.09, 0x2f80ed);
    V.overlay.add(arrowObj);
  };
  const resetParticles = () => {
    const t = tunnel;
    P.pos = new Float32Array(P.n * 3); P.hist = new Float32Array(P.n * P.trail * 3); P.age = new Float32Array(P.n);
    // seed region: body cross-section bounds in lattice
    let y0 = Infinity, y1 = -Infinity, z0 = Infinity, z1 = -Infinity;
    for (let z = 0; z < t.N[2]; z++) for (let y = 0; y < t.N[1]; y++) for (let x = 0; x < t.N[0]; x++) if (t.occ[x + t.N[0] * (y + t.N[1] * z)] && z + 0.5 > t.zCut) { y0 = Math.min(y0, y); y1 = Math.max(y1, y); z0 = Math.min(z0, z); z1 = Math.max(z1, z); }
    const my = (y1 - y0) * 0.35 + 2, mz = (z1 - z0) * 0.35 + 2;
    P.box = [Math.max(1, y0 - my), Math.min(t.N[1] - 1, y1 + 1 + my), Math.max(isFinite(t.zCut) ? t.zCut + 0.3 : 1, z0 - mz), Math.min(t.N[2] - 1, z1 + 1 + mz)];
    for (let i = 0; i < P.n; i++) spawn(i, Math.random() * t.N[0] * 0.9);
    if (particles) { V.overlay.remove(particles); particles.geometry.dispose(); }
    const geo = new THREE.BufferGeometry();
    geo.setAttribute('position', new THREE.BufferAttribute(new Float32Array(P.n * (P.trail - 1) * 6), 3));
    geo.setAttribute('color', new THREE.BufferAttribute(new Float32Array(P.n * (P.trail - 1) * 6), 3));
    particles = new THREE.LineSegments(geo, new THREE.LineBasicMaterial({ vertexColors: true, transparent: true, opacity: 0.85, depthWrite: false }));
    particles.frustumCulled = false;
    particles.renderOrder = 4;
    V.overlay.add(particles);
  };
  const spawn = (i, x) => {
    const b = P.box;
    const p = [x != null ? x : 0.5 + Math.random() * 1.5, b[0] + Math.random() * (b[1] - b[0]), b[2] + Math.random() * (b[3] - b[2])];
    P.pos.set(p, 3 * i);
    for (let k = 0; k < P.trail; k++) P.hist.set(p, (i * P.trail + k) * 3);
    P.age[i] = 0;
  };
  const sample = [0, 0, 0, 0];
  const advect = () => {
    const t = tunnel;
    if (!t || !t.macro) return;
    const kv = t.N[0] / (200 * t.u0);
    const pos = particles.geometry.attributes.position.array, col = particles.geometry.attributes.color.array;
    const c = [0, 0, 0];
    for (let i = 0; i < P.n; i++) {
      const p = [P.pos[3 * i], P.pos[3 * i + 1], P.pos[3 * i + 2]];
      t.sample(p, sample);
      p[0] += sample[1] * kv; p[1] += sample[2] * kv; p[2] += sample[3] * kv;
      P.age[i]++;
      const xi = Math.floor(p[0]), yi = Math.floor(p[1]), zi = Math.floor(p[2]);
      if (p[0] >= t.N[0] - 1 || p[0] < 0 || p[1] < 0 || p[2] < 0 || p[2] < t.zCut || p[1] >= t.N[1] || p[2] >= t.N[2] || t.isSolid(xi, yi, zi) || P.age[i] > 420 || (Math.abs(sample[1]) + Math.abs(sample[2]) + Math.abs(sample[3]) < 1e-5 && P.age[i] > 60)) { spawn(i); continue; }
      P.pos.set(p, 3 * i);
      // shift trail
      const base = i * P.trail * 3;
      P.hist.copyWithin(base, base + 3, base + P.trail * 3);
      P.hist.set(p, base + (P.trail - 1) * 3);
      const sp = Math.hypot(sample[1], sample[2], sample[3]) / t.u0;
      ramp(PRESS_STOPS, Math.min(1, sp / 1.6), c);
      for (let k = 0; k < P.trail - 1; k++) {
        const o = (i * (P.trail - 1) + k) * 6;
        const a = t.toWorld([P.hist[base + 3 * k], P.hist[base + 3 * k + 1], P.hist[base + 3 * k + 2]]);
        const bq = t.toWorld([P.hist[base + 3 * k + 3], P.hist[base + 3 * k + 4], P.hist[base + 3 * k + 5]]);
        pos[o] = a[0]; pos[o + 1] = a[1]; pos[o + 2] = a[2]; pos[o + 3] = bq[0]; pos[o + 4] = bq[1]; pos[o + 5] = bq[2];
        const fade = (k + 1) / P.trail;
        for (let q = 0; q < 2; q++) { col[o + 3 * q] = c[0] * fade + (1 - fade) * 0.85; col[o + 3 * q + 1] = c[1] * fade + (1 - fade) * 0.88; col[o + 3 * q + 2] = c[2] * fade + (1 - fade) * 0.92; }
      }
    }
    particles.geometry.attributes.position.needsUpdate = true;
    particles.geometry.attributes.color.needsUpdate = true;
    particles.visible = st.flow;
  };
  const dmesh = new Map();
  const colorSurface = () => {
    const t = tunnel;
    const c = [0, 0, 0];
    for (const id of ids) {
      const g = geoOf(id);
      if (!g) continue;
      if (!st.surface) { setBodyColors(id, null); continue; }
      let dm = dmesh.get(id);
      if (!dm || dm.dx !== t.dx) { dm = subdivide(g.vertices, g.geom.attributes.normal.array, g.triangles, t.dx * 1.1, 250000); dm.dx = t.dx; dmesh.set(id, dm); }
      const n = dm.V.length / 3;
      const cols = new Float32Array(n * 3);
      const N = dm.N, VV = dm.V;
      for (let i = 0; i < n; i++) {
        const w = [VV[3 * i] + N[3 * i] * t.dx * 0.7, VV[3 * i + 1] + N[3 * i + 1] * t.dx * 0.7, VV[3 * i + 2] + N[3 * i + 2] * t.dx * 0.7];
        const rho = t.sampleRho(t.toLattice(w));
        const cp = rho == null ? 0 : t.cp(rho);
        ramp(PRESS_STOPS, (cp + 1.2) / 2.2, c);
        cols[3 * i] = c[0]; cols[3 * i + 1] = c[1]; cols[3 * i + 2] = c[2];
      }
      setBodyColors(id, cols, null, 0, dm);
    }
  };
  const drawSlice = () => {
    const t = tunnel;
    if (sliceMesh) { V.overlay.remove(sliceMesh); sliceMesh.geometry.dispose(); sliceMesh.material.map.dispose(); sliceMesh = null; }
    if (st.slice === 'off') return;
    const N = t.N;
    const vert = st.slice === 'vertical';
    const zs = vert && isFinite(t.zCut) ? Math.max(0, Math.round(t.zCut)) : 0;
    const W = N[0], H = vert ? N[2] - zs : N[1];
    const data = new Uint8Array(W * H * 4);
    const c = [0, 0, 0];
    const fix = vert ? Math.floor(N[1] / 2) : Math.floor((P.box[2] + P.box[3]) / 2);
    for (let j = 0; j < H; j++) for (let i = 0; i < W; i++) {
      const x = i, y = vert ? fix : j, z = vert ? j + zs : fix;
      const o = (j * W + i) * 4;
      if (t.isSolid(x, y, z)) { data[o] = 60; data[o + 1] = 64; data[o + 2] = 70; data[o + 3] = 255; continue; }
      const p = t._idx(x, y, z);
      const sp = Math.hypot(t.macro[p + 1], t.macro[p + 2], t.macro[p + 3]) / t.u0;
      ramp(PRESS_STOPS, Math.min(1, sp / 1.6), c);
      const s = new THREE.Color(c[0], c[1], c[2]);
      data[o] = Math.round(Math.pow(s.r, 1 / 2.2) * 255); data[o + 1] = Math.round(Math.pow(s.g, 1 / 2.2) * 255); data[o + 2] = Math.round(Math.pow(s.b, 1 / 2.2) * 255); data[o + 3] = 175;
    }
    const tex = new THREE.DataTexture(data, W, H, THREE.RGBAFormat);
    tex.needsUpdate = true; tex.magFilter = THREE.LinearFilter; tex.colorSpace = THREE.SRGBColorSpace;
    const geo = new THREE.BufferGeometry();
    const c0 = vert ? [0, fix + 0.5, zs] : [0, 0, fix + 0.5];
    const ax = [N[0], 0, 0], ay = vert ? [0, 0, N[2] - zs] : [0, N[1], 0];
    const corners = [c0, [c0[0] + ax[0], c0[1] + ax[1], c0[2] + ax[2]], [c0[0] + ax[0] + ay[0], c0[1] + ax[1] + ay[1], c0[2] + ax[2] + ay[2]], [c0[0] + ay[0], c0[1] + ay[1], c0[2] + ay[2]]].map((q) => t.toWorld(q));
    geo.setAttribute('position', new THREE.Float32BufferAttribute(corners.flat(), 3));
    geo.setAttribute('uv', new THREE.Float32BufferAttribute([0, 0, 1, 0, 1, 1, 0, 1], 2));
    geo.setIndex([0, 1, 2, 0, 2, 3]);
    sliceMesh = new THREE.Mesh(geo, new THREE.MeshBasicMaterial({ map: tex, transparent: true, side: THREE.DoubleSide, depthWrite: false }));
    sliceMesh.renderOrder = 2;
    V.overlay.add(sliceMesh);
  };
  const frame = () => {
    if (!st.running || !tunnel) return;
    const t0 = performance.now();
    try { tunnel.step(st.stepsPerFrame); } catch (e) { st.running = false; st.error = e.message; render(); return; }
    st.frame++;
    if (st.frame % 6 === 0) {
      const a = tunnel.analyze();
      const dt = performance.now() - t0;
      st.stepsPerFrame = Math.max(2, Math.min(60, Math.round(st.stepsPerFrame * (dt < 22 ? 1.15 : dt > 40 ? 0.8 : 1))));
      if (a.bad) {
        tunnel.re = Math.max(80, tunnel.re * 0.5);
        toast('The airflow got unstable, so the simulation restarted with smoother air.');
        setup(); render(); return;
      }
      st.forces = tunnel.forces();
      colorSurface();
      if (st.frame % 30 === 0) drawSlice();
      updateStats();
    }
    advect();
    V.dirty = true;
  };
  const updateStats = () => {
    const box = document.getElementById('aerostats');
    if (!box || !st.forces) return;
    const f = st.forces;
    const lift = f.lift;
    box.innerHTML = '';
    const ok = f.settled;
    const v = (x, d = 3) => (ok ? fmt(x, d) : '-');
    box.append(
      h('div', { class: 'big', text: ok ? fmt(Math.abs(f.drag), 3) + ' N drag' : 'Measuring...' }),
      h('div', { class: 'note', style: { marginTop: 0 }, text: ok ? 'Steady average (keeps refining while it runs)' : 'Letting the air settle: ' + Math.round(f.progress * 100) + '%' }),
      h('div', { class: 'prog' }, h('i', { style: { width: (f.progress * 100) + '%' } })),
      h('div', { class: 'stats' },
        h('div', { text: !ok || lift >= 0 ? 'Lift (up)' : 'Downforce' }), h('div', { text: ok ? fmt(Math.abs(lift), 3) + ' N' : '-' }),
        h('div', { text: 'Side force' }), h('div', { text: ok ? fmt(f.side, 3) + ' N' : '-' }),
        h('div', { text: 'Drag coefficient (Cd)' }), h('div', { text: v(f.cd) }),
        h('div', { text: 'Lift coefficient (Cl)' }), h('div', { text: v(f.cl) }),
        h('div', { text: 'Frontal area' }), h('div', { text: fmt(f.areaMM2 / 100, 2) + ' cm\u00b2' }),
        h('div', { text: 'Grid' }), h('div', { text: st.info.N.join(' x ') + ' (' + fmt(tunnel.dx, 2) + ' mm)' }),
        h('div', { text: 'Steps' }), h('div', { text: tunnel.steps.toLocaleString() })));
  };
  const render = () => {
    panel('wind', 'Wind tunnel',
      note('Testing: ' + ids.map(bodyName).join(', ')),
      sel('Wind blows toward', [['+X', '+X'], ['-X', '-X'], ['+Y', '+Y'], ['-Y', '-Y'], ['-Z', 'Down (-Z)'], ['+Z', 'Up (+Z)']], st.wind, (v) => { st.wind = v; setup(); render(); }),
      num('Wind speed', st.speed, (v) => { st.speed = Number(v) || 10; if (tunnel) tunnel.speed = st.speed; updateStats(); }, 'm/s'),
      seg('Detail', [['draft', 'Fast'], ['normal', 'Normal'], ['fine', 'Fine']], st.quality, (v) => { st.quality = v; setup(); render(); }),
      check('Part sits on the ground (air flows over the plate, not under it)', st.ground, (v) => { st.ground = v; setup(); render(); }),
      h('div', { class: 'acts' },
        h('button', { class: 'btn', type: 'button', onclick: () => { setup(); render(); } }, 'Restart'),
        h('button', { class: 'btn pri', type: 'button', onclick: () => { st.running = !st.running; render(); } }, st.running ? 'Pause' : 'Run')),
      st.error ? note(st.error, true) : null,
      check('Flow lines', st.flow, (v) => { st.flow = v; if (particles) particles.visible = v; V.dirty = true; }),
      check('Pressure colors on the part', st.surface, (v) => { st.surface = v; colorSurface(); legendAero(); }),
      seg('Speed slice', [['off', 'Off'], ['vertical', 'Side'], ['horizontal', 'Top']], st.slice, (v) => { st.slice = v; drawSlice(); }),
      h('div', { id: 'aerostats' }, note('Press Run. Forces settle after the air has flowed past the part a couple of times.')),
      note('These are estimates from a coarse virtual wind tunnel: good for comparing shapes and finding draggy spots; expect about 20 to 30 percent error on the numbers.'),
      h('div', { class: 'acts' }, h('button', { class: 'btn', type: 'button', onclick: () => cancelTool() }, 'Close')));
    updateStats();
  };
  const legendAero = () => legend(st.surface ? '<b>Air pressure on the part</b><div class="bar" style="background:' + cssGrad(PRESS_STOPS) + '"></div><div class="ends"><span>suction</span><span>pushing hard</span></div><div class="note" style="margin:4px 0 0">Flow lines: blue slow, red fast</div>' : null);
  tool.cleanup = () => {
    st.running = false;
    V.onFrame = V.onFrame.filter((f) => f !== frame);
    for (const id of ids) setBodyColors(id, null);
    legend(null);
    V.anim = 0;
  };
  tool.onRebuilt = () => { if (ids.some((id) => !A.bodyById.has(id))) cancelTool(); };
  cancelTool(true);
  T.active = tool;
  emit('tool');
  setup();
  V.onFrame.push(frame);
  V.anim = 1;
  st.running = !st.error;
  render();
  legendAero();
}
on('loaded', () => { if (T.active && (T.active.kind === 'stress' || T.active.kind === 'aero')) cancelTool(); });
export { fatLines };
