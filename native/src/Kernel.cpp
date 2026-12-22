#include "Kernel.h"
#include "Mat.h"
#include "Sketch2D.h"
#include "Solids.h"

#include <QElapsedTimer>
#include <QJsonDocument>
#include <QTemporaryFile>
#include <QColor>
#include <QDir>

#include <BRepAlgoAPI_Common.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepFilletAPI_MakeChamfer.hxx>
#include <BRepFilletAPI_MakeFillet.hxx>
#include <BRepGProp.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRepOffsetAPI_DraftAngle.hxx>
#include <BRepOffsetAPI_MakeThickSolid.hxx>
#include <BRepOffsetAPI_ThruSections.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeCone.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepPrimAPI_MakeSphere.hxx>
#include <BRepPrimAPI_MakeTorus.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <GProp_GProps.hxx>
#include <Interface_Static.hxx>
#include <Poly_Triangulation.hxx>
#include <STEPCAFControl_Writer.hxx>
#include <STEPControl_Reader.hxx>
#include <ShapeFix_Solid.hxx>
#include <Standard_Failure.hxx>
#include <TDataStd_Name.hxx>
#include <TDocStd_Document.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedDataMapOfShapeListOfShape.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopTools_ListOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <XCAFApp_Application.hxx>
#include <XCAFDoc_ColorTool.hxx>
#include <Quantity_Color.hxx>
#include <XCAFDoc_DocumentTool.hxx>
#include <XCAFDoc_ShapeTool.hxx>
#include <gp_Ax2.hxx>
#include <gp_Lin.hxx>
#include <gp_Pln.hxx>

#include <cmath>
#include <stdexcept>
#include <algorithm>

