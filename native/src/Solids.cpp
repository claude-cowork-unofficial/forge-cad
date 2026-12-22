#include "Solids.h"

#include <QFont>
#include <QFontMetricsF>
#include <QHash>
#include <vector>
#include <QSet>
#include <QPainterPath>
#include <QTransform>

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepAlgoAPI_Common.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeSolid.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepClass3d_SolidClassifier.hxx>
#include <BRepGProp.hxx>
#include <BRepLib.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRepOffsetAPI_MakePipeShell.hxx>
#include <BRepOffsetAPI_ThruSections.hxx>
#include <BRepPrimAPI_MakeCone.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepPrimAPI_MakeRevol.hxx>
#include <BRepTools.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <GC_MakeArcOfCircle.hxx>
#include <GProp_GProps.hxx>
#include <Geom2d_Line.hxx>
#include <Geom_BezierCurve.hxx>
#include <Geom_CylindricalSurface.hxx>
#include <Geom_TrimmedCurve.hxx>
#include <Poly_Triangulation.hxx>
#include <ShapeFix_Face.hxx>
#include <ShapeUpgrade_UnifySameDomain.hxx>
#include <Standard_Failure.hxx>
#include <TColgp_Array1OfPnt.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_ListOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Shell.hxx>
#include <TopoDS_Solid.hxx>
#include <gp_Circ.hxx>
#include <gp_Pln.hxx>

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <unordered_map>

namespace {
[[noreturn]] void fail(const QString& m) { throw std::runtime_error(m.toStdString()); }
double volumeOf(const TopoDS_Shape& s) { GProp_GProps g; BRepGProp::VolumeProperties(s, g); return g.Mass(); }
bool valid(const TopoDS_Shape& s) { try { return !s.IsNull() && BRepCheck_Analyzer(s, Standard_True).IsValid(); } catch (...) { return false; } }

TopoDS_Edge edgeOf(const sk2::Plane& P, const sk2::Seg& s) {
  if (s.t == 'C') return BRepBuilderAPI_MakeEdge(gp_Circ(gp_Ax2(P.at(s.a), P.n, P.x), s.r)).Edge();
  if (s.t == 'A') {
    GC_MakeArcOfCircle arc(P.at(s.a), P.at(s.m), P.at(s.b));
    if (arc.IsDone()) return BRepBuilderAPI_MakeEdge(arc.Value()).Edge();
  }
  return BRepBuilderAPI_MakeEdge(P.at(s.a), P.at(s.b)).Edge();
}
TopoDS_Wire wireOf(const sk2::Plane& P, const QVector<sk2::Seg>& segs) {
  BRepBuilderAPI_MakeWire mk;
  // share the corner vertices so the outline is really closed
  QVector<TopoDS_Edge> ed;
  for (const auto& s : segs) ed << edgeOf(P, s);
  for (const auto& e : ed) { mk.Add(e); if (!mk.IsDone()) fail("The sketch outline could not be closed."); }
  TopoDS_Wire w = mk.Wire();
  if (!BRep_Tool::IsClosed(w)) {}
  return w;
}
TopoDS_Face faceOf(const sk2::Plane& P, const sk2::Region& R, const sk2::Profile& p) {
  const gp_Pln pln(gp_Ax3(P.o, P.n, P.x));
  auto oriented = [&](int li, bool ccw) {
    TopoDS_Wire w = wireOf(P, R.loops[li].segs);
    const bool isCcw = R.loops[li].segs[0].t == 'C' ? true : sk2::polyArea(R.loops[li].poly) > 0;
    if (isCcw != ccw) w.Reverse();
    return w;
  };
  BRepBuilderAPI_MakeFace mk(pln, oriented(p.outer, true), Standard_True);
  for (int h : p.holes) mk.Add(oriented(h, false));
  if (!mk.IsDone()) fail("The sketch outline could not be filled.");
  return mk.Face();
}
TopoDS_Shape asSolid(const TopoDS_Shape& s) {
  TopoDS_Shape out = s;
  if (out.ShapeType() == TopAbs_SHELL) out = BRepBuilderAPI_MakeSolid(TopoDS::Shell(out)).Solid();
  if (out.ShapeType() == TopAbs_SOLID && volumeOf(out) < 0) { TopoDS_Solid q = TopoDS::Solid(out); BRepLib::OrientClosedSolid(q); out = q; }
  return out;
}
TopoDS_Shape cut(const TopoDS_Shape& a, const TopoDS_Shape& b) { BRepAlgoAPI_Cut c(a, b); if (!c.IsDone() || c.HasErrors()) fail("The shapes could not be combined here."); return c.Shape(); }
TopoDS_Shape fuse(const TopoDS_Shape& a, const TopoDS_Shape& b) { BRepAlgoAPI_Fuse c(a, b); if (!c.IsDone() || c.HasErrors()) fail("The shapes could not be combined here."); c.SimplifyResult(); return c.Shape(); }
}  // namespace

QVector<TopoDS_Shape> solids::profileFaces(const sk2::Plane& P, const sk2::Region& R, const QVector<int>& which) {
  if (R.profiles.isEmpty()) fail("The sketch has no closed shape. Close the outline first.");
  QVector<TopoDS_Shape> out;
  for (int i = 0; i < R.profiles.size(); i++)
    if (which.isEmpty() ? !R.profiles[i].inner : which.contains(i)) out << faceOf(P, R, R.profiles[i]);
  if (out.isEmpty()) fail("Pick at least one closed shape of the sketch.");
  return out;
}

TopoDS_Shape solids::extrude(const TopoDS_Shape& face, const gp_Vec& v) { return asSolid(BRepPrimAPI_MakePrism(face, v).Shape()); }

TopoDS_Shape solids::revolve(const TopoDS_Shape& face, const gp_Ax1& ax, double deg) {
  BRepPrimAPI_MakeRevol mk(face, ax, std::fabs(deg) >= 359.999 ? 2 * M_PI : deg * M_PI / 180);
  if (!mk.IsDone()) fail("The shape could not be spun here. The axis must not cross it.");
  TopoDS_Shape s = asSolid(mk.Shape());
  if (!valid(s) || volumeOf(s) < 1e-9) fail("The shape could not be spun here. The axis must not cross it.");
  return s;
}

