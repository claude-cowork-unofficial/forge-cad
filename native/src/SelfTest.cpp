// `ForgeCAD --selftest <folder>`: builds a small model through the real app, checks the
// geometry, exports and re-imports STEP, saves a screenshot, writes report.txt, then exits.
#include "Doc.h"
#ifndef FORGE_BUILD
#define FORGE_BUILD "local"
#endif
#include "MainWindow.h"
#include "Viewer.h"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonObject>
#include <QTextStream>
#include <QTimer>
#include <cmath>

int runSelfTest(MainWindow* w, const QString& outDir) {
  QDir().mkpath(outDir);
  auto* report = new QStringList;
  auto* failures = new int(0);
  auto check = [report, failures](bool ok, const QString& what) {
    *report << QString(ok ? "PASS  " : "FAIL  ") + what;
    if (!ok) ++*failures;
  };
  App& A = App::I();
  A.doc = App::newDoc();
  A.doc["name"] = "Self test";
  QJsonArray feats{
      QJsonObject{{"id", "f1"}, {"type", "prim"}, {"kind", "box"}, {"dims", QJsonObject{{"w", 40}, {"d", 30}, {"h", 10}, {"r", 0}}}, {"pos", QJsonArray{0, 0, 5}}, {"rot", QJsonArray{0, 0, 0}}},
      QJsonObject{{"id", "f2"}, {"type", "prim"}, {"kind", "cylinder"}, {"dims", QJsonObject{{"dia", 10}, {"h", 12}}}, {"pos", QJsonArray{0, 0, 6}}, {"rot", QJsonArray{0, 0, 0}}, {"hole", true}},
      QJsonObject{{"id", "f3"}, {"type", "group"}, {"bodies", QJsonArray{"f1", "f2"}}},
      QJsonObject{{"id", "f4"}, {"type", "fillet"}, {"body", "f3"}, {"edges", QJsonArray{QJsonArray{0, -15, 10}, QJsonArray{0, 15, 10}}}, {"r", 2}},
      QJsonObject{{"id", "f5"}, {"type", "prim"}, {"kind", "torus"}, {"dims", QJsonObject{{"dia", 24}, {"tube", 6}}}, {"pos", QJsonArray{0, 40, 3}}, {"rot", QJsonArray{0, 0, 0}}},
      QJsonObject{{"id", "f6"}, {"type", "pattern"}, {"bodies", QJsonArray{"f5"}}, {"kind", "lin"}, {"count", 3}, {"axis", "X"}, {"step", 30}},
      QJsonObject{{"id", "f7"}, {"type", "prim"}, {"kind", "polygon"}, {"dims", QJsonObject{{"n", 6}, {"dia", 20}, {"h", 15}}}, {"pos", QJsonArray{-45, 0, 7.5}}, {"rot", QJsonArray{0, 0, 30}}},
      QJsonObject{{"id", "f8"}, {"type", "mirror"}, {"bodies", QJsonArray{"f7"}}, {"plane", "YZ"}, {"off", 0}},
      QJsonObject{{"id", "f9"}, {"type", "prim"}, {"kind", "box"}, {"dims", QJsonObject{{"w", 30}, {"d", 30}, {"h", 20}, {"r", 0}}}, {"pos", QJsonArray{0, -50, 10}}, {"rot", QJsonArray{0, 0, 0}}},
      QJsonObject{{"id", "f10"}, {"type", "shell"}, {"body", "f9"}, {"faces", QJsonArray{QJsonObject{{"c", QJsonArray{0, -50, 20}}, {"n", QJsonArray{0, 0, 1}}}}}, {"t", 2}},
      QJsonObject{{"id", "f11"}, {"type", "prim"}, {"kind", "box"}, {"dims", QJsonObject{{"w", 20}, {"d", 20}, {"h", 20}, {"r", 0}}}, {"pos", QJsonArray{45, -50, 10}}, {"rot", QJsonArray{0, 0, 0}}},
      QJsonObject{{"id", "f12"}, {"type", "chamfer"}, {"body", "f11"}, {"edges", QJsonArray{QJsonObject{{"mid", QJsonArray{55, -50, 20}}, {"type", "LINE"}}}}, {"d", 4}},
  };
  A.doc["features"] = feats;
  QJsonObject look{{"f1", QJsonObject{{"color", "#3a9bff"}}}, {"f5", QJsonObject{{"color", "#ffa53a"}}}, {"f7", QJsonObject{{"color", "#7ad36b"}}}, {"f2", QJsonObject{{"hole", true}}}};
  A.doc["look"] = look;
  auto conn = std::make_shared<QMetaObject::Connection>();
  *conn = QObject::connect(&A, &App::rebuilt, w, [=]() {
    QObject::disconnect(*conn);
    App& A = App::I();
    for (const auto& s : A.status) check(s.ok, "step " + s.id + (s.ok ? "" : ": " + s.err));
    check(A.bodies.size() == 8, QString("8 bodies built (got %1)").arg(A.bodies.size()));
    if (const BodyOut* g = A.body("f3")) {
      double v = g->props.volume;
      check(v > 10900 && v < 11214, QString("grouped box with hole and fillets has the right volume (%1 mm3)").arg(v, 0, 'f', 1));
    } else check(false, "grouped body exists");
    if (const BodyOut* t = A.body("f9")) check(std::fabs(t->props.volume - 5832) < 0.5, QString("shelled box has 2 mm walls (%1 mm3)").arg(t->props.volume, 0, 'f', 1));
    else check(false, "shelled body exists");
    if (const BodyOut* t = A.body("f11")) check(std::fabs(t->props.volume - 7840) < 0.5, QString("chamfer cuts 4 mm (%1 mm3)").arg(t->props.volume, 0, 'f', 1));
    else check(false, "chamfered body exists");
    if (const BodyOut* t = A.body("f6.0.2")) check(std::fabs((t->props.xmin + t->props.xmax) / 2 - 60) < 1e-3, "pattern copy sits 60 mm along X");
    else check(false, "pattern copies exist");
    if (const BodyOut* m = A.body("f8.0")) check(std::fabs((m->props.xmin + m->props.xmax) / 2 - 45) < 1e-3, "mirror copy sits at x = +45");
    else check(false, "mirror copy exists");
    QTimer::singleShot(400, w, [=, &A]() {
      w->viewer()->fitAll();
      QTimer::singleShot(600, w, [=, &A]() {
        QImage img = w->viewer()->screenshot();
        bool shot = !img.isNull() && img.save(outDir + "/screenshot.png");
        check(shot, "viewport screenshot saved");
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
        check(blue > 300 && orange > 300 && green > 300, QString("parts are drawn (blue %1, orange %2, green %3 samples)").arg(blue).arg(orange).arg(green));
        QImage win = w->grab().toImage();
        win.save(outDir + "/window.png");
        QString step = outDir + "/selftest.step";
        QStringList warnings;
        QString err;
        bool ok = w->exportStepTo(step, &warnings, &err);
        check(ok, "STEP export" + (ok ? QString() : ": " + err));
        check(warnings.isEmpty(), "STEP export has no warnings" + (warnings.isEmpty() ? QString() : ": " + warnings.join("; ")));
        QFile f(step);
        QByteArray text;
        if (f.open(QIODevice::ReadOnly)) text = f.readAll();
        check(text.contains("MANIFOLD_SOLID_BREP") && text.contains("CYLINDRICAL_SURFACE") && text.contains("TOROIDAL_SURFACE"),
              "STEP has true solids and curved surfaces");
        Kernel k;
        int n = k.addStepFile("re", text);
        check(n == 8, QString("STEP re-import gives 8 solids (got %1)").arg(n));
        QFile pj(outDir + "/selftest.forgecad");
        if (pj.open(QIODevice::WriteOnly)) pj.write(A.projectJson());
        QFile out(outDir + "/report.txt");
        if (out.open(QIODevice::WriteOnly | QIODevice::Text)) {
          QTextStream ts(&out);
          ts << "Forge CAD native self test, build " << FORGE_BUILD << "\n";
          ts << "OpenGL renderer: " << w->viewer()->property("glinfo").toString() << "\n";
          for (const auto& line : *report) ts << line << "\n";
          ts << (*failures ? "RESULT FAIL\n" : "RESULT PASS\n");
        }
        for (const auto& line : *report) fprintf(stderr, "%s\n", line.toUtf8().constData());
        fprintf(stderr, "%s\n", *failures ? "RESULT FAIL" : "RESULT PASS");
        qApp->exit(*failures ? 1 : 0);
      });
    });
  });
  A.changed();
  QTimer::singleShot(120000, w, []() { fprintf(stderr, "RESULT FAIL (timeout)\n"); qApp->exit(2); });
  return 0;
}
