// Sketches and the shapes made from them: extrude, revolve, blend (loft) and sweep.
#include "MainWindow.h"
#include "Doc.h"
#include "Overlay.h"
#include "SceneObjs.h"
#include "Settings.h"
#include "Sketcher.h"
#include "Theme.h"
#include "UiKit.h"
#include "Viewer.h"

#include <QAction>
#include <QJsonDocument>
#include <QPainter>
#include <QPainterPath>
#include <QScrollArea>
#include <QSlider>
#include <QTabBar>
#include <QTimer>

#include <BRepAdaptor_Surface.hxx>
#include <TopoDS.hxx>
#include <gp_Pln.hxx>

using sk2::P2;

// ---------------- list and display ----------------
QVector<MainWindow::SketchInfo> MainWindow::sketchList(const QString& beforeId) const {
  App& A = App::I();
  QVector<SketchInfo> out;
  const QJsonArray f = A.features();
  const int end = beforeId.isEmpty() ? A.cursorIndex() : A.featureIndex(beforeId);
  for (int i = 0; i < end && i < f.size(); i++) {
    const QJsonObject o = resolveDeep(f[i], A.params).toObject();
    if (o.value("type").toString() != "sketch" || o.value("suppressed").toBool()) continue;
    SketchInfo s;
    s.id = o.value("id").toString();
    s.plane = sk2::planeOf(o.value("plane").toObject());
    s.ents = o.value("ents").toArray();
    s.region = sk2::buildProfiles(s.ents);
    out << s;
  }
  return out;
}

bool MainWindow::sketchUsed(const QString& id) const {
  for (const auto& v : App::I().features()) {
    const QJsonObject f = v.toObject();
    if (f.value("sketch").toString() == id || f.value("path").toString() == id) return true;
    for (const auto& s : f.value("sketches").toArray()) if (s.toString() == id) return true;
  }
  return false;
}

QString MainWindow::pickSketchId(const QVector<SketchInfo>& list, bool closedOnly) const {
  const QString sel = App::I().selFeature;
  QString last, lastFree;
  for (const auto& s : list) {
    if (closedOnly && s.region.profiles.isEmpty()) continue;
    if (s.id == sel) return sel;
    last = s.id;
    if (!sketchUsed(s.id)) lastFree = s.id;
  }
  return lastFree.isEmpty() ? last : lastFree;
}

void MainWindow::refreshSketches() {
  const bool drawing = sketcher_ && sketcher_->active();
  QSet<QString> keep;
  viewer_->sketchBox.SetVoid();
  for (const auto& s : sketchList()) {
    const bool sel = App::I().selFeature == s.id;
    if (drawing && s.id == sketchEditId_) continue;
    if (!showAllSketches_ && !sel && sketchUsed(s.id)) continue;
    keep << s.id;
    for (const auto& e : s.ents) for (const auto& q : sketchui::curve(e.toObject(), 30)) viewer_->sketchBox.Add(s.plane.at(q));
    const QColor acc = Theme::accent(), blue("#2f80ed"), gray("#8b96a3");
    QByteArray key = QJsonDocument(s.ents).toJson(QJsonDocument::Compact) + (sel ? acc.name().toUtf8() : QByteArray());
    for (double v : {s.plane.o.X(), s.plane.o.Y(), s.plane.o.Z(), s.plane.n.X(), s.plane.n.Y(), s.plane.x.X()}) key += QByteArray::number(v, 'f', 4) + ",";
    if (sketchKeys_.value(s.id) == key) continue;
    sketchKeys_[s.id] = key;
    Handle(LinesObj) L = new LinesObj();
    L->width = sel ? 3.2f : 2.2f;
    for (const auto& v : s.ents) {
      const QJsonObject e = v.toObject();
      const bool cons = e.value("cons").toBool();
      const QColor c = sel ? acc : cons ? gray : blue;
      const auto pts = sketchui::curve(e);
      for (int i = 0; i + 1 < pts.size(); i++) {
        if (cons && i % 2 && pts.size() > 3) continue;
        for (const auto& q : {pts[i], pts[i + 1]}) {
          const gp_Pnt p = s.plane.at(q);
          L->P.insert(L->P.end(), {float(p.X()), float(p.Y()), float(p.Z())});
          L->C.insert(L->C.end(), {float(c.redF()), float(c.greenF()), float(c.blueF())});
        }
      }
    }
    viewer_->showExtra("sk." + s.id, L);
  }
  for (const auto& k : sketchKeys_.keys()) if (!keep.contains(k)) { viewer_->removeExtra("sk." + k); sketchKeys_.remove(k); }
}

static double screenDist(const QPointF& p, const QPointF& a, const QPointF& b) {
  const QPointF d = b - a, q = p - a;
  const double l2 = d.x() * d.x() + d.y() * d.y();
  const double t = l2 > 0 ? std::max(0.0, std::min(1.0, (q.x() * d.x() + q.y() * d.y()) / l2)) : 0;
  return std::hypot(q.x() - t * d.x(), q.y() - t * d.y());
}
// nearest curve of a sketch, or -1
static int curveAt(Overlay* o, const sk2::Plane& P, const QJsonArray& ents, const QPoint& pos, double reach, double* dist = nullptr) {
  int best = -1;
  for (int i = 0; i < ents.size(); i++) {
    const auto pts = sketchui::curve(ents[i].toObject());
    for (int k = 0; k + 1 < pts.size(); k++) {
      const double d = screenDist(pos, o->at(P.at(pts[k])), o->at(P.at(pts[k + 1])));
      if (d < reach) { reach = d; best = i; }
    }
  }
  if (dist) *dist = reach;
  return best;
}