// ---------------- convex hull ----------------
namespace {
struct Tri { int v[3]; gp_XYZ n; double d; bool dead = false; int adj[3] = {-1, -1, -1}; };  // adj[e]: triangle across v[e]-v[e+1]
QVector<Tri> hullTriangles(const QVector<gp_XYZ>& P, double eps) {
  const int n = P.size();
  int a = 0, b = 0;
  for (int i = 0; i < n; i++) { if (P[i].X() < P[a].X()) a = i; if (P[i].X() > P[b].X()) b = i; }
  if ((P[b] - P[a]).Modulus() < eps) fail("Not enough points to make a hull");
  int c = -1, d = -1;
  double best = 0;
  const gp_XYZ ab = (P[b] - P[a]).Normalized();
  for (int i = 0; i < n; i++) { double q = ab.Crossed(P[i] - P[a]).Modulus(); if (q > best) { best = q; c = i; } }
  if (c < 0 || best < eps) fail("The picked shapes are flat, so no hull is possible.");
  gp_XYZ nn = (P[b] - P[a]).Crossed(P[c] - P[a]).Normalized();
  best = 0;
  for (int i = 0; i < n; i++) { double q = std::fabs(nn.Dot(P[i] - P[a])); if (q > best) { best = q; d = i; } }
  if (d < 0 || best < eps) fail("The picked shapes are flat, so no hull is possible.");
  std::vector<Tri> T;
  auto add = [&](int i, int j, int k) {
    Tri t{{i, j, k}, (P[j] - P[i]).Crossed(P[k] - P[i]), 0};
    const double m = t.n.Modulus();
    t.n = m > 0 ? t.n / m : gp_XYZ(0, 0, 0);
    t.d = t.n.Dot(P[i]);
    T.push_back(t);
    return int(T.size()) - 1;
  };
  if (nn.Dot(P[d] - P[a]) > 0) std::swap(b, c);
  add(a, b, c); add(a, d, b); add(b, d, c); add(c, d, a);
  for (int i = 0; i < 4; i++) for (int e = 0; e < 3; e++) for (int j = 0; j < 4; j++) for (int f = 0; f < 3; f++)
    if (i != j && T[i].v[e] == T[j].v[(f + 1) % 3] && T[i].v[(e + 1) % 3] == T[j].v[f]) T[i].adj[e] = j;
  // Each point removes the patch of triangles it can see and is joined to the patch's outline. The
  // patch grows from neighbor to neighbor, so the skin stays closed even when rounding is unkind.
  std::vector<int> mark(T.size(), -1), patch, stack;
  struct Rim { int from, to, outer; };
  std::vector<Rim> rim;
  size_t alive = 4;
  for (int i = 0; i < n; i++) {
    if (i == a || i == b || i == c || i == d) continue;
    int seed = -1;
    double farthest = eps;
    for (int t = 0; t < int(T.size()); t++) if (!T[t].dead) { const double q = T[t].n.Dot(P[i]) - T[t].d; if (q > farthest) { farthest = q; seed = t; } }
    if (seed < 0) continue;
    bool ok = false;
    double lim = eps;
    for (int attempt = 0; attempt < 6 && !ok; attempt++, lim = std::max(lim * 8, eps)) {
      patch.assign(1, seed);
      stack.assign(1, seed);
      rim.clear();
      const int tag = i * 8 + attempt;
      mark.resize(T.size(), -1);
      mark[seed] = tag;
      while (!stack.empty()) {
        const int t = stack.back();
        stack.pop_back();
        for (int e = 0; e < 3; e++) {
          const int o = T[t].adj[e];
          if (mark[o] == tag) continue;
          if (T[o].n.Dot(P[i]) - T[o].d > lim) { mark[o] = tag; patch.push_back(o); stack.push_back(o); }
        }
      }
      for (int t : patch) for (int e = 0; e < 3; e++) if (mark[T[t].adj[e]] != tag) rim.push_back({T[t].v[e], T[t].v[(e + 1) % 3], T[t].adj[e]});
      // the outline has to be one simple loop
      std::unordered_map<int, int> next;
      for (size_t r = 0; r < rim.size(); r++) next[rim[r].from] = int(r);
      ok = rim.size() >= 3 && next.size() == rim.size();
      if (ok) {
        size_t len = 0;
        int at = 0;
        do { auto it = next.find(rim[at].to); if (it == next.end()) { ok = false; break; } at = it->second; len++; } while (at != 0 && len <= rim.size());
        ok = ok && len == rim.size();
      }
    }
    if (!ok) continue;  // within rounding of the skin already
    for (int t : patch) T[t].dead = true;
    std::unordered_map<int, int> first, last;  // new triangles by the rim point they start and end at
    for (const Rim& r : rim) {
      const int t = add(r.from, r.to, i);
      T[t].adj[0] = r.outer;
      for (int e = 0; e < 3; e++) if (T[r.outer].v[e] == r.to && T[r.outer].v[(e + 1) % 3] == r.from) T[r.outer].adj[e] = t;
      first[r.from] = t;
      last[r.to] = t;
    }
    for (const Rim& r : rim) { const int t = first[r.from]; T[t].adj[1] = first[r.to]; T[t].adj[2] = last[r.from]; }
    alive += rim.size() - patch.size();
    if (T.size() > alive * 2 + 1000) {  // sweep out the removed ones
      std::vector<int> to(T.size(), -1);
      std::vector<Tri> keep;
      keep.reserve(alive);
      for (size_t t = 0; t < T.size(); t++) if (!T[t].dead) { to[t] = int(keep.size()); keep.push_back(T[t]); }
      for (auto& t : keep) for (int& o : t.adj) o = to[o];
      T.swap(keep);
      mark.assign(T.size(), -1);
    }
  }
  QVector<Tri> out;
  for (const auto& t : T) if (!t.dead) out << t;
  return out;
}
// faces given as rings of point indices that share their edges -> closed solid
TopoDS_Shape solidFromRings(const QVector<gp_XYZ>& P, const QVector<QVector<int>>& rings) {
  QHash<int, TopoDS_Vertex> vs;
  QHash<QPair<int, int>, TopoDS_Edge> es;
  auto vert = [&](int i) { if (!vs.contains(i)) vs[i] = BRepBuilderAPI_MakeVertex(gp_Pnt(P[i])).Vertex(); return vs[i]; };
  BRep_Builder bb;
  TopoDS_Shell sh;
  bb.MakeShell(sh);
  for (const auto& r : rings) {
    BRepBuilderAPI_MakeWire w;
    for (int i = 0; i < r.size(); i++) {
      const int u = r[i], v = r[(i + 1) % r.size()];
      const QPair<int, int> k(std::min(u, v), std::max(u, v));
      if (!es.contains(k)) { BRepBuilderAPI_MakeEdge me(vert(k.first), vert(k.second)); if (!me.IsDone()) fail("hull edge"); es[k] = me.Edge(); }
      TopoDS_Edge e = es[k];
      if (u != k.first) e.Reverse();
      w.Add(e);
    }
    if (!w.IsDone()) fail("hull wire");
    gp_XYZ n(0, 0, 0);
    for (int i = 0; i < r.size(); i++) n += P[r[i]].Crossed(P[r[(i + 1) % r.size()]]);
    BRepBuilderAPI_MakeFace mf(gp_Pln(gp_Pnt(P[r[0]]), gp_Dir(n)), w.Wire(), Standard_True);
    if (!mf.IsDone()) fail("hull face");
    bb.Add(sh, mf.Face());
  }
  sh.Closed(Standard_True);
  TopoDS_Solid so = BRepBuilderAPI_MakeSolid(sh).Solid();
  BRepLib::OrientClosedSolid(so);
  return so;
}
}  // namespace