namespace {
struct KErr : std::runtime_error { using std::runtime_error::runtime_error; };
[[noreturn]] void fail(const QString& msg) { throw KErr(msg.toStdString()); }

double num(const QJsonObject& o, const char* k, double def = 0) {
  QJsonValue v = o.value(k);
  return v.isDouble() ? v.toDouble() : def;
}
gp_Vec vec3(const QJsonValue& v, gp_Vec def = gp_Vec(0, 0, 0)) {
  QJsonArray a = v.toArray();
  if (a.size() < 3) return def;
  return gp_Vec(a[0].toDouble(), a[1].toDouble(), a[2].toDouble());
}
gp_Pnt pnt3(const QJsonValue& v, gp_Pnt def = gp_Pnt(0, 0, 0)) {
  QJsonArray a = v.toArray();
  if (a.size() < 3) return def;
  return gp_Pnt(a[0].toDouble(), a[1].toDouble(), a[2].toDouble());
}
QStringList strList(const QJsonValue& v) {
  QStringList out;
  for (const auto& x : v.toArray()) out << x.toString();
  return out;
}
double positive(double x, const char* name) {
  if (!(x > 0)) fail(QString("%1 must be greater than 0").arg(name));
  return x;
}

TopoDS_Shape transformed(const TopoDS_Shape& s, const gp_Trsf& t) {
  BRepBuilderAPI_Transform tr(s, t, Standard_True);
  if (!tr.IsDone()) fail("Could not move the shape");
  return tr.Shape();
}
TopoDS_Shape translated(const TopoDS_Shape& s, const gp_Vec& v) { gp_Trsf t; t.SetTranslation(v); return transformed(s, t); }

TopoDS_Shape boolOp(char op, const TopoDS_Shape& a, const TopoDS_Shape& b) {
  TopoDS_Shape r;
  bool bad = false;
  if (op == '+') { BRepAlgoAPI_Fuse f(a, b); bad = !f.IsDone() || f.HasErrors(); if (!bad) { f.SimplifyResult(); r = f.Shape(); } }
  else if (op == '-') { BRepAlgoAPI_Cut f(a, b); bad = !f.IsDone() || f.HasErrors(); if (!bad) r = f.Shape(); }
  else { BRepAlgoAPI_Common f(a, b); bad = !f.IsDone() || f.HasErrors(); if (!bad) r = f.Shape(); }
  if (bad || r.IsNull()) fail("The shapes could not be combined here.");
  return r;
}
TopoDS_Shape fuseAll(const QVector<TopoDS_Shape>& list) {
  if (list.isEmpty()) fail("Nothing to combine");
  TopoDS_Shape s = list[0];
  for (int i = 1; i < list.size(); i++) s = boolOp('+', s, list[i]);
  return s;
}

void bboxOf(const TopoDS_Shape& s, double b[6]);
bool bboxOverlap(const TopoDS_Shape& a, const TopoDS_Shape& b);
// joins shapes that may touch and keeps the others as separate solids of one body
TopoDS_Shape fuseTouching(const QVector<TopoDS_Shape>& list) {
  QVector<TopoDS_Shape> groups;
  for (const auto& s : list) {
    TopoDS_Shape cur = s;
    for (int i = 0; i < groups.size();) if (bboxOverlap(groups[i], cur)) { cur = boolOp('+', groups[i], cur); groups.removeAt(i); i = 0; } else i++;
    groups << cur;
  }
  if (groups.size() == 1) return groups[0];
  BRep_Builder b;
  TopoDS_Compound c;
  b.MakeCompound(c);
  for (const auto& g : groups) for (TopExp_Explorer ex(g, TopAbs_SOLID); ex.More(); ex.Next()) b.Add(c, ex.Current());
  return c;
}

void bboxOf(const TopoDS_Shape& s, double b[6]) {
  Bnd_Box box;
  BRepBndLib::Add(s, box, Standard_False);
  if (box.IsVoid()) { for (int i = 0; i < 6; i++) b[i] = 0; return; }
  box.Get(b[0], b[1], b[2], b[3], b[4], b[5]);
}
bool bboxOverlap(const TopoDS_Shape& a, const TopoDS_Shape& b) {
  double A[6], B[6];
  bboxOf(a, A); bboxOf(b, B);
  const double t = 1e-6;
  return A[0] <= B[3] + t && A[3] >= B[0] - t && A[1] <= B[4] + t && A[4] >= B[1] - t && A[2] <= B[5] + t && A[5] >= B[2] - t;
}
double diagOf(const TopoDS_Shape& s) {
  double b[6];
  bboxOf(s, b);
  double d = std::sqrt((b[3] - b[0]) * (b[3] - b[0]) + (b[4] - b[1]) * (b[4] - b[1]) + (b[5] - b[2]) * (b[5] - b[2]));
  return d > 0 ? d : 1;
}

int countSub(const TopoDS_Shape& s, TopAbs_ShapeEnum t) {
  int n = 0;
  for (TopExp_Explorer ex(s, t); ex.More(); ex.Next()) n++;
  return n;
}

// single-solid compounds become plain solids so later steps match faces and edges reliably
TopoDS_Shape unwrap(const TopoDS_Shape& s) {
  if (s.IsNull() || s.ShapeType() != TopAbs_COMPOUND) return s;
  TopExp_Explorer ex(s, TopAbs_SOLID);
  if (!ex.More()) return s;
  TopoDS_Shape first = ex.Current();
  ex.Next();
  return ex.More() ? s : first;
}

const char* curveTypeName(GeomAbs_CurveType t) {
  switch (t) {
    case GeomAbs_Line: return "LINE";
    case GeomAbs_Circle: return "CIRCLE";
    case GeomAbs_Ellipse: return "ELLIPSE";
    case GeomAbs_Hyperbola: return "HYPERBOLA";
    case GeomAbs_Parabola: return "PARABOLA";
    case GeomAbs_BezierCurve: return "BEZIER_CURVE";
    case GeomAbs_BSplineCurve: return "BSPLINE_CURVE";
    case GeomAbs_OffsetCurve: return "OFFSET_CURVE";
    default: return "OTHER_CURVE";
  }
}

// ---------- reference matching (edges / faces stored by position) ----------
QVector<TopoDS_Edge> matchEdges(const TopoDS_Shape& shape, const QJsonArray& refs) {
  TopTools_IndexedMapOfShape map;
  TopExp::MapShapes(shape, TopAbs_EDGE, map);
  struct EM { gp_Pnt p; QString t; };
  QVector<EM> em;
  for (int i = 1; i <= map.Extent(); i++) {
    const TopoDS_Edge& e = TopoDS::Edge(map(i));
    EM m{gp_Pnt(), "LINE"};
    if (BRep_Tool::Degenerated(e)) { m.t = "DEGENERATE"; em.push_back(m); continue; }
    BRepAdaptor_Curve c(e);
    m.p = c.Value(0.5 * (c.FirstParameter() + c.LastParameter()));
    m.t = curveTypeName(c.GetType());
    em.push_back(m);
  }
  double diag = diagOf(shape);
  struct Pair { double d; int ri, i; };
  std::vector<Pair> pairs;
  for (int ri = 0; ri < refs.size(); ri++) {
    QJsonValue r = refs[ri];
    gp_Pnt m = r.isArray() ? pnt3(r) : pnt3(r.toObject().value("mid"));
    QString ty = r.isObject() ? r.toObject().value("type").toString() : QString();
    for (int i = 0; i < em.size(); i++) {
      if (em[i].t == "DEGENERATE") continue;
      double d = em[i].p.Distance(m) + (!ty.isEmpty() && ty != em[i].t ? diag : 0);
      pairs.push_back({d, ri, i});
    }
  }
  std::sort(pairs.begin(), pairs.end(), [](const Pair& a, const Pair& b) { return a.d < b.d; });
  QVector<bool> done(refs.size(), false), used(em.size(), false);
  QVector<TopoDS_Edge> out;
  int ndone = 0;
  for (const auto& p : pairs) {
    if (done[p.ri] || used[p.i]) continue;
    if (p.d > std::max(0.05, diag * 0.2)) continue;
    done[p.ri] = true; used[p.i] = true; ndone++;
    out.push_back(TopoDS::Edge(map(p.i + 1)));
  }
  if (ndone < refs.size()) fail("An edge picked for this step no longer exists. Edit the step and pick the edges again.");
  return out;
}

double meshTol(const TopoDS_Shape& s) { return std::max(0.004, std::min(0.2, diagOf(s) * 0.0006)); }

struct FaceInfo { TopoDS_Face face; gp_Pnt c; gp_Vec n; double area = 0; };
QVector<FaceInfo> faceInfos(const TopoDS_Shape& shape) {
  BRepMesh_IncrementalMesh(shape, meshTol(shape), Standard_False, 0.25, Standard_False);
  TopTools_IndexedMapOfShape map;
  TopExp::MapShapes(shape, TopAbs_FACE, map);
  QVector<FaceInfo> out;
  for (int fi = 1; fi <= map.Extent(); fi++) {
    FaceInfo info;
    info.face = TopoDS::Face(map(fi));
    TopLoc_Location loc;
    Handle(Poly_Triangulation) tri = BRep_Tool::Triangulation(info.face, loc);
    double ax = 0, ay = 0, az = 0, A = 0;
    gp_Vec nsum(0, 0, 0);
    if (!tri.IsNull()) {
      const gp_Trsf tr = loc.Transformation();
      bool rev = info.face.Orientation() == TopAbs_REVERSED;
      for (int t = 1; t <= tri->NbTriangles(); t++) {
        int i1, i2, i3;
        tri->Triangle(t).Get(i1, i2, i3);
        if (rev) std::swap(i2, i3);
        gp_Pnt p = tri->Node(i1).Transformed(tr), q = tri->Node(i2).Transformed(tr), r = tri->Node(i3).Transformed(tr);
        gp_Vec c = gp_Vec(p, q).Crossed(gp_Vec(p, r));
        double a = c.Magnitude() / 2;
        A += a; nsum += c / 2;
        ax += a * (p.X() + q.X() + r.X()) / 3; ay += a * (p.Y() + q.Y() + r.Y()) / 3; az += a * (p.Z() + q.Z() + r.Z()) / 3;
      }
    }
    info.area = A;
    info.c = A > 0 ? gp_Pnt(ax / A, ay / A, az / A) : gp_Pnt();
    info.n = nsum.Magnitude() > 1e-12 ? nsum.Normalized() : gp_Vec(0, 0, 0);
    out.push_back(info);
  }
  return out;
}

QVector<TopoDS_Face> matchFaces(const TopoDS_Shape& shape, const QJsonArray& refs) {
  auto faces = faceInfos(shape);
  double diag = diagOf(shape);
  QVector<TopoDS_Face> out;
  for (const auto& rv : refs) {
    QJsonObject ref = rv.toObject();
    gp_Pnt c = pnt3(ref.value("c"));
    bool hasN = ref.value("n").isArray();
    gp_Vec n = vec3(ref.value("n"));
    int best = -1;
    double bd = 1e300;
    for (int i = 0; i < faces.size(); i++) {
      double d = faces[i].c.Distance(c) + (hasN ? (1 - faces[i].n.Dot(n)) * diag * 0.2 : 0);
      if (d < bd) { bd = d; best = i; }
    }
    if (best < 0 || bd > std::max(0.05, diag * 0.25)) fail("A face picked for this step no longer exists. Edit the step and pick the faces again.");
    out.push_back(faces[best].face);
  }
  return out;
}

const Body& need(const BodyMap& bodies, const QString& id) {
  if (!bodies.contains(id)) fail("The body this step uses is gone (it was deleted or merged earlier).");
  return bodies.get(id);
}
bool lookHole(const QJsonObject& look, const QString& id, bool def) {
  QJsonValue v = look.value(id).toObject().value("hole");
  return v.isBool() ? v.toBool() : def;
}

QString featureKey(const QJsonObject& f, const QJsonObject& look) {
  QString k = QString::fromUtf8(QJsonDocument(f).toJson(QJsonDocument::Compact));
  QString type = f.value("type").toString();
  if (type == "group") {
    QJsonArray a;
    for (const auto& id : f.value("bodies").toArray()) a.append(look.value(id.toString()).toObject().value("hole").toBool());
    k += QJsonDocument(a).toJson(QJsonDocument::Compact);
  }
  if (type == "extrude" || type == "revolve" || type == "text" || type == "loft" || type == "sweep") {
    QStringList holes;
    for (auto it = look.begin(); it != look.end(); ++it)
      if (it.value().toObject().value("hole").toBool()) holes << it.key();
    holes.sort();
    k += holes.join(',');
  }
  return k;
}

QString errText(const Standard_Failure& e) {
  QString m = e.GetMessageString();
  return m.isEmpty() ? QString("The geometry engine could not do this step.") : "The geometry engine could not do this step (" + m + ").";
}
}  // namespace

