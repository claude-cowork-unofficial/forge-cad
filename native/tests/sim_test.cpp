// Solver tests against known answers: a cantilever beam and the drag of a cube and a sphere.
#include "Aero.h"
#include "Fea.h"
#include "Kernel.h"
#include "Mesh.h"
#include <QElapsedTimer>
#include <QJsonObject>
#include <cmath>
#include <cstdio>

int main(int argc, char** argv) {
  int bad = 0;
  std::atomic<bool> stop{false};
  auto mesh = [](const char* kind, QJsonObject d) { return weld(meshOf(Kernel::makePrim(kind, d), 0.05, 0.1)); };
  for (int target : {5000, 15000, 40000}) {
    TriMesh m = mesh("box", {{"w", 100}, {"d", 10}, {"h", 10}, {"r", 0}});
    FeaIn in;
    in.V = m.V; in.T = m.T; in.target = target; in.VD = {50, 0, 0, -50, 0, 5};
    auto end = [](float x) { return std::vector<float>{x, -5, -5, x, 5, -5, x, 5, 5, x, -5, -5, x, 5, 5, x, -5, 5}; };
    in.bcs = {{true, end(-50), {0, 0, 0}}, {false, end(50), {0, 0, -10}}};
    auto r = solveStress(in, [](const char*, double) {}, stop);
    const double I = 1e4 / 12, bend = 10 * 1e6 / (3 * 3000 * I), G = 3000 / (2 * 1.36), shear = 10 * 100 / (5.0 / 6 * 100 * G);
    const double want = bend + shear, got = -r.move[2];
    const bool ok = std::fabs(got - want) < want * 0.02;
    bad += !ok;
    printf("%s beam tip %.4f mm (theory %.4f), peak %.2f MPa (theory 6.0), %d bricks, %d steps, %.2f s\n", ok ? "PASS" : "FAIL", got, want, r.maxStress, r.elements, r.iterations, r.seconds);
  }
  struct Case { const char* name; const char* kind; QJsonObject d; double lo, hi; bool ground; };
  const char* quality = argc > 1 ? argv[1] : "test";
  for (const Case& c : {Case{"cube", "box", {{"w", 20}, {"d", 20}, {"h", 20}, {"r", 0}}, 0.85, 1.35, false}, Case{"sphere", "sphere", {{"dia", 20}}, 0.45, 0.95, false}, Case{"cube on ground", "box", {{"w", 20}, {"d", 20}, {"h", 20}, {"r", 0}}, 0.6, 1.35, true}}) {
    TriMesh m = mesh(c.kind, c.d);
    WindTunnel w;
    QElapsedTimer t;
    t.start();
    w.setup(m.V, m.T, "+X", quality, 10, c.ground);
    bool stable = true;
    while (w.forces().progress < 1 && stable) { w.step(40); stable = w.analyze(); }
    const auto f = w.forces();
    const double mlups = double(w.cells()) * w.steps / t.elapsed() / 1000;
    const bool ok = stable && f.cd > c.lo && f.cd < c.hi;
    bad += !ok;
    printf("%s %s Cd %.3f (expected %.2f to %.2f) Cl %.3f drag %.4f N area %.2f mm2, %dx%dx%d, %ld steps, %.1f s, %.1f million cells/s\n", ok ? "PASS" : "FAIL", c.name, f.cd, c.lo, c.hi, f.cl, f.drag, f.areaMM2, w.N[0], w.N[1], w.N[2], w.steps, t.elapsed() / 1000.0, mlups);
  }
  printf("%s\n", bad ? "RESULT FAIL" : "RESULT PASS");
  return bad;
}