TopoDS_Shape solids::hull(const QVector<TopoDS_Shape>& shapes, const QString& smooth) {
  const double ang = smooth == "coarse" ? 20 : smooth == "fine" ? 7 : 12;
  QVector<gp_XYZ> P;
  QHash<QString, int> seen;
  double scale = 1;
  for (const auto& sh0 : shapes) {
    // mesh a copy: the display and export meshes of the original must stay as they are
    TopoDS_Shape sh = BRepBuilderAPI_Transform(sh0, gp_Trsf(), Standard_True).Shape();
    Bnd_Box bx;
    BRepBndLib::Add(sh, bx);
    double b[6];
    bx.Get(b[0], b[1], b[2], b[3], b[4], b[5]);
    const double diag = std::sqrt((b[3] - b[0]) * (b[3] - b[0]) + (b[4] - b[1]) * (b[4] - b[1]) + (b[5] - b[2]) * (b[5] - b[2]));
    BRepMesh_IncrementalMesh(sh, std::max(0.01, diag * 0.002), Standard_False, ang * M_PI / 180, Standard_False);
    for (TopExp_Explorer ex(sh, TopAbs_FACE); ex.More(); ex.Next()) {
      TopLoc_Location loc;
      auto tri = BRep_Tool::Triangulation(TopoDS::Face(ex.Current()), loc);
      if (tri.IsNull()) continue;
      for (int i = 1; i <= tri->NbNodes(); i++) {
        const gp_XYZ p = tri->Node(i).Transformed(loc.Transformation()).XYZ();
        const QString k = QString::number(p.X(), 'f', 4) + ',' + QString::number(p.Y(), 'f', 4) + ',' + QString::number(p.Z(), 'f', 4);
        if (seen.contains(k)) continue;
        seen.insert(k, P.size());
        P << p;
        scale = std::max({scale, std::fabs(p.X()), std::fabs(p.Y()), std::fabs(p.Z())});
      }
    }
  }
  if (P.size() < 4) fail("Not enough points to make a hull");
  // rounded areas are made of many small flat faces: mark their edges as smooth, so the view does not draw them
  auto smoothEdges = [](const TopoDS_Shape& s) {
    TopTools_IndexedDataMapOfShapeListOfShape m;
    TopExp::MapShapesAndAncestors(s, TopAbs_EDGE, TopAbs_FACE, m);
    BRep_Builder bb;
    for (int i = 1; i <= m.Extent(); i++) {
      if (m(i).Extent() != 2) continue;
      const TopoDS_Face a = TopoDS::Face(m(i).First()), b = TopoDS::Face(m(i).Last());
      BRepAdaptor_Surface sa(a), sb(b);
      if (sa.GetType() != GeomAbs_Plane || sb.GetType() != GeomAbs_Plane) continue;
      gp_Dir na = sa.Plane().Axis().Direction(), nb = sb.Plane().Axis().Direction();
      if (a.Orientation() == TopAbs_REVERSED) na.Reverse();
      if (b.Orientation() == TopAbs_REVERSED) nb.Reverse();
      if (na.Dot(nb) > 0.88) bb.Continuity(TopoDS::Edge(m.FindKey(i)), a, b, GeomAbs_CN);
    }
    return s;
  };
  // Threads and engraved text bring in tens of thousands of points that hardly change the skin.
  // Thin those out: one point per little cell, but always the outermost ones in every direction.
  auto thin = [](const QVector<gp_XYZ>& in, double cell) {
    QVector<gp_XYZ> out;
    QSet<QString> used;
    for (int x = -2; x <= 2; x++) for (int y = -2; y <= 2; y++) for (int z = -2; z <= 2; z++) {
      if (!x && !y && !z) continue;
      const gp_XYZ d(x, y, z);
      int best = 0;
      for (int i = 1; i < in.size(); i++) if (in[i].Dot(d) > in[best].Dot(d) + 1e-9) best = i;
      const QString k = QString::number(best);
      if (!used.contains(k)) { used.insert(k); out << in[best]; }
    }
    QSet<QString> cells;
    auto key = [cell](const gp_XYZ& p) { return QString("%1,%2,%3").arg(qint64(std::floor(p.X() / cell))).arg(qint64(std::floor(p.Y() / cell))).arg(qint64(std::floor(p.Z() / cell))); };
    for (const auto& p : out) cells.insert(key(p));
    for (const auto& p : in) { const QString k = key(p); if (!cells.contains(k)) { cells.insert(k); out << p; } }
    return out;
  };
  const int limit = smooth == "coarse" ? 900 : smooth == "fine" ? 3500 : 1800;
  if (P.size() > limit * 2) {
    gp_XYZ a = P[0], b = P[0];
    for (const auto& p : P) for (int k = 1; k <= 3; k++) { a.SetCoord(k, std::min(a.Coord(k), p.Coord(k))); b.SetCoord(k, std::max(b.Coord(k), p.Coord(k))); }
    double cell = (b - a).Modulus() / 400;
    const QVector<gp_XYZ> all = P;
    while (P.size() > limit) { P = thin(all, cell); cell *= 1.35; }
  }
  const double eps = scale * 2e-7;
  const auto T = hullTriangles(P, eps);
  // join triangles that lie in one plane into a single flat face
  try {
    QVector<QPair<Tri, QVector<int>>> groups;
    for (const auto& t : T) {
      if (t.n.Modulus() < 0.5) continue;
      int g = -1;
      for (int i = 0; i < groups.size(); i++) if (groups[i].first.n.Dot(t.n) > 1 - 1e-9 && std::fabs(groups[i].first.d - t.d) < scale * 1e-6) { g = i; break; }
      if (g < 0) { groups.push_back({t, {}}); g = groups.size() - 1; }
      for (int v : t.v) if (!groups[g].second.contains(v)) groups[g].second << v;
    }
    QVector<QVector<int>> rings;
    for (const auto& g : groups) {
      const gp_XYZ n = g.first.n;
      gp_XYZ u = std::fabs(n.X()) < 0.9 ? gp_XYZ(1, 0, 0) : gp_XYZ(0, 1, 0);
      u = (u - n * u.Dot(n)).Normalized();
      const gp_XYZ v = n.Crossed(u);
      struct Q { int i; double x, y; };
      QVector<Q> q;
      for (int i : g.second) q << Q{i, P[i].Dot(u), P[i].Dot(v)};
      std::sort(q.begin(), q.end(), [](const Q& a, const Q& b) { return a.x < b.x || (a.x == b.x && a.y < b.y); });
      auto cr = [](const Q& o, const Q& a, const Q& b) { return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x); };
      QVector<Q> lo, up;
      const double flat = scale * scale * 1e-10;
      for (const auto& k : q) { while (lo.size() >= 2 && cr(lo[lo.size() - 2], lo.last(), k) <= flat) lo.removeLast(); lo << k; }
      for (int i = q.size() - 1; i >= 0; i--) { while (up.size() >= 2 && cr(up[up.size() - 2], up.last(), q[i]) <= flat) up.removeLast(); up << q[i]; }
      QVector<int> ring;
      for (int i = 0; i + 1 < lo.size(); i++) ring << lo[i].i;
      for (int i = 0; i + 1 < up.size(); i++) ring << up[i].i;
      if (ring.size() >= 3) rings << ring;
    }
    // every edge must be used by exactly two faces
    QHash<QPair<int, int>, int> use;
    for (const auto& r : rings) for (int i = 0; i < r.size(); i++) { int a = r[i], b = r[(i + 1) % r.size()]; use[{std::min(a, b), std::max(a, b)}]++; }
    for (int c : use) if (c != 2) fail("open");
    TopoDS_Shape s = solidFromRings(P, rings);
    if (valid(s) && volumeOf(s) > 0) return smoothEdges(s);
  } catch (const Standard_Failure&) {} catch (const std::exception&) {}
  QVector<QVector<int>> rings;
  for (const auto& t : T) rings << QVector<int>{t.v[0], t.v[1], t.v[2]};
  TopoDS_Shape s;
  try { s = solidFromRings(P, rings); } catch (...) { fail("The hull could not be made. Try another smoothness."); }
  try { ShapeUpgrade_UnifySameDomain u(s); u.Build(); if (valid(u.Shape())) s = u.Shape(); } catch (...) {}
  if (!valid(s) || !(volumeOf(s) > 0)) fail("The hull could not be made. Try another smoothness.");
  return smoothEdges(s);
}

