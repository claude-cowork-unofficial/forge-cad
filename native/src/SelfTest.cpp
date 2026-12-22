// `ForgeCAD --selftest <folder>`: builds models with every tool through the real app, checks the
// geometry against exact values, exports STEP, 3MF and STL, draws with synthetic mouse clicks, runs
// the stress test and the wind tunnel, saves pictures, writes report.txt, then exits.
#include "Doc.h"
#ifndef FORGE_BUILD
#define FORGE_BUILD "local"
#endif
#include "MainWindow.h"
#include "Mesh.h"
#include "Sketch2D.h"
#include "Sketcher.h"
#include "Viewer.h"

#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QMouseEvent>
#include <QFile>
#include <QJsonArray>
#include <QJsonObject>
#include <QTextStream>
#include <QTimer>
#include <cmath>
#include <functional>
#include <memory>

namespace {
using O = QJsonObject;
using A_ = QJsonArray;

O prim(const char* id, const char* kind, O dims, A_ pos, bool hole = false) {
  O o{{"id", id}, {"type", "prim"}, {"kind", kind}, {"dims", dims}, {"pos", pos}, {"rot", A_{0, 0, 0}}};
  if (hole) o["hole"] = true;
  return o;
}
O rect(double x0, double y0, double x1, double y1) { return O{{"t", "rect"}, {"a", A_{x0, y0}}, {"b", A_{x1, y1}}}; }
O circle(double x, double y, double r) { return O{{"t", "circle"}, {"c", A_{x, y}}, {"r", r}}; }
O line(double x0, double y0, double x1, double y1) { return O{{"t", "line"}, {"a", A_{x0, y0}}, {"b", A_{x1, y1}}}; }
O sketch(const char* id, O plane, A_ ents) { return O{{"id", id}, {"type", "sketch"}, {"plane", plane}, {"ents", ents}}; }

// Runs one step after another, waiting for each to be ready without freezing the window.
class Runner : public QObject {
 public:
  Runner(MainWindow* w, const QString& dir) : QObject(w), w(w), dir(dir) { clock.start(); }
  MainWindow* w;
  QString dir;
  QStringList report;
  int failures = 0;
  QElapsedTimer clock;
  void check(bool ok, const QString& what) {
    report << QString(ok ? "PASS  " : "FAIL  ") + what;
    fprintf(stderr, "%s\n", report.last().toUtf8().constData());
    if (!ok) failures++;
  }
  void close(double got, double want, double tol, const QString& what) { check(std::fabs(got - want) <= tol, QString("%1 (%2, expected %3)").arg(what).arg(got, 0, 'f', 2).arg(want, 0, 'f', 2)); }
  void then(int delay, std::function<void()> fn) { steps << Step{delay, nullptr, 0, fn}; }
  void wait(std::function<bool()> ready, int limit, std::function<void()> fn) { steps << Step{50, ready, limit, fn}; }
  void go() {
    if (steps.isEmpty()) return;
    const Step s = steps.takeFirst();
    QElapsedTimer t;
    t.start();
    poll(s, t);
  }

 private:
  struct Step { int delay; std::function<bool()> ready; int limit; std::function<void()> fn; };
  QList<Step> steps;
  void poll(Step s, QElapsedTimer t) {
    QTimer::singleShot(s.delay, this, [this, s, t]() {
      if (s.ready && !s.ready() && t.elapsed() < s.limit) { poll(s, t); return; }
      try { s.fn(); } catch (const std::exception& e) { check(false, QString("no crash: ") + e.what()); }
      go();
    });
  }
};
}  // namespace

