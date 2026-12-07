// Linear-static stress solver on a voxel grid of 8-node bricks with incompatible
// (Wilson) bending modes, matrix-free preconditioned conjugate gradients.
// Units: mm, N, MPa.
import { voxelize, meshBounds, meshVolume, distPtTri } from './voxel.js';

function dMat(nu) {
  const lam = nu / ((1 + nu) * (1 - 2 * nu)), mu = 1 / (2 * (1 + nu));
  const D = new Float64Array(36);
  for (let i = 0; i < 3; i++) for (let j = 0; j < 3; j++) D[i * 6 + j] = lam + (i === j ? 2 * mu : 0);
  D[21] = mu; D[28] = mu; D[35] = mu;
  return D;
}
const NODE = [];
for (let c = 0; c < 8; c++) NODE.push([(c & 1) ? 1 : -1, (c & 2) ? 1 : -1, (c & 4) ? 1 : -1]);

function bAt(xi, eta, zeta, hx = 1, hy = 1, hz = 1) {
  // B (6x24) for a brick hx*hy*hz and Ba (6x9) incompatible modes
  const B = new Float64Array(6 * 24), Ba = new Float64Array(6 * 9);
  for (let c = 0; c < 8; c++) {
    const [a, b, g] = NODE[c];
    const dx = 2 * a * (1 + eta * b) * (1 + zeta * g) / 8 / hx;
    const dy = 2 * b * (1 + xi * a) * (1 + zeta * g) / 8 / hy;
    const dz = 2 * g * (1 + xi * a) * (1 + eta * b) / 8 / hz;
    const k = 3 * c;
    B[0 * 24 + k] = dx; B[1 * 24 + k + 1] = dy; B[2 * 24 + k + 2] = dz;
    B[3 * 24 + k] = dy; B[3 * 24 + k + 1] = dx;
    B[4 * 24 + k + 1] = dz; B[4 * 24 + k + 2] = dy;
    B[5 * 24 + k] = dz; B[5 * 24 + k + 2] = dx;
  }
  const g = [[-4 * xi / hx, 0, 0], [0, -4 * eta / hy, 0], [0, 0, -4 * zeta / hz]];
  for (let comp = 0; comp < 3; comp++) for (let m = 0; m < 3; m++) {
    const q = comp * 3 + m, [gx, gy, gz] = g[m];
    if (comp === 0) { Ba[0 * 9 + q] = gx; Ba[3 * 9 + q] = gy; Ba[5 * 9 + q] = gz; }
    if (comp === 1) { Ba[1 * 9 + q] = gy; Ba[3 * 9 + q] = gx; Ba[4 * 9 + q] = gz; }
    if (comp === 2) { Ba[2 * 9 + q] = gz; Ba[4 * 9 + q] = gy; Ba[5 * 9 + q] = gx; }
  }
  return { B, Ba };
}

function invert(A, n) {
  const M = new Float64Array(A), I = new Float64Array(n * n);
  for (let i = 0; i < n; i++) I[i * n + i] = 1;
  for (let c = 0; c < n; c++) {
    let p = c;
    for (let r = c + 1; r < n; r++) if (Math.abs(M[r * n + c]) > Math.abs(M[p * n + c])) p = r;
    for (let k = 0; k < n; k++) { let t = M[c * n + k]; M[c * n + k] = M[p * n + k]; M[p * n + k] = t; t = I[c * n + k]; I[c * n + k] = I[p * n + k]; I[p * n + k] = t; }
    const d = M[c * n + c];
    for (let k = 0; k < n; k++) { M[c * n + k] /= d; I[c * n + k] /= d; }
    for (let r = 0; r < n; r++) if (r !== c) {
      const f = M[r * n + c];
      if (f) for (let k = 0; k < n; k++) { M[r * n + k] -= f * M[c * n + k]; I[r * n + k] -= f * I[c * n + k]; }
    }
  }
  return I;
}