// ---------------- text ----------------
namespace {
// Some fonts have outlines that cross themselves. Redraw those, and leave everything else exactly
// as the font has it.
QPainterPath cleanOutline(const QPainterPath& in) {
  QVector<QPainterPath> sub;
  for (int i = 0; i < in.elementCount(); i++) {
    const auto e = in.elementAt(i);
    if (e.type == QPainterPath::MoveToElement) { sub << QPainterPath(); sub.last().moveTo(e); }
    else if (e.type == QPainterPath::LineToElement) sub.last().lineTo(e);
    else if (e.type == QPainterPath::CurveToElement) { sub.last().cubicTo(e, in.elementAt(i + 1), in.elementAt(i + 2)); i += 2; }
  }
  QVector<QVector<QPointF>> poly;
  for (auto& s : sub) { s.closeSubpath(); const auto q = s.toSubpathPolygons(); poly << (q.isEmpty() ? QVector<QPointF>() : QVector<QPointF>(q[0].begin(), q[0].end())); }
  auto crosses = [](const QVector<QPointF>& a, const QVector<QPointF>& b, bool self) {
    auto side = [](const QPointF& p, const QPointF& q, const QPointF& r) { return (q.x() - p.x()) * (r.y() - p.y()) - (q.y() - p.y()) * (r.x() - p.x()); };
    for (int i = 0; i + 1 < a.size(); i++) for (int j = self ? i + 2 : 0; j + 1 < b.size(); j++) {
      if (self && i == 0 && j + 2 == b.size()) continue;
      if (side(a[i], a[i + 1], b[j]) * side(a[i], a[i + 1], b[j + 1]) < 0 && side(b[j], b[j + 1], a[i]) * side(b[j], b[j + 1], a[i + 1]) < 0) return true;
    }
    return false;
  };
  // separate pieces that overlap are joined later as solids, which keeps their true curves; only an
  // outline that crosses itself has to be redrawn
  QPainterPath out;
  for (int i = 0; i < sub.size(); i++) {
    if (crosses(poly[i], poly[i], true)) { sub[i].setFillRule(Qt::WindingFill); sub[i] = sub[i].simplified(); }
    out.addPath(sub[i]);
  }
  return out;
}
}  // namespace