// ---------- primitives (each centered on its bounding box) ----------
TopoDS_Shape Kernel::makePrim(const QString& kind, const QJsonObject& d) {
  if (kind == "box") {
    double w = positive(num(d, "w"), "Width"), dd = positive(num(d, "d"), "Depth"), h = positive(num(d, "h"), "Height");
    TopoDS_Shape s = BRepPrimAPI_MakeBox(gp_Pnt(-w / 2, -dd / 2, -h / 2), w, dd, h).Shape();
    double r = std::min(num(d, "r"), std::min({w, dd, h}) / 2 - 1e-3);
    if (r > 1e-4) {
      BRepFilletAPI_MakeFillet mk(s);
      for (TopExp_Explorer ex(s, TopAbs_EDGE); ex.More(); ex.Next()) mk.Add(r, TopoDS::Edge(ex.Current()));
      mk.Build();
      if (!mk.IsDone()) fail("The rounded corners could not be made. Try a smaller radius.");
      s = mk.Shape();
    }
    return s;
  }
  if (kind == "cylinder") {
    double r = positive(num(d, "dia"), "Diameter") / 2, h = positive(num(d, "h"), "Height");
    return BRepPrimAPI_MakeCylinder(gp_Ax2(gp_Pnt(0, 0, -h / 2), gp::DZ()), r, h).Shape();
  }
  if (kind == "sphere") return BRepPrimAPI_MakeSphere(positive(num(d, "dia"), "Diameter") / 2).Shape();
  if (kind == "hemisphere") {
    double r = positive(num(d, "dia"), "Diameter") / 2;
    return BRepPrimAPI_MakeSphere(gp_Ax2(gp_Pnt(0, 0, -r / 2), gp::DZ()), r, 0, M_PI / 2).Shape();
  }
  if (kind == "cone") {
    double r1 = positive(num(d, "dia1"), "Bottom diameter") / 2, r2 = std::max(0.0, num(d, "dia2")) / 2, h = positive(num(d, "h"), "Height");
    return BRepPrimAPI_MakeCone(gp_Ax2(gp_Pnt(0, 0, -h / 2), gp::DZ()), r1, r2 > 1e-4 ? r2 : 0, h).Shape();
  }
  if (kind == "torus") {
    double R0 = positive(num(d, "dia"), "Diameter") / 2, t = positive(num(d, "tube"), "Tube") / 2;
    if (t >= R0) fail("Tube must be smaller than the ring diameter");
    return BRepPrimAPI_MakeTorus(R0, t).Shape();
  }
  if (kind == "tube") {
    double ro = positive(num(d, "od"), "Outer diameter") / 2, ri = positive(num(d, "id"), "Inner diameter") / 2, h = positive(num(d, "h"), "Height");
    if (ri >= ro) fail("Inner diameter must be smaller than outer");
    TopoDS_Shape a = BRepPrimAPI_MakeCylinder(gp_Ax2(gp_Pnt(0, 0, -h / 2), gp::DZ()), ro, h).Shape();
    TopoDS_Shape b = BRepPrimAPI_MakeCylinder(gp_Ax2(gp_Pnt(0, 0, -h / 2 - 1), gp::DZ()), ri, h + 2).Shape();
    return boolOp('-', a, b);
  }
  if (kind == "wedge") {
    double w = positive(num(d, "w"), "Width"), dd = positive(num(d, "d"), "Depth"), h = positive(num(d, "h"), "Height");
    BRepBuilderAPI_MakePolygon poly(gp_Pnt(-w / 2, -dd / 2, -h / 2), gp_Pnt(w / 2, -dd / 2, -h / 2), gp_Pnt(-w / 2, -dd / 2, h / 2), Standard_True);
    TopoDS_Face f = BRepBuilderAPI_MakeFace(poly.Wire()).Face();
    return BRepPrimAPI_MakePrism(f, gp_Vec(0, dd, 0)).Shape();
  }
  if (kind == "pyramid") {
    double w = positive(num(d, "w"), "Width") / 2, dd = positive(num(d, "d"), "Depth") / 2, h = positive(num(d, "h"), "Height");
    BRepBuilderAPI_MakePolygon poly;
    poly.Add(gp_Pnt(-w, -dd, -h / 2)); poly.Add(gp_Pnt(w, -dd, -h / 2)); poly.Add(gp_Pnt(w, dd, -h / 2)); poly.Add(gp_Pnt(-w, dd, -h / 2));
    poly.Close();
    BRepOffsetAPI_ThruSections loft(Standard_True, Standard_True);
    loft.AddWire(poly.Wire());
    loft.AddVertex(BRepBuilderAPI_MakeVertex(gp_Pnt(0, 0, h / 2)).Vertex());
    loft.Build();
    if (!loft.IsDone()) fail("The pyramid could not be made");
    return loft.Shape();
  }
  if (kind == "polygon") {
    int n = std::max(3, int(std::lround(num(d, "n", 6))));
    double r = positive(num(d, "dia"), "Diameter") / 2, h = positive(num(d, "h"), "Height");
    BRepBuilderAPI_MakePolygon poly;
    for (int i = 0; i < n; i++) {
      double th = -2 * M_PI / n * i;
      poly.Add(gp_Pnt(r * std::sin(th), r * std::cos(th), -h / 2));
    }
    poly.Close();
    TopoDS_Face f = BRepBuilderAPI_MakeFace(poly.Wire()).Face();
    return BRepPrimAPI_MakePrism(f, gp_Vec(0, 0, h)).Shape();
  }
  fail("Unknown shape " + kind);
}

