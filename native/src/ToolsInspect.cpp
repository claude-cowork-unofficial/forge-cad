// Measuring, cutting the view open, and getting parts ready for the 3D printer.
#include "MainWindow.h"
#include "Doc.h"
#include "Mesh.h"
#include "Overlay.h"
#include "SceneObjs.h"
#include "Settings.h"
#include "Sim.h"
#include "Theme.h"
#include "UiKit.h"
#include "Viewer.h"

#include <QAction>
#include <QApplication>
#include <QFileDialog>
#include <QFileInfo>
#include <QPainter>
#include <QRegularExpression>
#include <QSlider>
#include <QTimer>

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepGProp.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <TopoDS_Compound.hxx>
#include <GCPnts_AbscissaPoint.hxx>
#include <GProp_GProps.hxx>
#include <TopoDS.hxx>
#include <gp_Circ.hxx>
#include <gp_Cylinder.hxx>
#include <gp_Quaternion.hxx>
#include <gp_Sphere.hxx>

// ---------------- measure ----------------
namespace {
struct Measured {
  TopoDS_Shape shape;
  QString title;
  QList<QPair<QString, QString>> facts;
  bool hasCenter = false, hasDir = false, flat = false;
  gp_Pnt center;   // of a circle, cylinder, sphere, or the point itself
  gp_Dir dir;      // line direction, plane normal, or axis
  gp_Pnt mark;     // where the label goes
};

QString xyz(const gp_Pnt& p) {
  const Settings& S = Settings::get();
  return QString("%1, %2, %3").arg(fmtNum(S.toDisplay(p.X()), 3), fmtNum(S.toDisplay(p.Y()), 3), fmtNum(S.toDisplay(p.Z()), 3));
}

Measured measureShape(const TopoDS_Shape& s) {
  const Settings& S = Settings::get();
  Measured m;
  m.shape = s;
  if (s.ShapeType() == TopAbs_VERTEX) {
    m.title = "Corner";
    m.center = m.mark = BRep_Tool::Pnt(TopoDS::Vertex(s));
    m.hasCenter = true;
    m.facts << qMakePair(QString("Position"), xyz(m.center));
  } else if (s.ShapeType() == TopAbs_EDGE) {
    BRepAdaptor_Curve c(TopoDS::Edge(s));
    m.mark = c.Value((c.FirstParameter() + c.LastParameter()) / 2);
    const double len = GCPnts_AbscissaPoint::Length(c);
    if (c.GetType() == GeomAbs_Line) {
      m.title = "Straight edge";
      m.dir = c.Line().Direction();
      m.hasDir = true;
      m.facts << qMakePair(QString("Length"), S.len(len, 3));
    } else if (c.GetType() == GeomAbs_Circle) {
      const double r = c.Circle().Radius();
      const bool full = std::fabs(c.LastParameter() - c.FirstParameter()) > 2 * M_PI - 1e-6;
      m.title = full ? "Circle" : "Arc";
      m.center = c.Circle().Location();
      m.hasCenter = true;
      m.dir = c.Circle().Axis().Direction();
      m.hasDir = m.flat = true;
      m.facts << qMakePair(QString("Diameter"), S.len(2 * r, 3)) << qMakePair(QString("Radius"), S.len(r, 3)) << qMakePair(QString("Length"), S.len(len, 3)) << qMakePair(QString("Center"), xyz(m.center));
    } else {
      m.title = "Curved edge";
      m.facts << qMakePair(QString("Length"), S.len(len, 3));
    }
  } else {
    GProp_GProps g;
    BRepGProp::SurfaceProperties(s, g);
    m.mark = g.CentreOfMass();
    BRepAdaptor_Surface a(TopoDS::Face(s));
    const double area = g.Mass() / (S.units == "in" ? 645.16 : 1);
    const QString at = fmtNum(area, 2) + (S.units == "in" ? " in" : " mm") + QChar(0x00B2);
    if (a.GetType() == GeomAbs_Plane) {
      m.title = "Flat face";
      m.dir = a.Plane().Axis().Direction();
      m.hasDir = m.flat = true;
    } else if (a.GetType() == GeomAbs_Cylinder) {
      m.title = "Round face";
      const gp_Ax1 ax = a.Cylinder().Axis();
      const double t = gp_Vec(ax.Location(), m.mark).Dot(gp_Vec(ax.Direction()));
      m.center = ax.Location().Translated(gp_Vec(ax.Direction()) * t);
      m.mark = a.Value((a.FirstUParameter() + a.LastUParameter()) / 2, (a.FirstVParameter() + a.LastVParameter()) / 2);
      m.hasCenter = m.hasDir = true;
      m.dir = ax.Direction();
      m.facts << qMakePair(QString("Diameter"), S.len(2 * a.Cylinder().Radius(), 3)) << qMakePair(QString("Length"), S.len(std::fabs(a.LastVParameter() - a.FirstVParameter()), 3));
    } else if (a.GetType() == GeomAbs_Sphere) {
      m.title = "Ball face";
      m.center = a.Sphere().Location();
      m.hasCenter = true;
      m.facts << qMakePair(QString("Diameter"), S.len(2 * a.Sphere().Radius(), 3));
    } else m.title = "Curved face";
    m.facts << qMakePair(QString("Area"), at);
  }
  return m;
}
}  // namespace