QString MainWindow::sketchAt(const QPoint& pos) const {
  QString best;
  double reach = 8;
  viewer_->overlay()->syncCamera();
  for (const auto& s : sketchList()) {
    if (!sketchKeys_.contains(s.id)) continue;
    double d;
    if (curveAt(viewer_->overlay(), s.plane, s.ents, pos, reach, &d) >= 0) { best = s.id; reach = d; }
  }
  return best;
}

QWidget* MainWindow::sketchPanel(const QString& id) {
  App& A = App::I();
  QVBoxLayout* v;
  QWidget* w = panelShell("sketch", A.featureName(A.featureById(id)), v);
  for (const auto& s : sketchList()) {
    if (s.id != id) continue;
    const int c = s.ents.size(), n = s.region.profiles.size();
    v->addWidget(hintText(QString("%1 curve%2, %3 closed shape%4.").arg(c).arg(c == 1 ? "" : "s").arg(n).arg(n == 1 ? "" : "s")));
    v->addWidget(button("Edit sketch", [this, id]() { editFeature(id); }, true));
    if (n) {
      v->addWidget(button("Extrude", [this, id]() { extrudeTool({}, id); }));
      v->addWidget(button("Revolve", [this, id]() { revolveTool({}, id); }));
    }
    v->addWidget(button("Sweep along it", [this, id]() { sweepTool({}, id); }));
  }
  v->addWidget(button("Delete", [id]() { App::I().deleteFeature(id); }));
  v->addStretch(1);
  return w;
}

// ---------------- drawing a sketch ----------------
static bool planarFace(const TopoDS_Shape& s, gp_Pnt& c, gp_Dir& n) {
  if (s.IsNull() || s.ShapeType() != TopAbs_FACE) return false;
  BRepAdaptor_Surface a(TopoDS::Face(s));
  if (a.GetType() != GeomAbs_Plane) return false;
  const gp_Pln pl = a.Plane();
  c = pl.Location();
  n = pl.Axis().Direction();
  if (!pl.Direct()) n.Reverse();
  if (s.Orientation() == TopAbs_REVERSED) n.Reverse();
  return true;
}

void MainWindow::startSketch() {
  beginTool("sketchplane");
  hint("Click a flat face of a part, or click the plate, to draw there. Or choose a plane on the right.");
  QVBoxLayout* v;
  QWidget* w = panelShell("sketch", "New sketch", v);
  v->addWidget(hintText("Where do you want to draw? Click a flat face or the plate in the 3D view, or pick a plane:"));
  auto off = std::make_shared<double>(0);
  auto* row = new QHBoxLayout;
  for (auto [key, name] : QVector<QPair<QString, QString>>{{"XY", "Top"}, {"XZ", "Front"}, {"YZ", "Side"}}) {
    const QString k = key;
    row->addWidget(button(name, [this, k, off]() { sketchOn_.clear(); openSketch(sk2::standardPlane(k, *off), {}); }));
  }
  v->addLayout(row);
  auto* form = new QFormLayout;
  form->addRow("Plane offset", lenEdit(0, [off](QJsonValue x) { *off = x.isDouble() ? x.toDouble() : evalExpr(x.toString().mid(1), App::I().params); }));
  v->addLayout(form);
  v->addWidget(button("Cancel", [this]() { cancelTool(); }), 0, Qt::AlignLeft);
  v->addStretch(1);
  setPanel(w);
  viewer_->startPickAll({false, false, true}, [this](const Viewer::SubPick& s) {
    gp_Pnt c;
    gp_Dir n;
    if (!planarFace(s.shape, c, n)) { toast("That face is curved. Pick a flat one.", true); return; }
    sketchOn_ = s.body;
    const gp_Pnt at = s.point;
    openSketch(sk2::facePlane(c, n), {}, &at);
  }, [this](const QPoint& pos) {
    gp_Pnt p;
    if (!viewer_->planeHit(pos, 0, p)) return;
    sketchOn_.clear();
    openSketch(sk2::standardPlane("XY", 0), {}, &p);
  });
}

void MainWindow::openSketch(const QJsonObject& plane, const QString& editId, const gp_Pnt* focus) {
  gp_Pnt keep;
  if (focus) keep = *focus;
  cancelTool();
  App& A = App::I();
  A.sel.clear();
  A.selFeature.clear();
  emit A.selectionChanged();
  viewer_->setGizmo("");
  tool_ = "sketch";
  sketchEditId_ = editId;
  if (!editId.isEmpty()) { A.stopAfter = editId; A.rebuild(); }
  QSet<QString> all;
  for (const auto& b : A.bodies) all << b.id;
  viewer_->setFaded(all);
  sketcher_->begin(plane, editId.isEmpty() ? QJsonArray() : A.featureById(editId).value("ents").toArray(), focus ? &keep : nullptr);
  if (tabs_->tabText(0) != "Sketch") { QSignalBlocker b(tabs_); tabs_->insertTab(0, "Sketch"); }
  tabs_->setCurrentIndex(0);
  tab_ = "Sketch";
  updateCommandStates();
  renderRibbon();
  renderSketchPanel();
  refreshSketches();
}

void MainWindow::cancelSketch() {
  if (!sketcher_ || !sketcher_->active()) return;
  sketcher_->end();
  viewer_->setFaded({});
  tool_.clear();
  sketchEditId_.clear();
  if (!App::I().stopAfter.isEmpty()) { App::I().stopAfter.clear(); App::I().rebuild(); }
  { QSignalBlocker b(tabs_); if (tabs_->tabText(0) == "Sketch") tabs_->removeTab(0); tabs_->setCurrentIndex(0); }
  tab_ = tabs_->tabText(0);
  updateCommandStates();
  renderRibbon();
  refreshSketches();
  refreshPanel();
  hint({});
}