QVector<TopoDS_Shape> solids::textFaces(const QString& text, const QString& family, bool bold, bool italic, double size, const QString& align, const sk2::Plane& P, double turnDeg) {
  if (text.trimmed().isEmpty()) fail("Type some text first.");
  if (!(size > 0)) fail("The text height must be greater than 0");
  QFont f(family);
  f.setPixelSize(1000);
  f.setBold(bold);
  f.setItalic(italic);
  f.setHintingPreference(QFont::PreferNoHinting);
  f.setStyleStrategy(QFont::StyleStrategy(QFont::PreferOutline | QFont::NoSubpixelAntialias));
  // measured on the outline of an H, so "height" is the height of capital letters
  QPainterPath cap;
  cap.addText(0, 0, f, "H");
  const double k = size / std::max(1.0, cap.boundingRect().height());
  QFontMetricsF fm(f);
  QPainterPath path;
  const QStringList lines = text.split('\n');
  double widest = 0;
  QVector<double> w;
  for (const auto& l : lines) { w << fm.horizontalAdvance(l); widest = std::max(widest, w.last()); }
  for (int i = 0; i < lines.size(); i++) {
    const double x = align == "left" ? 0 : align == "right" ? widest - w[i] : (widest - w[i]) / 2;
    // letter by letter would lose the spacing, so split the line's outline afterwards
    path.addText(x, i * fm.lineSpacing(), f, lines[i]);
  }
  path = cleanOutline(path);
  const QRectF bb = path.boundingRect();
  if (bb.isEmpty()) fail("This font has no shapes for that text.");
  QTransform t;
  t.rotate(turnDeg);
  t.scale(k, -k);
  t.translate(-bb.center().x(), -bb.center().y());
  path = t.map(path);

  struct Contour { QVector<TopoDS_Edge> e; QVector<QPointF> poly; double area = 0; int depth = 0, parent = -1; };
  QVector<Contour> cs;
  auto p3 = [&](const QPointF& q) { return P.at(q); };
  Contour cur;
  QPointF start, last;
  auto line = [&](const QPointF& a, const QPointF& b) { if (sk2::dist(a, b) > size * 1e-5) { cur.e << BRepBuilderAPI_MakeEdge(p3(a), p3(b)).Edge(); cur.poly << a; return true; } return false; };
  auto finish = [&]() {
    if (!cur.e.isEmpty()) { line(last, start); if (cur.poly.size() >= 3) cs << cur; }
    cur = Contour();
  };
  for (int i = 0; i < path.elementCount(); i++) {
    const auto e = path.elementAt(i);
    if (e.type == QPainterPath::MoveToElement) { finish(); start = last = e; }
    else if (e.type == QPainterPath::LineToElement) { if (line(last, e)) last = e; }
    else if (e.type == QPainterPath::CurveToElement) {
      const QPointF c1 = e, c2 = path.elementAt(i + 1), b = path.elementAt(i + 2);
      i += 2;
      if (sk2::dist(last, b) < size * 1e-5 && sk2::dist(last, c1) < size * 1e-4) continue;
      TColgp_Array1OfPnt pol(1, 4);
      pol(1) = p3(last); pol(2) = p3(c1); pol(3) = p3(c2); pol(4) = p3(b);
      cur.e << BRepBuilderAPI_MakeEdge(Handle(Geom_BezierCurve)(new Geom_BezierCurve(pol))).Edge();
      for (int s = 0; s < 6; s++) { double u = s / 6.0, v = 1 - u; cur.poly << last * (v * v * v) + c1 * (3 * v * v * u) + c2 * (3 * v * u * u) + b * (u * u * u); }
      last = b;
    }
  }
  finish();
  for (auto& c : cs) c.area = sk2::polyArea(c.poly);
  // in a font, outlines and holes run in opposite directions; the biggest one is an outline
  int big = 0;
  for (int i = 0; i < cs.size(); i++) if (std::fabs(cs[i].area) > std::fabs(cs[big].area)) big = i;
  if (cs.isEmpty()) fail("This font has no shapes for that text.");
  const double sign = cs[big].area > 0 ? 1 : -1;
  QVector<TopoDS_Shape> out;
  const gp_Pln pln(gp_Ax3(P.o, P.n, P.x));
  auto wire = [](const Contour& c, bool ccw) {
    BRepBuilderAPI_MakeWire mw;
    for (const auto& e : c.e) mw.Add(e);
    if (!mw.IsDone()) fail("A letter outline could not be closed.");
    TopoDS_Wire w = mw.Wire();
    if ((c.area > 0) != ccw) w.Reverse();
    return w;
  };
  for (int i = 0; i < cs.size(); i++) {
    if (cs[i].area * sign <= 0) continue;
    BRepBuilderAPI_MakeFace mk(pln, wire(cs[i], true), Standard_True);
    for (int j = 0; j < cs.size(); j++) {
      if (cs[j].area * sign >= 0) continue;
      // the hole belongs to the smallest outline around it
      int owner = -1;
      for (int q = 0; q < cs.size(); q++)
        if (cs[q].area * sign > 0 && sk2::pointIn(cs[j].poly[0], cs[q].poly) && (owner < 0 || std::fabs(cs[q].area) < std::fabs(cs[owner].area))) owner = q;
      if (owner == i) mk.Add(wire(cs[j], false));
    }
    if (!mk.IsDone()) fail("A letter could not be filled.");
    out << mk.Face();
  }
  return out;
}

// ---------------- loft and sweep ----------------
TopoDS_Shape solids::loft(const QVector<LoftSection>& s, bool ruled) {
  if (s.size() < 2) fail("Pick at least two sketches to blend between.");
  auto biggest = [](const sk2::Region& r) { int b = -1; for (int i = 0; i < r.profiles.size(); i++) if (!r.profiles[i].inner && (b < 0 || r.profiles[i].area > r.profiles[b].area)) b = i; return b; };
  int holes = -1;
  bool same = true;
  for (const auto& q : s) {
    int b = biggest(q.region);
    if (b < 0) fail("One of the sketches has no closed shape.");
    const int h = q.region.profiles[b].holes.size();
    if (holes >= 0 && h != holes) same = false;
    holes = h;
  }
  auto build = [&](int hole) {
    BRepOffsetAPI_ThruSections mk(Standard_True, ruled);
    mk.CheckCompatibility(Standard_True);
    for (const auto& q : s) {
      const auto& p = q.region.profiles[biggest(q.region)];
      mk.AddWire(wireOf(q.plane, q.region.loops[hole < 0 ? p.outer : p.holes[hole]].segs));
    }
    mk.Build();
    if (!mk.IsDone()) fail("The blend could not be made. Check that the sketches are on different planes.");
    return asSolid(mk.Shape());
  };
  TopoDS_Shape r = build(-1);
  if (same) for (int h = 0; h < holes; h++) r = cut(r, build(h));
  if (!valid(r) || std::fabs(volumeOf(r)) < 1e-9) fail("The blend could not be made. Check that the sketches are on different planes.");
  return r;
}