bool Kernel::isValid(const TopoDS_Shape& s) {
  try { BRepCheck_Analyzer an(s, Standard_True); return an.IsValid(); } catch (...) { return true; }
}

BodyProps Kernel::props(const TopoDS_Shape& s) {
  BodyProps p;
  double b[6];
  Bnd_Box box;
  try { BRepBndLib::AddOptimal(s, box, Standard_False, Standard_False); } catch (...) { BRepBndLib::Add(s, box); }
  if (!box.IsVoid()) { box.Get(b[0], b[1], b[2], b[3], b[4], b[5]); p.xmin = b[0]; p.ymin = b[1]; p.zmin = b[2]; p.xmax = b[3]; p.ymax = b[4]; p.zmax = b[5]; }
  try {
    GProp_GProps vp; BRepGProp::VolumeProperties(s, vp); p.volume = vp.Mass(); p.com = vp.CentreOfMass();
    GProp_GProps sp; BRepGProp::SurfaceProperties(s, sp); p.area = sp.Mass();
  } catch (...) {}
  return p;
}

// ---------- feature evaluation ----------
void Kernel::evalFeature(const QJsonObject& f, State& st, const QJsonObject& look) {
  BodyMap& bodies = st.bodies;
  const QString type = f.value("type").toString();
  const QString fid = f.value("id").toString();

  auto applyOp = [&](const TopoDS_Shape& tool) {
    QString op = f.value("op").toString("new");
    if (op == "new") { bodies.set(fid, Body{tool, fid}); return; }
    QStringList targets;
    for (const auto& t : strList(f.value("targets"))) if (bodies.contains(t)) targets << t;
    if (targets.isEmpty())
      for (const auto& id : bodies.ids()) {
        const Body& b = bodies.get(id);
        if (lookHole(look, id, b.hole)) continue;
        if (bboxOverlap(b.shape, tool)) targets << id;
      }
    if (targets.isEmpty()) {
      if (op == "join") { bodies.set(fid, Body{tool, fid}); return; }
      fail("Nothing to " + op + ": the shape does not touch any body.");
    }
    if (op == "join") {
      TopoDS_Shape s = boolOp('+', bodies.get(targets[0]).shape, tool);
      for (int i = 1; i < targets.size(); i++) { s = boolOp('+', s, bodies.get(targets[i]).shape); bodies.remove(targets[i]); }
      bodies.set(targets[0], bodies.get(targets[0]).withShape(s));
    } else {
      for (const auto& t : targets) {
        const Body& b = bodies.get(t);
        bodies.set(t, b.withShape(boolOp(op == "cut" ? '-' : '*', b.shape, tool)));
      }
    }
  };

  if (type == "prim") {
    TopoDS_Shape s = makePrim(f.value("kind").toString(), f.value("dims").toObject());
    QJsonArray pa = f.value("pos").toArray(), ra = f.value("rot").toArray();
    double pos[3] = {pa.at(0).toDouble(), pa.at(1).toDouble(), pa.at(2).toDouble()};
    double rot[3] = {ra.at(0).toDouble(), ra.at(1).toDouble(), ra.at(2).toDouble()};
    s = transformed(s, toTrsf(compose(pos, rot)));
    Body b{s, fid};
    b.hole = f.value("hole").toBool();
    bodies.set(fid, b);
  } else if (type == "sketch") {
    st.sketches.insert(fid, SketchRec{f.value("plane").toObject(), f.value("ents").toArray()});
  } else if (type == "fillet" || type == "chamfer") {
    QString bid = f.value("body").toString();
    const Body& b = need(bodies, bid);
    QJsonArray refs = f.value("edges").toArray();
    if (refs.isEmpty()) fail("Pick at least one edge");
    double r = num(f, type == "fillet" ? "r" : "d");
    if (!(r > 0)) fail("Size must be greater than 0");
    auto edges = matchEdges(b.shape, refs);
    TopoDS_Shape s;
    if (type == "fillet") {
      BRepFilletAPI_MakeFillet mk(b.shape);
      for (const auto& e : edges) mk.Add(r, e);
      mk.Build();
      if (!mk.IsDone()) fail("The fillet could not be made here. Try a smaller size.");
      s = mk.Shape();
    } else {
      BRepFilletAPI_MakeChamfer mk(b.shape);
      for (const auto& e : edges) mk.Add(r, e);
      mk.Build();
      if (!mk.IsDone()) fail("The chamfer could not be made here. Try a smaller size.");
      s = mk.Shape();
    }
    bodies.set(bid, b.withShape(s));
  } else if (type == "shell") {
    QString bid = f.value("body").toString();
    const Body& b = need(bodies, bid);
    QJsonArray refs = f.value("faces").toArray();
    if (refs.isEmpty()) fail("Pick at least one face to open");
    double t = num(f, "t");
    if (!(t > 0)) fail("Thickness must be greater than 0");
    auto faces = matchFaces(b.shape, refs);
    TopTools_ListOfShape rm;
    for (const auto& fc : faces) rm.Append(fc);
    TopoDS_Shape s;
    try {
      BRepOffsetAPI_MakeThickSolid mk;
      mk.MakeThickSolidByJoin(b.shape, rm, -t, 1e-3);
      mk.Build();
      if (mk.IsDone()) s = mk.Shape();
    } catch (const Standard_Failure&) { s.Nullify(); }  // reported below with a tip
    double v0 = props(b.shape).volume, v1 = s.IsNull() ? 0 : props(s).volume;
    if (s.IsNull() || !(v1 > 0) || std::fabs(v1 - v0) < std::max(1e-6, v0 * 1e-6) || countSub(s, TopAbs_SHELL) > 1)
      fail("The shell could not be made here. The wall has to be thinner than any rounded edge. Try a thinner wall, or shell first and round the edges after.");
    bodies.set(bid, b.withShape(s));
  } else if (type == "draft") {
    QString bid = f.value("body").toString();
    const Body& b = need(bodies, bid);
    auto faces = matchFaces(b.shape, f.value("faces").toArray());
    if (faces.isEmpty()) fail("Pick at least one face");
    BRepOffsetAPI_DraftAngle dr(b.shape);
    gp_Pln neutral(gp_Pnt(0, 0, num(f, "z")), gp::DZ());
    for (const auto& fc : faces) dr.Add(fc, gp::DZ(), num(f, "angle") * M_PI / 180, neutral);
    dr.Build();
    if (!dr.IsDone()) fail("The draft could not be made here.");
    bodies.set(bid, b.withShape(dr.Shape()));
  } else if (type == "mirror") {
    QString pl = f.value("plane").toString();
    gp_Vec nrm = pl == "YZ" ? gp_Vec(1, 0, 0) : pl == "XZ" ? gp_Vec(0, 1, 0) : pl == "XY" ? gp_Vec(0, 0, 1) : vec3(f.value("normal"), gp_Vec(1, 0, 0));
    if (nrm.Magnitude() < 1e-12) nrm = gp_Vec(1, 0, 0);
    nrm.Normalize();
    double off = num(f, "off");
    gp_Pnt o = f.value("origin").isArray() ? pnt3(f.value("origin")) : gp_Pnt(nrm.X() * off, nrm.Y() * off, nrm.Z() * off);
    gp_Trsf t;
    t.SetMirror(gp_Ax2(o, gp_Dir(nrm)));
    QStringList ids = strList(f.value("bodies"));
    for (int i = 0; i < ids.size(); i++) {
      const Body& b = need(bodies, ids[i]);
      TopoDS_Shape m = transformed(b.shape, t);
      if (f.value("keep").isBool() && !f.value("keep").toBool()) bodies.set(ids[i], b.withShape(m));
      else if (f.value("join").toBool()) bodies.set(ids[i], b.withShape(boolOp('+', b.shape, m)));
      else { Body nb{m, fid}; nb.hole = b.hole; bodies.set(fid + "." + QString::number(i), nb); }
    }
  } else if (type == "pattern") {
    int count = std::max(2, std::min(200, int(std::lround(num(f, "count", 2)))));
    auto axisOf = [](const QString& a, gp_Vec def) { return a == "X" ? gp_Vec(1, 0, 0) : a == "Y" ? gp_Vec(0, 1, 0) : a == "Z" ? gp_Vec(0, 0, 1) : def; };
    QStringList ids = strList(f.value("bodies"));
    bool circ = f.value("kind").toString() == "circ";
    for (int bi = 0; bi < ids.size(); bi++) {
      const Body& b = need(bodies, ids[bi]);
      QVector<TopoDS_Shape> copies;
      for (int k = 1; k < count; k++) {
        if (circ) {
          double total = num(f, "angle", 360);
          if (total == 0) total = 360;
          double step = std::fabs(total) >= 359.999 ? total / count : total / (count - 1);
          gp_Trsf t;
          gp_Vec ax = axisOf(f.value("axis").toString(), gp_Vec(0, 0, 1));
          t.SetRotation(gp_Ax1(pnt3(f.value("center")), gp_Dir(ax)), step * k * M_PI / 180);
          copies.push_back(transformed(b.shape, t));
        } else {
          gp_Vec dir = axisOf(f.value("axis").toString(), gp_Vec(1, 0, 0));
          copies.push_back(translated(b.shape, dir * (num(f, "step", 10) * k)));
        }
      }
      if (!circ && !f.value("axis2").toString().isEmpty() && num(f, "count2") > 1) {
        gp_Vec dir2 = axisOf(f.value("axis2").toString(), gp_Vec(0, 1, 0));
        QVector<TopoDS_Shape> base{b.shape};
        base += copies;
        for (int j = 1; j < std::lround(num(f, "count2")); j++)
          for (const auto& sh : base) copies.push_back(translated(sh, dir2 * (num(f, "step2", 10) * j)));
      }
      if (f.value("join").toBool()) {
        QVector<TopoDS_Shape> all{b.shape};
        all += copies;
        bodies.set(ids[bi], b.withShape(fuseAll(all)));
      } else {
        for (int k = 0; k < copies.size(); k++) {
          Body nb{copies[k], fid};
          nb.hole = b.hole;
          bodies.set(QString("%1.%2.%3").arg(fid).arg(bi).arg(k + 1), nb);
        }
      }
    }
  } else if (type == "combine") {
    QString tid = f.value("target").toString();
    const Body& t = need(bodies, tid);
    QStringList tools;
    for (const auto& x : strList(f.value("tools"))) if (x != tid) { need(bodies, x); tools << x; }
    if (tools.isEmpty()) fail("Pick at least one tool body");
    QString op = f.value("op").toString();
    TopoDS_Shape s = t.shape;
    for (const auto& x : tools) s = boolOp(op == "cut" ? '-' : op == "intersect" ? '*' : '+', s, bodies.get(x).shape);
    bodies.set(tid, t.withShape(s));
    if (!f.value("keep").toBool()) for (const auto& x : tools) bodies.remove(x);
  } else if (type == "group") {
    QStringList ids;
    for (const auto& id : strList(f.value("bodies"))) if (bodies.contains(id)) ids << id;
    if (ids.size() < 2) fail("A group needs at least two shapes");
    QVector<TopoDS_Shape> solids, holes;
    for (const auto& id : ids) (lookHole(look, id, bodies.get(id).hole) ? holes : solids).push_back(bodies.get(id).shape);
    TopoDS_Shape s;
    bool hole = false;
    if (!solids.isEmpty()) { s = fuseAll(solids); for (const auto& h : holes) s = boolOp('-', s, h); }
    else { s = fuseAll(holes); hole = true; }
    for (const auto& id : ids) bodies.remove(id);
    Body nb{s, fid};
    nb.hole = hole;
    bodies.set(fid, nb);
  } else if (type == "move") {
    gp_Trsf t = toTrsf(m4FromJson(f.value("m").toArray()));
    for (const auto& id : strList(f.value("bodies"))) { const Body& b = need(bodies, id); bodies.set(id, b.withShape(transformed(b.shape, t))); }
  } else if (type == "copy") {
    QStringList ids = strList(f.value("bodies"));
    gp_Vec t = vec3(f.value("t"));
    for (int i = 0; i < ids.size(); i++) {
      const Body& b = need(bodies, ids[i]);
      Body nb{translated(b.shape, t), fid};
      nb.hole = b.hole; nb.from = ids[i];
      bodies.set(fid + "." + QString::number(i), nb);
    }
  } else if (type == "scale") {
    double s = num(f, "s");
    if (!(s > 0)) fail("Scale must be greater than 0");
    gp_Trsf t;
    t.SetScale(pnt3(f.value("center")), s);
    for (const auto& id : strList(f.value("bodies"))) { const Body& b = need(bodies, id); bodies.set(id, b.withShape(transformed(b.shape, t))); }
  } else if (type == "del") {
    for (const auto& id : strList(f.value("bodies"))) bodies.remove(id);
  } else if (type == "import") {
    QString key = f.value("key").toString();
    if (!imports_.contains(key)) fail("The imported STEP data is missing from this project.");
    const auto& list = imports_[key];
    for (int i = 0; i < list.size(); i++) bodies.set(i == 0 ? fid : fid + "." + QString::number(i), Body{list[i], fid});
  } else if (type == "extrude" || type == "revolve") {
    const QString sid = f.value("sketch").toString();
    if (!st.sketches.contains(sid)) fail("The sketch for this step is missing.");
    const SketchRec& sk = st.sketches[sid];
    const sk2::Plane P = sk2::planeOf(sk.plane);
    QVector<int> which;
    for (const auto& v : f.value("prof").toArray()) which << v.toInt();
    const auto R = sk2::buildProfiles(sk.ents);
    QVector<TopoDS_Shape> solids;
    if (type == "extrude") {
      const double d1 = num(f, "dist");
      if (std::fabs(d1) < 1e-6) fail("Distance cannot be 0");
      const QString mode = f.value("mode").toString("one");
      sk2::Plane from = P;
      gp_Vec v = gp_Vec(P.n) * d1;
      if (mode == "sym") from.o.Translate(gp_Vec(P.n) * (-d1 / 2));
      if (mode == "two") { const double d2 = std::fabs(num(f, "dist2")) * (d1 < 0 ? -1 : 1); from.o.Translate(gp_Vec(P.n) * -d2); v = gp_Vec(P.n) * (d1 + d2); }
      for (const auto& fc : solids::profileFaces(from, R, which)) solids << solids::extrude(fc, v);
    } else {
      gp_Pnt o = P.o;
      gp_Dir d = P.y;
      const QJsonValue ax = f.value("axis");
      if (ax.toString() == "x") d = P.x;
      else if (ax.toString() != "y") {
        const QJsonObject e = sk.ents.at(ax.isDouble() ? ax.toInt() : ax.toString().toInt()).toObject();
        if (e.value("t").toString() != "line") fail("Pick a sketch line as the axis");
        o = P.at(sk2::pt(e.value("a")));
        const gp_Vec v(o, P.at(sk2::pt(e.value("b"))));
        if (v.Magnitude() < 1e-9) fail("The axis line is too short");
        d = gp_Dir(v);
      }
      double ang = std::max(-360.0, std::min(360.0, num(f, "angle", 360)));
      if (ang == 0) ang = 360;
      for (const auto& fc : solids::profileFaces(P, R, which)) solids << solids::revolve(fc, gp_Ax1(o, d), ang);
    }
    applyOp(fuseAll(solids));
  } else if (type == "hull") {
    QStringList ids;
    for (const auto& id : strList(f.value("bodies"))) if (bodies.contains(id)) ids << id;
    if (ids.isEmpty()) fail("Pick at least one body");
    QVector<TopoDS_Shape> list;
    for (const auto& id : ids) list << bodies.get(id).shape;
    TopoDS_Shape s = solids::hull(list, f.value("smooth").toString("normal"));
    if (!f.value("keep").toBool()) for (const auto& id : ids) bodies.remove(id);
    bodies.set(fid, Body{s, fid});
  } else if (type == "text") {
    sk2::Plane P = sk2::planeOf(f.value("plane").toObject());
    const sk2::P2 at = sk2::pt(f.value("at"));
    P.o = P.at(at);
    const double depth = num(f, "depth", 2);
    if (std::fabs(depth) < 1e-6) fail("Depth cannot be 0");
    const QString op = f.value("op").toString("new");
    // cut goes into the part, everything else stands on it; both overlap the face a hair so nothing is left between
    const double lap = op == "new" ? 0 : 0.02;
    sk2::Plane from = P;
    from.o.Translate(gp_Vec(P.n) * (op == "cut" ? lap : -lap));
    const gp_Vec v = gp_Vec(P.n) * (op == "cut" ? -(depth + lap) : depth + lap);
    QVector<TopoDS_Shape> list;
    for (const auto& fc : solids::textFaces(f.value("text").toString(), f.value("font").toString("Roboto"), f.value("bold").toBool(), f.value("italic").toBool(), num(f, "size", 10), f.value("align").toString("center"), from, num(f, "turn"))) list << solids::extrude(fc, v);
    if (op == "new") applyOp(fuseTouching(list));
    else {
      // letters one by one: far quicker and safer than fusing them first
      QStringList targets;
      for (const auto& t : strList(f.value("targets"))) if (bodies.contains(t)) targets << t;
      if (targets.isEmpty()) fail("The part this text sits on is gone.");
      for (const auto& t : targets) {
        TopTools_ListOfShape args, tools;
        args.Append(bodies.get(t).shape);
        for (const auto& l : list) tools.Append(l);
        TopoDS_Shape s;
        if (op == "cut") { BRepAlgoAPI_Cut c; c.SetArguments(args); c.SetTools(tools); c.SetRunParallel(Standard_True); c.Build(); if (!c.IsDone() || c.HasErrors()) fail("The text could not be cut here."); s = c.Shape(); }
        else { BRepAlgoAPI_Fuse c; c.SetArguments(args); c.SetTools(tools); c.SetRunParallel(Standard_True); c.Build(); if (!c.IsDone() || c.HasErrors()) fail("The text could not be joined here."); c.SimplifyResult(); s = c.Shape(); }
        bodies.set(t, bodies.get(t).withShape(s));
      }
    }
  } else if (type == "loft") {
    QVector<solids::LoftSection> sec;
    for (const auto& id : strList(f.value("sketches"))) {
      if (!st.sketches.contains(id)) fail("A sketch for this blend is missing.");
      sec << solids::LoftSection{sk2::planeOf(st.sketches[id].plane), sk2::buildProfiles(st.sketches[id].ents)};
    }
    applyOp(solids::loft(sec, f.value("ruled").toBool()));
  } else if (type == "sweep") {
    const QString path = f.value("path").toString(), prof = f.value("sketch").toString();
    if (!st.sketches.contains(path)) fail("Pick a sketch to follow.");
    solids::LoftSection sec;
    const bool has = !prof.isEmpty();
    if (has) { if (!st.sketches.contains(prof)) fail("The shape sketch is missing."); sec = {sk2::planeOf(st.sketches[prof].plane), sk2::buildProfiles(st.sketches[prof].ents)}; }
    applyOp(solids::sweep(sk2::planeOf(st.sketches[path].plane), st.sketches[path].ents, has ? &sec : nullptr, num(f, "dia", 6), num(f, "wall", 0), !f.value("center").isBool() || f.value("center").toBool()));
  } else if (type == "hole") {
    const QString bid = f.value("body").toString();
    const Body& b = need(bodies, bid);
    const QJsonArray pts = f.value("points").toArray();
    if (pts.isEmpty()) fail("Click the part to place a hole");
    solids::HoleSpec h;
    h.kind = f.value("kind").toString("simple");
    h.d = num(f, "d", 3.4); h.depth = num(f, "depth", 10); h.headD = num(f, "headD", 6.5); h.headH = num(f, "headH", 3.4);
    h.pitch = num(f, "pitch", 0.5); h.loosen = num(f, "loosen", 0.1);
    h.through = f.value("through").toBool(); h.tip = !f.value("tip").isBool() || f.value("tip").toBool();
    TopTools_ListOfShape args, tools;
    args.Append(b.shape);
    for (const auto& v : pts) {
      const QJsonObject o = v.toObject();
      const gp_Vec n = vec3(o.value("n"), gp_Vec(0, 0, 1));
      for (const auto& t : solids::holeCutters(h, pnt3(o.value("p")), gp_Dir(n), b.shape)) tools.Append(t);
    }
    BRepAlgoAPI_Cut c;
    c.SetArguments(args); c.SetTools(tools); c.Build();
    if (!c.IsDone() || c.HasErrors()) fail("The hole could not be cut here.");
    TopoDS_Shape s = unwrap(c.Shape());
    if (h.kind == "thread") {
      // find the freshly drilled walls and turn them into threads
      TopTools_IndexedMapOfShape faces;
      TopExp::MapShapes(s, TopAbs_FACE, faces);
      int made = 0;
      for (const auto& v : pts) {
        const gp_Lin axis(pnt3(v.toObject().value("p")), gp_Dir(vec3(v.toObject().value("n"), gp_Vec(0, 0, 1))));
        QVector<solids::CylInfo> walls;
        for (int i = 1; i <= faces.Extent(); i++) {
          solids::CylInfo ci;
          if (!solids::cylinderOf(s, faces(i), ci) || !ci.hole || std::fabs(ci.r - h.d / 2) > 1e-6) continue;
          if (axis.Distance(ci.ax.Location()) < 1e-5 && ci.ax.Direction().IsParallel(axis.Direction(), 1e-6)) walls << ci;
        }
        for (const auto& ci : walls) { s = solids::cutThread(s, ci, h.pitch, h.loosen, 0, true, false); made++; }
      }
      if (!made) fail("The thread could not be cut here.");
    }
    bodies.set(bid, need(bodies, bid).withShape(s));
  } else if (type == "thread") {
    const QString bid = f.value("body").toString();
    const Body& b = need(bodies, bid);
    TopoDS_Shape s = b.shape;
    const auto faces = matchFaces(s, f.value("faces").toArray());
    if (faces.isEmpty()) fail("Click a round shaft or a round hole");
    QVector<solids::CylInfo> cy;
    for (const auto& fc : faces) {
      solids::CylInfo ci;
      if (!solids::cylinderOf(s, fc, ci)) fail("Threads need a round shaft or a round hole.");
      cy << ci;
    }
    for (const auto& ci : cy) s = solids::cutThread(s, ci, num(f, "pitch", 1), num(f, "loosen", 0.1), num(f, "length", 0), f.value("fromTop").toBool(), f.value("left").toBool());
    bodies.set(bid, b.withShape(s));
  } else {
    fail("Unknown step type " + type);
  }
}