// Unit stiffness (E=1, h=1) with static condensation of the 9 incompatible modes
export function unitStiffness(nu, hx = 1, hy = 1, hz = 1) {
  const D = dMat(nu);
  const Kuu = new Float64Array(576), Kua = new Float64Array(24 * 9), Kaa = new Float64Array(81);
  const gp = 1 / Math.sqrt(3), w = hx * hy * hz / 8; // detJ of the brick mapping
  for (const xi of [-gp, gp]) for (const eta of [-gp, gp]) for (const zeta of [-gp, gp]) {
    const { B, Ba } = bAt(xi, eta, zeta, hx, hy, hz);
    const DB = new Float64Array(6 * 24), DBa = new Float64Array(6 * 9);
    for (let i = 0; i < 6; i++) {
      for (let j = 0; j < 24; j++) { let s = 0; for (let k = 0; k < 6; k++) s += D[i * 6 + k] * B[k * 24 + j]; DB[i * 24 + j] = s; }
      for (let j = 0; j < 9; j++) { let s = 0; for (let k = 0; k < 6; k++) s += D[i * 6 + k] * Ba[k * 9 + j]; DBa[i * 9 + j] = s; }
    }
    for (let i = 0; i < 24; i++) {
      for (let j = 0; j < 24; j++) { let s = 0; for (let k = 0; k < 6; k++) s += B[k * 24 + i] * DB[k * 24 + j]; Kuu[i * 24 + j] += s * w; }
      for (let j = 0; j < 9; j++) { let s = 0; for (let k = 0; k < 6; k++) s += B[k * 24 + i] * DBa[k * 9 + j]; Kua[i * 9 + j] += s * w; }
    }
    for (let i = 0; i < 9; i++) for (let j = 0; j < 9; j++) { let s = 0; for (let k = 0; k < 6; k++) s += Ba[k * 9 + i] * DBa[k * 9 + j]; Kaa[i * 9 + j] += s * w; }
  }
  const Kinv = invert(Kaa, 9);
  const K = new Float64Array(576);
  for (let i = 0; i < 24; i++) for (let j = 0; j < 24; j++) {
    let s = 0;
    for (let a = 0; a < 9; a++) { let t = 0; for (let b = 0; b < 9; b++) t += Kinv[a * 9 + b] * Kua[j * 9 + b]; s += Kua[i * 9 + a] * t; }
    K[i * 24 + j] = Kuu[i * 24 + j] - s;
  }
  // symmetrize
  for (let i = 0; i < 24; i++) for (let j = i + 1; j < 24; j++) { const m = (K[i * 24 + j] + K[j * 24 + i]) / 2; K[i * 24 + j] = m; K[j * 24 + i] = m; }
  // corner strain operators S_c = B_c - Ba_c * Kaa^-1 * Kua^T (6x24 each, 8 corners)
  const S = new Float64Array(8 * 144);
  const KiKt = new Float64Array(9 * 24);
  for (let a = 0; a < 9; a++) for (let j = 0; j < 24; j++) { let t = 0; for (let b = 0; b < 9; b++) t += Kinv[a * 9 + b] * Kua[j * 9 + b]; KiKt[a * 24 + j] = t; }
  for (let c = 0; c < 8; c++) {
    const { B, Ba } = bAt(NODE[c][0], NODE[c][1], NODE[c][2], hx, hy, hz);
    for (let i = 0; i < 6; i++) for (let j = 0; j < 24; j++) {
      let t = 0; for (let a = 0; a < 9; a++) t += Ba[i * 9 + a] * KiKt[a * 24 + j];
      S[c * 144 + i * 24 + j] = B[i * 24 + j] - t;
    }
  }
  K.S = S;
  return K;
}

