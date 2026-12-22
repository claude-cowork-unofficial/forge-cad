// Engine tests: every feature has to give a valid solid with the right volume and a closed mesh.
#include "Kernel.h"
#include "Mesh.h"
#include "Sketch2D.h"
#include "Solids.h"
#include <QElapsedTimer>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QDirIterator>
#include <cmath>
#include <cstdio>
#include <cstring>

static int bad = 0;
using O = QJsonObject;
using A = QJsonArray;
static O prim(const char* id, const char* kind, O dims, A pos) { return O{{"id", id}, {"type", "prim"}, {"kind", kind}, {"dims", dims}, {"pos", pos}, {"rot", A{0, 0, 0}}}; }
static O sketch(const char* id, A ents, O plane = sk2::standardPlane("XY")) { return O{{"id", id}, {"type", "sketch"}, {"plane", plane}, {"ents", ents}}; }
static O rect(double x0, double y0, double x1, double y1) { return O{{"t", "rect"}, {"a", A{x0, y0}}, {"b", A{x1, y1}}}; }
static O circ(double x, double y, double r) { return O{{"t", "circle"}, {"c", A{x, y}}, {"r", r}}; }
static O line(double x0, double y0, double x1, double y1) { return O{{"t", "line"}, {"a", A{x0, y0}}, {"b", A{x1, y1}}}; }

static void run(const char* name, A feats, const char* body, double want, double tolPct = 0.05, bool mesh = true) {
  if (const char* f = getenv("ONLY")) if (!strstr(name, f)) return;
  Kernel k;
  QElapsedTimer t;
  t.start();
  auto r = k.rebuild(feats, {});
  const double ms = t.elapsed();
  QString err;
  for (const auto& s : r.status) if (!s.ok) err += s.id + ": " + s.err + " ";
  const BodyOut* b = nullptr;
  for (const auto& o : r.bodies) if (o.id == body) b = &o;
  bool ok = err.isEmpty() && b;
  double v = b ? b->props.volume : 0;
  bool val = b && Kernel::isValid(b->shape);
  MeshCheck mc;
  size_t tris = 0;
  double ems = 0;
  if (b && mesh) { t.restart(); auto m = exportMesh(b->shape, "fine", &mc); tris = m.tris(); ems = t.elapsed(); }
  if (want > 0 && std::fabs(v - want) > want * tolPct / 100) ok = false;
  if (!val) ok = false;
  if (mesh && (!mc.ok() || (v > 0 && std::fabs(mc.volume - v) > v * 0.01))) ok = false;
  if (!ok) bad++;
  printf("%s %-26s vol %.3f (want %.3f) valid %d mesh open %d nonman %d tris %zu  %0.f ms + %.0f ms %s\n", ok ? "PASS" : "FAIL", name, v, want, val, mc.open, mc.nonManifold, tris, ms, ems, err.toUtf8().constData());
}