void MainWindow::finishSketch(const QString& then) {
  if (!sketcher_->active()) return;
  App& A = App::I();
  const QJsonArray ents = sketcher_->ents();
  if (ents.isEmpty()) { cancelSketch(); toast("Nothing was drawn, so no sketch was kept."); return; }
  if (!then.isEmpty() && then != "sweep" && sketcher_->shapeCount() == 0) {
    toast("The curves do not close into a shape yet. End points have to meet.", true);
    return;
  }
  const QJsonObject plane = sketcher_->planeJson();
  QString id = sketchEditId_;
  const QString on = sketchOn_;
  cancelSketch();
  if (!id.isEmpty()) {
    QJsonObject f = A.featureById(id);
    if (f.value("ents").toArray() != ents) { f["ents"] = ents; A.replaceFeature(f); }
  } else {
    id = A.uid();
    QJsonObject f{{"id", id}, {"type", "sketch"}, {"plane", plane}, {"ents", ents}};
    if (!on.isEmpty()) f["on"] = on;
    A.addFeature(f);
  }
  A.selFeature = id;
  emit A.selectionChanged();
  refreshTimeline();
  if (then == "extrude") extrudeTool({}, id);
  else if (then == "revolve") revolveTool({}, id);
  else if (then == "sweep") sweepTool({}, id);
}

void MainWindow::renderSketchPanel() {
  if (!sketcher_ || !sketcher_->active()) return;
  const Settings& S = Settings::get();
  QVBoxLayout* v;
  QWidget* w = panelShell("sketch", sketchEditId_.isEmpty() ? "Draw a sketch" : "Edit sketch", v);
  const int n = sketcher_->shapeCount();
  auto* info = hintText(QString());
  info->setObjectName("skinfo");
  info->setText(sketcher_->ents().isEmpty() ? "Pick a drawing tool above and click on the grid." : n ? QString("%1 closed shape%2, ready to extrude.").arg(n).arg(n == 1 ? "" : "s") : "No closed shape yet. Extrude needs curves that meet at their ends.");
  v->addWidget(info);
  const int i = sketcher_->selected();
  auto* form = new QFormLayout;
  if (i >= 0) {
    const QJsonObject e = sketcher_->ents()[i].toObject();
    const QString t = e.value("t").toString();
    auto* head = new QLabel(sketchui::entName(e));
    QFont bf = head->font();
    bf.setBold(true);
    head->setFont(bf);
    v->addWidget(head);
    auto num = [](const QJsonValue& x) { return x.isDouble() ? x.toDouble() : evalExpr(x.toString().mid(1), App::I().params); };
    auto J = [](const P2& p) { return QJsonArray{r4(p.x()), r4(p.y())}; };
    const P2 a = sk2::pt(e.value("a")), b = sk2::pt(e.value("b")), c = sk2::pt(e.value("c"));
    auto point = [&](const QString& label, const QString& key, const P2& p) {
      auto* row = new QWidget;
      auto* l = new QHBoxLayout(row);
      l->setContentsMargins(0, 0, 0, 0);
      for (int k = 0; k < 2; k++)
        l->addWidget(numEdit(k ? p.y() : p.x(), true, [this, key, k, p, num, J](QJsonValue x) { P2 q = p; (k ? q.ry() : q.rx()) = num(x); sketcher_->patchSelected({{key, J(q)}}); }));
      form->addRow(label, withUnit(row, S.lenUnit()));
    };
    if (t == "line" || t == "slot") {
      const P2 d = b - a;
      const double L = std::hypot(d.x(), d.y()), w0 = std::atan2(d.y(), d.x());
      form->addRow("Length", lenEdit(r4(L), [=](QJsonValue x) { sketcher_->patchSelected({{"b", J(a + P2(std::cos(w0), std::sin(w0)) * num(x))}}); }, 1e-3));
      form->addRow("Angle", withUnit(numEdit(r4(w0 * 180 / M_PI), false, [=](QJsonValue x) { const double q = num(x) * M_PI / 180; sketcher_->patchSelected({{"b", J(a + P2(std::cos(q), std::sin(q)) * L)}}); }), "deg"));
      if (t == "slot") form->addRow("Width", lenEdit(e.value("w"), [=](QJsonValue x) { sketcher_->patchSelected({{"w", r4(num(x))}}); }, 1e-3));
      point("Start", "a", a);
      point("End", "b", b);
    } else if (t == "circle") {
      form->addRow("Diameter", lenEdit(r4(e.value("r").toDouble() * 2), [=](QJsonValue x) { sketcher_->patchSelected({{"r", r4(num(x) / 2)}}); }, 1e-3));
      point("Center", "c", c);
    } else if (t == "poly") {
      form->addRow("Diameter", lenEdit(r4(e.value("r").toDouble() * 2), [=](QJsonValue x) { sketcher_->patchSelected({{"r", r4(num(x) / 2)}}); }, 1e-3));
      form->addRow("Sides", numEdit(e.value("n"), false, [=](QJsonValue x) { sketcher_->patchSelected({{"n", std::max(3, int(num(x)))}}); }, 3));
      form->addRow("Turn", withUnit(numEdit(e.value("rot"), false, [=](QJsonValue x) { sketcher_->patchSelected({{"rot", r4(num(x))}}); }), "deg"));
      point("Center", "c", c);
    } else if (t == "rect") {
      const double x0 = std::min(a.x(), b.x()), y0 = std::min(a.y(), b.y());
      form->addRow("Width", lenEdit(r4(std::fabs(b.x() - a.x())), [=](QJsonValue x) { sketcher_->patchSelected({{"a", J(P2(x0, a.y()))}, {"b", J(P2(x0 + num(x), b.y()))}}); }, 1e-3));
      form->addRow("Height", lenEdit(r4(std::fabs(b.y() - a.y())), [=](QJsonValue x) { sketcher_->patchSelected({{"a", J(P2(a.x(), y0))}, {"b", J(P2(b.x(), y0 + num(x)))}}); }, 1e-3));
      point("Corner", "a", a);
    } else if (t == "arc") {
      point("Start", "a", a);
      point("End", "b", b);
      point("Through", "m", sk2::pt(e.value("m")));
    }
    v->addLayout(form);
    auto* row = new QHBoxLayout;
    row->addWidget(button(e.value("cons").toBool() ? "Make solid line" : "Make guide line", [this]() { sketcher_->toggleConstruction(); }));
    row->addWidget(button("Delete", [this]() { sketcher_->deleteSelected(); }));
    v->addLayout(row);
  } else if (sketcher_->tool() == "poly") {
    form->addRow("Sides", numEdit(sketcher_->sides(), false, [this](QJsonValue x) { sketcher_->setSides(x.isDouble() ? int(x.toDouble()) : 6); }, 3));
    v->addLayout(form);
  }
  v->addWidget(checkRow("Guide lines (not part of the shape)", sketcher_->construction(), [this](bool b) { if (b != sketcher_->construction()) sketcher_->toggleConstruction(); }));
  v->addWidget(lineRule());
  auto* ex = button("Extrude", [this]() { finishSketch("extrude"); }, true);
  ex->setObjectName("skextrude");
  auto* rv = button("Revolve", [this]() { finishSketch("revolve"); });
  rv->setObjectName("skrevolve");
  ex->setEnabled(n > 0);
  rv->setEnabled(n > 0);
  auto* r1 = new QHBoxLayout;
  r1->addWidget(ex);
  r1->addWidget(rv);
  v->addLayout(r1);
  auto* r2 = new QHBoxLayout;
  r2->addWidget(button("Cancel", [this]() { cancelSketch(); }));
  r2->addWidget(button("Finish", [this]() { finishSketch(); }));
  v->addLayout(r2);
  v->addStretch(1);
  setPanel(w);
}

