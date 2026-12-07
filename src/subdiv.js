// Conforming refinement of a triangle mesh so no edge is longer than maxLen.
// Used to show smooth stress / pressure colors on parts whose flat faces have very few triangles.
export function subdivide(V, N, T, maxLen, maxTris = 400000) {
  let verts = Array.from(V), norms = Array.from(N), tris = Array.from(T);
  const L2 = maxLen * maxLen;
  for (let pass = 0; pass < 12; pass++) {
    const key = (a, b) => (a < b ? a * 4194304 + b : b * 4194304 + a);
    const marked = new Map();
    const len2 = (a, b) => { const dx = verts[3 * a] - verts[3 * b], dy = verts[3 * a + 1] - verts[3 * b + 1], dz = verts[3 * a + 2] - verts[3 * b + 2]; return dx * dx + dy * dy + dz * dz; };
    for (let t = 0; t < tris.length; t += 3) {
      for (let e = 0; e < 3; e++) {
        const a = tris[t + e], b = tris[t + (e + 1) % 3];
        if (len2(a, b) > L2) { const k = key(a, b); if (!marked.has(k)) marked.set(k, -1); }
      }
    }
    if (!marked.size || tris.length / 3 > maxTris) break;
    const mid = (a, b) => {
      const k = key(a, b);
      let m = marked.get(k);
      if (m === undefined) return -1;
      if (m >= 0) return m;
      m = verts.length / 3;
      verts.push((verts[3 * a] + verts[3 * b]) / 2, (verts[3 * a + 1] + verts[3 * b + 1]) / 2, (verts[3 * a + 2] + verts[3 * b + 2]) / 2);
      let nx = norms[3 * a] + norms[3 * b], ny = norms[3 * a + 1] + norms[3 * b + 1], nz = norms[3 * a + 2] + norms[3 * b + 2];
      const l = Math.hypot(nx, ny, nz) || 1;
      norms.push(nx / l, ny / l, nz / l);
      marked.set(k, m);
      return m;
    };
    const out = [];
    for (let t = 0; t < tris.length; t += 3) {
      const a = tris[t], b = tris[t + 1], c = tris[t + 2];
      const ab = mid(a, b), bc = mid(b, c), ca = mid(c, a);
      const n = (ab >= 0) + (bc >= 0) + (ca >= 0);
      if (n === 0) out.push(a, b, c);
      else if (n === 3) out.push(a, ab, ca, ab, b, bc, ca, bc, c, ab, bc, ca);
      else if (n === 1) {
        if (ab >= 0) out.push(a, ab, c, ab, b, c);
        else if (bc >= 0) out.push(b, bc, a, bc, c, a);
        else out.push(c, ca, b, ca, a, b);
      } else {
        // two split edges: rotate so the unsplit edge is (c,a) / (a,b) etc.
        if (ab < 0) out.push(c, ca, bc, ca, a, b, ca, b, bc); // bc, ca split
        else if (bc < 0) out.push(a, ab, ca, ab, b, c, ab, c, ca); // ab, ca split
        else out.push(b, bc, ab, bc, c, a, bc, a, ab); // ab, bc split
      }
    }
    tris = out;
  }
  return { V: Float32Array.from(verts), N: Float32Array.from(norms), T: Uint32Array.from(tris) };
}