TopoDS_Shape solids::sweep(const sk2::Plane& pathPlane, const QJsonArray& ents, const LoftSection* profile, double dia, double wall, bool center) {
  // chain the path from a loose end
  QVector<sk2::Seg> segs;
  for (const auto& v : ents) { if (v.toObject().value("cons").toBool()) continue; segs += sk2::segments(v.toObject()); }
  if (segs.isEmpty()) fail("The path sketch is empty.");
  auto same = [](const QPointF& a, const QPointF& b) { return sk2::dist(a, b) < 1e-4; };
  auto degree = [&](const QPointF& p) { int n = 0; for (const auto& s : segs) if (s.t != 'C') n += same(s.a, p) + same(s.b, p); return n; };
  int first = 0;
  bool flip = false;
  for (int i = 0; i < segs.size(); i++) { if (segs[i].t == 'C') continue; if (degree(segs[i].a) == 1) { first = i; break; } if (degree(segs[i].b) == 1) { first = i; flip = true; break; } }
  QVector<sk2::Seg> chain{segs.takeAt(first)};
  if (flip) std::swap(chain[0].a, chain[0].b);
  while (chain[0].t != 'C' && !segs.isEmpty()) {
    bool found = false;
    for (int i = 0; i < segs.size(); i++) {
      if (segs[i].t == 'C') continue;
      if (same(segs[i].a, chain.last().b) || same(segs[i].b, chain.last().b)) { auto q = segs.takeAt(i); if (!same(q.a, chain.last().b)) std::swap(q.a, q.b); q.a = chain.last().b; chain << q; found = true; break; }
    }
    if (!found) break;
  }
  TopoDS_Wire spine = wireOf(pathPlane, chain);
  // start point and direction of the path
  const auto p0 = sk2::segPoints(chain[0], 0.5);
  const gp_Pnt o = pathPlane.at(p0[0]);
  gp_Vec dir;
  if (chain[0].t == 'L') dir = gp_Vec(o, pathPlane.at(chain[0].b));
  else { TopoDS_Edge e = edgeOf(pathPlane, chain[0]); BRepAdaptor_Curve c(e); gp_Pnt q; c.D1(c.FirstParameter(), q, dir); }
  const gp_Dir t(dir);
  sk2::Plane at;
  at.o = o; at.n = t; at.x = pathPlane.n; at.y = t.Crossed(at.x);
  auto pipe = [&](const TopoDS_Wire& w) {
    BRepOffsetAPI_MakePipeShell mk(spine);
    mk.SetTransitionMode(BRepBuilderAPI_RightCorner);
    mk.SetMode(gp_Dir(pathPlane.n));  // the path is flat, so its normal keeps the section from twisting
    mk.Add(w, Standard_False, Standard_False);
    if (!mk.IsReady()) fail("The sweep could not be made here.");
    mk.Build();
    if (!mk.IsDone() || !mk.MakeSolid()) fail("The sweep could not be made here. The shape may be too big for a tight bend in the path.");
    TopoDS_Shape s = asSolid(mk.Shape());
    if (!valid(s) || std::fabs(volumeOf(s)) < 1e-9) fail("The sweep could not be made here. The shape may be too big for a tight bend in the path.");
    return s;
  };
  if (!profile) {
    if (!(dia > 0)) fail("The pipe diameter must be greater than 0");
    auto ring = [&](double r) { return wireOf(at, {sk2::Seg{'C', {0, 0}, {}, {}, r}}); };
    TopoDS_Shape s = pipe(ring(dia / 2));
    if (wall > 0 && wall < dia / 2 - 1e-6) s = cut(s, pipe(ring(dia / 2 - wall)));
    return s;
  }
  int b = -1;
  for (int i = 0; i < profile->region.profiles.size(); i++) if (!profile->region.profiles[i].inner && (b < 0 || profile->region.profiles[i].area > profile->region.profiles[b].area)) b = i;
  if (b < 0) fail("The shape sketch has no closed outline.");
  const auto& pr = profile->region.profiles[b];
  sk2::Plane use = profile->plane;
  if (center) {
    // put the middle of the shape on the start of the path, facing along it
    double x0 = 1e300, x1 = -1e300, y0 = 1e300, y1 = -1e300;
    for (const auto& q : profile->region.loops[pr.outer].poly) { x0 = std::min(x0, q.x()); x1 = std::max(x1, q.x()); y0 = std::min(y0, q.y()); y1 = std::max(y1, q.y()); }
    use = at;
    // sketch "up" stays up when the path runs sideways
    if (std::fabs(at.y.Z()) > std::fabs(at.x.Z())) { if (at.y.Z() < 0) { use.x = at.x.Reversed(); use.y = at.y.Reversed(); } }
    else if (std::fabs(at.x.Z()) > 1e-6) { use.y = at.x.Z() > 0 ? at.x : at.x.Reversed(); use.x = use.y.Crossed(use.n); }
    use.o = o.Translated(gp_Vec(use.x) * (-(x0 + x1) / 2) + gp_Vec(use.y) * (-(y0 + y1) / 2));
  }
  TopoDS_Shape s = pipe(wireOf(use, profile->region.loops[pr.outer].segs));
  for (int h : pr.holes) s = cut(s, pipe(wireOf(use, profile->region.loops[h].segs)));
  return s;
}

// ---------------- screw holes and threads ----------------
// ISO 273 medium clearance, coarse pitch, tap drill, socket head counterbore, 90 degree countersink,
// and hole sizes for common heat-set inserts
const QVector<solids::Screw> solids::SCREWS = {
    {"M2", 2, 0.4, 2.4, 1.6, 4.4, 2.2, 4.4, 3.2, 5.0},     {"M2.5", 2.5, 0.45, 2.9, 2.05, 5.5, 2.7, 5.5, 4.0, 6.7},
    {"M3", 3, 0.5, 3.4, 2.5, 6.5, 3.4, 6.7, 4.0, 6.7},     {"M4", 4, 0.7, 4.5, 3.3, 8, 4.4, 9, 5.6, 9.1},
    {"M5", 5, 0.8, 5.5, 4.2, 10, 5.4, 11.2, 6.4, 10.5},    {"M6", 6, 1.0, 6.6, 5.0, 11, 6.4, 13.4, 8.0, 13.7},
    {"M8", 8, 1.25, 9.0, 6.8, 15, 8.6, 17.9, 9.7, 13.7},   {"M10", 10, 1.5, 11.0, 8.5, 18, 10.6, 22.4, 12.0, 13.7},
    {"M12", 12, 1.75, 13.5, 10.2, 20, 12.6, 26.9, 0, 0}};