void MainWindow::renderSketchInfo() {
  if (!sketcher_->active()) return;
  if (sketcher_->selected() >= 0) { renderSketchPanel(); return; }
  QWidget* w = panelArea_->widget();
  if (!w) return;
  const int n = sketcher_->shapeCount();
  if (auto* l = w->findChild<QLabel*>("skinfo"))
    l->setText(sketcher_->ents().isEmpty() ? "Pick a drawing tool above and click on the grid." : n ? QString("%1 closed shape%2, ready to extrude.").arg(n).arg(n == 1 ? "" : "s") : "No closed shape yet. Extrude needs curves that meet at their ends.");
  for (const char* k : {"skextrude", "skrevolve"}) if (auto* b = w->findChild<QPushButton*>(k)) b->setEnabled(n > 0);
}

// ---------------- shared by extrude and revolve ----------------
namespace {
struct PickState {
  QString sid;
  QSet<int> chosen;    // shapes to use
  int hover = -1;
  QString hoverSid;
};
int allOf(const sk2::Region& r) { return int(r.profiles.size()); }
QSet<int> usual(const sk2::Region& r) { QSet<int> o; for (int i = 0; i < r.profiles.size(); i++) if (!r.profiles[i].inner) o << i; return o; }
// the usual choice is stored as an empty list, so it keeps up when the sketch changes
QJsonArray profList(const QSet<int>& chosen, const sk2::Region& r) {
  QJsonArray a;
  if (chosen == usual(r)) return a;
  QList<int> l = chosen.values();
  std::sort(l.begin(), l.end());
  for (int i : l) a.append(i);
  return a;
}
P2 centerOf(const sk2::Region& R, const QSet<int>& chosen) {
  P2 c;
  double a = 0;
  for (int i : chosen) {
    if (i >= R.profiles.size()) continue;
    const auto& poly = R.loops[R.profiles[i].outer].poly;
    P2 m;
    for (const auto& p : poly) m += p;
    const double k = std::max(1e-9, std::fabs(R.profiles[i].area));
    c += m / std::max<double>(1, poly.size()) * k;
    a += k;
  }
  return a > 0 ? c / a : c;
}
QPainterPath regionPath(Overlay* o, const sk2::Plane& P, const sk2::Region& R, int i) {
  QPainterPath path;
  path.setFillRule(Qt::OddEvenFill);
  auto add = [&](int li) { QPolygonF q; for (const auto& s : R.loops[li].poly) q << o->at(P.at(s)); path.addPolygon(q); path.closeSubpath(); };
  add(R.profiles[i].outer);
  for (int h : R.profiles[i].holes) add(h);
  return path;
}
Choices opChoices() { return {{"new", "New part"}, {"join", "Join to the part"}, {"cut", "Cut from the part"}, {"intersect", "Keep only the overlap"}}; }
}  // namespace

// Which closed shape of which sketch is under the mouse
template <class List>
static bool regionAt(Viewer* v, const List& list, const QPoint& pos, QString& sid, int& prof) {
  double best = 1e300;
  bool ok = false;
  const gp_Lin ray = v->rayAt(pos);
  for (const auto& s : list) {
    gp_Pnt p;
    if (!v->hitPlane(pos, gp_Pln(s.plane.o, s.plane.n), p)) continue;
    const int i = sk2::profileAt(s.region, s.plane.to2(p));
    if (i < 0) continue;
    const double d = gp_Vec(ray.Location(), p).Dot(gp_Vec(ray.Direction()));
    if (d < best - 1e-6) { best = d; sid = s.id; prof = i; ok = true; }
  }
  return ok;
}