RebuildOut Kernel::rebuild(const QJsonArray& feats, const QJsonObject& look) {
  QElapsedTimer timer;
  timer.start();
  QStringList keys;
  for (const auto& f : feats) keys << featureKey(f.toObject(), look);
  int start = 0;
  while (start < keys.size() && start < cache_.size() && cache_[start].key == keys[start]) start++;
  cache_.resize(start);
  State st = start > 0 ? cache_[start - 1].st : State();
  for (int i = start; i < feats.size(); i++) {
    QJsonObject f = feats[i].toObject();
    FeatStatus status{f.value("id").toString(), true, {}};
    if (!f.value("suppressed").toBool()) {
      State before = st;
      try {
        evalFeature(f, st, look);
        for (const auto& id : st.bodies.ids()) {
          Body* b = st.bodies.find(id);
          TopoDS_Shape u = unwrap(b->shape);
          if (!u.IsSame(b->shape) || u.ShapeType() != b->shape.ShapeType()) *b = b->withShape(u);
        }
      } catch (const Standard_Failure& e) {
        status.ok = false; status.err = errText(e); st = before;
      } catch (const std::exception& e) {
        status.ok = false; status.err = QString::fromUtf8(e.what()); st = before;
      } catch (...) {
        status.ok = false; status.err = "The geometry engine could not do this step."; st = before;
      }
    }
    cache_.push_back(CacheEntry{keys[i], st, status});
  }
  RebuildOut out;
  for (const auto& c : cache_) out.status.push_back(c.status);
  if (!cache_.isEmpty()) {
    State& last = cache_.last().st;
    for (const auto& id : last.bodies.ids()) {
      Body* b = last.bodies.find(id);
      if (!b->serial) b->serial = serialNext_++;
      if (!b->props) {
        try { b->props = std::make_shared<BodyProps>(props(b->shape)); } catch (...) { b->props = std::make_shared<BodyProps>(); }
      }
      BodyOut o;
      o.id = id; o.src = b->src; o.shape = b->shape; o.serial = b->serial; o.props = *b->props;
      o.hole = lookHole(look, id, b->hole);
      out.bodies.push_back(o);
    }
  }
  out.ms = timer.elapsed();
  return out;
}

