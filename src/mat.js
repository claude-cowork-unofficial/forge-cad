// Small 4x4 matrix helpers. Matrices are 16-element column-major arrays (three.js layout).
const D2R = Math.PI / 180;

export function identity() { return [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]; }

// Rotation from Euler XYZ (degrees), matching three.js Euler order 'XYZ' (R = Rx*Ry*Rz)
export function eulerMat(rx, ry, rz) {
  const a = rx * D2R, b = ry * D2R, c = rz * D2R;
  const ca = Math.cos(a), sa = Math.sin(a), cb = Math.cos(b), sb = Math.sin(b), cc = Math.cos(c), sc = Math.sin(c);
  // row-major R
  const r00 = cb * cc, r01 = -cb * sc, r02 = sb;
  const r10 = ca * sc + sa * sb * cc, r11 = ca * cc - sa * sb * sc, r12 = -sa * cb;
  const r20 = sa * sc - ca * sb * cc, r21 = sa * cc + ca * sb * sc, r22 = ca * cb;
  return [r00, r10, r20, 0, r01, r11, r21, 0, r02, r12, r22, 0, 0, 0, 0, 1];
}

export function compose(pos, rotDeg) {
  const m = eulerMat(rotDeg[0] || 0, rotDeg[1] || 0, rotDeg[2] || 0);
  m[12] = pos[0] || 0; m[13] = pos[1] || 0; m[14] = pos[2] || 0;
  return m;
}

export function mul(a, b) {
  const o = new Array(16).fill(0);
  for (let c = 0; c < 4; c++) for (let r = 0; r < 4; r++) {
    let s = 0;
    for (let k = 0; k < 4; k++) s += a[k * 4 + r] * b[c * 4 + k];
    o[c * 4 + r] = s;
  }
  return o;
}

export function applyPt(m, p) {
  return [
    m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12],
    m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13],
    m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14],
  ];
}
export function applyDir(m, p) {
  return [m[0] * p[0] + m[4] * p[1] + m[8] * p[2], m[1] * p[0] + m[5] * p[1] + m[9] * p[2], m[2] * p[0] + m[6] * p[1] + m[10] * p[2]];
}

export function isIdentity(m) {
  const I = identity();
  return m.every((v, i) => Math.abs(v - I[i]) < 1e-12);
}

// Extract Euler XYZ (deg) from rotation part (inverse of eulerMat)
export function matEuler(m) {
  const r02 = m[8], r12 = m[9], r22 = m[10], r01 = m[4], r00 = m[0], r21 = m[6], r11 = m[5];
  const b = Math.asin(Math.max(-1, Math.min(1, r02)));
  let a, c;
  if (Math.abs(r02) < 0.9999999) { a = Math.atan2(-r12, r22); c = Math.atan2(-r01, r00); }
  else { a = Math.atan2(r21, r11); c = 0; }
  return [a / D2R, b / D2R, c / D2R];
}