void MainWindow::extrudeTool(const QString& editId, const QString& sketchId) {
  App& A = App::I();
  const auto list = sketchList(editId);
  const QString first = !sketchId.isEmpty() ? sketchId : editId.isEmpty() ? pickSketchId(list, true) : A.featureById(editId).value("sketch").toString();
  if (first.isEmpty()) { startSketch(); toast("Draw a closed shape first, then extrude it."); return; }
  const QJsonObject f = !editId.isEmpty() ? A.featureById(editId)
                                          : QJsonObject{{"id", A.uid()}, {"type", "extrude"}, {"sketch", first}, {"prof", QJsonArray()}, {"dist", 10}, {"mode", "one"}, {"dist2", 5}, {"op", "new"}};
  auto st = std::make_shared<PickState>();
  st->sid = first;
  auto info = [list](const QString& id) -> const SketchInfo* { for (const auto& s : list) if (s.id == id) return &s; return nullptr; };
  if (const auto* s = info(first)) {
    for (const auto& v : f.value("prof").toArray()) st->chosen << v.toInt();
    if (st->chosen.isEmpty()) st->chosen = usual(s->region);
  } else { toast("The sketch of this step is missing.", true); return; }
  auto userOp = std::make_shared<bool>(!editId.isEmpty());

  featureDialog("extrude", editId.isEmpty() ? "Extrude" : "Edit extrude", f, [=](QJsonObject& w, QFormLayout* form, std::function<void()> changed) {
    auto* wp = &w;
    showAllSketches_ = true;
    refreshSketches();
    toolEnd_ << [this]() { showAllSketches_ = false; refreshSketches(); };
    form->addRow(hintText("Click the blue shapes to add or remove them. Drag the arrow to set the height."));
    auto* count = new QLabel;
    form->addRow("Shapes", count);
    auto numOf = [](const QJsonValue& v) { return v.isDouble() ? v.toDouble() : evalExpr(v.toString().mid(1), App::I().params); };
    QLineEdit *dist, *dist2;
    auto refresh = std::make_shared<std::function<void()>>();
    form->addRow("Distance", lenEdit(w.value("dist"), [=](QJsonValue v) { if (std::fabs(numOf(v)) < 1e-9) return; (*wp)["dist"] = v; (*refresh)(); }, -1e300, &dist));
    auto* mode = optionRow({{"one", "One side"}, {"sym", "Both, even"}, {"two", "Two sides"}}, w.value("mode").toString("one"), [wp, form, refresh](QString v) {
      (*wp)["mode"] = v;
      form->setRowVisible(3, v == "two");
      (*refresh)();
    });
    QWidget* rowDist2 = lenEdit(w.value("dist2"), [wp, refresh](QJsonValue v) { (*wp)["dist2"] = v; (*refresh)(); }, 0, &dist2);
    form->addRow("Other side", rowDist2);
    form->setRowVisible(3, w.value("mode").toString() == "two");
    form->addRow(mode);
    auto* op = comboBox(opChoices(), w.value("op").toString("new"), [wp, userOp, refresh](QString v) { (*wp)["op"] = v; *userOp = true; (*refresh)(); });
    form->addRow("Result", op);

    *refresh = [=]() {
      const auto* s = info(st->sid);
      if (!s) return;
      const double d = numOf(wp->value("dist"));
      if (!*userOp) {
        // a sketch on a part grows it outward and cuts it inward
        const bool onPart = !App::I().featureById(st->sid).value("on").toString().isEmpty();
        const QString o = !onPart ? "new" : d < 0 ? "cut" : "join";
        if (wp->value("op").toString() != o) { (*wp)["op"] = o; QSignalBlocker b(op); op->setCurrentIndex(op->findData(o)); }
      }
      const int all = allOf(s->region);
      count->setText(st->chosen.isEmpty() ? "Click one" : QString("%1 of %2").arg(st->chosen.size()).arg(all));
      (*wp)["prof"] = s ? profList(st->chosen, s->region) : QJsonArray();
      (*wp)["sketch"] = st->sid;
      // the arrow
      const bool sym = wp->value("mode").toString() == "sym";
      const gp_Pnt base = s->plane.at(centerOf(s->region, st->chosen));
      const gp_Dir n = s->plane.n;
      OHandle h;
      h.kind = OHandle::Arrow;
      h.size = 58;
      h.color = QColor("#ffb14d");
      h.p = base.Translated(gp_Vec(n) * (sym ? d / 2 : d));
      h.dir = d < 0 ? n.Reversed() : n;
      h.tip = "Drag to set the height";
      auto from = std::make_shared<double>(0), d0 = std::make_shared<double>(d);
      h.start = [=](QMouseEvent* e) { *from = viewer_->axisParam(e->position().toPoint(), base, n); *d0 = d; };
      h.move = [=](QMouseEvent* e) {
        double q = *d0 + (viewer_->axisParam(e->position().toPoint(), base, n) - *from) * (sym ? 2 : 1);
        q = snapTo(q, docSnap());
        if (std::fabs(q) < 1e-6 || std::fabs(q - numOf(wp->value("dist"))) < 1e-9) return;
        (*wp)["dist"] = r4(q);
        showNum(dist, q);
        viewer_->overlay()->setTag(e->position().toPoint(), Settings::get().len(q));
        (*refresh)();
      };
      h.end = [refresh](bool) { (*refresh)(); };
      viewer_->overlay()->setHandles("tool", {h});
      changed();
    };
    viewer_->overlay()->setLayer("tool.shapes", [=](QPainter& p) {
      Overlay* o = viewer_->overlay();
      for (const auto& s : list) {
        if (s.id != st->sid && sketchUsed(s.id) && s.id != st->hoverSid) continue;
        for (int i = 0; i < allOf(s.region); i++) {
          const bool on = s.id == st->sid && st->chosen.contains(i), hv = s.id == st->hoverSid && i == st->hover;
          const auto path = regionPath(o, s.plane, s.region, i);
          p.fillPath(path, on ? QColor(59, 156, 255, hv ? 150 : 95) : QColor(150, 175, 200, hv ? 120 : 45));
          p.setPen(QPen(on ? QColor("#7cc0ff") : QColor(150, 175, 200, 160), hv ? 2.4 : 1.3));
          p.drawPath(path);
        }
      }
    });
    viewer_->toolHover = [=](QMouseEvent* e) {
      QString sid;
      int i = -1;
      regionAt(viewer_, list, e->position().toPoint(), sid, i);
      if (sid != st->hoverSid || i != st->hover) { st->hoverSid = sid; st->hover = i; viewer_->overlay()->update(); }
    };
    viewer_->startPickAll({false, false, false}, nullptr, [=](const QPoint& pos) {
      QString sid;
      int i = -1;
      if (!regionAt(viewer_, list, pos, sid, i)) return;
      if (sid != st->sid) { st->sid = sid; st->chosen = {i}; }
      else if (st->chosen.contains(i)) st->chosen.remove(i);
      else st->chosen << i;
      (*refresh)();
    });
    dlgNotReady_ = [st](const QJsonObject&) { return st->chosen.isEmpty() ? QString("Click at least one closed shape first.") : QString(); };
    (*refresh)();
  }, editId, editId.isEmpty() ? "OK" : "Save");
  hint("Drag the arrow to set the height. Click shapes to add or remove them. Enter finishes, Esc cancels.");
}