export function solveStress(inp, onProgress = () => {}, isCancelled = () => false) {
  const t0 = Date.now();
  const { V, T, bcs, E, nu, rho, gravity } = inp;
  const target = inp.target || 25000;
  const warnings = [];
  const [bmin, bmax] = meshBounds(V);
  const size = [bmax[0] - bmin[0], bmax[1] - bmin[1], bmax[2] - bmin[2]];
  const vol = meshVolume(V, T);
  let h0 = Math.cbrt(vol / target);
  h0 = Math.max(h0, Math.cbrt(Math.max(1e-9, size[0] * size[1] * size[2]) / 6e6));
  const nx = Math.max(1, Math.round(size[0] / h0)), ny = Math.max(1, Math.round(size[1] / h0)), nz = Math.max(1, Math.round(size[2] / h0));
  const hs = [size[0] / nx || h0, size[1] / ny || h0, size[2] / nz || h0];
  const h = Math.cbrt(hs[0] * hs[1] * hs[2]);
  const min = bmin.slice();
  onProgress({ stage: 'Building the mesh', frac: 0.02 });
  const Vs = new Float32Array(V.length);
  for (let i = 0; i < V.length; i += 3) { Vs[i] = (V[i] - min[0]) / hs[0]; Vs[i + 1] = (V[i + 1] - min[1]) / hs[1]; Vs[i + 2] = (V[i + 2] - min[2]) / hs[2]; }
  let occ = voxelize(Vs, T, [0, 0, 0], 1, nx, ny, nz);
  const NX = nx + 1, NY = ny + 1, NZ = nz + 1;
  const gid = (i, j, k) => i + NX * (j + NY * k);
  // boundary-condition nodes
  const nodeAdj = new Uint8Array(NX * NY * NZ);
  for (let k = 0; k < nz; k++) for (let j = 0; j < ny; j++) for (let i = 0; i < nx; i++) {
    if (!occ[i + nx * (j + ny * k)]) continue;
    for (let c = 0; c < 8; c++) nodeAdj[gid(i + (c & 1), j + ((c >> 1) & 1), k + ((c >> 2) & 1))]++;
  }
  function nodesNear(tris) {
    const set = new Set();
    const lim = 0.9 * Math.max(hs[0], hs[1], hs[2]);
    for (let t = 0; t < tris.length; t += 9) {
      const a = [tris[t], tris[t + 1], tris[t + 2]], b = [tris[t + 3], tris[t + 4], tris[t + 5]], c = [tris[t + 6], tris[t + 7], tris[t + 8]];
      const lo = [0, 1, 2].map((ax) => Math.max(0, Math.floor((Math.min(a[ax], b[ax], c[ax]) - lim - min[ax]) / hs[ax])));
      const hi = [0, 1, 2].map((ax, q) => Math.min([nx, ny, nz][q], Math.ceil((Math.max(a[ax], b[ax], c[ax]) + lim - min[ax]) / hs[ax])));
      for (let k = lo[2]; k <= hi[2]; k++) for (let j = lo[1]; j <= hi[1]; j++) for (let i = lo[0]; i <= hi[0]; i++) {
        const g = gid(i, j, k);
        if (!nodeAdj[g] || nodeAdj[g] === 8 || set.has(g)) continue;
        if (distPtTri([min[0] + i * hs[0], min[1] + j * hs[1], min[2] + k * hs[2]], a, b, c) <= lim) set.add(g);
      }
    }
    if (!set.size && tris.length) {
      // tiny face: take the nearest surface node to its centre
      let cx = 0, cy = 0, cz = 0, n = 0;
      for (let t = 0; t < tris.length; t += 3) { cx += tris[t]; cy += tris[t + 1]; cz += tris[t + 2]; n++; }
      cx /= n; cy /= n; cz /= n;
      let best = -1, bd = Infinity;
      for (let g = 0; g < nodeAdj.length; g++) {
        if (!nodeAdj[g] || nodeAdj[g] === 8) continue;
        const i = g % NX, j = ((g - i) / NX) % NY, k = Math.floor(g / (NX * NY));
        const d = Math.hypot(min[0] + i * hs[0] - cx, min[1] + j * hs[1] - cy, min[2] + k * hs[2] - cz);
        if (d < bd) { bd = d; best = g; }
      }
      if (best >= 0) set.add(best);
    }
    return set;
  }
  const fixedSet = new Set();
  const loadSets = [];
  for (const bc of bcs) {
    const s = nodesNear(bc.tris);
    if (bc.kind === 'fixed') for (const g of s) fixedSet.add(g);
    else loadSets.push({ nodes: [...s], vec: bc.vec });
  }
  if (!fixedSet.size) throw new Error('Mark at least one face as Fixed so the part is held in place.');
  // keep only voxel islands touching a fixed node
  const comp = new Int32Array(nx * ny * nz).fill(-1);
  let kept = 0, dropped = 0;
  const keepComp = [];
  for (let s = 0; s < occ.length; s++) {
    if (!occ[s] || comp[s] >= 0) continue;
    const id = keepComp.length;
    const stack = [s]; comp[s] = id;
    let touches = false, cnt = 0;
    while (stack.length) {
      const e = stack.pop(); cnt++;
      const i = e % nx, j = ((e - i) / nx) % ny, k = Math.floor(e / (nx * ny));
      if (!touches) for (let c = 0; c < 8; c++) if (fixedSet.has(gid(i + (c & 1), j + ((c >> 1) & 1), k + ((c >> 2) & 1)))) { touches = true; break; }
      const nb = [[i - 1, j, k], [i + 1, j, k], [i, j - 1, k], [i, j + 1, k], [i, j, k - 1], [i, j, k + 1]];
      for (const [a, b, c] of nb) {
        if (a < 0 || b < 0 || c < 0 || a >= nx || b >= ny || c >= nz) continue;
        const q = a + nx * (b + ny * c);
        if (occ[q] && comp[q] < 0) { comp[q] = id; stack.push(q); }
      }
    }
    keepComp.push(touches);
    if (touches) kept += cnt; else dropped += cnt;
  }
  if (dropped) {
    warnings.push('Some of the part is not connected to a fixed face, so it was left out of the test.');
    for (let s = 0; s < occ.length; s++) if (occ[s] && !keepComp[comp[s]]) occ[s] = 0;
  }
  if (!kept) throw new Error('The part could not be meshed. Try a finer quality setting.');
  // number nodes
  const nodeMap = new Int32Array(NX * NY * NZ).fill(-1);
  const elems = [];
  for (let k = 0; k < nz; k++) for (let j = 0; j < ny; j++) for (let i = 0; i < nx; i++) if (occ[i + nx * (j + ny * k)]) elems.push(i, j, k);
  const nel = elems.length / 3;
  let nn = 0;
  const edof = new Int32Array(nel * 24);
  for (let e = 0; e < nel; e++) {
    const i = elems[3 * e], j = elems[3 * e + 1], k = elems[3 * e + 2];
    for (let c = 0; c < 8; c++) {
      const g = gid(i + (c & 1), j + ((c >> 1) & 1), k + ((c >> 2) & 1));
      if (nodeMap[g] < 0) nodeMap[g] = nn++;
      const n = nodeMap[g];
      edof[e * 24 + 3 * c] = 3 * n; edof[e * 24 + 3 * c + 1] = 3 * n + 1; edof[e * 24 + 3 * c + 2] = 3 * n + 2;
    }
  }
  const ndof = nn * 3;
  const Ku = unitStiffness(nu, hs[0], hs[1], hs[2]);
  const scale = E;
  const K = new Float64Array(576);
  for (let i = 0; i < 576; i++) K[i] = Ku[i] * scale;
  const fixed = new Uint8Array(ndof);
  for (const g of fixedSet) { const n = nodeMap[g]; if (n >= 0) { fixed[3 * n] = 1; fixed[3 * n + 1] = 1; fixed[3 * n + 2] = 1; } }
  const f = new Float64Array(ndof);
  for (const L of loadSets) {
    const ns = L.nodes.map((g) => nodeMap[g]).filter((n) => n >= 0);
    if (!ns.length) { warnings.push('A load face had no mesh nodes and was skipped.'); continue; }
    for (const n of ns) for (let a = 0; a < 3; a++) f[3 * n + a] += L.vec[a] / ns.length;
  }
  if (gravity) {
    const fe = (rho || 0) * hs[0] * hs[1] * hs[2] * 1e-9 * 9.81 / 8;
    for (let e = 0; e < nel; e++) for (let c = 0; c < 8; c++) f[edof[e * 24 + 3 * c + 2]] -= fe;
  }
  for (let d = 0; d < ndof; d++) if (fixed[d]) f[d] = 0;
  const diag = new Float64Array(ndof);
  for (let e = 0; e < nel; e++) for (let l = 0; l < 24; l++) diag[edof[e * 24 + l]] += K[l * 25];
  const Minv = new Float64Array(ndof);
  for (let d = 0; d < ndof; d++) Minv[d] = fixed[d] || !diag[d] ? 0 : 1 / diag[d];
  const ue = new Float64Array(24);
  function matvec(x, y) {
    y.fill(0);
    for (let e = 0; e < nel; e++) {
      const b = e * 24;
      for (let l = 0; l < 24; l++) ue[l] = x[edof[b + l]];
      for (let r = 0; r < 24; r++) {
        let s = 0; const ro = r * 24;
        for (let c = 0; c < 24; c++) s += K[ro + c] * ue[c];
        y[edof[b + r]] += s;
      }
    }
    for (let d = 0; d < ndof; d++) if (fixed[d]) y[d] = 0;
  }
  const u = new Float64Array(ndof), r = new Float64Array(f), z = new Float64Array(ndof), p = new Float64Array(ndof), Ap = new Float64Array(ndof);
  let fn = 0; for (let d = 0; d < ndof; d++) fn += f[d] * f[d];
  fn = Math.sqrt(fn);
  if (fn === 0) throw new Error('Add a load (a force on a face, or turn on gravity).');
  for (let d = 0; d < ndof; d++) { z[d] = Minv[d] * r[d]; p[d] = z[d]; }
  let rz = 0; for (let d = 0; d < ndof; d++) rz += r[d] * z[d];
  const tol = inp.tol || 1e-6, maxIt = inp.maxIter || 20000;
  let it = 0, rel = 1;
  const estIt = Math.max(200, 6 * Math.max(nx, ny, nz) * 4);
  for (it = 0; it < maxIt; it++) {
    matvec(p, Ap);
    let pAp = 0; for (let d = 0; d < ndof; d++) pAp += p[d] * Ap[d];
    if (pAp <= 0) break;
    const al = rz / pAp;
    let rr = 0;
    for (let d = 0; d < ndof; d++) { u[d] += al * p[d]; r[d] -= al * Ap[d]; rr += r[d] * r[d]; }
    rel = Math.sqrt(rr) / fn;
    if (rel < tol) break;
    let rz2 = 0;
    for (let d = 0; d < ndof; d++) { z[d] = Minv[d] * r[d]; rz2 += r[d] * z[d]; }
    const be = rz2 / rz; rz = rz2;
    for (let d = 0; d < ndof; d++) p[d] = z[d] + be * p[d];
    if (it % 25 === 0) {
      if (isCancelled()) throw new Error('Cancelled');
      const conv = Math.min(1, Math.log10(Math.max(rel, 1e-12)) / Math.log10(tol));
      onProgress({ stage: 'Solving', frac: 0.05 + 0.9 * Math.max(conv * conv, Math.min(0.9, it / estIt)), it, rel });
    }
  }
  if (rel > 1e-3) warnings.push('The solver did not fully settle; results may be rough. The part may not be held well enough.');
  // stresses at element corners (includes the bending modes), averaged at nodes
  const D = dMat(nu);
  const S = Ku.S;
  const vmN = new Float32Array(nn), cnt = new Float32Array(nn);
  const eps = new Float64Array(6), sig = new Float64Array(6);
  let maxE = 0, maxEv = 0;
  for (let e = 0; e < nel; e++) {
    const b = e * 24;
    for (let l = 0; l < 24; l++) ue[l] = u[edof[b + l]];
    let emax = 0;
    for (let c = 0; c < 8; c++) {
      const So = c * 144;
      for (let i = 0; i < 6; i++) { let s2 = 0; for (let l = 0; l < 24; l++) s2 += S[So + i * 24 + l] * ue[l]; eps[i] = s2; }
      for (let i = 0; i < 6; i++) { let s2 = 0; for (let k = 0; k < 6; k++) s2 += D[i * 6 + k] * eps[k]; sig[i] = s2 * E; }
      const [sx, sy, sz, txy, tyz, tzx] = sig;
      const vm = Math.sqrt(0.5 * ((sx - sy) ** 2 + (sy - sz) ** 2 + (sz - sx) ** 2) + 3 * (txy * txy + tyz * tyz + tzx * tzx));
      const n = edof[b + 3 * c] / 3;
      vmN[n] += vm; cnt[n]++;
      if (vm > emax) emax = vm;
    }
    if (emax > maxEv) { maxEv = emax; maxE = e; }
  }
  let maxVM = 0, maxN = -1;
  for (let n = 0; n < nn; n++) {
    vmN[n] /= cnt[n] || 1;
    if (fixed[3 * n]) continue; // idealised clamps give unrealistic spikes; skip them for the peak
    if (vmN[n] > maxVM) { maxVM = vmN[n]; maxN = n; }
  }
  if (maxN < 0) for (let n = 0; n < nn; n++) if (vmN[n] > maxVM) { maxVM = vmN[n]; maxN = n; }
  const sorted = Float32Array.from(vmN).sort();
  const p995 = sorted[Math.min(nn - 1, Math.floor(nn * 0.995))];
  void maxE;
  // map to the display mesh vertices
  const VD = inp.VD || V;
  const nv = VD.length / 3;
  const vVM = new Float32Array(nv), vU = new Float32Array(nv * 3);
  let maxU = 0;
  for (let n = 0; n < nn; n++) { const m = Math.hypot(u[3 * n], u[3 * n + 1], u[3 * n + 2]); if (m > maxU) maxU = m; }
  for (let v = 0; v < nv; v++) {
    const gx = (VD[3 * v] - min[0]) / hs[0], gy = (VD[3 * v + 1] - min[1]) / hs[1], gz = (VD[3 * v + 2] - min[2]) / hs[2];
    const i0 = Math.max(0, Math.min(nx - 1, Math.floor(gx))), j0 = Math.max(0, Math.min(ny - 1, Math.floor(gy))), k0 = Math.max(0, Math.min(nz - 1, Math.floor(gz)));
    const fx = Math.max(0, Math.min(1, gx - i0)), fy = Math.max(0, Math.min(1, gy - j0)), fz = Math.max(0, Math.min(1, gz - k0));
    let wsum = 0, s = 0, ux = 0, uy = 0, uz = 0;
    for (let c = 0; c < 8; c++) {
      const di = c & 1, dj = (c >> 1) & 1, dk = (c >> 2) & 1;
      const n = nodeMap[gid(i0 + di, j0 + dj, k0 + dk)];
      if (n < 0) continue;
      const w = (di ? fx : 1 - fx) * (dj ? fy : 1 - fy) * (dk ? fz : 1 - fz) + 1e-6;
      wsum += w; s += w * vmN[n]; ux += w * u[3 * n]; uy += w * u[3 * n + 1]; uz += w * u[3 * n + 2];
    }
    if (!wsum) {
      let best = -1, bd = Infinity;
      for (let dk = -2; dk <= 3; dk++) for (let dj = -2; dj <= 3; dj++) for (let di = -2; di <= 3; di++) {
        const i = i0 + di, j = j0 + dj, k = k0 + dk;
        if (i < 0 || j < 0 || k < 0 || i > nx || j > ny || k > nz) continue;
        const n = nodeMap[gid(i, j, k)];
        if (n < 0) continue;
        const d = (i - gx) ** 2 + (j - gy) ** 2 + (k - gz) ** 2;
        if (d < bd) { bd = d; best = n; }
      }
      if (best >= 0) { wsum = 1; s = vmN[best]; ux = u[3 * best]; uy = u[3 * best + 1]; uz = u[3 * best + 2]; }
    }
    if (wsum) { vVM[v] = s / wsum; vU[3 * v] = ux / wsum; vU[3 * v + 1] = uy / wsum; vU[3 * v + 2] = uz / wsum; }
  }
  let maxAt = [0, 0, 0];
  for (let g = 0; g < nodeMap.length; g++) if (nodeMap[g] === maxN) { const i = g % NX, j = ((g - i) / NX) % NY, k = Math.floor(g / (NX * NY)); maxAt = [min[0] + i * hs[0], min[1] + j * hs[1], min[2] + k * hs[2]]; break; }
  return {
    vVM, vU, maxVM, peakVM: p995, maxU,
    maxAt,
    elements: nel, nodes: nn, h, iterations: it, residual: rel, ms: Date.now() - t0, warnings,
  };
}