void MainWindow::measureTool() {
  if (App::I().bodies.isEmpty()) { toast("Add a part first.", true); return; }
  beginTool("measure");
  hint("Click a corner, edge or face to measure it. Click a second one for the distance between them. Esc closes.");
  auto picks = std::make_shared<QVector<Measured>>();
  auto what = std::make_shared<Viewer::PickWhat>(Viewer::PickWhat{true, true, true});
  auto render = std::make_shared<std::function<void()>>();
  auto onPick = std::make_shared<std::function<void(const Viewer::SubPick&)>>();
  struct Line { bool on = false; gp_Pnt a, b; QString text; bool centers = false; gp_Pnt ca, cb; QString ctext; };
  auto line = std::make_shared<Line>();

  *render = [=]() {
    QVBoxLayout* v;
    QWidget* w = panelShell("measure", "Measure", v);
    v->addWidget(optionRow({{"all", "Anything"}, {"v", "Corners"}, {"e", "Edges"}, {"f", "Faces"}},
                           what->vertices && what->faces ? "all" : what->vertices ? "v" : what->edges ? "e" : "f", [=](QString k) {
      *what = k == "all" ? Viewer::PickWhat{true, true, true} : Viewer::PickWhat{k == "v", k == "e", k == "f"};
      viewer_->startPickAll(*what, *onPick);
      QTimer::singleShot(0, this, [=]() { if (tool_ == "measure") (*render)(); });
    }));
    if (picks->isEmpty()) v->addWidget(hintText("Click a corner, an edge or a face. Two clicks give the distance and the angle between them."));
    for (int i = 0; i < picks->size(); i++) {
      const Measured& m = picks->at(i);
      auto* t = new QLabel(QString("%1. %2").arg(i + 1).arg(m.title));
      QFont f = t->font();
      f.setBold(true);
      t->setFont(f);
      v->addWidget(t);
      auto* form = new QFormLayout;
      for (const auto& q : m.facts) { auto* l = new QLabel(q.second); l->setTextInteractionFlags(Qt::TextSelectableByMouse); form->addRow(q.first, l); }
      v->addLayout(form);
    }
    if (picks->size() == 2) {
      v->addWidget(lineRule());
      const Measured &a = picks->at(0), &b = picks->at(1);
      const Settings& S = Settings::get();
      auto* big = new QLabel(line->text);
      big->setObjectName("big");
      big->setTextInteractionFlags(Qt::TextSelectableByMouse);
      v->addWidget(hintText("Shortest distance"));
      v->addWidget(big);
      auto* form = new QFormLayout;
      const gp_Vec d(line->a, line->b);
      form->addRow("Along X, Y, Z", new QLabel(QString("%1, %2, %3").arg(fmtNum(S.toDisplay(std::fabs(d.X())), 3), fmtNum(S.toDisplay(std::fabs(d.Y())), 3), fmtNum(S.toDisplay(std::fabs(d.Z())), 3))));
      if (line->centers) form->addRow("Center to center", new QLabel(line->ctext));
      if (a.hasDir && b.hasDir) {
        double ang = a.dir.Angle(b.dir) * 180 / M_PI;
        if (a.flat != b.flat) ang = std::fabs(90 - ang);
        if (ang > 90) ang = 180 - ang;
        form->addRow("Angle", new QLabel(fmtNum(ang, 2) + QChar(0x00B0)));
      }
      v->addLayout(form);
    }
    auto* row = new QHBoxLayout;
    row->addWidget(button("Clear", [=]() { picks->clear(); line->on = line->centers = false; viewer_->overlay()->update(); viewer_->removeExtra("tool.marks"); QTimer::singleShot(0, this, [=]() { if (tool_ == "measure") (*render)(); }); }));
    row->addWidget(button("Done", [this]() { cancelTool(); }, true));
    row->addStretch(1);
    v->addLayout(row);
    v->addStretch(1);
    setPanel(w);
  };
  auto marks = [=]() {
    if (picks->isEmpty()) { viewer_->removeExtra("tool.marks"); return; }
    BRep_Builder bb;
    TopoDS_Compound c;
    bb.MakeCompound(c);
    for (const auto& m : *picks) if (m.shape.ShapeType() != TopAbs_VERTEX) bb.Add(c, m.shape);
    Handle(AIS_Shape) s = new AIS_Shape(c);
    const QColor q = Theme::accent();
    s->SetColor(Quantity_Color(q.redF(), q.greenF(), q.blueF(), Quantity_TOC_sRGB));
    s->SetWidth(4);
    s->SetDisplayMode(0);
    viewer_->showExtra("tool.marks", s, true);
  };
  *onPick = [=](const Viewer::SubPick& s) {
    if (picks->size() >= 2) picks->clear();
    try { picks->push_back(measureShape(s.shape)); } catch (const Standard_Failure&) { toast("That cannot be measured.", true); return; }
    line->on = line->centers = false;
    if (picks->size() == 2) {
      const Measured &a = picks->at(0), &b = picks->at(1);
      try {
        BRepExtrema_DistShapeShape d(a.shape, b.shape);
        if (d.IsDone() && d.NbSolution() > 0) { line->on = true; line->a = d.PointOnShape1(1); line->b = d.PointOnShape2(1); line->text = Settings::get().len(d.Value(), 3); }
      } catch (const Standard_Failure&) {}
      if (a.hasCenter && b.hasCenter) { line->centers = true; line->ca = a.center; line->cb = b.center; line->ctext = Settings::get().len(a.center.Distance(b.center), 3); }
    }
    marks();
    viewer_->overlay()->update();
    (*render)();
  };
  viewer_->overlay()->setLayer("tool.measure", [=](QPainter& p) {
    Overlay* o = viewer_->overlay();
    for (const auto& m : *picks) if (m.shape.ShapeType() == TopAbs_VERTEX) { p.setBrush(Theme::accent()); p.setPen(QPen(QColor(20, 24, 28), 1.3)); p.drawEllipse(o->at(m.center), 5, 5); }
    auto dim = [&](const gp_Pnt& a, const gp_Pnt& b, const QString& t, const QColor& c, Qt::PenStyle st) {
      if (a.Distance(b) < 1e-7) return;
      o->polyline(p, {a, b}, QPen(QColor(20, 24, 28, 200), 4.5));
      o->polyline(p, {a, b}, QPen(c, 2.2, st));
      p.setBrush(c);
      p.setPen(Qt::NoPen);
      for (const auto& q : {a, b}) p.drawEllipse(o->at(q), 3.5, 3.5);
      o->label(p, (o->at(a) + o->at(b)) / 2 + QPointF(10, 6), t);
    };
    if (picks->size() == 1 && !picks->at(0).facts.isEmpty()) o->label(p, o->at(picks->at(0).mark) + QPointF(12, 10), picks->at(0).facts[0].first + " " + picks->at(0).facts[0].second);
    if (line->centers) dim(line->ca, line->cb, "Centers " + line->ctext, QColor("#7cc0ff"), Qt::DashLine);
    if (line->on) dim(line->a, line->b, line->text, Theme::accent(), Qt::SolidLine);
  });
  toolRebuilt_ = [=]() { picks->clear(); line->on = line->centers = false; viewer_->removeExtra("tool.marks"); (*render)(); };
  (*render)();
  viewer_->startPickAll(*what, *onPick);
}

