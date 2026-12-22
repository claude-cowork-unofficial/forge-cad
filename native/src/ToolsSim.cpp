// Stress test and wind tunnel: panels, picking, and showing the results on the part.
#include "MainWindow.h"
#include "Aero.h"
#include "Doc.h"
#include "Fea.h"
#include "Mesh.h"
#include "Overlay.h"
#include "SceneObjs.h"
#include "Settings.h"
#include "Sim.h"
#include "Theme.h"
#include "UiKit.h"
#include "Viewer.h"

#include <QAction>
#include <QElapsedTimer>
#include <QMenu>
#include <QPainter>
#include <QPointer>
#include <QProgressBar>
#include <QRandomGenerator>
#include <QTimer>

#include <BRepAdaptor_Surface.hxx>
#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <condition_variable>
#include <mutex>
#include <thread>

const QVector<Material> MATERIALS = {
    {"pla", "PLA (printed)", 3000, 0.36, 40, 1240},      {"petg", "PETG (printed)", 1900, 0.38, 35, 1270},
    {"abs", "ABS (printed)", 1900, 0.35, 30, 1050},      {"asa", "ASA (printed)", 2000, 0.35, 33, 1070},
    {"tpu", "TPU (flexible, rough)", 25, 0.45, 10, 1210}, {"nylon", "Nylon (printed)", 2000, 0.39, 45, 1130},
    {"pc", "Polycarbonate (printed)", 2200, 0.37, 50, 1200}, {"al6061", "Aluminum 6061-T6", 68900, 0.33, 276, 2700},
    {"steel", "Mild steel", 205000, 0.29, 370, 7870},    {"ss304", "Stainless 304", 193000, 0.29, 215, 8000},
    {"ti", "Titanium Ti-6Al-4V", 113800, 0.34, 880, 4430}};
const Material& materialById(const QString& id) { for (const auto& m : MATERIALS) if (id == m.id) return m; return MATERIALS[0]; }

// green (little stress) to red (most stress)
const Ramp STRESS_RAMP = {{0, QColor(48, 163, 107)}, {0.5, QColor(245, 204, 41)}, {1, QColor(230, 56, 61)}};
const Ramp FLOW_RAMP = {{0, QColor(41, 92, 242)}, {0.3, QColor(51, 191, 242)}, {0.6, QColor(77, 191, 89)}, {0.8, QColor(245, 204, 41)}, {1, QColor(230, 56, 61)}};
void rampColor(const Ramp& r, double t, float out[3]) {
  t = std::max(0.0, std::min(1.0, t));
  int i = 1;
  while (i + 1 < r.size() && t > r[i].first) i++;
  const auto &a = r[i - 1], &b = r[i];
  const float k = float((t - a.first) / std::max(1e-9, b.first - a.first));
  out[0] = float(a.second.redF() + (b.second.redF() - a.second.redF()) * k);
  out[1] = float(a.second.greenF() + (b.second.greenF() - a.second.greenF()) * k);
  out[2] = float(a.second.blueF() + (b.second.blueF() - a.second.blueF()) * k);
}

namespace {
struct FaceInfo { int index = -1; gp_Pnt c; gp_Dir n; double area = 0; };
FaceInfo faceInfo(const TopoDS_Shape& body, const TopoDS_Shape& face) {
  FaceInfo f;
  TopTools_IndexedMapOfShape map;
  TopExp::MapShapes(body, TopAbs_FACE, map);
  f.index = map.FindIndex(face) - 1;
  GProp_GProps g;
  BRepGProp::SurfaceProperties(face, g);
  f.area = g.Mass();
  BRepAdaptor_Surface a(TopoDS::Face(face));
  const double u = (a.FirstUParameter() + a.LastUParameter()) / 2, v = (a.FirstVParameter() + a.LastVParameter()) / 2;
  gp_Pnt p;
  gp_Vec du, dv;
  a.D1(u, v, p, du, dv);
  f.c = a.GetType() == GeomAbs_Plane ? g.CentreOfMass() : p;
  gp_Vec n = du.Crossed(dv);
  if (n.Magnitude() < 1e-12) n = gp_Vec(0, 0, 1);
  if (face.Orientation() == TopAbs_REVERSED) n.Reverse();
  f.n = gp_Dir(n);
  return f;
}
QProgressBar* bar(double v) {
  auto* b = new QProgressBar;
  b->setRange(0, 1000);
  b->setValue(int(v * 1000));
  b->setTextVisible(false);
  b->setFixedHeight(8);
  return b;
}
}  // namespace

// ======================= stress test =======================
struct StressLoad { QVector<FaceInfo> faces; double force = 50; QString dir = "push"; };
struct StressState {
  QString body;
  quint64 serial = 0;
  QVector<FaceInfo> fixed;
  QVector<StressLoad> loads;
  bool gravity = false;
  QString quality = "normal", scale = "relative", bend = "off";
  double diag = 1;
  TriMesh faces;        // triangles by face, for loads
  TriMesh shown;        // finer mesh the colors are drawn on
  Handle(MeshObj) obj;
  bool has = false, running = false;
  FeaOut out;
  std::thread worker;
  std::atomic<bool> cancel{false}, done{false};
  std::atomic<double> frac{0};
  std::string error;
  QTimer* poll = nullptr;
  QElapsedTimer clock;
  QPointer<QProgressBar> bar;
  QPointer<QLabel> label;
  ~StressState() { cancel = true; if (worker.joinable()) worker.join(); }
};

static gp_Dir loadDir(const StressLoad& L, const gp_Dir& n) {
  if (L.dir == "push") return n.Reversed();
  if (L.dir == "pull") return n;
  const int s = L.dir.startsWith('-') ? -1 : 1;
  const QChar a = L.dir.back();
  return gp_Dir(a == 'X' ? s : 0, a == 'Y' ? s : 0, a == 'Z' ? s : 0);
}