TopoDS_Shape Kernel::bodyShape(const QString& id) const {
  if (cache_.isEmpty() || !cache_.last().st.bodies.contains(id)) return TopoDS_Shape();
  return cache_.last().st.bodies.get(id).shape;
}

TopoDS_Shape Kernel::bodyShapeAfter(const QString& featureId, const QString& bodyId) const {
  for (const auto& c : cache_)
    if (c.status.id == featureId) return c.st.bodies.contains(bodyId) ? c.st.bodies.get(bodyId).shape : TopoDS_Shape();
  return TopoDS_Shape();
}

QJsonObject Kernel::edgeRef(const TopoDS_Shape& edge) {
  BRepAdaptor_Curve c(TopoDS::Edge(edge));
  gp_Pnt p = c.Value(0.5 * (c.FirstParameter() + c.LastParameter()));
  return QJsonObject{{"mid", QJsonArray{p.X(), p.Y(), p.Z()}}, {"type", curveTypeName(c.GetType())}};
}

QJsonObject Kernel::faceRef(const TopoDS_Shape& body, const TopoDS_Shape& face) {
  for (const auto& f : faceInfos(body))
    if (f.face.IsSame(face)) return QJsonObject{{"c", QJsonArray{f.c.X(), f.c.Y(), f.c.Z()}}, {"n", QJsonArray{f.n.X(), f.n.Y(), f.n.Z()}}};
  return {};
}