// ---------------- section view ----------------
void MainWindow::sectionTool() {
  QStringList all;
  for (const auto& b : App::I().bodies) if (!App::I().isHidden(b.id)) all << b.id;
  const Bnd_Box box = boxOf(all);
  if (box.IsVoid()) { toast("Add a part first.", true); return; }
  beginTool("section");
  hint("Drag the arrow to slide the cut. Esc closes the cut view.");
  auto c = std::make_shared<std::array<double, 6>>();
  box.Get((*c)[0], (*c)[1], (*c)[2], (*c)[3], (*c)[4], (*c)[5]);
  struct Sec { int axis = 1; double at = 0; bool flip = false; };
  auto st = std::make_shared<Sec>();
  st->at = ((*c)[1] + (*c)[4]) / 2;
  QLineEdit* pos;
  QVBoxLayout* v;
  QWidget* w = panelShell("section", "Section view", v);
  v->addWidget(hintText("Cuts the view open so you can look inside. The parts stay whole."));
  auto refresh = std::make_shared<std::function<void()>>();
  auto* form = new QFormLayout;
  auto* slide = new QSlider(Qt::Horizontal);
  slide->setRange(0, 200);
  slide->setValue(100);
  form->addRow("Cut across", optionRow({{"0", "X"}, {"1", "Y"}, {"2", "Z"}}, "1", [=](QString a) {
    st->axis = a.toInt();
    st->at = ((*c)[st->axis] + (*c)[st->axis + 3]) / 2;
    (*refresh)();
  }));
  form->addRow("Position", lenEdit(r4(st->at), [=](QJsonValue x) { st->at = x.isDouble() ? x.toDouble() : evalExpr(x.toString().mid(1), App::I().params); (*refresh)(); }, -1e300, &pos));
  form->addRow("", slide);
  form->addRow(checkRow("Show the other half", false, [=](bool b) { st->flip = b; (*refresh)(); }));
  v->addLayout(form);
  v->addWidget(button("Done", [this]() { cancelTool(); }, true), 0, Qt::AlignLeft);
  v->addStretch(1);
  setPanel(w);
  QObject::connect(slide, &QSlider::valueChanged, slide, [=](int k) { const double lo = (*c)[st->axis], hi = (*c)[st->axis + 3]; st->at = r4(lo + (hi - lo) * k / 200.0); (*refresh)(); });
  *refresh = [=]() {
    const int a = st->axis;
    gp_Pnt o(((*c)[0] + (*c)[3]) / 2, ((*c)[1] + (*c)[4]) / 2, ((*c)[2] + (*c)[5]) / 2);
    o.SetCoord(a + 1, st->at);
    const gp_Dir ax(a == 0, a == 1, a == 2);
    // the front half goes away by default, so the inside faces the usual view
    const bool back = (a == 0 || a == 2) != st->flip;
    viewer_->setSection(true, gp_Pln(o, back ? ax.Reversed() : ax));
    showNum(pos, st->at);
    { QSignalBlocker b(slide); slide->setValue(int(std::lround((st->at - (*c)[a]) / std::max(1e-9, (*c)[a + 3] - (*c)[a]) * 200))); }
    OHandle h;
    h.kind = OHandle::Arrow;
    h.size = 60;
    h.color = QColor("#ffb14d");
    gp_Pnt e = o;
    e.SetCoord(a == 2 ? 1 : 3, a == 2 ? (*c)[3] : (*c)[5]);
    h.p = e;
    h.dir = back ? ax : ax.Reversed();
    h.tip = "Drag to slide the cut";
    auto from = std::make_shared<double>(0), at0 = std::make_shared<double>(0);
    h.start = [=](QMouseEvent* ev) { *from = viewer_->axisParam(ev->position().toPoint(), e, ax); *at0 = st->at; };
    h.move = [=](QMouseEvent* ev) {
      const double q = *at0 + viewer_->axisParam(ev->position().toPoint(), e, ax) - *from;
      st->at = r4(std::max((*c)[a], std::min((*c)[a + 3], snapTo(q, docSnap() / 2))));
      viewer_->overlay()->setTag(ev->position().toPoint(), Settings::get().len(st->at));
      (*refresh)();
    };
    viewer_->overlay()->setHandles("tool", {h});
    viewer_->overlay()->setLayer("tool.section", [=](QPainter& p) {
      QVector<gp_Pnt> q;
      const int i = (a + 1) % 3, j = (a + 2) % 3;
      for (const auto& k : {std::pair(0, 0), std::pair(1, 0), std::pair(1, 1), std::pair(0, 1), std::pair(0, 0)}) {
        gp_Pnt t = o;
        const double m = 0.06;
        t.SetCoord(i + 1, k.first ? (*c)[i + 3] + ((*c)[i + 3] - (*c)[i]) * m : (*c)[i] - ((*c)[i + 3] - (*c)[i]) * m);
        t.SetCoord(j + 1, k.second ? (*c)[j + 3] + ((*c)[j + 3] - (*c)[j]) * m : (*c)[j] - ((*c)[j + 3] - (*c)[j]) * m);
        q << t;
      }
      viewer_->overlay()->polyline(p, q, QPen(Theme::accent(), 1.6));
    });
  };
  toolEnd_ << [this]() { viewer_->setSection(false); };
  (*refresh)();
}