namespace {
TopoDS_Shape cyl(const gp_Pnt& p, const gp_Dir& d, double r, double h) { return BRepPrimAPI_MakeCylinder(gp_Ax2(p, d), r, h).Shape(); }
struct Groove { double root, open, wOpen, wRoot, h; };  // section of the cut
Groove grooveOf(double rBase, bool internal, double pitch, double loosen) {
  Groove g;
  g.h = (internal ? 0.54127 : 0.61343) * pitch + loosen;
  g.root = internal ? rBase + g.h : rBase - g.h;
  if (g.root < 0.2) fail("This pitch is too coarse for such a small diameter.");
  g.wOpen = std::min(pitch * 0.92, pitch * (internal ? 0.75 : 0.875) + 2 * loosen * 0.577);
  g.wRoot = std::max(pitch * 0.12, g.wOpen - 2 * g.h * 0.57735);
  const double side = (g.wOpen - g.wRoot) / 2 / g.h, over = std::min(0.08 * pitch, (pitch * 0.485 - g.wOpen / 2) / std::max(side, 0.05));
  g.open = internal ? rBase - over : rBase + over;
  return g;
}
double grooveVolume(const Groove& g, double rBase, double pitch, double L) {
  const double A = g.h * (g.wOpen + g.wRoot) / 2;
  // centroid of the trapezoid, measured from the surface
  const double c = g.h * (g.wOpen + 2 * g.wRoot) / (3 * (g.wOpen + g.wRoot));
  const double r = g.root > rBase ? rBase + c : rBase - c;
  return A * 2 * M_PI * r * L / pitch;
}
// The groove as pieces of a few turns each: one long spiral is quick for short threads but gets
// slow and unreliable for long ones.
QVector<TopoDS_Shape> helixGroove(const gp_Ax3& ax, const Groove& g, double rBase, double pitch, double z0, double z1, bool left, int per) {
  const int turns = int(std::ceil((z1 - z0) / pitch - 1e-9));
  if (turns > 120) fail("That is more than 120 turns. Use a shorter thread or a coarser pitch.");
  const Handle(Geom_CylindricalSurface) surf = new Geom_CylindricalSurface(ax, g.root);
  const Handle(Geom2d_Line) l2 = new Geom2d_Line(gp_Pnt2d(0, z0), gp_Dir2d(left ? -2 * M_PI : 2 * M_PI, pitch));
  TopoDS_Edge he = BRepBuilderAPI_MakeEdge(l2, surf, 0, per * std::sqrt(4 * M_PI * M_PI + pitch * pitch)).Edge();
  BRepLib::BuildCurves3d(he, 1e-6, GeomAbs_C2, 14, 60 * per);
  const gp_Pnt o = ax.Location();
  auto at = [&](double x, double z) { return o.Translated(gp_Vec(ax.XDirection()) * x + gp_Vec(ax.Direction()) * z); };
  const double side = (g.wOpen - g.wRoot) / 2 / g.h, w2 = std::min(pitch * 0.49, g.wOpen / 2 + side * std::fabs(g.open - rBase));
  const gp_Pnt a = at(g.root, z0 - g.wRoot / 2), b = at(g.root, z0 + g.wRoot / 2), c = at(g.open, z0 + w2), d = at(g.open, z0 - w2);
  BRepBuilderAPI_MakeWire w(BRepBuilderAPI_MakeEdge(a, b).Edge(), BRepBuilderAPI_MakeEdge(b, c).Edge(), BRepBuilderAPI_MakeEdge(c, d).Edge(), BRepBuilderAPI_MakeEdge(d, a).Edge());
  BRepOffsetAPI_MakePipeShell mk(BRepBuilderAPI_MakeWire(he).Wire());
  mk.SetMode(ax.Direction());
  mk.SetTolerance(1e-4, 1e-4, 1e-3);
  mk.SetMaxSegments(60 * per + 40);
  mk.Add(w.Wire(), Standard_False, Standard_False);
  mk.Build();
  if (!mk.IsDone() || !mk.MakeSolid()) fail("The thread could not be made here.");
  const TopoDS_Shape one = asSolid(mk.Shape());
  QVector<TopoDS_Shape> out;
  for (int k = 0; k < turns; k += per) {
    gp_Trsf t;
    t.SetTranslation(gp_Vec(ax.Direction()) * (pitch * k));
    out << BRepBuilderAPI_Transform(one, t, Standard_True).Shape();
  }
  return out;
}
}  // namespace

bool solids::cylinderOf(const TopoDS_Shape& body, const TopoDS_Shape& face, CylInfo& out) {
  if (face.IsNull() || face.ShapeType() != TopAbs_FACE) return false;
  BRepAdaptor_Surface s(TopoDS::Face(face));
  if (s.GetType() != GeomAbs_Cylinder) return false;
  out.ax = s.Cylinder().Position();
  out.r = s.Cylinder().Radius();
  if (!out.ax.Direct()) out.ax.ZReverse();
  // real extent along the axis from the face's corners
  double u0, u1, v0, v1;
  BRepTools::UVBounds(TopoDS::Face(face), u0, u1, v0, v1);
  const gp_Pnt q0 = s.Value(u0, v0), q1 = s.Value(u0, v1);
  const gp_Vec z(out.ax.Direction());
  const double a = gp_Vec(out.ax.Location(), q0).Dot(z), b = gp_Vec(out.ax.Location(), q1).Dot(z);
  out.z0 = std::min(a, b);
  out.z1 = std::max(a, b);
  // material outside the surface means it is a bore
  const double zm = (out.z0 + out.z1) / 2, um = (u0 + u1) / 2;
  const gp_Pnt on = s.Value(um, (v0 + v1) / 2);
  const gp_Pnt mid = out.ax.Location().Translated(z * zm);
  const gp_Vec rad = gp_Vec(mid, on).Normalized();
  BRepClass3d_SolidClassifier cl(body);
  const double e = std::min(0.05, out.r * 0.02);
  cl.Perform(mid.Translated(rad * (out.r + e)), 1e-6);
  const bool outside = cl.State() == TopAbs_IN;
  cl.Perform(mid.Translated(rad * (out.r - e)), 1e-6);
  const bool inside = cl.State() == TopAbs_IN;
  if (outside == inside) return false;
  out.hole = outside;
  return true;
}