QVector<TopoDS_Shape> Kernel::findEdges(const TopoDS_Shape& body, const QJsonArray& refs) {
  QVector<TopoDS_Shape> out;
  for (const auto& e : matchEdges(body, refs)) out.push_back(e);
  return out;
}
QVector<TopoDS_Shape> Kernel::findFaces(const TopoDS_Shape& body, const QJsonArray& refs) {
  QVector<TopoDS_Shape> out;
  for (const auto& f : matchFaces(body, refs)) out.push_back(f);
  return out;
}
QVector<TopoDS_Shape> Kernel::edgesOfFace(const TopoDS_Shape& face) {
  QVector<TopoDS_Shape> out;
  TopTools_IndexedMapOfShape map;
  TopExp::MapShapes(face, TopAbs_EDGE, map);
  for (int i = 1; i <= map.Extent(); i++) {
    const TopoDS_Edge& e = TopoDS::Edge(map(i));
    if (!BRep_Tool::Degenerated(e) && !BRep_Tool::IsClosed(e, TopoDS::Face(face))) out.push_back(e);
  }
  return out;
}

int Kernel::addStepFile(const QString& key, const QByteArray& text, QString* err) {
  if (imports_.contains(key)) return imports_[key].size();
  QTemporaryFile tmp(QDir::tempPath() + "/forgecad-XXXXXX.step");
  if (!tmp.open()) { if (err) *err = "Could not write a temporary file"; return 0; }
  tmp.write(text);
  tmp.flush();
  STEPControl_Reader reader;
  if (reader.ReadFile(tmp.fileName().toUtf8().constData()) != IFSelect_RetDone) { if (err) *err = "The file could not be read as STEP"; return 0; }
  reader.TransferRoots();
  TopoDS_Shape shp = reader.OneShape();
  QVector<TopoDS_Shape> solids;
  for (TopExp_Explorer ex(shp, TopAbs_SOLID); ex.More(); ex.Next()) solids.push_back(ex.Current());
  if (solids.isEmpty() && !shp.IsNull()) solids.push_back(shp);
  if (solids.isEmpty()) { if (err) *err = "No solids found in this STEP file"; return 0; }
  imports_.insert(key, solids);
  return solids.size();
}