// ---------------- 3D print ----------------
struct Printer { const char* id; const char* name; double x, y, z, exX, exY; };  // exX/exY: corner the head cannot reach (front left)
static const QVector<Printer> PRINTERS = {
    {"p1s", "Bambu Lab P1S / X1C", 256, 256, 256, 18, 28}, {"a1", "Bambu Lab A1", 256, 256, 256, 0, 0}, {"a1mini", "Bambu Lab A1 mini", 180, 180, 180, 0, 0},
    {"mk4", "Prusa MK4", 250, 210, 220, 0, 0}, {"ender3", "Creality Ender 3", 220, 220, 250, 0, 0}};
static const Printer& printerNow() { for (const auto& p : PRINTERS) if (Settings::get().printer == p.id) return p; return PRINTERS[0]; }

static QStringList printIds() {
  App& A = App::I();
  QStringList out, all;
  for (const auto& b : A.bodies) if (!b.hole && !A.isHidden(b.id)) all << b.id;
  for (const auto& id : selIds()) if (all.contains(id)) out << id;
  return out.isEmpty() ? all : out;
}

static QVector<MeshPart> meshParts(const QStringList& ids, QStringList& bad) {
  App& A = App::I();
  QVector<MeshPart> parts;
  for (const auto& id : ids) {
    const BodyOut* b = A.body(id);
    if (!b) continue;
    MeshCheck c;
    MeshPart p{A.bodyName(id), QColor(A.bodyColor(id)), exportMesh(b->shape, Settings::get().exportQuality, &c)};
    if (!c.ok()) bad << QString("%1 (%2 open, %3 shared edges)").arg(p.name).arg(c.open).arg(c.nonManifold);
    parts << p;
  }
  return parts;
}