void MainWindow::stressTool() {
  App& A = App::I();
  QStringList solids;
  for (const auto& b : A.bodies) if (!b.hole && !A.isHidden(b.id)) solids << b.id;
  QString id;
  for (const auto& i : selIds()) if (solids.contains(i)) { id = i; break; }
  if (id.isEmpty() && solids.size() == 1) id = solids[0];
  if (id.isEmpty()) { toast(solids.isEmpty() ? "Make a part first." : "Select the part to test first.", true); return; }
  beginTool("stress");
  A.sel.clear();
  emit A.selectionChanged();
  hint("Click a face to hold it still or push on it. Drag the round knob of a red arrow to change the force. Esc closes.");
  auto st = std::make_shared<StressState>();
  stress_ = st;
  st->body = id;
  st->serial = A.body(id)->serial;
  const BodyProps bp = A.body(id)->props;
  st->diag = std::sqrt(std::pow(bp.xmax - bp.xmin, 2) + std::pow(bp.ymax - bp.ymin, 2) + std::pow(bp.zmax - bp.zmin, 2));
  QSet<QString> others;
  for (const auto& b : A.bodies) if (b.id != id) others << b.id;
  viewer_->setFaded(others);
  std::weak_ptr<StressState> weak = st;

  auto render = std::make_shared<std::function<void()>>();
  auto draw = std::make_shared<std::function<void()>>();
  auto colors = std::make_shared<std::function<void()>>();
  auto later = [this, render]() { QTimer::singleShot(0, this, [this, render]() { if (tool_ == "stress") (*render)(); }); };
  auto material = []() -> const Material& { return materialById(Settings::get().material); };

  *colors = [=]() {
    auto s = weak.lock();
    if (!s) return;
    Overlay* o = viewer_->overlay();
    if (!s->has) {
      viewer_->removeExtra("tool.stress");
      viewer_->setMasked({});
      o->clearLegend();
      return;
    }
    const double top = std::max(1e-9, s->scale == "relative" ? s->out.maxStress : material().strength);
    const double k = s->bend == "off" ? 0 : s->bend == "true" ? 1 : s->out.maxMove > 0 ? s->diag * 0.06 / s->out.maxMove : 0;
    const size_t n = s->shown.verts();
    Handle(MeshObj) m = new MeshObj();
    m->V = s->shown.V;
    m->N = s->shown.N;
    m->T = s->shown.T;
    m->C.resize(3 * n);
    for (size_t i = 0; i < n; i++) {
      rampColor(STRESS_RAMP, s->out.stress[i] / top, &m->C[3 * i]);
      for (int a = 0; a < 3; a++) m->V[3 * i + a] += float(k * s->out.move[3 * i + a]);
    }
    s->obj = m;
    viewer_->showExtra("tool.stress", m);
    viewer_->setMasked({s->body});
    o->setLegend("Stress (von Mises)", STRESS_RAMP, "0, strong", fmtNum(top, 2) + (s->scale == "relative" ? " MPa, weakest" : " MPa, breaks"));
  };

  auto reset = [=]() { auto s = weak.lock(); if (s && s->has) { s->has = false; (*colors)(); } };

  *draw = [=]() {
    auto s = weak.lock();
    if (!s) return;
    const double k = s->diag * 0.15 / 50;  // mm of arrow per newton
    QVector<OHandle> hs;
    for (int li = 0; li < s->loads.size(); li++) {
      const StressLoad& L = s->loads[li];
      if (L.faces.isEmpty()) continue;
      const FaceInfo f = L.faces[0];
      const gp_Dir d = loadDir(L, f.n);
      OHandle h;
      h.kind = OHandle::Dot;
      h.size = 9;
      h.color = QColor("#ff6b70");
      h.p = f.c.Translated(gp_Vec(d) * -(std::max(0.1, std::fabs(L.force)) * k + s->diag * 0.03));
      h.tip = "Drag to change the force";
      auto from = std::make_shared<double>(0), f0 = std::make_shared<double>(L.force);
      const gp_Dir out = d.Reversed();
      h.start = [=](QMouseEvent* e) { *from = viewer_->axisParam(e->position().toPoint(), f.c, out); };
      h.move = [=](QMouseEvent* e) {
        auto s = weak.lock();
        if (!s || li >= s->loads.size()) return;
        const double raw = *f0 + (viewer_->axisParam(e->position().toPoint(), f.c, out) - *from) / k;
        s->loads[li].force = std::max(1.0, snapTo(raw, raw > 200 ? 10 : raw > 50 ? 5 : 1));
        viewer_->overlay()->setTag(e->position().toPoint(), QString("%1 N, about %2 kg").arg(fmtNum(s->loads[li].force, 0), fmtNum(s->loads[li].force / 9.81, 1)));
        (*draw)();
      };
      h.end = [=](bool moved) { if (moved) { reset(); (*draw)(); later(); } };
      hs << h;
    }
    viewer_->overlay()->setHandles("tool", hs);
    viewer_->overlay()->update();
  };
  viewer_->overlay()->setLayer("tool.bc", [=](QPainter& p) {
    auto s = weak.lock();
    if (!s) return;
    Overlay* o = viewer_->overlay();
    for (const auto& f : s->fixed) {  // a small blue lock on every held face
      const QPointF q = o->at(f.c);
      p.setPen(QPen(QColor(20, 24, 28), 1.4));
      p.setBrush(QColor("#4b9dff"));
      p.drawEllipse(q, 10, 10);
      p.setPen(Qt::NoPen);
      p.setBrush(Qt::white);
      p.drawRoundedRect(QRectF(q.x() - 4.5, q.y() - 1, 9, 6.5), 1.2, 1.2);
      p.setPen(QPen(Qt::white, 1.7));
      p.setBrush(Qt::NoBrush);
      p.drawArc(QRectF(q.x() - 3, q.y() - 6, 6, 9), 0, 180 * 16);
    }
    const double k = s->diag * 0.15 / 50;
    for (const auto& L : s->loads)
      for (int i = 0; i < L.faces.size(); i++) {
        const FaceInfo& f = L.faces[i];
        const gp_Dir d = loadDir(L, f.n);
        const gp_Pnt tail = f.c.Translated(gp_Vec(d) * -(std::max(0.1, std::fabs(L.force)) * k + s->diag * 0.03));
        const QPointF a = o->at(tail), b = o->at(f.c), v = b - a;
        const double len = std::hypot(v.x(), v.y());
        const QPointF u = len > 1e-6 ? v / len : QPointF(0, 1), n(-u.y(), u.x()), base = b - u * std::min(14.0, len * 0.6);
        p.setPen(QPen(QColor(20, 24, 28), 6.5, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(a, base);
        p.setPen(QPen(QColor("#ff5a60"), 4, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(a, base);
        p.setPen(QPen(QColor(20, 24, 28), 1.3));
        p.setBrush(QColor("#ff5a60"));
        p.drawPolygon(QPolygonF{b, base + n * 7.5, base - n * 7.5});
        if (i == 0) o->label(p, a + QPointF(13, -10), fmtNum(L.force, 0) + " N");
      }
    if (s->has) {
      const QPointF q = o->at(gp_Pnt(s->out.maxAt[0], s->out.maxAt[1], s->out.maxAt[2]));
      p.setPen(QPen(Qt::white, 2));
      p.setBrush(QColor(230, 56, 61));
      p.drawEllipse(q, 6, 6);
      o->label(p, q + QPointF(11, 9), "Weakest spot\n" + fmtNum(s->out.maxStress, 2) + " MPa", QColor(150, 30, 34, 235));
    }
  });

  auto run = [=]() {
    auto s = weak.lock();
    const BodyOut* b = s ? App::I().body(s->body) : nullptr;
    if (!b || s->running) return;
    if (s->fixed.isEmpty()) { toast("Click a face and choose Hold still, so the part is held somewhere.", true); return; }
    bool any = s->gravity;
    for (const auto& L : s->loads) any = any || (!L.faces.isEmpty() && L.force != 0);
    if (!any) { toast("Add a load: click a face and choose Push, Pull or Press down (or turn on gravity).", true); return; }
    if (s->worker.joinable()) s->worker.join();
    s->has = false;
    (*colors)();
    s->faces = meshOf(b->shape, std::max(0.01, s->diag * 0.001), 0.2);
    const TriMesh w = weld(s->faces);
    const Material& m = material();
    auto in = std::make_shared<FeaIn>();
    in->V = w.V;
    in->T = w.T;
    in->E = m.E;
    in->nu = m.nu;
    in->rho = m.rho;
    in->gravity = s->gravity;
    in->target = s->quality == "draft" ? 5000 : s->quality == "fine" ? 60000 : 20000;
    s->shown = subdivide(s->faces, std::max(0.05, std::cbrt(b->props.volume / in->target) * 1.2), 300000);
    in->VD = s->shown.V;
    auto tris = [&](int fi) {
      std::vector<float> o;
      for (size_t t = 0; t < s->faces.tris(); t++) if (s->faces.face[t] == fi) for (int k = 0; k < 3; k++) for (int a = 0; a < 3; a++) o.push_back(s->faces.V[3 * s->faces.T[3 * t + k] + a]);
      return o;
    };
    for (const auto& f : s->fixed) in->bcs.push_back({true, tris(f.index), {0, 0, 0}});
    for (const auto& L : s->loads) {
      double area = 0;
      for (const auto& f : L.faces) area += f.area;
      for (const auto& f : L.faces) {
        const gp_Dir d = loadDir(L, f.n);
        const double F = L.force * f.area / std::max(1e-12, area);
        in->bcs.push_back({false, tris(f.index), {d.X() * F, d.Y() * F, d.Z() * F}});
      }
    }
    s->cancel = false;
    s->done = false;
    s->frac = 0;
    s->error.clear();
    s->running = true;
    s->clock.start();
    StressState* raw = s.get();  // the state joins this thread before it goes away
    s->worker = std::thread([raw, in]() {
      try { raw->out = solveStress(*in, [raw](const char*, double f) { raw->frac = f; }, raw->cancel); }
      catch (const std::exception& e) { raw->error = e.what(); }
      raw->done = true;
    });
    s->poll->start(60);
    (*render)();
  };

  st->poll = new QTimer(this);
  toolEnd_ << [this, t = QPointer<QTimer>(st->poll)]() {
    if (t) { t->stop(); t->deleteLater(); }
    stress_.reset();
    viewer_->setMasked({});
    viewer_->setFaded({});
    viewer_->overlay()->clearLegend();
  };
  connect(st->poll, &QTimer::timeout, this, [=]() {
    auto s = weak.lock();
    if (!s || !s->running) return;
    if (!s->done) {
      if (s->bar) s->bar->setValue(int(s->frac * 1000));
      if (s->label) s->label->setText(QString("Solving... %1 s").arg(s->clock.elapsed() / 1000));
      return;
    }
    s->poll->stop();
    s->worker.join();
    s->running = false;
    if (!s->error.empty()) { if (!s->cancel) toast(QString::fromStdString(s->error), true); }
    else {
      s->has = true;
      for (const auto& w : s->out.warnings) toast(QString::fromStdString(w));
    }
    (*colors)();
    (*render)();
  });

  *render = [=]() {
    auto s = weak.lock();
    if (!s) return;
    const Material& m = material();
    QVBoxLayout* v;
    QWidget* w = panelShell("stress", "Stress test", v);
    v->addWidget(hintText("Testing " + App::I().bodyName(s->body) + ". Click its faces to hold them still or put a load on them."));
    auto* held = new QHBoxLayout;
    auto* hl = new QLabel(QString("Held still: %1 face%2").arg(s->fixed.size()).arg(s->fixed.size() == 1 ? "" : "s"));
    hl->setStyleSheet("color:#4b9dff; font-weight:600;");
    held->addWidget(hl, 1);
    if (!s->fixed.isEmpty()) held->addWidget(button("Clear", [=]() { if (auto s = weak.lock()) { s->fixed.clear(); reset(); (*draw)(); later(); } }));
    v->addLayout(held);
    for (int i = 0; i < s->loads.size(); i++) {
      auto* row = new QHBoxLayout;
      auto* t = new QLabel(QString("Load %1").arg(i + 1));
      t->setStyleSheet("color:#ff6b70; font-weight:600;");
      row->addWidget(t, 1);
      row->addWidget(button("Remove", [=]() { if (auto s = weak.lock()) { s->loads.removeAt(i); reset(); (*draw)(); later(); } }));
      v->addLayout(row);
      auto* f = new QFormLayout;
      f->addRow("Force", withUnit(numEdit(s->loads[i].force, false, [=](QJsonValue x) {
        auto s = weak.lock();
        if (!s) return;
        s->loads[i].force = x.isDouble() ? x.toDouble() : evalExpr(x.toString().mid(1), App::I().params);
        reset();
        (*draw)();
        later();
      }, 0), "N"));
      f->addRow("Direction", comboBox({{"push", "Push into the face"}, {"pull", "Pull away from the face"}, {"-Z", "Down"}, {"+Z", "Up"}, {"-X", "Left (-X)"}, {"+X", "Right (+X)"}, {"-Y", "Forward (-Y)"}, {"+Y", "Back (+Y)"}},
                                      s->loads[i].dir, [=](QString d) { if (auto s = weak.lock()) { s->loads[i].dir = d; reset(); (*draw)(); later(); } }));
      v->addLayout(f);
    }
    if (!s->loads.isEmpty()) v->addWidget(hintText("10 N is about the weight of 1 kg."));
    v->addWidget(checkRow("Include the part's own weight", s->gravity, [=](bool b) { if (auto s = weak.lock()) { s->gravity = b; reset(); later(); } }));
    auto* f = new QFormLayout;
    Choices mats;
    for (const auto& q : MATERIALS) mats << qMakePair(QString(q.id), QString(q.name));
    f->addRow("Material", comboBox(mats, m.id, [=](QString q) { Settings::get().material = q; Settings::get().save(); reset(); later(); }));
    f->addRow("Detail", optionRow({{"draft", "Fast"}, {"normal", "Normal"}, {"fine", "Fine"}}, s->quality, [=](QString q) { if (auto s = weak.lock()) s->quality = q; }));
    v->addLayout(f);
    if (s->running) {
      s->bar = bar(s->frac);
      v->addWidget(s->bar);
      s->label = hintText("Solving...");
      v->addWidget(s->label);
      v->addWidget(button("Stop", [=]() { if (auto s = weak.lock()) s->cancel = true; }), 0, Qt::AlignLeft);
    } else {
      auto* row = new QHBoxLayout;
      row->addWidget(button("Close", [this]() { cancelTool(); }));
      auto* go = button(s->has ? "Run again" : "Run stress test", run, true);
      go->setObjectName("okbtn");
      row->addWidget(go);
      v->addLayout(row);
    }
    if (s->has) {
      const double sf = m.strength / std::max(1e-9, s->out.maxStress);
      const QString c = sf < 1 ? "#ff6b70" : sf < 2 ? "#e8a93a" : "#3fbf7f";
      v->addWidget(lineRule());
      auto* big = new QLabel("Safety factor " + fmtNum(std::min(sf, 9999.0), 2));
      big->setObjectName("big");
      big->setStyleSheet("color:" + c + ";");
      v->addWidget(big);
      auto* say = new QLabel(sf < 1 ? "Likely to break." : sf < 2 ? "Marginal. Add material or reduce the load." : "Should hold.");
      say->setStyleSheet("color:" + c + ";");
      v->addWidget(say);
      const BodyOut* b = App::I().body(s->body);
      auto* r = new QFormLayout;
      auto val = [](const QString& t) { auto* l = new QLabel(t); l->setTextInteractionFlags(Qt::TextSelectableByMouse); return l; };
      r->addRow("Highest stress", val(fmtNum(s->out.maxStress, 2) + " MPa"));
      r->addRow("Material strength", val(fmtNum(m.strength, 0) + " MPa"));
      r->addRow("Bends at most", val(Settings::get().len(s->out.maxMove, 3)));
      r->addRow("Weight", val(fmtNum(b ? b->props.volume * m.rho * 1e-6 : 0, 1) + " g"));
      r->addRow("Mesh", val(QString("%L1 bricks, %2 s").arg(s->out.elements).arg(fmtNum(s->out.seconds, 1))));
      v->addLayout(r);
      auto* o = new QFormLayout;
      o->addRow("Red means", optionRow({{"relative", "Weakest"}, {"strength", "Breaks"}}, s->scale, [=](QString q) { if (auto s = weak.lock()) { s->scale = q; (*colors)(); } }));
      o->addRow("Bending", optionRow({{"off", "Off"}, {"true", "Real"}, {"big", "Big"}}, s->bend, [=](QString q) { if (auto s = weak.lock()) { s->bend = q; (*colors)(); } }));
      v->addLayout(o);
      v->addWidget(hintText("Printed parts are weaker between layers, so leave extra margin. Rounding sharp inside corners lowers the stress there."));
    }
    v->addStretch(1);
    setPanel(w);
  };

  viewer_->startPickAll({false, false, true}, [=](const Viewer::SubPick& p) {
    auto s = weak.lock();
    if (!s || s->running) return;
    if (p.body != s->body) { toast("Only the part being tested can be loaded. Close this and select the other one to test it."); return; }
    const FaceInfo fi = faceInfo(App::I().body(s->body)->shape, p.shape);
    if (fi.index < 0) return;
    QTimer::singleShot(0, this, [=]() {
      auto s = weak.lock();
      if (!s) return;
      auto same = [fi](const FaceInfo& f) { return f.index == fi.index; };
      bool used = false;
      for (const auto& f : s->fixed) used = used || same(f);
      for (const auto& L : s->loads) for (const auto& f : L.faces) used = used || same(f);
      auto take = [=]() {
        auto s = weak.lock();
        s->fixed.erase(std::remove_if(s->fixed.begin(), s->fixed.end(), same), s->fixed.end());
        for (auto& L : s->loads) L.faces.erase(std::remove_if(L.faces.begin(), L.faces.end(), same), L.faces.end());
        s->loads.erase(std::remove_if(s->loads.begin(), s->loads.end(), [](const StressLoad& L) { return L.faces.isEmpty(); }), s->loads.end());
      };
      auto done = [=]() { reset(); (*draw)(); (*render)(); };
      auto add = [=](const QString& dir) { take(); if (auto s = weak.lock()) s->loads.push_back({{fi}, 50, dir}); done(); };
      QMenu m(this);
      m.addAction("Hold still here", this, [=]() { take(); if (auto s = weak.lock()) s->fixed.push_back(fi); done(); });
      m.addAction("Push on this face", this, [=]() { add("push"); });
      m.addAction("Pull on this face", this, [=]() { add("pull"); });
      m.addAction("Press down here", this, [=]() { add("-Z"); });
      if (!s->loads.isEmpty() && !used) m.addAction(QString("Share load %1").arg(s->loads.size()), this, [=]() { if (auto s = weak.lock()) s->loads.last().faces.push_back(fi); done(); });
      if (used) { m.addSeparator(); m.addAction("Take it off this face", this, [=]() { take(); done(); }); }
      m.exec(QCursor::pos());
    });
  });
  toolRebuilt_ = [=]() {
    auto s = weak.lock();
    if (!s) return;
    const BodyOut* b = App::I().body(s->body);
    if (!b) { QTimer::singleShot(0, this, [this]() { cancelTool(); }); return; }
    if (b->serial == s->serial) return;
    s->serial = b->serial;
    s->cancel = true;
    s->fixed.clear();
    s->loads.clear();
    s->has = false;
    (*colors)();
    (*draw)();
    (*render)();
    toast("The part changed, so pick the faces again.");
  };
  toolDemo_ = [=]() { (*draw)(); run(); };
  (*draw)();
  (*render)();
}

// ======================= wind tunnel =======================
struct WindState {
  QStringList ids;
  QString wind = "+X", quality = "draft", slice = "off", smooth = "normal";
  bool ground = true, flow = true, surface = true;
  double speed = 10;
  WindTunnel t;
  std::mutex m;                 // guards what analyze() writes and forces
  std::condition_variable cv;
  std::thread worker;
  bool quit = false, run = true, restart = true, ready = false;
  std::string error;
  std::vector<float> V;
  std::vector<unsigned> T;
  int gen = 0, seenGen = 0;     // finished readings
  WindTunnel::Forces f;
  double re = 600;
  bool grounded = false;
  // display
  struct Part { TriMesh mesh; Handle(MeshObj) obj; };
  std::vector<Part> parts;
  double partDx = 0;
  static constexpr int NP = 1100, TRAIL = 10;
  std::vector<std::array<double, 3>> pos, hist;
  std::vector<int> age;
  double box[4] = {0, 0, 0, 0};
  int frame = 0;
  bool framed = false;
  bool fresh = false;           // the grid changed: flow lines start over
  QTimer* tick = nullptr;
  QPointer<QLabel> big, note, cd, cl, lift, side, area, grid;
  QPointer<QProgressBar> bar;
  ~WindState() {
    { std::lock_guard<std::mutex> l(m); quit = true; }
    cv.notify_all();
    if (worker.joinable()) worker.join();
  }
};

static void windLoop(WindState* s) {
  int k = 4;
  for (;;) {
    bool setup = false;
    {
      std::unique_lock<std::mutex> l(s->m);
      s->cv.wait(l, [s]() { return s->quit || s->restart || (s->run && s->ready); });
      if (s->quit) return;
      if (s->restart) { setup = true; s->restart = false; s->ready = false; }
    }
    if (setup) {
      std::lock_guard<std::mutex> l(s->m);
      try {
        double low = 1e300;
        for (size_t i = 2; i < s->V.size(); i += 3) low = std::min(low, double(s->V[i]));
        s->grounded = s->ground && std::fabs(low) < 0.6 && s->wind[1] != 'Z';
        s->t.setup(s->V, s->T, s->wind.toStdString(), s->quality.toStdString(), s->speed, s->grounded, s->re);
        s->error.clear();
        s->ready = s->fresh = true;
        s->f = {};
        k = 4;
      } catch (const std::exception& e) { s->error = e.what(); s->run = false; }
      s->gen++;
      continue;
    }
    const auto t0 = std::chrono::steady_clock::now();
    s->t.step(k);
    {
      std::lock_guard<std::mutex> l(s->m);
      if (!s->t.analyze()) {  // too rough for this grid: use thicker air
        s->re = std::max(80.0, s->re * 0.6);
        s->restart = true;
      } else { s->f = s->t.forces(); s->gen++; }
    }
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    k = std::max(2, std::min(40, int(k * (ms < 60 ? 1.4 : ms > 140 ? 0.7 : 1) + 0.5)));
    std::this_thread::sleep_for(std::chrono::milliseconds(2));  // lets the window have a turn
  }
}

void MainWindow::windTool() {
  App& A = App::I();
  QStringList ids, all;
  for (const auto& b : A.bodies) if (!b.hole && !A.isHidden(b.id)) all << b.id;
  for (const auto& i : selIds()) if (all.contains(i)) ids << i;
  if (ids.isEmpty()) ids = all;
  if (ids.isEmpty()) { toast("Make a part first.", true); return; }
  beginTool("wind");
  A.sel.clear();
  emit A.selectionChanged();
  hint("Air flows past the part. Red = air pushing hard, blue = suction. Drag to look around. Esc closes.");
  auto st = std::make_shared<WindState>();
  wind_ = st;
  st->ids = ids;
  for (const auto& id : ids) {
    const BodyOut* b = A.body(id);
    const double diag = std::sqrt(std::pow(b->props.xmax - b->props.xmin, 2) + std::pow(b->props.ymax - b->props.ymin, 2) + std::pow(b->props.zmax - b->props.zmin, 2));
    WindState::Part p;
    p.mesh = meshOf(b->shape, std::max(0.02, diag * 0.002), 0.25);
    const TriMesh w = weld(p.mesh);
    const unsigned base = unsigned(st->V.size() / 3);
    st->V.insert(st->V.end(), w.V.begin(), w.V.end());
    for (unsigned t : w.T) st->T.push_back(base + t);
    st->parts.push_back(p);
  }
  std::weak_ptr<WindState> weak = st;
  st->worker = std::thread(windLoop, st.get());
  st->cv.notify_all();

  auto spawn = [](WindState& s, int i, double x) {
    auto* r = QRandomGenerator::global();
    const std::array<double, 3> p{x >= 0 ? x : 0.5 + r->generateDouble() * 1.5, s.box[0] + r->generateDouble() * (s.box[1] - s.box[0]), s.box[2] + r->generateDouble() * (s.box[3] - s.box[2])};
    s.pos[i] = p;
    for (int k = 0; k < WindState::TRAIL; k++) s.hist[i * WindState::TRAIL + k] = p;
    s.age[i] = 0;
  };
  auto restart = [weak]() { if (auto s = weak.lock()) { { std::lock_guard<std::mutex> l(s->m); s->restart = true; s->run = true; s->ready = false; s->re = 600; } s->cv.notify_all(); } };

  auto surface = [=](WindState& s) {
    for (size_t k = 0; k < s.parts.size(); k++) {
      const QString key = "tool.wind" + QString::number(k);
      if (!s.surface) { viewer_->removeExtra(key); continue; }
      auto& P = s.parts[k];
      if (s.partDx != s.t.dx || P.obj.IsNull()) {
        const TriMesh m = subdivide(P.mesh, s.t.dx * 1.1, 200000);
        P.obj = new MeshObj();
        P.obj->V = m.V;
        P.obj->N = m.N;
        P.obj->T = m.T;
        P.obj->C.resize(m.V.size());
      }
      const auto &V = P.obj->V, &N = P.obj->N;
      for (size_t i = 0; i < V.size() / 3; i++) {
        bool ok;
        const double g = s.t.dx * 0.7;
        const double rho = s.t.sampleRho(s.t.toLattice({V[3 * i] + N[3 * i] * g, V[3 * i + 1] + N[3 * i + 1] * g, V[3 * i + 2] + N[3 * i + 2] * g}), &ok);
        rampColor(FLOW_RAMP, ((ok ? s.t.cp(rho) : 0) + 1.2) / 2.2, &P.obj->C[3 * i]);
      }
      viewer_->showExtra(key, P.obj);
    }
    s.partDx = s.t.dx;
    viewer_->setMasked(s.surface ? QSet<QString>(s.ids.begin(), s.ids.end()) : QSet<QString>());
  };
  auto sliceView = [=](WindState& s) {
    if (s.slice == "off") { viewer_->removeExtra("tool.slice"); return; }
    const WindTunnel& t = s.t;
    const bool side = s.slice == "side";
    const int W = t.N[0], H = side ? t.N[2] : t.N[1], fix = side ? t.N[1] / 2 : int((s.box[2] + s.box[3]) / 2);
    Handle(MeshObj) m = new MeshObj();
    m->unlit = true;
    m->alpha = 0.8f;
    m->V.reserve(size_t(W) * H * 3);
    for (int j = 0; j < H; j++) for (int i = 0; i < W; i++) {
      const int x = i, y = side ? fix : j, z = side ? j : fix;
      const auto p = t.toWorld({x + 0.5, y + 0.5, z + 0.5});
      m->V.insert(m->V.end(), {float(p[0]), float(p[1]), float(p[2])});
      float c[3] = {0.25f, 0.26f, 0.28f};
      if (!t.solid(x, y, z)) rampColor(FLOW_RAMP, t.speedAt(t.at(x, y, z)) / 1.6, c);
      m->C.insert(m->C.end(), {c[0], c[1], c[2]});
    }
    for (int j = 0; j + 1 < H; j++) for (int i = 0; i + 1 < W; i++) { const unsigned a = j * W + i; m->T.insert(m->T.end(), {a, a + 1, a + W + 1, a, a + W + 1, a + W}); }
    viewer_->showExtra("tool.slice", m);
  };
  auto stats = [=](WindState& s) {
    if (!s.big) return;
    const auto& f = s.f;
    s.big->setText(!s.error.empty() ? "Stopped" : !s.ready ? "Preparing..." : f.settled ? fmtNum(std::fabs(f.drag), 3) + " N drag" : "Measuring...");
    s.note->setText(!s.error.empty() ? QString::fromStdString(s.error) : f.settled ? "Steady average. It keeps getting better while it runs." : QString("Letting the air settle: %1%").arg(int(f.progress * 100)));
    s.bar->setValue(int(f.progress * 1000));
    auto v = [&](double x, int d = 3) { return f.settled ? fmtNum(x, d) : QString("-"); };
    s.cd->setText(v(f.cd));
    s.cl->setText(v(f.cl));
    s.lift->setText(f.settled ? fmtNum(std::fabs(f.lift), 3) + (f.lift >= 0 ? " N up" : " N down") : "-");
    s.side->setText(f.settled ? fmtNum(f.side, 3) + " N" : "-");
    s.area->setText(fmtNum(f.areaMM2 / 100, 2) + " cm" + QChar(0x00B2));
    s.grid->setText(QString("%1 x %2 x %3, %L4 steps").arg(s.t.N[0]).arg(s.t.N[1]).arg(s.t.N[2]).arg(s.t.steps));
  };

  st->tick = new QTimer(this);
  connect(st->tick, &QTimer::timeout, this, [=]() {
    auto sp = weak.lock();
    if (!sp) return;
    WindState& s = *sp;
    std::unique_lock<std::mutex> l(s.m, std::try_to_lock);
    if (!l.owns_lock()) return;
    s.frame++;
    if (!s.ready) { stats(s); return; }
    const WindTunnel& t = s.t;
    if (s.fresh) {
      s.fresh = false;
      int y0 = t.N[1], y1 = 0, z0 = t.N[2], z1 = 0;
      for (int z = 0; z < t.N[2]; z++) for (int y = 0; y < t.N[1]; y++) for (int x = 0; x < t.N[0]; x++) if (t.solid(x, y, z)) { y0 = std::min(y0, y); y1 = std::max(y1, y); z0 = std::min(z0, z); z1 = std::max(z1, z); }
      const double my = (y1 - y0) * 0.35 + 2, mz = (z1 - z0) * 0.35 + 2;
      s.box[0] = std::max(1.0, y0 - my); s.box[1] = std::min(t.N[1] - 1.0, y1 + 1 + my);
      s.box[2] = std::max(s.grounded ? 0.2 : 1.0, z0 - mz); s.box[3] = std::min(t.N[2] - 1.0, z1 + 1 + mz);
      s.pos.assign(s.NP, {});
      s.hist.assign(size_t(s.NP) * s.TRAIL, {});
      s.age.assign(s.NP, 0);
      for (int i = 0; i < s.NP; i++) spawn(s, i, QRandomGenerator::global()->generateDouble() * t.N[0] * 0.9);
      sliceView(s);
      if (!s.framed) {  // step back far enough to see the air around the part
        s.framed = true;
        Bnd_Box b = boxOf(s.ids);
        double q[6];
        b.Get(q[0], q[1], q[2], q[3], q[4], q[5]);
        const double g = 0.55 * std::max({q[3] - q[0], q[4] - q[1], q[5] - q[2]});
        Bnd_Box all;
        all.Update(q[0] - g, q[1] - g, q[2], q[3] + 1.6 * g, q[4] + g, q[5] + g);
        viewer_->fitBox(all);
      }
    }
    if (s.gen != s.seenGen && s.frame % 6 == 0) {
      s.seenGen = s.gen;
      surface(s);
      if (s.frame % 24 == 0) sliceView(s);
      stats(s);
    }
    if (!s.flow) { viewer_->removeExtra("tool.flow"); return; }
    if (!s.run) return;
    const double kv = t.N[0] / (110 * t.u0);
    Handle(LinesObj) L = new LinesObj();
    L->width = 1.7f;
    L->P.reserve(size_t(s.NP) * (s.TRAIL - 1) * 6);
    L->C.reserve(L->P.capacity());
    for (int i = 0; i < s.NP; i++) {
      auto p = s.pos[i];
      const auto q = t.sample(p);
      for (int a = 0; a < 3; a++) p[a] += q[a + 1] * kv;
      s.age[i]++;
      const double sp = std::sqrt(q[1] * q[1] + q[2] * q[2] + q[3] * q[3]) / t.u0;
      if (p[0] < 0 || p[1] < 0 || p[2] < 0 || p[0] >= t.N[0] - 1 || p[1] >= t.N[1] || p[2] >= t.N[2] || t.solid(int(p[0]), int(p[1]), int(p[2])) || s.age[i] > 420 || (sp < 1e-4 && s.age[i] > 60)) { spawn(s, i, -1); continue; }
      s.pos[i] = p;
      auto* h = &s.hist[size_t(i) * s.TRAIL];
      std::copy(h + 1, h + s.TRAIL, h);
      h[s.TRAIL - 1] = p;
      float c[3];
      rampColor(FLOW_RAMP, sp / 1.6, c);
      auto a = t.toWorld(h[0]);
      for (int k = 1; k < s.TRAIL; k++) {
        const auto b = t.toWorld(h[k]);
        const float g = float(k) / s.TRAIL, bg = 0.45f;
        L->P.insert(L->P.end(), {float(a[0]), float(a[1]), float(a[2]), float(b[0]), float(b[1]), float(b[2])});
        for (int e = 0; e < 2; e++) L->C.insert(L->C.end(), {c[0] * g + bg * (1 - g), c[1] * g + bg * (1 - g), c[2] * g + bg * (1 - g)});
        a = b;
      }
    }
    viewer_->showExtra("tool.flow", L);
  });
  toolEnd_ << [this, t = QPointer<QTimer>(st->tick)]() {
    if (t) { t->stop(); t->deleteLater(); }
    wind_.reset();
    viewer_->setMasked({});
    viewer_->overlay()->clearLegend();
  };

  viewer_->overlay()->setLayer("tool.windarrow", [=](QPainter& p) {
    auto s = weak.lock();
    if (!s) return;
    // in front of the part, pointing at it
    const Bnd_Box box = boxOf(s->ids);
    if (box.IsVoid()) return;
    double q[6];
    box.Get(q[0], q[1], q[2], q[3], q[4], q[5]);
    const int ax = s->wind[1] == 'X' ? 0 : s->wind[1] == 'Y' ? 1 : 2;
    const double sg = s->wind[0] == '-' ? -1 : 1, big = std::max({q[3] - q[0], q[4] - q[1], q[5] - q[2]});
    gp_Pnt tip((q[0] + q[3]) / 2, (q[1] + q[4]) / 2, ax == 2 ? (q[2] + q[5]) / 2 : q[2] + (q[5] - q[2]) * 0.6), tail;
    tip.SetCoord(ax + 1, (sg > 0 ? q[ax] : q[ax + 3]) - sg * big * 0.18);
    tail = tip;
    tail.SetCoord(ax + 1, tip.Coord(ax + 1) - sg * big * 0.32);
    const QPointF a = viewer_->overlay()->at(tail), b = viewer_->overlay()->at(tip);
    const QPointF d = b - a;
    const double L = std::hypot(d.x(), d.y());
    if (L < 4) return;
    const QPointF u = d / L, n(-u.y(), u.x()), base = b - u * 18;
    p.setPen(QPen(QColor(20, 24, 28), 9, Qt::SolidLine, Qt::RoundCap));
    p.drawLine(a, base);
    p.setPen(QPen(QColor("#5aa2ff"), 6, Qt::SolidLine, Qt::RoundCap));
    p.drawLine(a, base);
    p.setPen(QPen(QColor(20, 24, 28), 1.5));
    p.setBrush(QColor("#5aa2ff"));
    p.drawPolygon(QPolygonF{b, base + n * 11, base - n * 11});
    viewer_->overlay()->label(p, a + QPointF(-10, 14), "Wind " + fmtNum(s->speed, 1) + " m/s");
  });
  auto legend = [=]() { auto s = weak.lock(); if (s && s->surface) viewer_->overlay()->setLegend("Air pressure on the part", FLOW_RAMP, "suction", "pushing hard", "Flow lines: blue is slow, red is fast"); else viewer_->overlay()->clearLegend(); };

  QVBoxLayout* v;
  QWidget* w = panelShell("wind", "Wind tunnel", v);
  QStringList names;
  for (const auto& i : ids) names << A.bodyName(i);
  v->addWidget(hintText("Testing " + (names.size() > 3 ? QString("%1 parts").arg(names.size()) : names.join(", "))));
  st->big = new QLabel("Preparing...");
  st->big->setObjectName("big");
  v->addWidget(st->big);
  st->note = hintText("");
  v->addWidget(st->note);
  st->bar = bar(0);
  v->addWidget(st->bar);
  auto* r = new QFormLayout;
  auto val = [r](const QString& n) { auto* l = new QLabel("-"); l->setTextInteractionFlags(Qt::TextSelectableByMouse); r->addRow(n, l); return l; };
  st->cd = val("Drag coefficient (Cd)");
  st->lift = val("Lift");
  st->cl = val("Lift coefficient (Cl)");
  st->side = val("Side force");
  st->area = val("Frontal area");
  st->grid = val("Grid");
  v->addLayout(r);
  v->addWidget(lineRule());
  auto* f = new QFormLayout;
  f->addRow("Wind blows", comboBox({{"+X", "Toward +X (right)"}, {"-X", "Toward -X (left)"}, {"+Y", "Toward +Y (back)"}, {"-Y", "Toward -Y (front)"}, {"-Z", "Down"}, {"+Z", "Up"}}, "+X", [=](QString q) { if (auto s = weak.lock()) { { std::lock_guard<std::mutex> l(s->m); s->wind = q; } restart(); } }));
  f->addRow("Speed", withUnit(numEdit(10, false, [=](QJsonValue x) { if (auto s = weak.lock()) { std::lock_guard<std::mutex> l(s->m); s->speed = std::max(0.1, x.toDouble(10)); s->t.speed = s->speed; if (s->ready) s->f = s->t.forces(); stats(*s); } viewer_->overlay()->update(); }, 0.1), "m/s"));
  f->addRow("Detail", optionRow({{"test", "Fast"}, {"draft", "Normal"}, {"normal", "Fine"}}, "draft", [=](QString q) { if (auto s = weak.lock()) { { std::lock_guard<std::mutex> l(s->m); s->quality = q; } restart(); } }));
  v->addLayout(f);
  v->addWidget(checkRow("Stands on the ground, no air under it", true, [=](bool b) { if (auto s = weak.lock()) { { std::lock_guard<std::mutex> l(s->m); s->ground = b; } restart(); } }));
  v->addWidget(checkRow("Flow lines", true, [=](bool b) { if (auto s = weak.lock()) s->flow = b; }));
  v->addWidget(checkRow("Pressure colors on the part", true, [=](bool b) { if (auto s = weak.lock()) { std::lock_guard<std::mutex> l(s->m); s->surface = b; if (s->ready) surface(*s); } legend(); }));
  auto* f2 = new QFormLayout;
  f2->addRow("Speed slice", optionRow({{"off", "Off"}, {"side", "Side"}, {"top", "Top"}}, "off", [=](QString q) { if (auto s = weak.lock()) { std::lock_guard<std::mutex> l(s->m); s->slice = q; if (s->ready) sliceView(*s); } }));
  v->addLayout(f2);
  auto* row = new QHBoxLayout;
  row->addWidget(button("Close", [this]() { cancelTool(); }));
  auto* pause = new QPushButton("Pause");
  connect(pause, &QPushButton::clicked, this, [=]() {
    auto s = weak.lock();
    if (!s) return;
    bool on;
    { std::lock_guard<std::mutex> l(s->m); on = s->run = !s->run; }
    s->cv.notify_all();
    pause->setText(on ? "Pause" : "Go on");
  });
  row->addWidget(pause);
  row->addWidget(button("Restart", [=]() { restart(); pause->setText("Pause"); }));
  v->addLayout(row);
  v->addWidget(hintText("These are estimates: good for comparing shapes and finding draggy spots. Expect the numbers to be off by 20 to 30 percent."));
  v->addStretch(1);
  setPanel(w);
  legend();
  toolRebuilt_ = [=]() { auto s = weak.lock(); if (!s) return; for (const auto& i : s->ids) if (!App::I().body(i)) { QTimer::singleShot(0, this, [this]() { cancelTool(); }); return; } };
  st->tick->start(33);
}

// ======================= for the self test =======================
bool MainWindow::startDemo(const QString& what, const QString& body) {
  App& A = App::I();
  cancelTool();
  if (!A.body(body)) return false;
  A.sel = {body};
  emit A.selectionChanged();
  if (what == "wind") {
    windTool();
    if (!wind_) return false;
    { std::lock_guard<std::mutex> l(wind_->m); wind_->quality = "test"; wind_->restart = true; }
    wind_->cv.notify_all();
    return true;
  }
  stressTool();
  if (!stress_) return false;
  // hold the back of the wall, press on the shelf
  const TopoDS_Shape s = A.body(body)->shape;
  TopTools_IndexedMapOfShape map;
  TopExp::MapShapes(s, TopAbs_FACE, map);
  FaceInfo lo, hi;
  for (int i = 1; i <= map.Extent(); i++) {
    const FaceInfo f = faceInfo(s, map(i));
    if (lo.index < 0 || f.c.X() < lo.c.X()) lo = f;
    if (f.n.Z() > 0.99 && f.area > hi.area) hi = f;
  }
  stress_->fixed = {lo};
  stress_->loads = {{{hi}, 40, "-Z"}};
  stress_->bend = "big";
  toolDemo_();
  return true;
}
bool MainWindow::demoResult(double* a, double* b) const {
  if (stress_) { if (!stress_->has) return false; *a = stress_->out.maxStress; *b = stress_->out.maxMove; return true; }
  if (wind_) { std::lock_guard<std::mutex> l(wind_->m); if (!wind_->f.settled) return false; *a = wind_->f.cd; *b = wind_->f.drag; return true; }
  return false;
}