void MainWindow::revolveTool(const QString& editId, const QString& sketchId) {
  App& A = App::I();
  const auto list = sketchList(editId);
  const QString first = !sketchId.isEmpty() ? sketchId : editId.isEmpty() ? pickSketchId(list, true) : A.featureById(editId).value("sketch").toString();
  if (first.isEmpty()) { startSketch(); toast("Draw half of the outline first, beside the axis it should spin around."); return; }
  auto info = [list](const QString& id) -> const SketchInfo* { for (const auto& s : list) if (s.id == id) return &s; return nullptr; };
  const SketchInfo* s0 = info(first);
  if (!s0) { toast("The sketch of this step is missing.", true); return; }
  // a guide line is the natural axis, then a side of the shape lying on X or Y
  auto axisFor = [](const SketchInfo& s) -> QJsonValue {
    for (int i = 0; i < s.ents.size(); i++) { const QJsonObject e = s.ents[i].toObject(); if (e.value("t").toString() == "line" && e.value("cons").toBool()) return i; }
    double x0 = 1e9, x1 = -1e9, y0 = 1e9, y1 = -1e9;
    for (const auto& l : s.region.loops) for (const auto& p : l.poly) { x0 = std::min(x0, p.x()); x1 = std::max(x1, p.x()); y0 = std::min(y0, p.y()); y1 = std::max(y1, p.y()); }
    if (x0 >= -1e-6 || x1 <= 1e-6) return "y";
    if (y0 >= -1e-6 || y1 <= 1e-6) return "x";
    for (int i = 0; i < s.ents.size(); i++) if (s.ents[i].toObject().value("t").toString() == "line") return i;
    return "y";
  };
  const QJsonObject f = !editId.isEmpty() ? A.featureById(editId)
                                          : QJsonObject{{"id", A.uid()}, {"type", "revolve"}, {"sketch", first}, {"prof", QJsonArray()}, {"axis", axisFor(*s0)}, {"angle", 360}, {"op", "new"}};
  auto st = std::make_shared<PickState>();
  st->sid = first;
  for (const auto& v : f.value("prof").toArray()) st->chosen << v.toInt();
  if (st->chosen.isEmpty()) st->chosen = usual(s0->region);

  featureDialog("revolve", editId.isEmpty() ? "Revolve" : "Edit revolve", f, [=](QJsonObject& w, QFormLayout* form, std::function<void()> changed) {
    auto* wp = &w;
    showAllSketches_ = true;
    refreshSketches();
    toolEnd_ << [this]() { showAllSketches_ = false; refreshSketches(); };
    form->addRow(hintText("Click a line to spin around it. Click a shape to add or remove it."));
    auto* axis = new QComboBox;
    auto* count = new QLabel;
    form->addRow("Shapes", count);
    form->addRow("Spin around", axis);
    auto fillAxis = [=]() {
      QSignalBlocker b(axis);
      axis->clear();
      axis->addItem("Sketch X axis (red)", "x");
      axis->addItem("Sketch Y axis (green)", "y");
      const auto* s = info(st->sid);
      for (int i = 0; s && i < s->ents.size(); i++) {
        const QJsonObject e = s->ents[i].toObject();
        if (e.value("t").toString() == "line") axis->addItem(QString("%1 %2").arg(e.value("cons").toBool() ? "Guide line" : "Line").arg(i + 1), i);
      }
      const QJsonValue v = wp->value("axis");
      axis->setCurrentIndex(std::max(0, axis->findData(v.isDouble() ? QVariant(v.toInt()) : QVariant(v.toString()))));
    };
    auto apply = [=]() {
      const auto* s = info(st->sid);
      const int all = s ? allOf(s->region) : 0;
      count->setText(st->chosen.isEmpty() ? "Click one" : QString("%1 of %2").arg(st->chosen.size()).arg(all));
      (*wp)["prof"] = s ? profList(st->chosen, s->region) : QJsonArray();
      (*wp)["sketch"] = st->sid;
      viewer_->overlay()->update();
      changed();
    };
    QObject::connect(axis, &QComboBox::currentIndexChanged, axis, [=]() { const QVariant d = axis->currentData(); (*wp)["axis"] = d.typeId() == QMetaType::Int ? QJsonValue(d.toInt()) : QJsonValue(d.toString()); apply(); });
    fillAxis();
    auto* ang = numEdit(w.value("angle"), false, [=](QJsonValue v) { (*wp)["angle"] = v; changed(); });
    form->addRow("Angle", withUnit(ang, "deg"));
    auto* sl = new QSlider(Qt::Horizontal);
    sl->setRange(-72, 72);
    sl->setValue(int(w.value("angle").toDouble(360) / 5));
    QObject::connect(sl, &QSlider::valueChanged, sl, [ang](int v) { if (v) setNum(ang, v * 5, false); });
    form->addRow("", sl);
    form->addRow("Result", comboBox(opChoices(), w.value("op").toString("new"), [=](QString v) { (*wp)["op"] = v; changed(); }));
    viewer_->overlay()->setLayer("tool.shapes", [=](QPainter& p) {
      Overlay* o = viewer_->overlay();
      const auto* s = info(st->sid);
      if (!s) return;
      for (int i = 0; i < allOf(s->region); i++) {
        const auto path = regionPath(o, s->plane, s->region, i);
        p.fillPath(path, st->chosen.contains(i) ? QColor(59, 156, 255, 70) : QColor(150, 175, 200, 45));
      }
      // the axis, drawn long
      const QJsonValue ax = wp->value("axis");
      P2 a(0, 0), d = ax.toString() == "x" ? P2(1, 0) : P2(0, 1);
      if (ax.isDouble()) { const QJsonObject e = s->ents.at(ax.toInt()).toObject(); a = sk2::pt(e.value("a")); d = sk2::pt(e.value("b")) - a; d /= std::max(1e-9, std::hypot(d.x(), d.y())); }
      const double L = 400 * viewer_->pixelSize(s->plane.at(a));
      QPen pen(Theme::accent(), 2.4);
      pen.setDashPattern({8, 4, 2, 4});
      o->polyline(p, {s->plane.at(a - d * L), s->plane.at(a + d * L)}, pen);
    });
    viewer_->startPickAll({false, false, false}, nullptr, [=](const QPoint& pos) {
      viewer_->overlay()->syncCamera();
      if (const auto* s = info(st->sid)) {
        const int c = curveAt(viewer_->overlay(), s->plane, s->ents, pos, 8);
        if (c >= 0 && s->ents[c].toObject().value("t").toString() == "line") { (*wp)["axis"] = c; fillAxis(); apply(); return; }
      }
      QString sid;
      int i = -1;
      if (!regionAt(viewer_, list, pos, sid, i)) return;
      if (sid != st->sid) { st->sid = sid; st->chosen = {i}; (*wp)["axis"] = axisFor(*info(sid)); fillAxis(); }
      else if (st->chosen.contains(i)) st->chosen.remove(i);
      else st->chosen << i;
      apply();
    });
    dlgNotReady_ = [st](const QJsonObject&) { return st->chosen.isEmpty() ? QString("Click at least one closed shape first.") : QString(); };
    apply();
  }, editId, editId.isEmpty() ? "OK" : "Save");
  hint("Click a line to spin around it. Enter finishes, Esc cancels.");
}

