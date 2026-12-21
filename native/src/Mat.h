// 4x4 matrices as 16-element column-major arrays (same layout as the web version / three.js).
#pragma once
#include <array>
#include <cmath>
#include <QJsonArray>
#include <gp_Trsf.hxx>

using M4 = std::array<double, 16>;

inline M4 m4Identity() { return {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}; }

// Euler XYZ in degrees, three.js order 'XYZ' (R = Rx * Ry * Rz)
inline M4 eulerMat(double rx, double ry, double rz) {
  const double D = M_PI / 180.0;
  double a = rx * D, b = ry * D, c = rz * D;
  double ca = std::cos(a), sa = std::sin(a), cb = std::cos(b), sb = std::sin(b), cc = std::cos(c), sc = std::sin(c);
  double r00 = cb * cc, r01 = -cb * sc, r02 = sb;
  double r10 = ca * sc + sa * sb * cc, r11 = ca * cc - sa * sb * sc, r12 = -sa * cb;
  double r20 = sa * sc - ca * sb * cc, r21 = sa * cc + ca * sb * sc, r22 = ca * cb;
  return {r00, r10, r20, 0, r01, r11, r21, 0, r02, r12, r22, 0, 0, 0, 0, 1};
}

inline M4 compose(const double pos[3], const double rot[3]) {
  M4 m = eulerMat(rot[0], rot[1], rot[2]);
  m[12] = pos[0]; m[13] = pos[1]; m[14] = pos[2];
  return m;
}

inline M4 m4Mul(const M4& a, const M4& b) {
  M4 o{};
  for (int c = 0; c < 4; c++)
    for (int r = 0; r < 4; r++) {
      double s = 0;
      for (int k = 0; k < 4; k++) s += a[k * 4 + r] * b[c * 4 + k];
      o[c * 4 + r] = s;
    }
  return o;
}

inline void matEuler(const M4& m, double out[3]) {
  const double D = M_PI / 180.0;
  double r02 = m[8], r12 = m[9], r22 = m[10], r01 = m[4], r00 = m[0], r21 = m[6], r11 = m[5];
  double b = std::asin(std::max(-1.0, std::min(1.0, r02))), a, c;
  if (std::fabs(r02) < 0.9999999) { a = std::atan2(-r12, r22); c = std::atan2(-r01, r00); }
  else { a = std::atan2(r21, r11); c = 0; }
  out[0] = a / D; out[1] = b / D; out[2] = c / D;
}

inline gp_Trsf toTrsf(const M4& m) {
  gp_Trsf t;
  t.SetValues(m[0], m[4], m[8], m[12], m[1], m[5], m[9], m[13], m[2], m[6], m[10], m[14]);
  return t;
}

inline M4 fromTrsf(const gp_Trsf& t) {
  M4 m = m4Identity();
  for (int r = 0; r < 3; r++)
    for (int c = 0; c < 4; c++) m[c * 4 + r] = t.Value(r + 1, c + 1);
  return m;
}

inline M4 m4FromJson(const QJsonArray& a) {
  M4 m = m4Identity();
  if (a.size() == 16)
    for (int i = 0; i < 16; i++) m[i] = a[i].toDouble();
  return m;
}
inline QJsonArray m4ToJson(const M4& m) {
  QJsonArray a;
  for (double v : m) a.append(std::fabs(v) < 1e-12 ? 0.0 : v);
  return a;
}
