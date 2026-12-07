// Voxelize a closed triangle mesh on a regular grid by casting rays along Z.
// Returns Uint8Array occupancy, index = i + nx*(j + ny*k). Cell (i,j,k) centre = min + (idx+0.5)*h.
export function voxelize(V, T, min, h, nx, ny, nz) {
  const occ = new Uint8Array(nx * ny * nz);
  const cols = new Map();
  const jx = h * 0.00061803, jy = h * 0.00041421; // tiny offsets so rays avoid exact edges
  const ntri = T.length / 3;
  for (let t = 0; t < ntri; t++) {
    const a = T[3 * t] * 3, b = T[3 * t + 1] * 3, c = T[3 * t + 2] * 3;
    const ax = V[a], ay = V[a + 1], az = V[a + 2];
    const bx = V[b], by = V[b + 1], bz = V[b + 2];
    const cx = V[c], cy = V[c + 1], cz = V[c + 2];
    const det = (bx - ax) * (cy - ay) - (cx - ax) * (by - ay);
    if (Math.abs(det) < 1e-14) continue;
    const i0 = Math.max(0, Math.ceil((Math.min(ax, bx, cx) - min[0] - jx) / h - 0.5));
    const i1 = Math.min(nx - 1, Math.floor((Math.max(ax, bx, cx) - min[0] - jx) / h - 0.5));
    const j0 = Math.max(0, Math.ceil((Math.min(ay, by, cy) - min[1] - jy) / h - 0.5));
    const j1 = Math.min(ny - 1, Math.floor((Math.max(ay, by, cy) - min[1] - jy) / h - 0.5));
    for (let j = j0; j <= j1; j++) {
      const py = min[1] + (j + 0.5) * h + jy;
      for (let i = i0; i <= i1; i++) {
        const px = min[0] + (i + 0.5) * h + jx;
        const l1 = ((bx - px) * (cy - py) - (cx - px) * (by - py)) / det;
        const l2 = ((cx - px) * (ay - py) - (ax - px) * (cy - py)) / det;
        const l3 = 1 - l1 - l2;
        if (l1 < 0 || l2 < 0 || l3 < 0) continue;
        const z = l1 * az + l2 * bz + l3 * cz;
        const key = i + nx * j;
        let arr = cols.get(key);
        if (!arr) { arr = []; cols.set(key, arr); }
        arr.push(z);
      }
    }
  }
  for (const [key, arr] of cols) {
    if (arr.length < 2) continue;
    arr.sort((p, q) => p - q);
    const i = key % nx, j = (key - i) / nx;
    for (let s = 0; s + 1 < arr.length; s += 2) {
      const k0 = Math.max(0, Math.ceil((arr[s] - min[2]) / h - 0.5));
      const k1 = Math.min(nz - 1, Math.floor((arr[s + 1] - min[2]) / h - 0.5));
      for (let k = k0; k <= k1; k++) occ[i + nx * (j + ny * k)] = 1;
    }
  }
  return occ;
}

export function meshBounds(V) {
  const mn = [Infinity, Infinity, Infinity], mx = [-Infinity, -Infinity, -Infinity];
  for (let i = 0; i < V.length; i += 3) for (let a = 0; a < 3; a++) { const v = V[i + a]; if (v < mn[a]) mn[a] = v; if (v > mx[a]) mx[a] = v; }
  return [mn, mx];
}

export function meshVolume(V, T) {
  let vol = 0;
  for (let t = 0; t < T.length; t += 3) {
    const a = T[t] * 3, b = T[t + 1] * 3, c = T[t + 2] * 3;
    vol += (V[a] * (V[b + 1] * V[c + 2] - V[b + 2] * V[c + 1]) - V[a + 1] * (V[b] * V[c + 2] - V[b + 2] * V[c]) + V[a + 2] * (V[b] * V[c + 1] - V[b + 1] * V[c])) / 6;
  }
  return Math.abs(vol);
}

// distance from point p to triangle (a,b,c); all [x,y,z]
export function distPtTri(p, a, b, c) {
  const ab = [b[0] - a[0], b[1] - a[1], b[2] - a[2]], ac = [c[0] - a[0], c[1] - a[1], c[2] - a[2]], ap = [p[0] - a[0], p[1] - a[1], p[2] - a[2]];
  const d = (u, v) => u[0] * v[0] + u[1] * v[1] + u[2] * v[2];
  const d1 = d(ab, ap), d2 = d(ac, ap);
  let q;
  if (d1 <= 0 && d2 <= 0) q = a;
  else {
    const bp = [p[0] - b[0], p[1] - b[1], p[2] - b[2]];
    const d3 = d(ab, bp), d4 = d(ac, bp);
    if (d3 >= 0 && d4 <= d3) q = b;
    else {
      const vc = d1 * d4 - d3 * d2;
      if (vc <= 0 && d1 >= 0 && d3 <= 0) { const v = d1 / (d1 - d3); q = [a[0] + v * ab[0], a[1] + v * ab[1], a[2] + v * ab[2]]; }
      else {
        const cp = [p[0] - c[0], p[1] - c[1], p[2] - c[2]];
        const d5 = d(ab, cp), d6 = d(ac, cp);
        if (d6 >= 0 && d5 <= d6) q = c;
        else {
          const vb = d5 * d2 - d1 * d6;
          if (vb <= 0 && d2 >= 0 && d6 <= 0) { const w = d2 / (d2 - d6); q = [a[0] + w * ac[0], a[1] + w * ac[1], a[2] + w * ac[2]]; }
          else {
            const va = d3 * d6 - d5 * d4;
            if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) { const w = (d4 - d3) / ((d4 - d3) + (d5 - d6)); q = [b[0] + w * (c[0] - b[0]), b[1] + w * (c[1] - b[1]), b[2] + w * (c[2] - b[2])]; }
            else { const den = 1 / (va + vb + vc); const v = vb * den, w = vc * den; q = [a[0] + ab[0] * v + ac[0] * w, a[1] + ab[1] * v + ac[1] * w, a[2] + ab[2] * v + ac[2] * w]; }
          }
        }
      }
    }
  }
  return Math.hypot(p[0] - q[0], p[1] - q[1], p[2] - q[2]);
}