// ---------------- loft ----------------
void MainWindow::loftTool(const QString& editId) {
  App& A = App::I();
  const auto list = sketchList(editId);
  int closed = 0;
  for (const auto& s : list) if (!s.region.profiles.isEmpty()) closed++;
  if (closed < 2) { toast("A loft blends between two or more closed sketches. Draw them on different heights first (use Plane offset when you start a sketch).", true); return; }
  QJsonObject f = !editId.isEmpty() ? A.featureById(editId) : QJsonObject{{"id", A.uid()}, {"type", "loft"}, {"sketches", QJsonArray()}, {"ruled", false}, {"op", "new"}};
  if (editId.isEmpty()) {
    QJsonArray pre;
    for (const auto& s : list) if (!s.region.profiles.isEmpty() && !sketchUsed(s.id)) pre.append(s.id);
    if (pre.size() >= 2) f["sketches"] = pre;
  }
  featureDialog("loft", editId.isEmpty() ? "Loft" : "Edit loft", f, [=](QJsonObject& w, QFormLayout* form, std::function<void()> changed) {
    auto* wp = &w;
    showAllSketches_ = true;
    refreshSketches();
    toolEnd_ << [this]() { showAllSketches_ = false; refreshSketches(); };
    form->addRow(hintText("Click the sketches in the order the shape should pass through them. Click again to take one out."));
    auto* order = new QLabel;
    order->setWordWrap(true);
    form->addRow("Order", order);
    auto apply = [=]() {
      QStringList n;
      for (const auto& v : wp->value("sketches").toArray()) n << App::I().featureName(App::I().featureById(v.toString()));
      order->setText(n.isEmpty() ? "None yet" : n.join("  >  "));
      viewer_->overlay()->update();
      if (n.size() >= 2) changed(); else App::I().clearPreview();
    };
    auto toggle = [=](const QString& id) {
      QJsonArray a = wp->value("sketches").toArray();
      int at = -1;
      for (int i = 0; i < a.size(); i++) if (a[i].toString() == id) at = i;
      if (at >= 0) a.removeAt(at); else a.append(id);
      (*wp)["sketches"] = a;
      apply();
    };
    form->addRow("Sides", optionRow({{"smooth", "Smooth"}, {"ruled", "Straight"}}, w.value("ruled").toBool() ? "ruled" : "smooth", [=](QString v) { (*wp)["ruled"] = v == "ruled"; apply(); }));
    form->addRow("Result", comboBox(opChoices(), w.value("op").toString("new"), [=](QString v) { (*wp)["op"] = v; apply(); }));
    viewer_->overlay()->setLayer("tool.shapes", [=](QPainter& p) {
      Overlay* o = viewer_->overlay();
      const QJsonArray a = wp->value("sketches").toArray();
      for (const auto& s : list) {
        int at = -1;
        for (int i = 0; i < a.size(); i++) if (a[i].toString() == s.id) at = i;
        for (int i = 0; i < allOf(s.region); i++) p.fillPath(regionPath(o, s.plane, s.region, i), at >= 0 ? QColor(59, 156, 255, 85) : QColor(150, 175, 200, 45));
        if (at >= 0 && !s.region.profiles.isEmpty()) o->label(p, o->at(s.plane.at(centerOf(s.region, {0}))), QString::number(at + 1), Theme::accent());
      }
    });
    viewer_->startPickAll({false, false, false}, nullptr, [=](const QPoint& pos) {
      QString id = sketchAt(pos);
      int i;
      if (id.isEmpty()) regionAt(viewer_, list, pos, id, i);
      if (!id.isEmpty()) toggle(id);
    });
    dlgNotReady_ = [](const QJsonObject& o) { return o.value("sketches").toArray().size() < 2 ? QString("Click at least two sketches first.") : QString(); };
    apply();
  }, editId, editId.isEmpty() ? "OK" : "Save");
  hint("Click sketches in order. Enter finishes, Esc cancels.");
}