bool Kernel::exportStep(const QString& path, const QStringList& ids, const QMap<QString, QString>& names,
                        const QMap<QString, QString>& colors, QStringList& warnings, QString* err) {
  if (cache_.isEmpty()) { if (err) *err = "Nothing to export"; return false; }
  const BodyMap& bodies = cache_.last().st.bodies;
  Handle(TDocStd_Document) doc;
  XCAFApp_Application::GetApplication()->NewDocument("MDTV-XCAF", doc);
  Handle(XCAFDoc_ShapeTool) shapeTool = XCAFDoc_DocumentTool::ShapeTool(doc->Main());
  Handle(XCAFDoc_ColorTool) colorTool = XCAFDoc_DocumentTool::ColorTool(doc->Main());
  int n = 0;
  for (const auto& id : ids) {
    if (!bodies.contains(id)) continue;
    TopoDS_Shape shape = bodies.get(id).shape;
    QString name = names.value(id, id);
    if (!isValid(shape)) {
      try {
        ShapeFix_Solid fix;
        if (shape.ShapeType() == TopAbs_SOLID) {
          fix.Init(TopoDS::Solid(shape));
          fix.Perform();
          TopoDS_Shape fixed = fix.Solid();
          if (!fixed.IsNull() && isValid(fixed)) shape = fixed;
          else warnings << name + " has geometry problems; check it in another CAD program.";
        } else warnings << name + " has geometry problems; check it in another CAD program.";
      } catch (...) { warnings << name + " has geometry problems; check it in another CAD program."; }
    }
    TopTools_IndexedDataMapOfShapeListOfShape emap;
    TopExp::MapShapesAndAncestors(shape, TopAbs_EDGE, TopAbs_FACE, emap);
    int nonManifold = 0, open = 0;
    for (int i = 1; i <= emap.Extent(); i++) {
      if (BRep_Tool::Degenerated(TopoDS::Edge(emap.FindKey(i)))) continue;
      int c = emap(i).Extent();
      if (c > 2) nonManifold++;
      else if (c == 1) open++;
    }
    if (nonManifold) warnings << QString("%1 has %2 non-manifold edge%3 (parts touching only along an edge). Move them apart a little or overlap them, then export again.").arg(name).arg(nonManifold).arg(nonManifold > 1 ? "s" : "");
    if (open) warnings << QString("%1 is not fully closed (%2 open edge%3).").arg(name).arg(open).arg(open > 1 ? "s" : "");
    TDF_Label label = shapeTool->AddShape(shape, Standard_False);
    TDataStd_Name::Set(label, TCollection_ExtendedString(name.toUtf8().constData(), Standard_True));
    QColor qc(colors.value(id, "#888888"));
    colorTool->SetColor(label, Quantity_Color(qc.redF(), qc.greenF(), qc.blueF(), Quantity_TOC_sRGB), XCAFDoc_ColorSurf);
    n++;
  }
  if (!n) { if (err) *err = "Nothing to export"; return false; }
  Interface_Static::SetCVal("write.step.unit", "MM");
  Interface_Static::SetCVal("write.step.schema", "AP214IS");
  STEPCAFControl_Writer writer;
  writer.SetColorMode(Standard_True);
  writer.SetNameMode(Standard_True);
  if (!writer.Transfer(doc, STEPControl_AsIs)) { if (err) *err = "The shapes could not be converted to STEP"; return false; }
  if (writer.Write(path.toUtf8().constData()) != IFSelect_RetDone) { if (err) *err = "Could not write " + path; return false; }
  return true;
}