int runSelfTest(MainWindow* w, const QString& outDir) {
  QDir().mkpath(outDir);
  auto* R = new Runner(w, outDir);
  App& A = App::I();
  auto built = std::make_shared<bool>(false);
  QObject::connect(&A, &App::rebuilt, w, [built]() { *built = true; });
  auto ready = [built]() { return *built && !App::I().busy(); };
  auto load = [built, w](const QString& name, const A_& feats, const O& look = {}) {
    w->endDemo();
    *built = false;
    App& A = App::I();
    A.doc = App::newDoc();
    A.doc["name"] = name;
    A.doc["nextId"] = 100;
    A.doc["features"] = feats;
    A.doc["look"] = look;
    A.sel.clear();
    A.changed();
  };
  auto grab = [R, w](const QString& name) { R->check(w->grab().toImage().save(R->dir + "/" + name + ".png"), "picture " + name); };
  auto volume = [](const QString& id) { const BodyOut* b = App::I().body(id); return b ? b->props.volume : -1; };
  auto statuses = [R]() { for (const auto& s : App::I().status) if (!s.ok) R->check(false, "step " + s.id + ": " + s.err); };

  // ---- shapes, holes, groups, edges, copies
  R->then(200, [=]() {
    load("Self test", {
      prim("f1", "box", {{"w", 40}, {"d", 30}, {"h", 10}, {"r", 0}}, {0, 0, 5}),
      prim("f2", "cylinder", {{"dia", 10}, {"h", 12}}, {0, 0, 6}, true),
      O{{"id", "f3"}, {"type", "group"}, {"bodies", A_{"f1", "f2"}}},
      O{{"id", "f4"}, {"type", "fillet"}, {"body", "f3"}, {"edges", A_{A_{0, -15, 10}, A_{0, 15, 10}}}, {"r", 2}},
      prim("f5", "torus", {{"dia", 24}, {"tube", 6}}, {0, 40, 3}),
      O{{"id", "f6"}, {"type", "pattern"}, {"bodies", A_{"f5"}}, {"kind", "lin"}, {"count", 3}, {"axis", "X"}, {"step", 30}},
      O{{"id", "f7"}, {"type", "prim"}, {"kind", "polygon"}, {"dims", O{{"n", 6}, {"dia", 20}, {"h", 15}}}, {"pos", A_{-45, 0, 7.5}}, {"rot", A_{0, 0, 30}}},
      O{{"id", "f8"}, {"type", "mirror"}, {"bodies", A_{"f7"}}, {"plane", "YZ"}, {"off", 0}},
      prim("f9", "box", {{"w", 30}, {"d", 30}, {"h", 20}, {"r", 0}}, {0, -50, 10}),
      O{{"id", "f10"}, {"type", "shell"}, {"body", "f9"}, {"faces", A_{O{{"c", A_{0, -50, 20}}, {"n", A_{0, 0, 1}}}}}, {"t", 2}},
      prim("f11", "box", {{"w", 20}, {"d", 20}, {"h", 20}, {"r", 0}}, {45, -50, 10}),
      O{{"id", "f12"}, {"type", "chamfer"}, {"body", "f11"}, {"edges", A_{O{{"mid", A_{55, -50, 20}}, {"type", "LINE"}}}}, {"d", 4}},
    }, O{{"f1", O{{"color", "#3a9bff"}}}, {"f5", O{{"color", "#ffa53a"}}}, {"f7", O{{"color", "#7ad36b"}}}, {"f2", O{{"hole", true}}}});
  });
  R->wait(ready, 60000, [=]() {
    App& A = App::I();
    statuses();
    R->check(A.bodies.size() == 8, QString("8 bodies built (got %1)").arg(A.bodies.size()));
    R->check(volume("f3") > 10900 && volume("f3") < 11214, QString("grouped box with hole and fillets has the right volume (%1 mm3)").arg(volume("f3"), 0, 'f', 1));
    R->close(volume("f9"), 5832, 0.5, "shelled box has 2 mm walls, mm3");
    R->close(volume("f11"), 7840, 0.5, "chamfer cuts 4 mm, mm3");
    if (const BodyOut* t = A.body("f6.0.2")) R->close((t->props.xmin + t->props.xmax) / 2, 60, 1e-3, "pattern copy sits along X"); else R->check(false, "pattern copies exist");
    if (const BodyOut* m = A.body("f8.0")) R->close((m->props.xmin + m->props.xmax) / 2, 45, 1e-3, "mirror copy sits on the other side"); else R->check(false, "mirror copy exists");
    w->viewer()->fitAll();
  });
  R->then(700, [=]() {
    QImage img = w->viewer()->screenshot();
    R->check(!img.isNull() && img.save(outDir + "/screenshot.png"), "viewport screenshot saved");
    // the parts really have to be on screen: look for their blue, orange and green
    int blue = 0, orange = 0, green = 0;
    for (int y = 0; y < img.height(); y += 2)
      for (int x = 0; x < img.width(); x += 2) {
        const QColor c = img.pixelColor(x, y);
        if (c.saturation() < 90 || c.value() < 70) continue;
        const int hue = c.hue();
        if (c.saturation() > 150 && hue > 200 && hue < 222) blue++;
        else if (hue > 24 && hue < 44) orange++;
        else if (hue > 95 && hue < 125) green++;
      }
    R->check(blue > 300 && orange > 300 && green > 300, QString("parts are drawn (blue %1, orange %2, green %3 samples)").arg(blue).arg(orange).arg(green));
    grab("window");
    const QString step = outDir + "/selftest.step";
    QStringList warnings;
    QString err;
    const bool ok = w->exportStepTo(step, &warnings, &err);
    R->check(ok, "STEP export" + (ok ? QString() : ": " + err));
    R->check(warnings.isEmpty(), "STEP export has no warnings" + (warnings.isEmpty() ? QString() : ": " + warnings.join("; ")));
    QFile f(step);
    QByteArray text;
    if (f.open(QIODevice::ReadOnly)) text = f.readAll();
    R->check(text.contains("MANIFOLD_SOLID_BREP") && text.contains("CYLINDRICAL_SURFACE") && text.contains("TOROIDAL_SURFACE"), "STEP has true solids and curved surfaces");
    Kernel k;
    const int n = k.addStepFile("re", text);
    R->check(n == 8, QString("STEP re-import gives 8 solids (got %1)").arg(n));
    QFile pj(outDir + "/selftest.forgecad");
    if (pj.open(QIODevice::WriteOnly)) pj.write(App::I().projectJson());
  });

  // ---- sketches, text, screws and the other new tools
  const O XZ = sk2::standardPlane("XZ");
  R->then(100, [=]() {
    load("Tools", {
      sketch("f1", sk2::standardPlane("XY"), {rect(-90, -20, -50, 20), circle(-70, 0, 8)}),
      O{{"id", "f2"}, {"type", "extrude"}, {"sketch", "f1"}, {"prof", A_{0}}, {"dist", 12}, {"mode", "one"}, {"op", "new"}},
      sketch("f3", XZ, {line(-30, 0, -20, 0), line(-20, 0, -20, 30), line(-20, 30, -30, 0)}),
      O{{"id", "f4"}, {"type", "revolve"}, {"sketch", "f3"}, {"axis", 1}, {"angle", 360}, {"op", "new"}},
      sketch("f5", sk2::standardPlane("XY", 0), {rect(10, -15, 40, 15)}),
      sketch("f6", sk2::standardPlane("XY", 30), {circle(25, 0, 8)}),
      O{{"id", "f7"}, {"type", "loft"}, {"sketches", A_{"f5", "f6"}}, {"ruled", false}, {"op", "new"}},
      sketch("f8", XZ, {line(55, 0, 55, 20), O{{"t", "arc"}, {"a", A_{55, 20}}, {"m", A_{60.858, 34.142}}, {"b", A_{75, 40}}}, line(75, 40, 95, 40)}),
      O{{"id", "f9"}, {"type", "sweep"}, {"path", "f8"}, {"sketch", ""}, {"dia", 8}, {"wall", 1.5}, {"op", "new"}},
      prim("f10", "box", {{"w", 80}, {"d", 30}, {"h", 10}, {"r", 0}}, {-50, -55, 5}),
      O{{"id", "f11"}, {"type", "text"}, {"text", "Forge CAD"}, {"font", "Roboto"}, {"bold", true}, {"size", 9}, {"depth", 1.5}, {"align", "center"}, {"plane", sk2::standardPlane("XY", 10)}, {"at", A_{-50, -51}}, {"op", "cut"}, {"targets", A_{"f10"}}},
      O{{"id", "f12"}, {"type", "hole"}, {"body", "f10"}, {"points", A_{O{{"p", A_{-84, -55, 10}}, {"n", A_{0, 0, 1}}}, O{{"p", A_{-16, -55, 10}}, {"n", A_{0, 0, 1}}}}}, {"kind", "cbore"}, {"d", 3.4}, {"headD", 6.5}, {"headH", 3.4}, {"through", true}, {"tip", true}},
      prim("f13", "cylinder", {{"dia", 10}, {"h", 24}}, {15, -55, 12}),
      O{{"id", "f14"}, {"type", "thread"}, {"body", "f13"}, {"faces", A_{O{{"c", A_{15, -55, 12}}, {"n", A_{1, 0, 0}}}}}, {"pitch", 1.5}, {"loosen", 0.1}, {"length", 0}, {"fromTop", true}, {"left", false}},
      prim("f15", "box", {{"w", 20}, {"d", 20}, {"h", 6}, {"r", 0}}, {45, -55, 3}),
      prim("f16", "sphere", {{"dia", 14}}, {80, -55, 14}),
      O{{"id", "f17"}, {"type", "hull"}, {"bodies", A_{"f15", "f16"}}, {"smooth", "normal"}, {"keep", false}},
      prim("f18", "box", {{"w", 20}, {"d", 20}, {"h", 20}, {"r", 0}}, {-20, 50, 10}),
      O{{"id", "f19"}, {"type", "draft"}, {"body", "f18"}, {"faces", A_{O{{"c", A_{-10, 50, 10}}, {"n", A_{1, 0, 0}}}}}, {"angle", 10}, {"z", 0}},
      O{{"id", "f20"}, {"type", "text"}, {"text", "3D"}, {"font", "Pacifico"}, {"size", 16}, {"depth", 5}, {"align", "center"}, {"plane", sk2::standardPlane("XY")}, {"at", A_{25, 50}}, {"op", "new"}},
    }, O{{"f2", O{{"color", "#3a9bff"}}}, {"f4", O{{"color", "#ffa53a"}}}, {"f7", O{{"color", "#7ad36b"}}}, {"f9", O{{"color", "#2fbf9b"}}}, {"f10", O{{"color", "#5b6cff"}}}, {"f13", O{{"color", "#eceff1"}}},
         {"f17", O{{"color", "#ff5fa8"}}}, {"f18", O{{"color", "#f2c94c"}}}, {"f20", O{{"color", "#e0483a"}}}});
  });
  R->wait(ready, 180000, [=]() {
    const double pi = M_PI;
    statuses();
    R->close(volume("f2"), (1600 - pi * 64) * 12, 0.05, "extruded sketch with a round hole, mm3");
    R->close(volume("f4"), pi * 100 * 30 / 3, 0.05, "revolved triangle is a cone, mm3");
    R->check(volume("f7") > 8000 && volume("f7") < 27000, QString("loft blends square to circle (%1 mm3)").arg(volume("f7"), 0, 'f', 0));
    R->close(volume("f9"), pi * (16 - 6.25) * (20 + pi * 10 + 20), 2, "hollow pipe along a path, mm3");
    const double block = 24000 - 2 * (pi * 1.7 * 1.7 * 10 + pi * (3.25 * 3.25 - 1.7 * 1.7) * 3.4);
    R->check(volume("f10") < block - 100 && volume("f10") > block - 900, QString("engraved block with two counterbored holes (%1 mm3)").arg(volume("f10"), 0, 'f', 1));
    const double rod = pi * 25 * 24;
    R->check(volume("f13") < rod * 0.92 && volume("f13") > rod * 0.75, QString("M10 thread cut into the rod (%1 of %2 mm3)").arg(volume("f13"), 0, 'f', 1).arg(rod, 0, 'f', 1));
    R->check(volume("f17") > 2400 + 1436, QString("hull wraps box and ball (%1 mm3)").arg(volume("f17"), 0, 'f', 0));
    R->close(volume("f18"), 8000 - 20 * 20 * 20 * std::tan(10 * pi / 180) / 2, 0.5, "drafted side leans 10 degrees, mm3");
    R->check(App::I().body("f20") != nullptr, "separate letters exist");
    // every mesh has to be watertight
    QVector<MeshPart> parts;
    int bad = 0;
    for (const auto& b : App::I().bodies) {
      MeshCheck c;
      parts << MeshPart{App::I().bodyName(b.id), QColor(App::I().bodyColor(b.id)), exportMesh(b.shape, "normal", &c)};
      if (!c.ok()) { bad++; R->check(false, QString("mesh of %1: %2 open, %3 shared edges").arg(b.id).arg(c.open).arg(c.nonManifold)); }
      R->check(Kernel::isValid(b.shape), "solid " + b.id + " is valid");
    }
    R->check(bad == 0, QString("%1 meshes are watertight and manifold").arg(parts.size()));
    QString err;
    R->check(write3mf(outDir + "/tools.3mf", parts, 256, 256, &err), "3MF written " + err);
    R->check(writeStl(outDir + "/tools.stl", parts, &err), "STL written " + err);
    const QString step = outDir + "/tools.step";
    QStringList warnings;
    R->check(w->exportStepTo(step, &warnings, &err) && warnings.isEmpty(), "STEP export of the new tools " + err + warnings.join("; "));
    w->viewer()->fitAll();
  });
  R->then(700, [=]() { grab("tools"); });

  // ---- a cut has to follow when its part is moved, and an edited step hides the later ones
  R->then(100, [=]() {
    load("Move after cut", {prim("f1", "box", {{"w", 40}, {"d", 40}, {"h", 20}, {"r", 0}}, {0, 0, 10}), sketch("f2", sk2::standardPlane("XY", 20), {circle(10, 0, 5)}),
                            O{{"id", "f3"}, {"type", "extrude"}, {"sketch", "f2"}, {"prof", A_{}}, {"dist", -8}, {"mode", "one"}, {"op", "cut"}}});
  });
  R->wait(ready, 20000, [=]() {
    R->check(App::I().isReferenced("f1", "f1"), "a cut counts as using the part it cuts");
    gp_Trsf t;
    t.SetTranslation(gp_Vec(100, 0, 0));
    *built = false;
    w->moveParts({"f1"}, t);
  });
  R->wait(ready, 20000, [=]() {
    const BodyOut* b = App::I().body("f1");
    R->check(b && std::fabs(b->props.volume - (32000 - M_PI * 25 * 8)) < 0.05 && std::fabs(b->props.com.X() - 100) < 1, "the hole moved along with its part");
    *built = false;
    App::I().stopAfter = "f1";
    App::I().rebuild();
  });
  R->wait(ready, 20000, [=]() { R->close(volume("f1"), 32000, 1e-3, "looking back at the first step, mm3"); App::I().stopAfter.clear(); });

  // ---- drawing with the mouse
  R->then(100, [=]() { load("Sketch", {}); });
  R->wait(ready, 20000, [=]() { w->beginSketchOn(sk2::standardPlane("XY")); });
  R->then(900, [=]() {
    Viewer* v = w->viewer();
    auto send = [v](QEvent::Type t, QPoint p, Qt::MouseButton b, Qt::MouseButtons bs) { QMouseEvent e(t, QPointF(p), v->mapToGlobal(QPointF(p)), b, bs, Qt::NoModifier); QApplication::sendEvent(v, &e); };
    auto click = [&](int x, int y) { const QPoint p(x, y); send(QEvent::MouseMove, p, Qt::NoButton, Qt::NoButton); send(QEvent::MouseButtonPress, p, Qt::LeftButton, Qt::LeftButton); send(QEvent::MouseButtonRelease, p, Qt::LeftButton, Qt::NoButton); };
    const int cx = v->width() / 2, cy = v->height() / 2;
    w->sketcher()->setTool("rect");
    click(cx - 160, cy + 100);
    click(cx + 160, cy - 100);
    w->sketcher()->setTool("circle");
    click(cx, cy);
    click(cx + 50, cy);
    R->check(w->sketcher()->ents().size() == 2 && w->sketcher()->shapeCount() == 2, QString("rectangle and circle drawn with the mouse (%1 curves, %2 shapes)").arg(w->sketcher()->ents().size()).arg(w->sketcher()->shapeCount()));
  });
  R->then(300, [=]() { grab("sketch"); *built = false; w->finishSketchNow(); });
  R->wait(ready, 20000, [=]() { R->check(App::I().features().size() == 1, "finished sketch is in the history"); });

  // ---- stress test and wind tunnel, through their panels
  R->then(100, [=]() {
    load("Bracket", {
      prim("f1", "box", {{"w", 60}, {"d", 30}, {"h", 6}, {"r", 0}}, {0, 0, 3}), prim("f2", "box", {{"w", 6}, {"d", 30}, {"h", 50}, {"r", 0}}, {-27, 0, 25}),
      O{{"id", "f3"}, {"type", "group"}, {"bodies", A_{"f1", "f2"}}}, O{{"id", "f4"}, {"type", "fillet"}, {"body", "f3"}, {"edges", A_{O{{"mid", A_{-24, 0, 6}}, {"type", "LINE"}}}}, {"r", 6}}});
  });
  R->wait(ready, 20000, [=]() { w->viewer()->fitAll(); });
  auto a = std::make_shared<double>(0), b = std::make_shared<double>(0);
  R->then(500, [=]() { R->check(w->startDemo("stress", "f3"), "stress test starts"); });
  R->wait([=]() { return w->demoResult(a.get(), b.get()); }, 120000, [=]() { R->check(*a > 1 && *a < 200 && *b > 0.001 && *b < 20, QString("stress test solved (peak %1 MPa, bends %2 mm)").arg(*a, 0, 'f', 2).arg(*b, 0, 'f', 3)); });
  R->then(500, [=]() { grab("stress"); w->endDemo(); *a = *b = 0; });
  R->then(300, [=]() { R->check(w->startDemo("wind", "f3"), "wind tunnel starts"); });
  R->wait([=]() { return w->demoResult(a.get(), b.get()); }, 240000, [=]() { R->check(*a > 0.5 && *a < 2.5, QString("wind tunnel settled (Cd %1, %2 N)").arg(*a, 0, 'f', 3).arg(*b, 0, 'f', 4)); });
  R->then(800, [=]() { grab("wind"); w->endDemo(); });

  R->then(200, [=]() {
    QFile out(outDir + "/report.txt");
    if (out.open(QIODevice::WriteOnly | QIODevice::Text)) {
      QTextStream ts(&out);
      ts << "Forge CAD native self test, build " << FORGE_BUILD << "\n";
      ts << "OpenGL renderer: " << w->viewer()->property("glinfo").toString() << "\n";
      for (const auto& l : R->report) ts << l << "\n";
      ts << QString("Took %1 s\n").arg(R->clock.elapsed() / 1000);
      ts << (R->failures ? "RESULT FAIL\n" : "RESULT PASS\n");
    }
    fprintf(stderr, "%s\n", R->failures ? "RESULT FAIL" : "RESULT PASS");
    qApp->exit(R->failures ? 1 : 0);
  });
  QTimer::singleShot(900000, w, []() { fprintf(stderr, "RESULT FAIL (timeout)\n"); qApp->exit(2); });
  R->go();
  return 0;
}