// ---------------- sweep ----------------
void MainWindow::sweepTool(const QString& editId, const QString& sketchId) {
  App& A = App::I();
  const auto list = sketchList(editId);
  if (list.isEmpty()) { startSketch(); toast("Draw the path first: lines and arcs joined end to end."); return; }
  QString path = sketchId;
  if (path.isEmpty()) { for (const auto& s : list) if (s.region.profiles.isEmpty()) path = s.id; if (path.isEmpty()) path = pickSketchId(list, false); }
  const QJsonObject f = !editId.isEmpty() ? A.featureById(editId)
                                          : QJsonObject{{"id", A.uid()}, {"type", "sweep"}, {"path", path}, {"sketch", ""}, {"dia", 6}, {"wall", 0}, {"center", true}, {"op", "new"}};
  featureDialog("sweep", editId.isEmpty() ? "Sweep" : "Edit sweep", f, [=](QJsonObject& w, QFormLayout* form, std::function<void()> changed) {
    auto* wp = &w;
    showAllSketches_ = true;
    refreshSketches();
    toolEnd_ << [this]() { showAllSketches_ = false; refreshSketches(); };
    Choices paths, shapes{{"", "Round pipe"}};
    for (const auto& s : list) {
      const QString n = App::I().featureName(App::I().featureById(s.id));
      paths << qMakePair(s.id, n);
      if (!s.region.profiles.isEmpty()) shapes << qMakePair(s.id, n);
    }
    form->addRow(hintText("Moves a shape along a drawn path."));
    auto* pc = comboBox(paths, w.value("path").toString(), [=](QString v) { (*wp)["path"] = v; viewer_->overlay()->update(); changed(); });
    form->addRow("Follow", pc);
    auto pipeRows = std::make_shared<std::function<void()>>();
    form->addRow("Shape", comboBox(shapes, w.value("sketch").toString(), [=](QString v) { (*wp)["sketch"] = v; (*pipeRows)(); changed(); }));
    form->addRow("Pipe diameter", lenEdit(w.value("dia"), [=](QJsonValue v) { (*wp)["dia"] = v; changed(); }, 1e-3));
    form->addRow("Wall (0 = solid)", lenEdit(w.value("wall"), [=](QJsonValue v) { (*wp)["wall"] = v; changed(); }, 0));
    form->addRow(checkRow("Center the shape on the path", w.value("center").toBool(true), [=](bool b) { (*wp)["center"] = b; changed(); }));
    *pipeRows = [=]() { const bool pipe = wp->value("sketch").toString().isEmpty(); form->setRowVisible(3, pipe); form->setRowVisible(4, pipe); form->setRowVisible(5, !pipe); };
    (*pipeRows)();
    form->addRow("Result", comboBox(opChoices(), w.value("op").toString("new"), [=](QString v) { (*wp)["op"] = v; changed(); }));
    viewer_->overlay()->setLayer("tool.path", [=](QPainter& p) {
      for (const auto& s : list) {
        if (s.id != wp->value("path").toString()) continue;
        for (const auto& e : s.ents) {
          if (e.toObject().value("cons").toBool()) continue;
          QVector<gp_Pnt> pts;
          for (const auto& q : sketchui::curve(e.toObject())) pts << s.plane.at(q);
          viewer_->overlay()->polyline(p, pts, QPen(Theme::accent(), 3));
        }
      }
    });
    viewer_->startPickAll({false, false, false}, nullptr, [=](const QPoint& pos) {
      const QString id = sketchAt(pos);
      if (!id.isEmpty()) pc->setCurrentIndex(pc->findData(id));
    });
  }, editId, editId.isEmpty() ? "OK" : "Save");
  hint("Click a sketch to follow it. Enter finishes, Esc cancels.");
}
