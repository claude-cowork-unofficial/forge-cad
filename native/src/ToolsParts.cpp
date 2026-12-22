// Tools that work on parts: hull, text, holes, threads, align, and the handles on the selection.
#include "MainWindow.h"
#include "Doc.h"
#include "Mat.h"
#include "Overlay.h"
#include "Settings.h"
#include "Solids.h"
#include "Theme.h"
#include "UiKit.h"
#include "Viewer.h"

#include <QAction>
#include <QCheckBox>
#include <QCursor>
#include <QFontDatabase>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QSlider>
#include <QTimer>

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <gp_Circ.hxx>
#include <gp_Pln.hxx>

using sk2::P2;

namespace {
double numOf(const QJsonValue& v) { return v.isDouble() ? v.toDouble() : evalExpr(v.toString().mid(1), App::I().params); }

bool planarFace(const TopoDS_Shape& s, gp_Pnt& c, gp_Dir& n) {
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
gp_Pnt faceCenter(const TopoDS_Shape& f) { GProp_GProps g; BRepGProp::SurfaceProperties(f, g); return g.CentreOfMass(); }
}  // namespace

// ---------------- hull ----------------
void MainWindow::hullTool(const QString& editId) {
  App& A = App::I();
  QStringList ids = selIds();
  if (editId.isEmpty() && ids.isEmpty()) { toast("Select the shapes to wrap first. A hull stretches a skin around all of them.", true); return; }
  const QJsonObject f = !editId.isEmpty() ? A.featureById(editId) : QJsonObject{{"id", A.uid()}, {"type", "hull"}, {"bodies", QJsonArray::fromStringList(ids)}, {"smooth", "normal"}, {"keep", false}};
  featureDialog("hull", editId.isEmpty() ? "Hull" : "Edit hull", f, [](QJsonObject& w, QFormLayout* form, std::function<void()> changed) {
    auto* wp = &w;
    form->addRow(hintText("Wraps the selected shapes in one tight skin, like shrink wrap."));
    form->addRow("Curves", optionRow({{"coarse", "Fast"}, {"normal", "Normal"}, {"fine", "Fine"}}, w.value("smooth").toString("normal"), [=](QString v) { (*wp)["smooth"] = v; changed(); }));
    form->addRow(checkRow("Keep the original shapes", w.value("keep").toBool(), [=](bool b) { (*wp)["keep"] = b; changed(); }));
  }, editId, editId.isEmpty() ? "OK" : "Save");
}

// ---------------- text ----------------
void MainWindow::textTool(const QString& editId) {
  App& A = App::I();
  QJsonObject f;
  if (!editId.isEmpty()) f = A.featureById(editId);
  else {
    f = QJsonObject{{"id", A.uid()}, {"type", "text"}, {"text", "Hello"}, {"font", "Roboto"}, {"bold", true}, {"italic", false}, {"size", 10}, {"depth", 2},
                    {"align", "center"}, {"turn", 0}, {"plane", sk2::standardPlane("XY")}, {"at", QJsonArray{0, 0}}, {"op", "new"}, {"targets", QJsonArray()}};
    // with one part selected, start on its top face
    const QStringList ids = selIds();
    if (ids.size() == 1 && !A.isHole(ids[0])) {
      const BodyOut* b = A.body(ids[0]);
      double best = 0;
      for (TopExp_Explorer ex(b->shape, TopAbs_FACE); ex.More(); ex.Next()) {
        gp_Pnt c;
        gp_Dir n;
        if (!planarFace(ex.Current(), c, n) || n.Z() < 0.999) continue;
        GProp_GProps g;
        BRepGProp::SurfaceProperties(ex.Current(), g);
        if (g.Mass() <= best) continue;
        best = g.Mass();
        const auto pl = sk2::facePlane(c, n);
        const P2 at = sk2::planeOf(pl).to2(g.CentreOfMass());
        f["plane"] = pl;
        f["at"] = QJsonArray{r4(at.x()), r4(at.y())};
        f["op"] = "cut";
        f["depth"] = 1;
        f["targets"] = QJsonArray{ids[0]};
        const double room = std::min(b->props.xmax - b->props.xmin, 3 * (b->props.ymax - b->props.ymin));
        f["size"] = r4(std::max(2.0, std::min(10.0, std::floor(room / 5))));
      }
    }
  }
  featureDialog("text", editId.isEmpty() ? "Text" : "Edit text", f, [this](QJsonObject& w, QFormLayout* form, std::function<void()> changed) {
    auto* wp = &w;
    form->addRow(hintText("Click a flat face or the plate to put the text there. Drag the round handle to slide it, and the small one to turn it."));
    auto* edit = new QPlainTextEdit(w.value("text").toString());
    edit->setFixedHeight(58);
    edit->setTabChangesFocus(true);
    auto refresh = std::make_shared<std::function<void()>>();
    auto* wait = new QTimer(edit);
    wait->setSingleShot(true);
    wait->setInterval(350);
    QObject::connect(edit, &QPlainTextEdit::textChanged, wait, [wait]() { wait->start(); });
    QObject::connect(wait, &QTimer::timeout, edit, [=]() { (*wp)["text"] = edit->toPlainText(); if (!edit->toPlainText().trimmed().isEmpty()) (*refresh)(); });
    form->addRow("Text", edit);
    Choices fonts;
    static const QStringList OWN{"Roboto", "Roboto Mono", "Bebas Neue", "Pacifico"};
    for (const auto& n : OWN) fonts << qMakePair(n, n);
    for (const auto& n : QFontDatabase::families())
      if (!OWN.contains(n) && !n.startsWith('@') && !n.startsWith('.') && QFontDatabase::isSmoothlyScalable(n)) fonts << qMakePair(n, n);
    auto* fc = comboBox(fonts, w.value("font").toString(), [=](QString v) { (*wp)["font"] = v; (*refresh)(); });
    fc->setMaxVisibleItems(18);
    fc->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    form->addRow("Font", fc);
    auto* st = new QWidget;
    auto* sl = new QHBoxLayout(st);
    sl->setContentsMargins(0, 0, 0, 0);
    sl->addWidget(checkRow("Bold", w.value("bold").toBool(), [=](bool b) { (*wp)["bold"] = b; (*refresh)(); }));
    sl->addWidget(checkRow("Italic", w.value("italic").toBool(), [=](bool b) { (*wp)["italic"] = b; (*refresh)(); }));
    sl->addStretch(1);
    form->addRow("", st);
    form->addRow("Letter height", lenEdit(w.value("size"), [=](QJsonValue v) { (*wp)["size"] = v; (*refresh)(); }, 0.1));
    form->addRow("Depth", lenEdit(w.value("depth"), [=](QJsonValue v) { (*wp)["depth"] = v; (*refresh)(); }, 0.01));
    QLineEdit* turn = numEdit(w.value("turn"), false, [=](QJsonValue v) { (*wp)["turn"] = v; (*refresh)(); });
    form->addRow("Turn", withUnit(turn, "deg"));
    form->addRow("Lines", optionRow({{"left", "Left"}, {"center", "Center"}, {"right", "Right"}}, w.value("align").toString("center"), [=](QString v) { (*wp)["align"] = v; (*refresh)(); }));
    auto* op = comboBox({{"new", "Separate part"}, {"join", "Raised letters"}, {"cut", "Engraved into the part"}}, w.value("op").toString(), [=](QString v) {
      if (v != "new" && wp->value("targets").toArray().isEmpty()) toast("Click a face of the part the text belongs to.");
      (*wp)["op"] = v;
      (*refresh)();
    });
    form->addRow("Result", op);

    // where the letters will be, drawn while dragging so the slow part runs once at the end
    struct Live { bool on = false; P2 at; double turn = 0; };
    auto live = std::make_shared<Live>();
    auto outline = [=]() {
      QFont fo(wp->value("font").toString());
      fo.setPixelSize(200);
      fo.setBold(wp->value("bold").toBool());
      fo.setItalic(wp->value("italic").toBool());
      fo.setHintingPreference(QFont::PreferNoHinting);
      QPainterPath cap, path;
      cap.addText(0, 0, fo, "H");
      const QFontMetricsF fm(fo);
      const QStringList lines = wp->value("text").toString().split('\n');
      double widest = 0;
      for (const auto& l : lines) widest = std::max(widest, fm.horizontalAdvance(l));
      const QString al = wp->value("align").toString();
      for (int i = 0; i < lines.size(); i++) {
        const double q = fm.horizontalAdvance(lines[i]);
        path.addText(al == "left" ? 0 : al == "right" ? widest - q : (widest - q) / 2, i * fm.lineSpacing(), fo, lines[i]);
      }
      const double k = numOf(wp->value("size")) / std::max(1.0, cap.boundingRect().height());
      QTransform t;
      t.scale(k, -k);
      t.translate(-path.boundingRect().center().x(), -path.boundingRect().center().y());
      return t.map(path);
    };
    *refresh = [=]() {
      const sk2::Plane P = sk2::planeOf(wp->value("plane").toObject());
      const P2 at = sk2::pt(wp->value("at"));
      const double tr = numOf(wp->value("turn"));
      const QRectF box = outline().boundingRect();
      const double up = wp->value("op").toString() == "cut" ? 0 : numOf(wp->value("depth"));
      const gp_Vec lift = gp_Vec(P.n) * up;
      const double R = box.height() / 2 + std::max(3.0, box.height() * 0.6);
      auto turnAt = [=](const P2& c, double deg) { const double q = (deg + 90) * M_PI / 180; return P.at(c + P2(std::cos(q), std::sin(q)) * R).Translated(lift); };
      const gp_Pln pln(P.o.Translated(lift), P.n);
      OHandle mv, tn;
      mv.kind = OHandle::Move;
      mv.size = 11;
      mv.color = QColor("#ffb14d");
      mv.cursor = Qt::SizeAllCursor;
      mv.p = P.at(live->on ? live->at : at).Translated(lift);
      mv.tip = "Drag to slide the text";
      auto from = std::make_shared<P2>();
      mv.start = [=](QMouseEvent* e) { gp_Pnt h; if (viewer_->hitPlane(e->position().toPoint(), pln, h)) *from = P.to2(h) - at; live->turn = tr; live->at = at; };
      mv.move = [=](QMouseEvent* e) {
        gp_Pnt h;
        if (!viewer_->hitPlane(e->position().toPoint(), pln, h)) return;
        const P2 q = P.to2(h) - *from;
        live->on = true;
        live->at = P2(snapTo(q.x(), docSnap()), snapTo(q.y(), docSnap()));
        viewer_->overlay()->update();
        (*wp)["at"] = QJsonArray{r4(live->at.x()), r4(live->at.y())};
      };
      mv.end = [=](bool moved) { live->on = false; if (moved) (*refresh)(); };
      tn.kind = OHandle::Dot;
      tn.size = 7;
      tn.color = QColor("#ffffff");
      tn.p = turnAt(at, tr);
      tn.tip = "Drag to turn the text";
      tn.start = [=](QMouseEvent*) { live->at = at; live->turn = tr; };
      tn.move = [=](QMouseEvent* e) {
        gp_Pnt h;
        if (!viewer_->hitPlane(e->position().toPoint(), pln, h)) return;
        const P2 d = P.to2(h) - at;
        double a = std::atan2(d.y(), d.x()) * 180 / M_PI - 90;
        a = snapTo(a, e->modifiers() & Qt::ShiftModifier ? 1 : Settings::get().snapAngle);
        while (a <= -180) a += 360;
        while (a > 180) a -= 360;
        live->on = true;
        live->turn = a;
        (*wp)["turn"] = a;
        showNum(turn, a, false);
        viewer_->overlay()->setTag(e->position().toPoint(), fmtNum(a, 1) + QChar(0x00B0));
        viewer_->overlay()->update();
      };
      tn.end = [=](bool moved) { live->on = false; if (moved) (*refresh)(); };
      viewer_->overlay()->setHandles("tool", {mv, tn});
      changed();
    };
    viewer_->overlay()->setLayer("tool.text", [=](QPainter& p) {
      if (!live->on) return;
      const sk2::Plane P = sk2::planeOf(wp->value("plane").toObject());
      const double up = wp->value("op").toString() == "cut" ? 0 : numOf(wp->value("depth"));
      const gp_Vec lift = gp_Vec(P.n) * up;
      QTransform t;
      t.translate(live->at.x(), live->at.y());
      t.rotate(live->turn);
      const auto polys = t.map(outline()).toSubpathPolygons();
      QPainterPath path;
      path.setFillRule(Qt::OddEvenFill);
      for (const auto& q : polys) { QPolygonF s; for (const auto& a : q) s << viewer_->overlay()->at(P.at(a).Translated(lift)); path.addPolygon(s); path.closeSubpath(); }
      p.fillPath(path, QColor(255, 177, 77, 170));
    });
    viewer_->startPickAll({false, false, true}, [=](const Viewer::SubPick& s) {
      gp_Pnt c;
      gp_Dir n;
      if (!planarFace(s.shape, c, n)) { toast("That face is curved. Text needs a flat one.", true); return; }
      const sk2::Plane old = sk2::planeOf(wp->value("plane").toObject());
      const double off = std::fabs(gp_Vec(old.o, s.point).Dot(gp_Vec(old.n)));
      const bool same = n.IsParallel(old.n, 1e-4) && off < numOf(wp->value("depth")) + 0.05;  // the letters themselves were clicked
      if (!same) (*wp)["plane"] = sk2::facePlane(c, n);
      const P2 at = sk2::planeOf(wp->value("plane").toObject()).to2(s.point);
      (*wp)["at"] = QJsonArray{r4(snapTo(at.x(), docSnap())), r4(snapTo(at.y(), docSnap()))};
      const QString own = wp->value("id").toString();
      if (s.body != own && !s.body.startsWith(own + ".")) {
        (*wp)["targets"] = QJsonArray{s.body};
        if (wp->value("op").toString() == "new") { (*wp)["op"] = "cut"; QSignalBlocker b(op); op->setCurrentIndex(2); }
      }
      (*refresh)();
    }, [=](const QPoint& pos) {
      gp_Pnt p;
      if (!viewer_->planeHit(pos, 0, p)) return;
      (*wp)["plane"] = sk2::standardPlane("XY");
      (*wp)["at"] = QJsonArray{r4(snapTo(p.X(), docSnap())), r4(snapTo(p.Y(), docSnap()))};
      (*wp)["op"] = "new";
      (*wp)["targets"] = QJsonArray();
      { QSignalBlocker b(op); op->setCurrentIndex(0); }
      (*refresh)();
    });
    dlgNotReady_ = [](const QJsonObject& o) -> QString {
      if (o.value("text").toString().trimmed().isEmpty()) return "Type some text first.";
      if (o.value("op").toString() != "new" && o.value("targets").toArray().isEmpty()) return "Click a face of the part the text belongs to.";
      return {};
    };
    (*refresh)();
  }, editId, editId.isEmpty() ? "OK" : "Save");
  hint("Click a flat face or the plate to place the text. Drag the handle to slide it. Enter finishes, Esc cancels.");
}

// ---------------- holes ----------------
static const solids::Screw& screwByName(const QString& n) {
  for (const auto& s : solids::SCREWS) if (n == s.name) return s;
  return solids::SCREWS[2];
}
static void applyScrew(QJsonObject& w) {
  const auto& s = screwByName(w.value("screw").toString("M3"));
  const QString use = w.value("use").toString("clear");
  if (use == "plain") { w["kind"] = "simple"; return; }
  w["pitch"] = s.pitch;
  w["headD"] = use == "csink" ? s.sinkD : s.headD;
  w["headH"] = s.headH;
  if (use == "clear") { w["kind"] = "simple"; w["d"] = s.clear; }
  else if (use == "tap") { w["kind"] = "simple"; w["d"] = s.tap; }
  else if (use == "thread") { w["kind"] = "thread"; w["d"] = r4(s.d - 1.0825 * s.pitch); }
  else if (use == "insert") { w["kind"] = "insert"; w["d"] = s.insertD; w["depth"] = s.insertL; w["through"] = false; }
  else if (use == "cbore" || use == "csink") { w["kind"] = use; w["d"] = s.clear; }
}

void MainWindow::holeTool(const QString& editId) {
  App& A = App::I();
  QJsonObject f;
  if (!editId.isEmpty()) {
    f = A.featureById(editId);
    if (!f.contains("use")) f["use"] = "plain";
  } else {
    const QStringList ids = selIds();
    f = QJsonObject{{"id", A.uid()}, {"type", "hole"}, {"body", ids.size() == 1 ? ids[0] : QString()}, {"points", QJsonArray()}, {"use", "clear"}, {"screw", "M3"}, {"depth", 10}, {"through", true}, {"tip", true}, {"loosen", 0.1}};
    applyScrew(f);
  }
  A.sel.clear();
  emit A.selectionChanged();
  featureDialog("holetool", editId.isEmpty() ? "Holes" : "Edit holes", f, [this](QJsonObject& w, QFormLayout* form, std::function<void()> changed) {
    auto* wp = &w;
    form->addRow(hintText("Click a flat face to drill there, as many times as you like. Drag a hole to move it, click it to take it out."));
    auto refresh = std::make_shared<std::function<void()>>();
    auto rows = std::make_shared<std::function<void()>>();
    Choices screws;
    for (const auto& s : solids::SCREWS) screws << qMakePair(QString(s.name), QString(s.name));
    auto preset = [=]() { applyScrew(*wp); (*rows)(); (*refresh)(); };
    form->addRow("Used for", comboBox({{"clear", "Screw slides through"}, {"tap", "Screw bites into plastic"}, {"thread", "Real modeled thread"}, {"insert", "Heat-set insert"},
                                       {"cbore", "Sunk socket head"}, {"csink", "Flush flat head"}, {"plain", "Plain hole"}}, w.value("use").toString(), [=](QString v) { (*wp)["use"] = v; preset(); }));
    form->addRow("Screw", comboBox(screws, w.value("screw").toString("M3"), [=](QString v) { (*wp)["screw"] = v; preset(); }));
    QLineEdit *d, *depth, *headD, *headH;
    form->addRow("Hole diameter", lenEdit(w.value("d"), [=](QJsonValue v) { (*wp)["d"] = v; (*refresh)(); }, 0.05, &d));
    form->addRow(checkRow("All the way through", w.value("through").toBool(), [=](bool b) { (*wp)["through"] = b; (*rows)(); (*refresh)(); }));
    auto* through = qobject_cast<QCheckBox*>(form->itemAt(form->rowCount() - 1, QFormLayout::SpanningRole)->widget());
    form->addRow("Depth", lenEdit(w.value("depth"), [=](QJsonValue v) { (*wp)["depth"] = v; (*refresh)(); }, 0.05, &depth));
    form->addRow("Head diameter", lenEdit(w.value("headD"), [=](QJsonValue v) { (*wp)["headD"] = v; (*refresh)(); }, 0.05, &headD));
    form->addRow("Head depth", lenEdit(w.value("headH"), [=](QJsonValue v) { (*wp)["headH"] = v; (*refresh)(); }, 0.05, &headH));
    form->addRow("Extra room", lenEdit(w.value("loosen"), [=](QJsonValue v) { (*wp)["loosen"] = v; (*refresh)(); }, 0));
    auto* count = new QLabel;
    form->addRow("Holes", count);
    *rows = [=]() {
      const QString use = wp->value("use").toString();
      form->setRowVisible(2, use != "plain");
      form->setRowVisible(3, use != "thread");
      form->setRowVisible(5, !wp->value("through").toBool());
      form->setRowVisible(6, use == "cbore" || use == "csink");
      form->setRowVisible(7, use == "cbore");
      form->setRowVisible(8, use == "thread");
      showNum(d, numOf(wp->value("d")));
      showNum(depth, numOf(wp->value("depth")));
      showNum(headD, numOf(wp->value("headD")));
      showNum(headH, numOf(wp->value("headH")));
      QSignalBlocker b(through);
      through->setChecked(wp->value("through").toBool());
    };
    (*rows)();
    // centers of round edges and of the face pull the hole onto them
    auto snapped = std::make_shared<std::function<gp_Pnt(const gp_Pnt&, const gp_Dir&, const QPoint&)>>();
    auto magnets = std::make_shared<QVector<gp_Pnt>>();
    auto collect = [=](const TopoDS_Shape& face) {
      magnets->clear();
      *magnets << faceCenter(face);
      for (TopExp_Explorer ex(face, TopAbs_EDGE); ex.More(); ex.Next()) {
        BRepAdaptor_Curve c(TopoDS::Edge(ex.Current()));
        if (c.GetType() == GeomAbs_Circle) *magnets << c.Circle().Location();
      }
    };
    *snapped = [=](const gp_Pnt& p, const gp_Dir& n, const QPoint& pos) {
      viewer_->overlay()->syncCamera();
      double best = 11;
      gp_Pnt out = p;
      bool hit = false;
      for (const auto& m : *magnets) {
        const QPointF s = viewer_->overlay()->at(m);
        const double q = std::hypot(s.x() - pos.x(), s.y() - pos.y());
        if (q < best) { best = q; out = m; hit = true; }
      }
      if (hit) return out;
      const sk2::Plane P = sk2::planeOf(sk2::facePlane(p, n));
      const P2 q = P.to2(p);
      return P.at(P2(snapTo(q.x(), docSnap()), snapTo(q.y(), docSnap())));
    };
    *refresh = [=]() {
      const QJsonArray pts = wp->value("points").toArray();
      count->setText(pts.isEmpty() ? "Click the part" : QString::number(pts.size()));
      QVector<OHandle> hs;
      for (int i = 0; i < pts.size(); i++) {
        const QJsonObject o = pts[i].toObject();
        const QJsonArray pa = o.value("p").toArray(), na = o.value("n").toArray();
        const gp_Pnt p(pa[0].toDouble(), pa[1].toDouble(), pa[2].toDouble());
        const gp_Dir n(na[0].toDouble(), na[1].toDouble(), na[2].toDouble());
        OHandle h;
        h.kind = OHandle::Dot;
        h.size = 7;
        h.color = QColor("#ffb14d");
        h.p = p;
        h.tip = "Drag to move, click to take out";
        h.cursor = Qt::SizeAllCursor;
        h.move = [=](QMouseEvent* e) {
          gp_Pnt q;
          if (!viewer_->hitPlane(e->position().toPoint(), gp_Pln(p, n), q)) return;
          q = (*snapped)(q, n, e->position().toPoint());
          QJsonArray a = wp->value("points").toArray();
          QJsonObject x = a[i].toObject();
          if (x.value("p").toArray() == arr3(q)) return;
          x["p"] = arr3(q);
          a[i] = x;
          (*wp)["points"] = a;
          viewer_->overlay()->setTag(e->position().toPoint(), QString("X %1  Y %2  Z %3").arg(fmtNum(Settings::get().toDisplay(q.X()), 2), fmtNum(Settings::get().toDisplay(q.Y()), 2), fmtNum(Settings::get().toDisplay(q.Z()), 2)));
          (*refresh)();
        };
        h.end = [=](bool moved) {
          if (moved) { (*refresh)(); return; }
          QJsonArray a = wp->value("points").toArray();
          a.removeAt(i);
          (*wp)["points"] = a;
          (*refresh)();
        };
        hs << h;
      }
      viewer_->overlay()->setHandles("tool", hs);
      if (pts.isEmpty()) App::I().clearPreview(); else changed();
    };
    viewer_->overlay()->setLayer("tool.magnets", [=](QPainter& p) {
      p.setPen(QPen(QColor(255, 255, 255, 190), 1.4));
      for (const auto& m : *magnets) { const QPointF s = viewer_->overlay()->at(m); p.drawLine(s - QPointF(5, 0), s + QPointF(5, 0)); p.drawLine(s - QPointF(0, 5), s + QPointF(0, 5)); }
    });
    viewer_->toolHover = [=](QMouseEvent* e) {
      Viewer::SubPick s;
      const int before = magnets->size();
      gp_Pnt c;
      gp_Dir n;
      if (viewer_->detectSub(e->position().toPoint(), s) && planarFace(s.shape, c, n)) collect(s.shape); else magnets->clear();
      if (before != magnets->size() || !magnets->isEmpty()) viewer_->overlay()->update();
    };
    viewer_->startPickAll({false, false, true}, [=](const Viewer::SubPick& s) {
      gp_Pnt c;
      gp_Dir n;
      if (!planarFace(s.shape, c, n)) { toast("Holes go into flat faces. Click a flat one.", true); return; }
      const QString cur = wp->value("body").toString();
      if (!wp->value("points").toArray().isEmpty() && cur != s.body) { toast("These holes belong to one part. Finish them first, then start on the other part."); return; }
      (*wp)["body"] = s.body;
      collect(s.shape);
      gp_Pnt p = s.point;
      p.Translate(gp_Vec(n) * -gp_Vec(c, p).Dot(gp_Vec(n)));
      p = (*snapped)(p, n, viewer_->mapFromGlobal(QCursor::pos()));
      QJsonArray a = wp->value("points").toArray();
      a.append(QJsonObject{{"p", arr3(p)}, {"n", QJsonArray{r4(n.X()), r4(n.Y()), r4(n.Z())}}});
      (*wp)["points"] = a;
      (*refresh)();
    });
    dlgNotReady_ = [](const QJsonObject& o) { return o.value("points").toArray().isEmpty() ? QString("Click a flat face to place a hole first.") : QString(); };
    // cutting real threads takes seconds, so show the plain bore while placing
    dlgPreview_ = [](const QJsonObject& o) {
      QJsonObject q = o;
      if (o.value("kind").toString() == "thread") { q["kind"] = "simple"; }
      return q;
    };
    (*refresh)();
  }, editId, editId.isEmpty() ? "OK" : "Save");
  hint("Click flat faces to add holes. They snap to the middle of the face and to round edges. Enter finishes, Esc cancels.");
}

// ---------------- threads ----------------
void MainWindow::threadTool(const QString& editId) {
  App& A = App::I();
  const QJsonObject f = !editId.isEmpty() ? A.featureById(editId)
                                          : QJsonObject{{"id", A.uid()}, {"type", "thread"}, {"body", ""}, {"faces", QJsonArray()}, {"pitch", 1}, {"loosen", 0.15}, {"length", 0}, {"fromTop", true}, {"left", false}};
  A.sel.clear();
  emit A.selectionChanged();
  featureDialog("thread", editId.isEmpty() ? "Thread" : "Edit thread", f, [this](QJsonObject& w, QFormLayout* form, std::function<void()> changed) {
    auto* wp = &w;
    form->addRow(hintText("Click a round shaft or the inside of a round hole. It becomes a real screw thread when you press OK."));
    auto picks = std::make_shared<QVector<solids::CylInfo>>();
    auto* what = new QLabel("Click a round face");
    what->setWordWrap(true);
    form->addRow("Picked", what);
    QLineEdit* pitch;
    form->addRow("Pitch", lenEdit(w.value("pitch"), [=](QJsonValue v) { (*wp)["pitch"] = v; }, 0.1, &pitch));
    form->addRow("Extra room", lenEdit(w.value("loosen"), [=](QJsonValue v) { (*wp)["loosen"] = v; }, 0));
    form->addRow("Length (0 = all)", lenEdit(w.value("length"), [=](QJsonValue v) { (*wp)["length"] = v; viewer_->overlay()->update(); }, 0));
    form->addRow("Starts at", optionRow({{"top", "Top"}, {"bottom", "Bottom"}}, w.value("fromTop").toBool() ? "top" : "bottom", [=](QString v) { (*wp)["fromTop"] = v == "top"; viewer_->overlay()->update(); }));
    form->addRow(checkRow("Left-handed", w.value("left").toBool(), [=](bool b) { (*wp)["left"] = b; }));
    form->addRow(hintText("Extra room of 0.1 to 0.2 mm makes printed threads turn freely."));
    auto describe = [=]() {
      QStringList l;
      for (const auto& c : *picks) l << QString("%1 %2 %3, %4 long").arg(c.hole ? "Hole" : "Shaft").arg(QChar(0x00D8)).arg(Settings::get().len(2 * c.r), Settings::get().len(c.z1 - c.z0));
      what->setText(l.isEmpty() ? QString("%1 saved").arg(wp->value("faces").toArray().size()) : l.join("\n"));
    };
    if (!w.value("faces").toArray().isEmpty()) describe();
    viewer_->overlay()->setLayer("tool.thread", [=](QPainter& p) {
      double pt = 1;
      try { pt = std::max(0.1, numOf(wp->value("pitch"))); } catch (...) {}
      const double len = numOf(wp->value("length"));
      for (const auto& c : *picks) {
        double a = c.z0, b = c.z1;
        if (len > 0 && len < b - a) { if (wp->value("fromTop").toBool()) a = b - len; else b = a + len; }
        const gp_Pnt o = c.ax.Location();
        QVector<gp_Pnt> pts;
        const int n = std::min(6000, int((b - a) / pt * 24));
        const double hand = wp->value("left").toBool() ? -1 : 1;
        for (int i = 0; i <= n; i++) {
          const double t = i * M_PI / 12 * hand, z = a + (b - a) * i / std::max(1, n);
          pts << o.Translated(gp_Vec(c.ax.XDirection()) * (c.r * std::cos(t)) + gp_Vec(c.ax.YDirection()) * (c.r * std::sin(t)) + gp_Vec(c.ax.Direction()) * z);
        }
        viewer_->overlay()->polyline(p, pts, QPen(Theme::accent(), 1.6));
      }
    });
    viewer_->startPickAll({false, false, true}, [=](const Viewer::SubPick& s) {
      const BodyOut* b = App::I().body(s.body);
      solids::CylInfo ci;
      if (!b || !solids::cylinderOf(b->shape, s.shape, ci)) { toast("Threads need a round shaft or a round hole.", true); return; }
      if (wp->value("body").toString() != s.body) { picks->clear(); (*wp)["body"] = s.body; (*wp)["faces"] = QJsonArray(); }
      QJsonArray faces = wp->value("faces").toArray();
      for (int i = 0; i < picks->size(); i++)
        if (std::fabs(picks->at(i).r - ci.r) < 1e-6 && picks->at(i).ax.Location().Distance(ci.ax.Location()) < 1e-6) {
          picks->removeAt(i);
          faces.removeAt(i);
          (*wp)["faces"] = faces;
          describe();
          viewer_->overlay()->update();
          return;
        }
      picks->push_back(ci);
      faces.append(Kernel::faceRef(b->shape, s.shape));
      (*wp)["faces"] = faces;
      // the usual pitch for this size: a shaft has the outside size, a hole the inside one
      double best = 1e9;
      const solids::Screw* sc = nullptr;
      for (const auto& q : solids::SCREWS) {
        const double d = std::fabs((ci.hole ? q.d - 1.0825 * q.pitch : q.d) - 2 * ci.r);
        if (d < best) { best = d; sc = &q; }
      }
      const double p = sc && best < 0.6 ? sc->pitch : std::max(0.5, std::round(ci.r * 2 * 0.15 * 4) / 4);
      (*wp)["pitch"] = p;
      showNum(pitch, p);
      describe();
      if (sc && best < 0.6) what->setText(what->text() + QString("\nClosest standard size: %1").arg(sc->name));
      viewer_->overlay()->update();
    });
    dlgNotReady_ = [](const QJsonObject& o) { return o.value("faces").toArray().isEmpty() ? QString("Click a round shaft or a round hole first.") : QString(); };
    dlgPreview_ = [](const QJsonObject& o) { QJsonObject q = o; q["suppressed"] = true; return q; };
    changed();
  }, editId, editId.isEmpty() ? "OK" : "Save");
  hint("Click a round shaft or hole. Enter cuts the thread, Esc cancels.");
}

// ---------------- align ----------------
void MainWindow::commitTransforms(const QVector<QPair<QString, gp_Trsf>>& list) {
  if (list.isEmpty()) return;
  App& A = App::I();
  A.pushUndo();
  QJsonArray feats = A.features();
  QJsonArray moves;
  for (const auto& it : list) {
    const M4 m = fromTrsf(it.second);
    const int i = A.featureIndex(it.first);
    if (i >= 0 && i < A.cursorIndex() && feats[i].toObject().value("type").toString() == "prim" && !A.isReferenced(it.first, it.first)) {
      QJsonObject f = feats[i].toObject();
      const QJsonArray pa = resolveDeep(f.value("pos"), A.params).toArray(), ra = resolveDeep(f.value("rot"), A.params).toArray();
      double pos[3] = {pa.at(0).toDouble(), pa.at(1).toDouble(), pa.at(2).toDouble()}, rot[3] = {ra.at(0).toDouble(), ra.at(1).toDouble(), ra.at(2).toDouble()}, e[3];
      const M4 nm = m4Mul(m, compose(pos, rot));
      matEuler(nm, e);
      f["pos"] = arr3(nm[12], nm[13], nm[14]);
      f["rot"] = arr3(e[0], e[1], e[2]);
      feats[i] = f;
    } else moves.append(QJsonObject{{"id", A.uid()}, {"type", "move"}, {"bodies", QJsonArray{it.first}}, {"m", m4ToJson(m)}});
  }
  int at = A.cursorIndex();
  for (const auto& v : moves) feats.insert(at++, v);
  A.doc["features"] = feats;
  if (!moves.isEmpty() && !A.doc.value("cursor").isNull()) A.doc["cursor"] = moves.last().toObject().value("id");
  A.changed();
}

void MainWindow::alignTool() {
  const QStringList ids = selIds();
  if (ids.size() < 2) { toast("Select two or more parts first, then line them up.", true); return; }
  beginTool("align");
  hint("Click a dot to line the parts up there. Esc closes.");
  auto to = std::make_shared<QString>();
  auto refresh = std::make_shared<std::function<void()>>();
  auto target = [=]() { return to->isEmpty() ? boxOf(ids) : boxOf({*to}); };
  auto apply = [=](int axis, int where) {  // where: -1 low, 0 middle, 1 high
    double t[6];
    target().Get(t[0], t[1], t[2], t[3], t[4], t[5]);
    const double goal = where < 0 ? t[axis] : where > 0 ? t[axis + 3] : (t[axis] + t[axis + 3]) / 2;
    QVector<QPair<QString, gp_Trsf>> list;
    for (const auto& id : ids) {
      if (id == *to || !App::I().body(id)) continue;
      double b[6];
      boxOf({id}).Get(b[0], b[1], b[2], b[3], b[4], b[5]);
      const double d = goal - (where < 0 ? b[axis] : where > 0 ? b[axis + 3] : (b[axis] + b[axis + 3]) / 2);
      if (std::fabs(d) < 1e-7) continue;
      gp_Trsf m;
      m.SetTranslation(gp_Vec(axis == 0 ? d : 0, axis == 1 ? d : 0, axis == 2 ? d : 0));
      list << qMakePair(id, m);
    }
    if (list.isEmpty()) toast("Already lined up there."); else commitTransforms(list);
  };
  auto spread = [=](int axis) {
    struct It { QString id; double lo, hi; };
    QVector<It> v;
    double used = 0;
    for (const auto& id : ids) { double b[6]; boxOf({id}).Get(b[0], b[1], b[2], b[3], b[4], b[5]); v << It{id, b[axis], b[axis + 3]}; used += b[axis + 3] - b[axis]; }
    if (v.size() < 3) { toast("Even spacing needs three or more parts.", true); return; }
    std::sort(v.begin(), v.end(), [](const It& a, const It& b) { return a.lo + a.hi < b.lo + b.hi; });
    double lo = v.first().lo, hi = v.last().hi;
    const double gap = (hi - lo - used) / (v.size() - 1);
    QVector<QPair<QString, gp_Trsf>> list;
    double at = lo;
    for (const auto& i : v) {
      gp_Trsf m;
      const double d = at - i.lo;
      m.SetTranslation(gp_Vec(axis == 0 ? d : 0, axis == 1 ? d : 0, axis == 2 ? d : 0));
      if (std::fabs(d) > 1e-7) list << qMakePair(i.id, m);
      at += i.hi - i.lo + gap;
    }
    if (!list.isEmpty()) commitTransforms(list);
  };
  QVBoxLayout* v;
  QWidget* w = panelShell("align", "Align", v);
  v->addWidget(hintText("Click the dots in the 3D view, or use the buttons."));
  Choices who{{"", "The whole group"}};
  for (const auto& id : ids) who << qMakePair(id, App::I().bodyName(id));
  auto* form = new QFormLayout;
  form->addRow("Line up with", comboBox(who, "", [=](QString s) { *to = s; (*refresh)(); }));
  static const char* AX[3] = {"Left / right", "Front / back", "Up / down"};
  static const char* LAB[3][3] = {{"Left", "Middle", "Right"}, {"Front", "Middle", "Back"}, {"Bottom", "Middle", "Top"}};
  for (int a = 0; a < 3; a++) {
    auto* row = new QWidget;
    auto* l = new QHBoxLayout(row);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(4);
    for (int k = 0; k < 3; k++) { auto* b = button(LAB[a][k], [=]() { apply(a, k - 1); }); b->setObjectName("opt"); l->addWidget(b, 1); }
    form->addRow(AX[a], row);
  }
  auto* sp = new QWidget;
  auto* spl = new QHBoxLayout(sp);
  spl->setContentsMargins(0, 0, 0, 0);
  spl->setSpacing(4);
  for (int a = 0; a < 3; a++) { auto* b = button(QString("XYZ").mid(a, 1), [=]() { spread(a); }); b->setObjectName("opt"); spl->addWidget(b, 1); }
  form->addRow("Even gaps", sp);
  v->addLayout(form);
  v->addWidget(button("Done", [this]() { cancelTool(); }, true), 0, Qt::AlignLeft);
  v->addStretch(1);
  setPanel(w);
  *refresh = [=]() {
    const Bnd_Box box = target();
    if (box.IsVoid()) return;
    double x0, y0, z0, x1, y1, z1;
    box.Get(x0, y0, z0, x1, y1, z1);
    const double pad = std::max(4.0, 0.12 * std::max({x1 - x0, y1 - y0, z1 - z0}));
    QVector<OHandle> hs;
    for (int a = 0; a < 3; a++)
      for (int k = -1; k <= 1; k++) {
        auto mid = [k](double lo, double hi) { return k < 0 ? lo : k > 0 ? hi : (lo + hi) / 2; };
        OHandle h;
        h.kind = OHandle::Dot;
        h.size = 8;
        h.color = a == 0 ? QColor("#e5686c") : a == 1 ? QColor("#4fbf87") : QColor("#5aa2ff");
        h.p = a == 0 ? gp_Pnt(mid(x0, x1), y0 - pad, z0) : a == 1 ? gp_Pnt(x1 + pad, mid(y0, y1), z0) : gp_Pnt(x1 + pad, y0 - pad, mid(z0, z1));
        h.tip = QString("Line up: ") + QString(LAB[a][k + 1]).toLower();
        h.end = [=](bool moved) { if (!moved) apply(a, k); };
        hs << h;
      }
    viewer_->overlay()->setHandles("tool", hs);
    viewer_->overlay()->setLayer("tool.box", [=](QPainter& p) {
      Overlay* o = viewer_->overlay();
      QPen pen(QColor(255, 255, 255, 120), 1.2);
      pen.setDashPattern({4, 4});
      o->polyline(p, {{x0, y0 - pad, z0}, {x1, y0 - pad, z0}}, pen);
      o->polyline(p, {{x1 + pad, y0, z0}, {x1 + pad, y1, z0}}, pen);
      o->polyline(p, {{x1 + pad, y0 - pad, z0}, {x1 + pad, y0 - pad, z1}}, pen);
      o->polyline(p, {{x0, y0, z0}, {x1, y0, z0}, {x1, y1, z0}, {x0, y1, z0}, {x0, y0, z0}}, pen);
    });
  };
  toolRebuilt_ = [=]() {
    for (const auto& id : ids) if (!App::I().body(id)) { QTimer::singleShot(0, this, [this]() { cancelTool(); }); return; }
    (*refresh)();
  };
  (*refresh)();
}

// ---------------- handles on the selected part ----------------
static QJsonObject resizedDims(const QJsonObject& f, const double S0[3], const double S1[3], int axis) {  // axis 0..2, or 3 = both sides
  QJsonObject d = f.value("dims").toObject();
  const QString k = f.value("kind").toString();
  const double fx = S1[0] / S0[0], fy = S1[1] / S0[1], fz = S1[2] / S0[2];
  const double fxy = axis == 0 ? fx : axis == 1 ? fy : axis == 2 ? 1 : std::max(fx, fy);
  auto mul = [&](const char* key, double s) { d[key] = r4(d.value(key).toDouble() * s); };
  if (k == "box" || k == "wedge" || k == "pyramid") { d["w"] = r4(S1[0]); d["d"] = r4(S1[1]); d["h"] = r4(S1[2]); }
  else if (k == "cylinder" || k == "polygon") { mul("dia", fxy); d["h"] = r4(S1[2]); }
  else if (k == "tube") { mul("od", fxy); mul("id", fxy); d["h"] = r4(S1[2]); }
  else if (k == "cone") { mul("dia1", fxy); mul("dia2", fxy); d["h"] = r4(S1[2]); }
  else if (k == "sphere" || k == "hemisphere") mul("dia", axis == 2 ? fz : fxy);
  else if (k == "torus") { mul("dia", fxy); mul("tube", axis == 2 ? fz : fxy); }
  return d;
}

void MainWindow::refreshBodyHandles() {
  Overlay* ov = viewer_->overlay();
  App& A = App::I();
  if (handleDrag_) return;
  const QStringList ids = selIds();
  if (ids.size() != 1 || !tool_.isEmpty() || dialogOpen_ || !viewer_->gizmoMode().isEmpty() || A.isHidden(ids[0]) || !A.body(ids[0])) { ov->clearGroup("body"); return; }
  const QString id = ids[0];
  const BodyProps b = A.body(id)->props;
  const QJsonObject f = A.featureById(id);
  const int fi = A.featureIndex(id);
  bool exact = fi >= 0 && fi < A.cursorIndex() && f.value("type").toString() == "prim" && !A.isReferenced(id, id);
  if (exact) {
    for (const auto& v : f.value("rot").toArray()) exact = exact && v.isDouble() && v.toDouble() == 0;
    for (const auto& v : f.value("dims").toObject()) exact = exact && v.isDouble();
  }
  const QString kind = f.value("kind").toString();
  const bool round = exact && kind != "box" && kind != "wedge" && kind != "pyramid", ball = kind == "sphere" || kind == "hemisphere";
  const double mn[3] = {b.xmin, b.ymin, b.zmin}, mx[3] = {b.xmax, b.ymax, b.zmax};
  const double S0[3] = {mx[0] - mn[0], mx[1] - mn[1], mx[2] - mn[2]};
  const double c[3] = {(mn[0] + mx[0]) / 2, (mn[1] + mx[1]) / 2, (mn[2] + mx[2]) / 2};
  struct Drag { double S1[3]; gp_Pnt anchor; int axis = 3; bool any = false; double lift = 0, turn = 0; };
  auto dr = std::make_shared<Drag>();
  std::copy(S0, S0 + 3, dr->S1);
  const std::array<double, 3> s0{S0[0], S0[1], S0[2]}, cc{c[0], c[1], c[2]};

  auto sized = [=]() {
    // exact shapes really change size while dragging, everything else grows evenly
    if (exact) {
      QJsonObject g = f;
      g["dims"] = resizedDims(f, s0.data(), dr->S1, dr->axis);
      const gp_Pnt a = dr->anchor;
      const double a3[3] = {a.X(), a.Y(), a.Z()};
      double p[3];
      for (int k = 0; k < 3; k++) p[k] = a3[k] + (cc[k] - a3[k]) * dr->S1[k] / s0[k];
      g["pos"] = arr3(p[0], p[1], p[2]);
      return g;
    }
    return QJsonObject();
  };
  auto preview = [=]() {
    if (exact) App::I().setPreview(sized(), id);
    else { gp_Trsf t; t.SetScale(dr->anchor, dr->S1[2] / s0[2]); viewer_->previewTransform({id}, t); }
  };
  auto commit = [=]() {
    handleDrag_ = false;
    App& A = App::I();
    if (!dr->any) { refreshBodyHandles(); return; }
    if (exact) {
      const QJsonObject g = sized();
      A.hasPreview = false;
      A.preview = {};
      A.previewReplaceId.clear();
      A.updateFeature(id, {{"dims", g.value("dims")}, {"pos", g.value("pos")}});
    } else {
      const double k = dr->S1[2] / s0[2];
      if (std::fabs(k - 1) < 1e-9) { viewer_->previewTransform({id}, gp_Trsf()); refreshBodyHandles(); return; }
      A.addFeature({{"id", A.uid()}, {"type", "scale"}, {"bodies", QJsonArray{id}}, {"s", r4(k)}, {"center", arr3(dr->anchor)}});
    }
  };
  auto tag = [=](QMouseEvent* e, const QString& t) { viewer_->overlay()->setTag(e->position().toPoint(), t); };
  auto sizeText = [=]() { const Settings& S = Settings::get(); return QString("%1 x %2 x %3").arg(fmtNum(S.toDisplay(dr->S1[0]), 2), fmtNum(S.toDisplay(dr->S1[1]), 2), S.len(dr->S1[2])); };
  QVector<OHandle> hs;

  // turn ring first, so everything else wins where they overlap
  {
    OHandle h;
    h.kind = OHandle::Ring;
    h.size = std::hypot(S0[0], S0[1]) / 2 * 1.08 + 2;
    h.p = gp_Pnt(c[0], c[1], mn[2]);
    h.dir = gp_Dir(0, 0, 1);
    h.color = QColor("#5aa2ff");
    h.cursor = Qt::OpenHandCursor;
    h.tip = "Drag to turn";
    auto a0 = std::make_shared<double>(0);
    const double z = mn[2], cx = c[0], cy = c[1];
    h.start = [=](QMouseEvent* e) { gp_Pnt p; if (viewer_->planeHit(e->position().toPoint(), z, p)) *a0 = std::atan2(p.Y() - cy, p.X() - cx); handleDrag_ = true; };
    h.move = [=](QMouseEvent* e) {
      gp_Pnt p;
      if (!viewer_->planeHit(e->position().toPoint(), z, p)) return;
      double a = (std::atan2(p.Y() - cy, p.X() - cx) - *a0) * 180 / M_PI;
      while (a > 180) a -= 360;
      while (a < -180) a += 360;
      dr->turn = snapTo(a, e->modifiers() & Qt::ShiftModifier ? 1 : Settings::get().snapAngle);
      gp_Trsf t;
      t.SetRotation(gp_Ax1(gp_Pnt(cx, cy, 0), gp::DZ()), dr->turn * M_PI / 180);
      viewer_->previewTransform({id}, t);
      tag(e, QString("Turn %1").arg(fmtNum(dr->turn, 1)) + QChar(0x00B0) + (e->modifiers() & Qt::ShiftModifier ? "" : "  (Shift = fine)"));
    };
    h.end = [=](bool) {
      handleDrag_ = false;
      if (!dr->turn) { viewer_->previewTransform({id}, gp_Trsf()); refreshBodyHandles(); return; }
      gp_Trsf t;
      t.SetRotation(gp_Ax1(gp_Pnt(cx, cy, 0), gp::DZ()), dr->turn * M_PI / 180);
      commitTransform({id}, t);
    };
    hs << h;
  }
  for (const auto& [sx, sy] : std::vector<std::pair<int, int>>{{0, -1}, {1, 0}, {0, 1}, {-1, 0}, {-1, -1}, {1, -1}, {1, 1}, {-1, 1}}) {
    const int ix = sx, iy = sy;
    const bool corner = ix && iy;
    OHandle h;
    h.kind = OHandle::Square;
    h.size = corner ? 6 : 5;
    h.color = corner ? QColor("#ffffff") : QColor("#2b3036");
    h.p = gp_Pnt(ix == 0 ? c[0] : ix < 0 ? mn[0] : mx[0], iy == 0 ? c[1] : iy < 0 ? mn[1] : mx[1], mn[2]);
    h.cursor = corner ? Qt::SizeAllCursor : Qt::PointingHandCursor;
    h.tip = "Drag to resize";
    const gp_Pnt anchor(ix == 0 ? c[0] : ix < 0 ? mx[0] : mn[0], iy == 0 ? c[1] : iy < 0 ? mx[1] : mn[1], mn[2]);
    h.start = [=](QMouseEvent*) { dr->anchor = anchor; dr->axis = corner ? 3 : ix ? 0 : 1; handleDrag_ = true; };
    h.move = [=](QMouseEvent* e) {
      gp_Pnt p;
      if (!viewer_->planeHit(e->position().toPoint(), anchor.Z(), p)) return;
      const double snap = docSnap();
      double S[3] = {s0[0], s0[1], s0[2]};
      if (ix) S[0] = std::max(0.2, snapTo(std::fabs(p.X() - anchor.X()), snap));
      if (iy) S[1] = std::max(0.2, snapTo(std::fabs(p.Y() - anchor.Y()), snap));
      if (!exact || round || (corner && e->modifiers() & Qt::ShiftModifier)) {
        const double k = corner ? std::max(S[0] / s0[0], S[1] / s0[1]) : ix ? S[0] / s0[0] : S[1] / s0[1];
        S[0] = s0[0] * k;
        S[1] = s0[1] * k;
        if (!exact || ball || (e->modifiers() & Qt::ShiftModifier && !round)) S[2] = s0[2] * k;
      }
      std::copy(S, S + 3, dr->S1);
      dr->any = true;
      preview();
      tag(e, sizeText() + (exact ? "" : "  (even)"));
    };
    h.end = [=](bool) { commit(); };
    hs << h;
  }
  const gp_Pnt top(c[0], c[1], mx[2]);
  {
    OHandle h;
    h.kind = OHandle::Square;
    h.size = 6;
    h.p = top;
    h.color = QColor("#ffffff");
    h.cursor = Qt::SizeVerCursor;
    h.tip = "Drag to change the height";
    auto z0 = std::make_shared<double>(0);
    const gp_Pnt anchor(c[0], c[1], mn[2]);
    h.start = [=](QMouseEvent* e) { *z0 = viewer_->axisParam(e->position().toPoint(), top, gp::DZ()); dr->anchor = anchor; dr->axis = 2; handleDrag_ = true; };
    h.move = [=](QMouseEvent* e) {
      const double q = std::max(std::max(0.2, s0[2] * 0.02), snapTo(s0[2] + viewer_->axisParam(e->position().toPoint(), top, gp::DZ()) - *z0, docSnap()));
      const double k = q / s0[2];
      const bool even = !exact || ball;
      const double S[3] = {even ? s0[0] * k : s0[0], even ? s0[1] * k : s0[1], q};
      std::copy(S, S + 3, dr->S1);
      dr->any = true;
      preview();
      tag(e, "Height " + Settings::get().len(q) + (even ? "  (even)" : ""));
    };
    h.end = [=](bool) { commit(); };
    hs << h;
  }
  {
    OHandle h;
    h.kind = OHandle::Arrow;
    h.size = 46;
    h.p = top.Translated(gp_Vec(0, 0, 1e-3));
    h.dir = gp::DZ();
    h.color = QColor("#8fd0ff");
    h.cursor = Qt::SizeVerCursor;
    h.tip = "Drag to lift";
    auto z0 = std::make_shared<double>(0);
    const double low = mn[2];
    h.start = [=](QMouseEvent* e) { *z0 = viewer_->axisParam(e->position().toPoint(), top, gp::DZ()); handleDrag_ = true; };
    h.move = [=](QMouseEvent* e) {
      dr->lift = snapTo(viewer_->axisParam(e->position().toPoint(), top, gp::DZ()) - *z0, docSnap());
      if (std::fabs(low + dr->lift) < 0.6 * std::max(0.5, docSnap())) dr->lift = -low;  // settle on the plate
      gp_Trsf t;
      t.SetTranslation(gp_Vec(0, 0, dr->lift));
      viewer_->previewTransform({id}, t);
      tag(e, "Raise " + Settings::get().len(dr->lift) + ", bottom at " + Settings::get().len(low + dr->lift));
    };
    h.end = [=](bool) {
      handleDrag_ = false;
      if (std::fabs(dr->lift) < 1e-9) { viewer_->previewTransform({id}, gp_Trsf()); refreshBodyHandles(); return; }
      gp_Trsf t;
      t.SetTranslation(gp_Vec(0, 0, dr->lift));
      commitTransform({id}, t);
    };
    hs << h;
  }
  for (auto& h : hs) {
    if (h.kind != OHandle::Square) continue;
    h.boxed = h.p.Z() < mx[2] - 1e-9;
    h.lo = gp_Pnt(mn[0], mn[1], mn[2]);
    h.hi = gp_Pnt(mx[0], mx[1], mx[2]);
    h.from = gp_Pnt(c[0], c[1], mn[2]);
    if (h.size < 6) h.needPx = 34;  // the ones in the middle of a side
  }
  ov->setHandles("body", hs);
}

// ---------------- dragging parts onto the trash ----------------
void MainWindow::setupPartDrag() {
  auto over = std::make_shared<bool>(false);
  auto zone = [this]() { return QRectF(16, viewer_->height() - 92, 76, 76); };
  viewer_->partDrag = [=](int phase, const QPoint& pos, const QStringList& ids) {
    Overlay* o = viewer_->overlay();
    if (phase == 0) {
      o->clearGroup("body");
      o->setLayer("trash", [=](QPainter& p) {
        const QRectF r = zone();
        p.setPen(QPen(*over ? QColor("#ff6b70") : QColor(255, 255, 255, 110), 2));
        p.setBrush(*over ? QColor(229, 72, 77, 230) : QColor(24, 28, 33, 200));
        p.drawRoundedRect(r, 12, 12);
        const QPixmap pm = Theme::icon("trash", 34).pixmap(34, 34);
        p.drawPixmap(QPointF(r.center().x() - 17, r.center().y() - 25), pm);
        QFont f = p.font();
        f.setPixelSize(11);
        p.setFont(f);
        p.setPen(Qt::white);
        p.drawText(r.adjusted(0, 0, 0, -8), Qt::AlignHCenter | Qt::AlignBottom, "Trash");
      });
      return false;
    }
    if (phase == 1) {
      const bool in = zone().contains(pos);
      if (in != *over) { *over = in; o->update(); }
      return false;
    }
    o->removeLayer("trash");
    const bool drop = *over;
    *over = false;
    if (!drop) { QTimer::singleShot(0, this, [this]() { refreshBodyHandles(); }); return false; }
    viewer_->previewTransform(ids, gp_Trsf());
    deleteSelection();
    toast("Deleted. " + QKeySequence("Ctrl+Z").toString(QKeySequence::NativeText) + " brings it back.");
    return true;
  };
}