int main(int argc, char** argv) {
  QGuiApplication app(argc, argv);
  QDirIterator it(":/fonts", {"*.ttf"});
  while (it.hasNext()) QFontDatabase::addApplicationFont(it.next());
  const double pi = M_PI;
  auto ex = [](const char* id, const char* sk, double d, const char* op = "new", const char* mode = "one") { return O{{"id", id}, {"type", "extrude"}, {"sketch", sk}, {"dist", d}, {"op", op}, {"mode", mode}}; };
  run("extrude rect with hole", {sketch("s1", {rect(-10, -10, 10, 10), circ(0, 0, 4)}), ex("e1", "s1", 5)}, "e1", (400 - pi * 16) * 5);
  run("extrude down", {sketch("s1", {circ(0, 0, 5)}), ex("e1", "s1", -8)}, "e1", pi * 25 * 8);
  run("extrude sym", {sketch("s1", {rect(0, 0, 10, 4)}, sk2::standardPlane("XZ")), ex("e1", "s1", 6, "new", "sym")}, "e1", 240);
  O two = ex("e1", "s1", 6, "new", "two"); two["dist2"] = 4;
  run("extrude two ways", {sketch("s1", {rect(0, 0, 10, 4)}, sk2::standardPlane("YZ")), two}, "e1", 400);
  run("lines and arc", {sketch("s1", {line(0, 0, 20, 0), O{{"t", "arc"}, {"a", A{20, 0}}, {"m", A{25, 5}}, {"b", A{20, 10}}}, line(20, 10, 0, 10), line(0, 10, 0, 0)}), ex("e1", "s1", 3)}, "e1", (200 + pi * 25 / 2) * 3);
  run("slot and polygon", {sketch("s1", {O{{"t", "slot"}, {"a", A{0, 0}}, {"b", A{20, 0}}, {"w", 6}}}), ex("e1", "s1", 2)}, "e1", (120 + pi * 9) * 2);
  run("hexagon", {sketch("s1", {O{{"t", "poly"}, {"c", A{0, 0}}, {"r", 10}, {"n", 6}, {"rot", 30}}}), ex("e1", "s1", 2)}, "e1", 3 * std::sqrt(3.0) / 2 * 100 * 2);
  run("cut into box", {prim("b", "box", {{"w", 30}, {"d", 30}, {"h", 10}, {"r", 0}}, {0, 0, 5}), sketch("s1", {circ(0, 0, 5)}, sk2::standardPlane("XY", 10)), ex("e1", "s1", -4, "cut")}, "b", 9000 - pi * 25 * 4);
  run("revolve ring", {sketch("s1", {rect(10, 0, 15, 4)}, sk2::standardPlane("XZ")), O{{"id", "r"}, {"type", "revolve"}, {"sketch", "s1"}, {"axis", "y"}, {"angle", 360}}}, "r", pi * (225 - 100) * 4);
  run("revolve 90 about line", {sketch("s1", {rect(10, 0, 15, 4), line(0, 0, 0, 10)}, sk2::standardPlane("XZ")), O{{"id", "r"}, {"type", "revolve"}, {"sketch", "s1"}, {"axis", 1}, {"angle", 90}}}, "r", pi * 125 * 4 / 4);
  run("hull of two boxes", {prim("a", "box", {{"w", 10}, {"d", 10}, {"h", 10}, {"r", 0}}, {0, 0, 5}), prim("b", "box", {{"w", 10}, {"d", 10}, {"h", 10}, {"r", 0}}, {30, 0, 5}), O{{"id", "h"}, {"type", "hull"}, {"bodies", A{"a", "b"}}}}, "h", 4000);
  run("hull cylinder+sphere", {prim("a", "cylinder", {{"dia", 20}, {"h", 10}}, {0, 0, 5}), prim("b", "sphere", {{"dia", 12}}, {30, 5, 20}), O{{"id", "h"}, {"type", "hull"}, {"bodies", A{"a", "b"}}, {"smooth", "fine"}}}, "h", 0);
  run("hull tilted mix", {prim("a", "cone", {{"dia1", 20}, {"dia2", 5}, {"h", 10}}, {0, 0, 5}), prim("b", "torus", {{"dia", 20}, {"tube", 5}}, {30, 5, 20}), prim("c", "polygon", {{"n", 5}, {"dia", 15}, {"h", 8}}, {-10, 25, 9}), O{{"id", "h"}, {"type", "hull"}, {"bodies", A{"a", "b", "c"}}}}, "h", 0);
  for (const char* font : {"Roboto", "Roboto Mono", "Bebas Neue", "Pacifico"}) {
    O t{{"id", "t"}, {"type", "text"}, {"text", "Forge 380 %&\nBag"}, {"font", font}, {"bold", QString(font).startsWith("Roboto")}, {"size", 10}, {"depth", 2}, {"plane", sk2::standardPlane("XY")}, {"at", A{0, 0}}, {"op", "new"}};
    run(QString("text %1").arg(font).toUtf8().constData(), {t}, "t", 0);
    t["op"] = "cut"; t["targets"] = A{"b"}; t["plane"] = sk2::standardPlane("XY", 6); t["depth"] = 1;
    run(QString("engrave %1").arg(font).toUtf8().constData(), {prim("b", "box", {{"w", 120}, {"d", 60}, {"h", 6}, {"r", 0}}, {0, 0, 3}), t}, "b", 0);
    t["op"] = "join";
    run(QString("emboss %1").arg(font).toUtf8().constData(), {prim("b", "box", {{"w", 120}, {"d", 60}, {"h", 6}, {"r", 0}}, {0, 0, 3}), t}, "b", 0);
  }
  run("loft square to circle", {sketch("s1", {rect(-10, -10, 10, 10)}), sketch("s2", {circ(0, 0, 6)}, sk2::standardPlane("XY", 30)), O{{"id", "l"}, {"type", "loft"}, {"sketches", A{"s1", "s2"}}}}, "l", 0);
  run("loft 3 smooth, hollow", {sketch("s1", {circ(0, 0, 10), circ(0, 0, 8)}), sketch("s2", {circ(0, 0, 6), circ(0, 0, 4)}, sk2::standardPlane("XY", 15)), sketch("s3", {circ(0, 0, 12), circ(0, 0, 10)}, sk2::standardPlane("XY", 30)), O{{"id", "l"}, {"type", "loft"}, {"sketches", A{"s1", "s2", "s3"}}}}, "l", 0);
  A path{line(0, 0, 0, 30), O{{"t", "arc"}, {"a", A{0, 30}}, {"m", A{5.857864, 44.142136}}, {"b", A{20, 50}}}, line(20, 50, 50, 50)};
  const double plen = 30 + pi * 10 + 30;
  run("sweep round pipe", {sketch("p", path, sk2::standardPlane("XZ")), O{{"id", "w"}, {"type", "sweep"}, {"path", "p"}, {"dia", 6}}}, "w", pi * 9 * plen);
  run("sweep hollow pipe", {sketch("p", path, sk2::standardPlane("XZ")), O{{"id", "w"}, {"type", "sweep"}, {"path", "p"}, {"dia", 6}, {"wall", 1}}}, "w", pi * 5 * plen);
  run("sweep sharp corner", {sketch("p", {line(0, 0, 0, 30), line(0, 30, 30, 30)}, sk2::standardPlane("XZ")), O{{"id", "w"}, {"type", "sweep"}, {"path", "p"}, {"dia", 6}}}, "w", pi * 9 * 60);
  run("sweep profile", {sketch("p", path, sk2::standardPlane("XY")), sketch("q", {rect(20, 20, 24, 30)}, sk2::standardPlane("XZ")), O{{"id", "w"}, {"type", "sweep"}, {"path", "p"}, {"sketch", "q"}}}, "w", 40 * plen);
  auto box = prim("b", "box", {{"w", 40}, {"d", 40}, {"h", 20}, {"r", 0}}, {0, 0, 10});
  auto hole = [](const char* kind, double d, bool through, O more = {}) { O h{{"id", "h"}, {"type", "hole"}, {"body", "b"}, {"kind", kind}, {"d", d}, {"depth", 12}, {"through", through}, {"tip", false}, {"points", A{O{{"p", A{-10, 0, 20}}, {"n", A{0, 0, 1}}}, O{{"p", A{10, 0, 20}}, {"n", A{0, 0, 1}}}}}}; for (auto i = more.begin(); i != more.end(); ++i) h[i.key()] = i.value(); return h; };
  run("hole through", {box, hole("simple", 5, true)}, "b", 32000 - 2 * pi * 6.25 * 20);
  run("hole blind", {box, hole("simple", 5, false)}, "b", 32000 - 2 * pi * 6.25 * 12);
  run("counterbore", {box, hole("cbore", 5.5, true, {{"headD", 10}, {"headH", 5.4}})}, "b", 32000 - 2 * (pi * 7.5625 * 20 + pi * (25 - 7.5625) * 5.4));
  run("countersink", {box, hole("csink", 3.4, true, {{"headD", 6.7}})}, "b", 0);
  run("insert hole", {box, hole("insert", 4, false)}, "b", 0);
  run("threaded hole M8", {box, hole("thread", 6.647, true, {{"pitch", 1.25}, {"loosen", 0.1}})}, "b", 0);
  run("threaded hole M6 blind", {box, hole("thread", 4.917, false, {{"pitch", 1}, {"loosen", 0.1}})}, "b", 0);
  auto thr = [](A c, A n, double pitch, double len = 0, bool top = false, bool left = false) { return O{{"id", "t"}, {"type", "thread"}, {"body", "b"}, {"faces", A{O{{"c", c}, {"n", n}}}}, {"pitch", pitch}, {"loosen", 0.1}, {"length", len}, {"fromTop", top}, {"left", left}}; };
  run("hull around a threaded rod", {box, O{{"id", "r"}, {"type", "prim"}, {"kind", "cylinder"}, {"dims", O{{"dia", 10}, {"h", 30}}}, {"pos", A{55, 0, 15}}, {"rot", A{0, 0, 0}}},
      O{{"id", "t"}, {"type", "thread"}, {"body", "r"}, {"faces", A{O{{"c", A{55, 0, 15}}, {"n", A{1, 0, 0}}}}}, {"pitch", 1.5}, {"loosen", 0.1}, {"length", 0}, {"fromTop", true}, {"left", false}},
      O{{"id", "h"}, {"type", "hull"}, {"bodies", A{"b", "r"}}, {"smooth", "normal"}, {"keep", false}}}, "h", 0);
  run("M10 rod", {prim("b", "cylinder", {{"dia", 10}, {"h", 20}}, {0, 0, 10}), thr({0, 0, 10}, {0, 0, 0}, 1.5)}, "b", 0);
  run("M10 rod half, left", {prim("b", "cylinder", {{"dia", 10}, {"h", 20}}, {0, 0, 10}), thr({0, 0, 10}, {0, 0, 0}, 1.5, 10, true, true)}, "b", 0);
  A bolt{prim("b1", "polygon", {{"n", 6}, {"dia", 19.6}, {"h", 7}}, {0, 0, 3.5}), prim("b2", "cylinder", {{"dia", 10}, {"h", 25}}, {0, 0, 19}), O{{"id", "b"}, {"type", "group"}, {"bodies", A{"b1", "b2"}}}, thr({0, 0, 19.25}, {0, 0, 0}, 1.5)};
  run("bolt with head", bolt, "b", 0);
  run("jar lid thread 60x3", {prim("b", "cylinder", {{"dia", 60}, {"h", 15}}, {0, 0, 7.5}), thr({0, 0, 7.5}, {0, 0, 0}, 3)}, "b", 0);
  run("M3 rod 30 long", {prim("b", "cylinder", {{"dia", 3}, {"h", 30}}, {0, 0, 15}), thr({0, 0, 15}, {0, 0, 0}, 0.5)}, "b", 0);
  printf("%s\n", bad ? "RESULT FAIL" : "RESULT PASS");
  return bad;
}