void MainWindow::exportMesh(bool threeMf) {
  const QStringList ids = printIds();
  if (ids.isEmpty()) { toast("Nothing to export yet.", true); return; }
  QString base = App::I().doc.value("name").toString("Untitled");
  base.remove(QRegularExpression("[^A-Za-z0-9 ._-]+"));
  if (base.trimmed().isEmpty()) base = "Untitled";
  const QString ext = threeMf ? ".3mf" : ".stl";
  QString path = QFileDialog::getSaveFileName(this, threeMf ? "Export 3MF" : "Export STL", base.trimmed() + ext, threeMf ? "3MF files (*.3mf)" : "STL files (*.stl)");
  if (path.isEmpty()) return;
  if (!path.endsWith(ext, Qt::CaseInsensitive)) path += ext;
  QApplication::setOverrideCursor(Qt::WaitCursor);
  QStringList bad;
  QString err;
  const auto parts = meshParts(ids, bad);
  const Printer& pr = printerNow();
  const bool ok = !parts.isEmpty() && (threeMf ? write3mf(path, parts, pr.x, pr.y, &err) : writeStl(path, parts, &err));
  QApplication::restoreOverrideCursor();
  if (!ok) { toast("Export failed: " + err, true); return; }
  if (!bad.isEmpty()) toast("Saved, but these meshes are not watertight: " + bad.join("; "), true);
  else toast("Saved " + QFileInfo(path).fileName() + ". Watertight, ready to slice.");
}

