#include "Sketch2D.h"
#include <QMultiHash>
#include <algorithm>
#include <cmath>

namespace sk2 {
double dist(const P2& a, const P2& b) { return std::hypot(a.x() - b.x(), a.y() - b.y()); }
static bool same(const P2& a, const P2& b) { return std::fabs(a.x() - b.x()) < 1e-4 && std::fabs(a.y() - b.y()) < 1e-4; }

static gp_Pnt p3(const QJsonValue& v) { QJsonArray a = v.toArray(); return gp_Pnt(a.at(0).toDouble(), a.at(1).toDouble(), a.at(2).toDouble()); }
static gp_Dir d3(const QJsonValue& v, const gp_Dir& def) {
  gp_Vec d(p3(v).XYZ());
  return d.Magnitude() > 1e-12 ? gp_Dir(d) : def;
}
static double r6(double v) { v = std::round(v * 1e6) / 1e6; return v == 0 ? 0 : v; }

Plane planeOf(const QJsonObject& pl) {
  Plane P;
  P.o = p3(pl.value("o"));
  P.n = d3(pl.value("n"), gp_Dir(0, 0, 1));
  P.x = d3(pl.value("x"), gp_Dir(1, 0, 0));
  P.y = P.n.Crossed(P.x);
  return P;
}
QJsonObject planeJson(const gp_Pnt& o, const gp_Dir& x, const gp_Dir& n) {
  return {{"o", QJsonArray{r6(o.X()), r6(o.Y()), r6(o.Z())}}, {"x", QJsonArray{r6(x.X()), r6(x.Y()), r6(x.Z())}}, {"n", QJsonArray{r6(n.X()), r6(n.Y()), r6(n.Z())}}};
}
QJsonObject standardPlane(const QString& name, double off) {
  if (name == "XZ") return planeJson(gp_Pnt(0, off, 0), gp_Dir(1, 0, 0), gp_Dir(0, -1, 0));
  if (name == "YZ") return planeJson(gp_Pnt(off, 0, 0), gp_Dir(0, 1, 0), gp_Dir(1, 0, 0));
  return planeJson(gp_Pnt(0, 0, off), gp_Dir(1, 0, 0), gp_Dir(0, 0, 1));
}
QJsonObject facePlane(const gp_Pnt& c, const gp_Dir& n) {
  gp_Dir x = std::fabs(n.Z()) > 0.9 ? gp_Dir(1, 0, 0) : gp_Dir(0, 0, 1).Crossed(n);
  const double d = gp_Vec(c.XYZ()).Dot(gp_Vec(n));
  // keep x in the plane when the face is a little tilted
  gp_Vec xv = gp_Vec(x) - gp_Vec(n) * gp_Vec(x).Dot(gp_Vec(n));
  return planeJson(gp_Pnt(n.XYZ() * d), gp_Dir(xv), n);
}

P2 pt(const QJsonValue& v) { QJsonArray a = v.toArray(); return P2(a.at(0).toDouble(), a.at(1).toDouble()); }
QJsonArray js(const P2& p) { return QJsonArray{r6(p.x()), r6(p.y())}; }

bool arcCenter(const P2& a, const P2& m, const P2& b, P2& c) {
  const double d = 2 * (a.x() * (m.y() - b.y()) + m.x() * (b.y() - a.y()) + b.x() * (a.y() - m.y()));
  if (std::fabs(d) < 1e-12) return false;
  const double A = a.x() * a.x() + a.y() * a.y(), M = m.x() * m.x() + m.y() * m.y(), B = b.x() * b.x() + b.y() * b.y();
  c = P2((A * (m.y() - b.y()) + M * (b.y() - a.y()) + B * (a.y() - m.y())) / d, (A * (b.x() - m.x()) + M * (a.x() - b.x()) + B * (m.x() - a.x())) / d);
  return true;
}

QVector<P2> tessArc(const P2& a, const P2& m, const P2& b, double step) {
  P2 c;
  if (!arcCenter(a, m, b, c)) return {a, b};
  const double r = dist(a, c), a0 = std::atan2(a.y() - c.y(), a.x() - c.x());
  auto norm = [](double x) { x = std::fmod(x, 2 * M_PI); return x < 0 ? x + 2 * M_PI : x; };
  const double sw = norm(std::atan2(b.y() - c.y(), b.x() - c.x()) - a0), mid = norm(std::atan2(m.y() - c.y(), m.x() - c.x()) - a0);
  const double sweep = mid < sw ? sw : sw - 2 * M_PI;
  const int n = std::max(2, int(std::ceil(std::fabs(sweep) * 180 / M_PI / step)));
  QVector<P2> out;
  for (int i = 0; i <= n; i++) { double t = a0 + sweep * i / n; out << P2(c.x() + r * std::cos(t), c.y() + r * std::sin(t)); }
  out.first() = a;
  out.last() = b;
  return out;
}

QVector<P2> polyVerts(const QJsonObject& e) {
  QVector<P2> out;
  const int n = std::max(3, int(std::lround(e.value("n").toDouble(6))));
  const double rot = e.value("rot").toDouble() * M_PI / 180, r = e.value("r").toDouble();
  const P2 c = pt(e.value("c"));
  for (int i = 0; i < n; i++) { double t = rot + 2 * M_PI * i / n; out << P2(c.x() + r * std::cos(t), c.y() + r * std::sin(t)); }
  return out;
}

static QVector<Seg> ring(const QVector<P2>& p) {
  QVector<Seg> s;
  for (int i = 0; i < p.size(); i++) s << Seg{'L', p[i], {}, p[(i + 1) % p.size()]};
  return s;
}

QVector<Seg> segments(const QJsonObject& e, bool* closed) {
  const QString t = e.value("t").toString();
  if (closed) *closed = t != "line" && t != "arc";
  if (t == "line") return {Seg{'L', pt(e.value("a")), {}, pt(e.value("b"))}};
  if (t == "arc") return {Seg{'A', pt(e.value("a")), pt(e.value("m")), pt(e.value("b"))}};
  if (t == "circle") return {Seg{'C', pt(e.value("c")), {}, {}, e.value("r").toDouble()}};
  if (t == "rect") {
    const P2 a = pt(e.value("a")), b = pt(e.value("b"));
    return ring({a, P2(b.x(), a.y()), b, P2(a.x(), b.y())});
  }
  if (t == "poly") return ring(polyVerts(e));
  if (t == "slot") {
    const P2 a = pt(e.value("a")), b = pt(e.value("b"));
    const double L = std::max(1e-9, dist(a, b)), r = e.value("w").toDouble() / 2;
    const P2 u = (b - a) / L, n(-u.y(), u.x());
    return {Seg{'L', a - n * r, {}, b - n * r}, Seg{'A', b - n * r, b + u * r, b + n * r}, Seg{'L', b + n * r, {}, a + n * r}, Seg{'A', a + n * r, a - u * r, a - n * r}};
  }
  return {};
}

QVector<P2> segPoints(const Seg& s, double step) {
  if (s.t == 'L') return {s.a, s.b};
  if (s.t == 'A') return tessArc(s.a, s.m, s.b, step);
  QVector<P2> out;
  const int n = std::max(16, int(360 / step));
  for (int i = 0; i <= n; i++) { double t = 2 * M_PI * i / n; out << P2(s.a.x() + s.r * std::cos(t), s.a.y() + s.r * std::sin(t)); }
  return out;
}

double polyArea(const QVector<P2>& p) {
  double a = 0;
  for (int i = 0; i < p.size(); i++) { const P2 &q = p[i], &r = p[(i + 1) % p.size()]; a += q.x() * r.y() - r.x() * q.y(); }
  return a / 2;
}
bool pointIn(const P2& p, const QVector<P2>& poly) {
  bool in = false;
  for (int i = 0, j = poly.size() - 1; i < poly.size(); j = i++)
    if ((poly[i].y() > p.y()) != (poly[j].y() > p.y()) && p.x() < (poly[j].x() - poly[i].x()) * (p.y() - poly[i].y()) / (poly[j].y() - poly[i].y()) + poly[i].x()) in = !in;
  return in;
}

Region buildProfiles(const QJsonArray& ents) {
  Region R;
  struct Open { Seg s; int ei; bool used = false; };
  QVector<Open> open;
  for (int ei = 0; ei < ents.size(); ei++) {
    const QJsonObject e = ents[ei].toObject();
    if (e.value("cons").toBool()) continue;  // construction lines are only guides
    bool closed = false;
    const auto segs = segments(e, &closed);
    if (segs.isEmpty()) continue;
    if (closed) {
      if (segs[0].t == 'C' && !(segs[0].r > 1e-6)) continue;
      R.loops.push_back(Loop{segs, {ei}, {}, 0});
    } else for (const auto& s : segs) if (!(s.t == 'L' && same(s.a, s.b))) open.push_back({s, ei});
  }
  for (int i = 0; i < open.size(); i++) {
    if (open[i].used) continue;
    open[i].used = true;
    Loop L{{open[i].s}, {open[i].ei}, {}, 0};
    const P2 start = open[i].s.a;
    P2 end = open[i].s.b;
    bool closed = false;
    for (int guard = 0; guard <= open.size(); guard++) {
      if (same(end, start)) { closed = true; break; }
      int j = -1;
      for (int k = 0; k < open.size(); k++) if (!open[k].used && (same(open[k].s.a, end) || same(open[k].s.b, end))) { j = k; break; }
      if (j < 0) break;
      open[j].used = true;
      Seg s = open[j].s;
      if (!same(s.a, end)) std::swap(s.a, s.b);
      s.a = end;
      L.segs << s;
      L.ents << open[j].ei;
      end = s.b;
    }
    if (closed && (L.segs.size() >= 2 || L.segs[0].t == 'A')) { L.segs.last().b = start; R.loops.push_back(L); }
  }
  for (auto& L : R.loops) {
    for (const auto& s : L.segs) { auto p = segPoints(s); p.removeLast(); L.poly += p; }
    L.area = std::fabs(polyArea(L.poly));
  }
  R.loops.erase(std::remove_if(R.loops.begin(), R.loops.end(), [](const Loop& l) { return l.area < 1e-9; }), R.loops.end());
  const int n = R.loops.size();
  QVector<int> parent(n, -1), depth(n, 0);
  for (int i = 0; i < n; i++) for (int j = 0; j < n; j++) {
    if (i == j || R.loops[j].area <= R.loops[i].area) continue;
    int in = 0, tests = 0;
    const auto& P = R.loops[i].poly;
    for (int k = 0; k < P.size(); k += std::max(1, int(P.size() / 5))) { tests++; if (pointIn(P[k], R.loops[j].poly)) in++; }
    if (in * 2 > tests) { depth[i]++; if (parent[i] < 0 || R.loops[j].area < R.loops[parent[i]].area) parent[i] = j; }
  }
  for (int odd = 0; odd < 2; odd++) for (int i = 0; i < n; i++) {  // inner ones last, so numbers in saved files stay valid
    if (depth[i] % 2 != odd) continue;
    Profile p;
    p.outer = i;
    p.inner = odd;
    p.area = R.loops[i].area;
    for (int j = 0; j < n; j++) if (parent[j] == i && depth[j] == depth[i] + 1) { p.holes << j; p.area -= R.loops[j].area; }
    R.profiles.push_back(p);
  }
  return R;
}

int profileAt(const Region& r, const P2& p) {
  int best = -1;
  for (int i = 0; i < r.profiles.size(); i++) {
    const auto& q = r.profiles[i];
    if (!pointIn(p, r.loops[q.outer].poly)) continue;
    bool hole = false;
    for (int h : q.holes) hole = hole || pointIn(p, r.loops[h].poly);
    if (!hole && (best < 0 || r.loops[q.outer].area < r.loops[r.profiles[best].outer].area)) best = i;
  }
  return best;
}

double distTo(const QJsonObject& e, const P2& p) {
  double best = 1e300;
  for (const auto& s : segments(e)) {
    if (s.t == 'C') { best = std::min(best, std::fabs(dist(p, s.a) - s.r)); continue; }
    const auto q = segPoints(s, 3);
    for (int i = 0; i + 1 < q.size(); i++) {
      const P2 d = q[i + 1] - q[i];
      const double L2 = d.x() * d.x() + d.y() * d.y();
      double t = L2 > 0 ? ((p.x() - q[i].x()) * d.x() + (p.y() - q[i].y()) * d.y()) / L2 : 0;
      t = std::max(0.0, std::min(1.0, t));
      best = std::min(best, dist(p, q[i] + d * t));
    }
  }
  return best;
}

QVector<P2> snapPoints(const QJsonObject& e) {
  const QString t = e.value("t").toString();
  const P2 a = pt(e.value("a")), b = pt(e.value("b")), c = pt(e.value("c"));
  if (t == "line") return {a, b, (a + b) / 2};
  if (t == "arc") { QVector<P2> o{a, b, pt(e.value("m"))}; P2 q; if (arcCenter(a, o[2], b, q)) o << q; return o; }
  if (t == "circle") { double r = e.value("r").toDouble(); return {c, c + P2(r, 0), c - P2(r, 0), c + P2(0, r), c - P2(0, r)}; }
  if (t == "rect") return {a, P2(b.x(), a.y()), b, P2(a.x(), b.y()), (a + b) / 2, P2((a.x() + b.x()) / 2, a.y()), P2((a.x() + b.x()) / 2, b.y()), P2(a.x(), (a.y() + b.y()) / 2), P2(b.x(), (a.y() + b.y()) / 2)};
  if (t == "poly") { auto v = polyVerts(e); v << c; return v; }
  if (t == "slot") return {a, b, (a + b) / 2};
  return {};
}
}  // namespace sk2