TopoDS_Shape solids::cutThread(const TopoDS_Shape& body, const CylInfo& c, double pitch, double loosen, double length, bool fromTop, bool left) {
  if (!(pitch > 0.05)) fail("The pitch must be greater than 0");
  const Groove g = grooveOf(c.r, c.hole, pitch, loosen);
  double z0 = c.z0, z1 = c.z1;
  bool cut0 = false, cut1 = false;  // ends that stop in the middle of the surface
  if (length > 0 && length < z1 - z0 - 1e-6) { if (fromTop) { z0 = z1 - length; cut0 = true; } else { z1 = z0 + length; cut1 = true; } }
  // an end with material right behind it (a screw head, the bottom of a hole) must not be cut
  const gp_Vec z(c.ax.Direction()), x(c.ax.XDirection());
  auto wallBehind = [&](double zz, double s) {
    BRepClass3d_SolidClassifier cl(body);
    for (int k = 0; k < 8; k++) {
      const double t = k * M_PI / 4 + 0.1;
      const gp_Vec rad = x * std::cos(t) + gp_Vec(c.ax.YDirection()) * std::sin(t);
      cl.Perform(c.ax.Location().Translated(z * (zz + s * 0.02 * pitch) + rad * (c.hole ? c.r - 0.02 * pitch : c.r + 0.02 * pitch)), 1e-7);
      if (cl.State() == TopAbs_IN) return true;
    }
    return false;
  };
  const bool stop0 = cut0 || wallBehind(c.z0, -1), stop1 = cut1 || wallBehind(c.z1, 1);
  const double v0 = volumeOf(body), want = grooveVolume(g, c.r, pitch, z1 - z0);
  for (int attempt = 0; attempt < 5; attempt++) {
    try {
      gp_Ax3 start = c.ax;  // away from the seam line of the cylinder, which confuses the cut
      start.Rotate(gp_Ax1(c.ax.Location(), c.ax.Direction()), 0.6 + attempt * 1.1);
      const double from = z0 - pitch, to = z1 + pitch;
      const int per = attempt == 0 ? 6 : attempt == 1 ? 3 : 1;
      auto tools = helixGroove(start, g, c.r, pitch, from, to, left, per);
      TopTools_ListOfShape a, t;
      a.Append(body);
      if (stop0 || stop1) {
        // trim the pieces that reach past a wall so the groove ends flat there
        const double lo = stop0 ? z0 : z0 - 3 * pitch, hi = stop1 ? z1 : z1 + 3 * pitch;
        const TopoDS_Shape band = BRepPrimAPI_MakeCylinder(gp_Ax2(c.ax.Location().Translated(z * lo), c.ax.Direction()), std::max(c.r, g.root) + pitch * 2, hi - lo).Shape();
        for (int k = 0; k < tools.size(); k++) {
          const double p0 = from + pitch * per * k - g.wOpen, p1 = from + pitch * per * (k + 1) + g.wOpen;
          if (p1 < lo || p0 > hi) continue;
          if (p0 >= lo && p1 <= hi) { t.Append(tools[k]); continue; }
          BRepAlgoAPI_Common cm(tools[k], band);
          if (!cm.IsDone() || cm.HasErrors()) throw std::runtime_error("trim");
          if (std::fabs(volumeOf(cm.Shape())) > 1e-9) for (TopExp_Explorer ex(cm.Shape(), TopAbs_SOLID); ex.More(); ex.Next()) t.Append(ex.Current());
        }
      } else for (const auto& q : tools) t.Append(q);
      BRepAlgoAPI_Cut cut;
      cut.SetArguments(a);
      cut.SetTools(t);
      cut.SetRunParallel(Standard_True);
      if (attempt >= 3) cut.SetFuzzyValue(1e-5);
      cut.Build();
      if (!cut.IsDone() || cut.HasErrors()) continue;
      const TopoDS_Shape s = cut.Shape();
      const double gone = v0 - volumeOf(s);
      if (std::fabs(gone - want) < want * 0.02 && valid(s)) return s;
    } catch (const Standard_Failure&) {} catch (const std::exception&) {}
  }
  fail("The thread could not be made here. Try another pitch or length.");
}

QVector<TopoDS_Shape> solids::holeCutters(const HoleSpec& h, const gp_Pnt& p, const gp_Dir& out, const TopoDS_Shape& body) {
  if (!(h.d > 0)) fail("The hole diameter must be greater than 0");
  const gp_Dir in = out.Reversed();
  const double lift = 0.05;  // start just above the face so no paper-thin skin is left
  const gp_Pnt top = p.Translated(gp_Vec(out) * lift);
  double depth = h.depth;
  if (h.through) {
    Bnd_Box b;
    BRepBndLib::Add(body, b);
    depth = std::sqrt(b.SquareExtent()) + 1;
  }
  if (!(depth > 0)) fail("The hole depth must be greater than 0");
  const double r = h.d / 2;
  QVector<TopoDS_Shape> tools;
  TopoDS_Shape t = cyl(top, in, r, depth + lift);
  if (!h.through && h.tip && h.kind != "insert") t = fuse(t, BRepPrimAPI_MakeCone(gp_Ax2(p.Translated(gp_Vec(in) * depth), in), r, 0, r / std::tan(59 * M_PI / 180)).Shape());
  if (h.kind == "cbore") {
    if (h.headD <= h.d) fail("The head must be wider than the hole");
    t = fuse(t, cyl(top, in, h.headD / 2, h.headH + lift));
  } else if (h.kind == "csink") {
    if (h.headD <= h.d) fail("The head must be wider than the hole");
    const double dz = (h.headD - h.d) / 2;
    t = fuse(t, BRepPrimAPI_MakeCone(gp_Ax2(top, in), h.headD / 2 + lift, r, dz + lift).Shape());
  } else if (h.kind == "insert") {
    t = fuse(t, BRepPrimAPI_MakeCone(gp_Ax2(top, in), r + 0.4 + lift, r, 0.4 + lift).Shape());  // helps the insert start straight
  }
  tools << t;
  return tools;
}