void MainWindow::printTool() {
  if (printIds().isEmpty()) { toast("Add a part first.", true); return; }
  beginTool("print");
  hint("Click a face to lay the part flat on it. Red areas would print in the air. Esc closes.");
  struct Pr { bool overhang = true, lay = true; double limit = 45; };
  auto st = std::make_shared<Pr>();
  const QStringList want = selIds();
  auto ids = [=]() { QStringList o; for (const auto& i : want) if (App::I().body(i) && !App::I().isHole(i)) o << i; return o.isEmpty() ? printIds() : o; };
  auto render = std::make_shared<std::function<void()>>();
  auto paint = std::make_shared<std::function<void()>>();
  auto over = std::make_shared<double>(0);  // overhang area, mm2
  toolEnd_ << [this]() { viewer_->setMasked({}); };

  *paint = [=]() {
    // the printer's plate
    const Printer& pr = printerNow();
    Handle(LinesObj) L = new LinesObj();
    L->width = 2.6f;
    auto seg = [&](double x0, double y0, double x1, double y1, float r, float g, float b) { L->P.insert(L->P.end(), {float(x0), float(y0), 0.05f, float(x1), float(y1), 0.05f}); for (int k = 0; k < 2; k++) L->C.insert(L->C.end(), {r, g, b}); };
    const double X = pr.x / 2, Y = pr.y / 2;
    seg(-X, -Y, X, -Y, 1, .6f, .2f); seg(X, -Y, X, Y, 1, .6f, .2f); seg(X, Y, -X, Y, 1, .6f, .2f); seg(-X, Y, -X, -Y, 1, .6f, .2f);
    if (pr.exX > 0) { seg(-X + pr.exX, -Y, -X + pr.exX, -Y + pr.exY, .9f, .28f, .3f); seg(-X, -Y + pr.exY, -X + pr.exX, -Y + pr.exY, .9f, .28f, .3f); }
    viewer_->showExtra("tool.bed", L);
    *over = 0;
    viewer_->clearExtras("tool.over");
    if (!st->overhang) { viewer_->setMasked({}); viewer_->overlay()->clearLegend(); return; }
    QSet<QString> mask;
    const double lim = -std::sin(st->limit * M_PI / 180) - 1e-6;
    int n = 0;
    double low = 1e300;
    for (const auto& id : ids()) low = std::min(low, App::I().body(id)->props.zmin);
    for (const auto& id : ids()) {
      const BodyOut* b = App::I().body(id);
      const BodyProps& q = b->props;
      const double diag = std::sqrt(std::pow(q.xmax - q.xmin, 2) + std::pow(q.ymax - q.ymin, 2) + std::pow(q.zmax - q.zmin, 2));
      const TriMesh m = meshOf(b->shape, std::max(0.02, diag * 0.0012), 0.2);
      Handle(MeshObj) o = new MeshObj();
      const QColor c(App::I().bodyColor(id));
      for (size_t t = 0; t < m.tris(); t++) {
        gp_Pnt p[3];
        for (int k = 0; k < 3; k++) { const unsigned v = m.T[3 * t + k]; p[k] = gp_Pnt(m.V[3 * v], m.V[3 * v + 1], m.V[3 * v + 2]); }
        gp_Vec nn = gp_Vec(p[0], p[1]).Crossed(gp_Vec(p[0], p[2]));
        const double A2 = nn.Magnitude();
        if (A2 < 1e-12) continue;
        const bool onBed = std::max({p[0].Z(), p[1].Z(), p[2].Z()}) < low + 0.05;
        const bool red = !onBed && nn.Z() / A2 < lim;
        if (red) *over += A2 / 2;
        for (int k = 0; k < 3; k++) {
          const unsigned v = m.T[3 * t + k];
          o->V.insert(o->V.end(), {m.V[3 * v], m.V[3 * v + 1], m.V[3 * v + 2]});
          o->N.insert(o->N.end(), {m.N[3 * v], m.N[3 * v + 1], m.N[3 * v + 2]});
          if (red) o->C.insert(o->C.end(), {0.92f, 0.25f, 0.27f});
          else o->C.insert(o->C.end(), {float(c.redF() * 0.55 + 0.25), float(c.greenF() * 0.55 + 0.25), float(c.blueF() * 0.55 + 0.25)});
          o->T.push_back(unsigned(o->T.size()));
        }
      }
      viewer_->showExtra("tool.over" + QString::number(n++), o);
      mask << id;
    }
    // the real parts stay clickable: they are drawn see-through under the colored copy
    viewer_->setMasked(st->lay ? QSet<QString>() : mask);
    viewer_->setFaded(st->lay ? mask : QSet<QString>());
  };
  toolEnd_ << [this]() { viewer_->setFaded({}); };

  *render = [=]() {
    const Printer& pr = printerNow();
    const Settings& S = Settings::get();
    QVBoxLayout* v;
    QWidget* w = panelShell("print", "3D print", v);
    auto* form = new QFormLayout;
    Choices names;
    for (const auto& p : PRINTERS) names << qMakePair(QString(p.id), QString(p.name));
    form->addRow("Printer", comboBox(names, pr.id, [=](QString id) { Settings::get().printer = id; Settings::get().save(); (*paint)(); QTimer::singleShot(0, this, [=]() { if (tool_ == "print") (*render)(); }); }));
    v->addLayout(form);
    const Bnd_Box box = boxOf(ids());
    double x0 = 0, y0 = 0, z0 = 0, x1 = 0, y1 = 0, z1 = 0;
    if (!box.IsVoid()) box.Get(x0, y0, z0, x1, y1, z1);
    const bool fits = x1 - x0 <= pr.x && y1 - y0 <= pr.y && z1 - z0 <= pr.z;
    const bool on = x0 >= -pr.x / 2 - 1e-6 && x1 <= pr.x / 2 + 1e-6 && y0 >= -pr.y / 2 - 1e-6 && y1 <= pr.y / 2 + 1e-6 && z0 > -0.02;
    const bool corner = pr.exX > 0 && x0 < -pr.x / 2 + pr.exX && y0 < -pr.y / 2 + pr.exY;
    auto line = [&](const QString& t, int good) { auto* l = new QLabel(t); l->setWordWrap(true); l->setStyleSheet(QString("color:%1;").arg(good > 0 ? "#3fbf7f" : good < 0 ? "#ff6b70" : "#e8a93a")); v->addWidget(l); };
    line(!fits ? QString("Too big: %1 x %2 x %3 does not fit this printer.").arg(fmtNum(S.toDisplay(x1 - x0), 1), fmtNum(S.toDisplay(y1 - y0), 1), S.len(z1 - z0, 1))
               : !on ? "Fits, but it is not fully on the plate." : corner ? "It touches the corner this printer cannot use." : "Fits on the plate.", !fits ? -1 : !on || corner ? 0 : 1);
    if (std::fabs(z0) > 0.02) line(z0 > 0 ? "It floats " + S.len(z0) + " above the plate." : "It sticks " + S.len(-z0) + " below the plate.", 0);
    if (st->overhang) line(*over < 1 ? "No steep overhangs. Prints without supports." : QString("%1 cm%2 of overhang (red) needs supports.").arg(fmtNum(*over / 100, 2)).arg(QChar(0x00B2)), *over < 1 ? 1 : 0);
    double vol = 0;
    for (const auto& id : ids()) vol += App::I().body(id)->props.volume;
    const Material& mt = materialById(S.material);
    v->addWidget(hintText(QString("Solid weight in %1: %2 g. Printed with infill it is less.").arg(mt.name, fmtNum(vol * mt.rho * 1e-6, 1))));
    v->addWidget(checkRow("Click a face to lay it on the plate", st->lay, [=](bool b) { st->lay = b; (*paint)(); }));
    v->addWidget(checkRow("Show steep overhangs in red", st->overhang, [=](bool b) { st->overhang = b; (*paint)(); QTimer::singleShot(0, this, [=]() { if (tool_ == "print") (*render)(); }); }));
    auto* f2 = new QFormLayout;
    f2->addRow("Steeper than", withUnit(numEdit(st->limit, false, [=](QJsonValue x) { st->limit = std::max(5.0, std::min(89.0, x.toDouble(45))); (*paint)(); QTimer::singleShot(0, this, [=]() { if (tool_ == "print") (*render)(); }); }), "deg"));
    f2->addRow("Smoothness", optionRow({{"normal", "Normal"}, {"fine", "Fine"}, {"ultra", "Ultra"}}, S.exportQuality, [](QString q) { Settings::get().exportQuality = q; Settings::get().save(); }));
    v->addLayout(f2);
    v->addWidget(button("Center on the plate", [=]() {
      const Bnd_Box b = boxOf(ids());
      if (b.IsVoid()) return;
      double q[6];
      b.Get(q[0], q[1], q[2], q[3], q[4], q[5]);
      gp_Trsf t;
      t.SetTranslation(gp_Vec(-(q[0] + q[3]) / 2, -(q[1] + q[4]) / 2, -q[2]));
      if (t.TranslationPart().Modulus() > 1e-6) commitTransform(ids(), t); else toast("Already centered.");
    }));
    v->addWidget(lineRule());
    v->addWidget(button("Save 3MF (keeps colors)", [this]() { exportMesh(true); }, true));
    v->addWidget(button("Save STL", [this]() { exportMesh(false); }));
    v->addWidget(button("Done", [this]() { cancelTool(); }), 0, Qt::AlignLeft);
    v->addStretch(1);
    setPanel(w);
  };
  viewer_->startPickAll({false, false, true}, [=](const Viewer::SubPick& s) {
    if (!st->lay) return;
    BRepAdaptor_Surface a(TopoDS::Face(s.shape));
    if (a.GetType() != GeomAbs_Plane) { toast("Pick a flat face to lay the part on.", true); return; }
    gp_Dir n = a.Plane().Axis().Direction();
    if (!a.Plane().Direct()) n.Reverse();
    if (s.shape.Orientation() == TopAbs_REVERSED) n.Reverse();
    const QStringList group = ids().contains(s.body) ? ids() : QStringList{s.body};
    if (n.Z() < -0.999999) { toast("That face is already at the bottom."); return; }
    const Bnd_Box b = boxOf(group);
    double q[6];
    b.Get(q[0], q[1], q[2], q[3], q[4], q[5]);
    const gp_Pnt c((q[0] + q[3]) / 2, (q[1] + q[4]) / 2, (q[2] + q[5]) / 2);
    gp_Trsf r, back;
    r.SetRotation(gp_Quaternion(gp_Vec(n), gp_Vec(0, 0, -1)));
    gp_Trsf toO, fromO;
    toO.SetTranslation(gp_Vec(c, gp::Origin()));
    fromO.SetTranslation(gp_Vec(gp::Origin(), c));
    gp_Trsf t = fromO * r * toO;
    // set the clicked face on the plate
    back.SetTranslation(gp_Vec(0, 0, -a.Plane().Location().Transformed(t).Z()));
    commitTransform(group, back * t);
  });
  toolRebuilt_ = [=]() { if (ids().isEmpty()) { QTimer::singleShot(0, this, [this]() { cancelTool(); }); return; } (*paint)(); (*render)(); };
  (*paint)();
  (*render)();
}
