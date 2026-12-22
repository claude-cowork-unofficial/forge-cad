#include "Fea.h"
#include "Par.h"

#include <chrono>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <unordered_set>

using std::vector;
namespace {
using P3 = std::array<double, 3>;
[[noreturn]] void fail(const char* m) { throw std::runtime_error(m); }

void dMat(double nu, double D[36]) {
  const double lam = nu / ((1 + nu) * (1 - 2 * nu)), mu = 1 / (2 * (1 + nu));
  std::memset(D, 0, 36 * sizeof(double));
  for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) D[i * 6 + j] = lam + (i == j ? 2 * mu : 0);
  D[21] = D[28] = D[35] = mu;
}
double sgn(int c, int a) { return (c >> a) & 1 ? 1 : -1; }

void bAt(double xi, double eta, double ze, const double h[3], double B[144], double Ba[54]) {
  std::memset(B, 0, 144 * sizeof(double));
  std::memset(Ba, 0, 54 * sizeof(double));
  for (int c = 0; c < 8; c++) {
    const double a = sgn(c, 0), b = sgn(c, 1), g = sgn(c, 2);
    const double dx = a * (1 + eta * b) * (1 + ze * g) / 4 / h[0], dy = b * (1 + xi * a) * (1 + ze * g) / 4 / h[1], dz = g * (1 + xi * a) * (1 + eta * b) / 4 / h[2];
    const int k = 3 * c;
    B[k] = dx; B[24 + k + 1] = dy; B[48 + k + 2] = dz;
    B[72 + k] = dy; B[72 + k + 1] = dx;
    B[96 + k + 1] = dz; B[96 + k + 2] = dy;
    B[120 + k] = dz; B[120 + k + 2] = dx;
  }
  const double g[3] = {-4 * xi / h[0], -4 * eta / h[1], -4 * ze / h[2]};
  for (int comp = 0; comp < 3; comp++) for (int m = 0; m < 3; m++) {
    const int q = comp * 3 + m;
    const double gx = m == 0 ? g[0] : 0, gy = m == 1 ? g[1] : 0, gz = m == 2 ? g[2] : 0;
    if (comp == 0) { Ba[q] = gx; Ba[27 + q] = gy; Ba[45 + q] = gz; }
    if (comp == 1) { Ba[9 + q] = gy; Ba[27 + q] = gx; Ba[36 + q] = gz; }
    if (comp == 2) { Ba[18 + q] = gz; Ba[36 + q] = gy; Ba[45 + q] = gx; }
  }
}

void invert9(const double* A, double* I) {
  double M[81];
  std::memcpy(M, A, sizeof M);
  std::memset(I, 0, 81 * sizeof(double));
  for (int i = 0; i < 9; i++) I[i * 10] = 1;
  for (int c = 0; c < 9; c++) {
    int p = c;
    for (int r = c + 1; r < 9; r++) if (std::fabs(M[r * 9 + c]) > std::fabs(M[p * 9 + c])) p = r;
    for (int k = 0; k < 9; k++) { std::swap(M[c * 9 + k], M[p * 9 + k]); std::swap(I[c * 9 + k], I[p * 9 + k]); }
    const double d = M[c * 9 + c];
    for (int k = 0; k < 9; k++) { M[c * 9 + k] /= d; I[c * 9 + k] /= d; }
    for (int r = 0; r < 9; r++) if (r != c) { const double f = M[r * 9 + c]; for (int k = 0; k < 9; k++) { M[r * 9 + k] -= f * M[c * 9 + k]; I[r * 9 + k] -= f * I[c * 9 + k]; } }
  }
}

// stiffness for E = 1 with the bending modes condensed out, and corner strain operators
void brick(double nu, const double h[3], double K[576], double S[8 * 144]) {
  double D[36], B[144], Ba[54];
  dMat(nu, D);
  static thread_local double Kuu[576], Kua[216], Kaa[81];
  std::memset(Kuu, 0, sizeof Kuu); std::memset(Kua, 0, sizeof Kua); std::memset(Kaa, 0, sizeof Kaa);
  const double gp = 1 / std::sqrt(3.0), w = h[0] * h[1] * h[2] / 8;
  for (int q = 0; q < 8; q++) {
    bAt(sgn(q, 0) * gp, sgn(q, 1) * gp, sgn(q, 2) * gp, h, B, Ba);
    double DB[144], DBa[54];
    for (int i = 0; i < 6; i++) {
      for (int j = 0; j < 24; j++) { double s = 0; for (int k = 0; k < 6; k++) s += D[i * 6 + k] * B[k * 24 + j]; DB[i * 24 + j] = s; }
      for (int j = 0; j < 9; j++) { double s = 0; for (int k = 0; k < 6; k++) s += D[i * 6 + k] * Ba[k * 9 + j]; DBa[i * 9 + j] = s; }
    }
    for (int i = 0; i < 24; i++) {
      for (int j = 0; j < 24; j++) { double s = 0; for (int k = 0; k < 6; k++) s += B[k * 24 + i] * DB[k * 24 + j]; Kuu[i * 24 + j] += s * w; }
      for (int j = 0; j < 9; j++) { double s = 0; for (int k = 0; k < 6; k++) s += B[k * 24 + i] * DBa[k * 9 + j]; Kua[i * 9 + j] += s * w; }
    }
    for (int i = 0; i < 9; i++) for (int j = 0; j < 9; j++) { double s = 0; for (int k = 0; k < 6; k++) s += Ba[k * 9 + i] * DBa[k * 9 + j]; Kaa[i * 9 + j] += s * w; }
  }
  double Ki[81], KK[216];
  invert9(Kaa, Ki);
  for (int a = 0; a < 9; a++) for (int j = 0; j < 24; j++) { double t = 0; for (int b = 0; b < 9; b++) t += Ki[a * 9 + b] * Kua[j * 9 + b]; KK[a * 24 + j] = t; }
  for (int i = 0; i < 24; i++) for (int j = 0; j < 24; j++) { double s = 0; for (int a = 0; a < 9; a++) s += Kua[i * 9 + a] * KK[a * 24 + j]; K[i * 24 + j] = Kuu[i * 24 + j] - s; }
  for (int i = 0; i < 24; i++) for (int j = i + 1; j < 24; j++) K[i * 24 + j] = K[j * 24 + i] = (K[i * 24 + j] + K[j * 24 + i]) / 2;
  for (int c = 0; c < 8; c++) {
    bAt(sgn(c, 0), sgn(c, 1), sgn(c, 2), h, B, Ba);
    for (int i = 0; i < 6; i++) for (int j = 0; j < 24; j++) { double t = 0; for (int a = 0; a < 9; a++) t += Ba[i * 9 + a] * KK[a * 24 + j]; S[c * 144 + i * 24 + j] = B[i * 24 + j] - t; }
  }
}

double distPtTri(const P3& p, const float* A, const float* Bq, const float* C) {
  const P3 a{A[0], A[1], A[2]}, b{Bq[0], Bq[1], Bq[2]}, c{C[0], C[1], C[2]};
  auto sub = [](const P3& u, const P3& v) { return P3{u[0] - v[0], u[1] - v[1], u[2] - v[2]}; };
  auto dot = [](const P3& u, const P3& v) { return u[0] * v[0] + u[1] * v[1] + u[2] * v[2]; };
  auto mix = [](const P3& o, const P3& u, double s, const P3& v, double t) { return P3{o[0] + u[0] * s + v[0] * t, o[1] + u[1] * s + v[1] * t, o[2] + u[2] * s + v[2] * t}; };
  const P3 ab = sub(b, a), ac = sub(c, a), ap = sub(p, a);
  const double d1 = dot(ab, ap), d2 = dot(ac, ap);
  P3 q;
  if (d1 <= 0 && d2 <= 0) q = a;
  else {
    const P3 bp = sub(p, b);
    const double d3 = dot(ab, bp), d4 = dot(ac, bp);
    if (d3 >= 0 && d4 <= d3) q = b;
    else {
      const double vc = d1 * d4 - d3 * d2;
      if (vc <= 0 && d1 >= 0 && d3 <= 0) q = mix(a, ab, d1 / (d1 - d3), ac, 0);
      else {
        const P3 cp = sub(p, c);
        const double d5 = dot(ab, cp), d6 = dot(ac, cp);
        if (d6 >= 0 && d5 <= d6) q = c;
        else {
          const double vb = d5 * d2 - d1 * d6, va = d3 * d6 - d5 * d4;
          if (vb <= 0 && d2 >= 0 && d6 <= 0) q = mix(a, ab, 0, ac, d2 / (d2 - d6));
          else if (va <= 0 && d4 - d3 >= 0 && d5 - d6 >= 0) { const double w = (d4 - d3) / ((d4 - d3) + (d5 - d6)); q = mix(b, sub(c, b), w, ab, 0); }
          else { const double den = 1 / (va + vb + vc); q = mix(a, ab, vb * den, ac, vc * den); }
        }
      }
    }
  }
  const P3 r = sub(p, q);
  return std::sqrt(dot(r, r));
}
}  // namespace

vector<unsigned char> voxelize(const vector<float>& V, const vector<unsigned>& T, int nx, int ny, int nz) {
  vector<unsigned char> occ(size_t(nx) * ny * nz, 0);
  vector<vector<double>> col(size_t(nx) * ny);
  const double jx = 0.00061803, jy = 0.00041421;  // tiny offsets so rays avoid exact edges
  for (size_t t = 0; t + 2 < T.size(); t += 3) {
    const float *a = &V[3 * T[t]], *b = &V[3 * T[t + 1]], *c = &V[3 * T[t + 2]];
    const double det = (double(b[0]) - a[0]) * (double(c[1]) - a[1]) - (double(c[0]) - a[0]) * (double(b[1]) - a[1]);
    if (std::fabs(det) < 1e-14) continue;
    const int i0 = std::max(0, int(std::ceil(std::min({a[0], b[0], c[0]}) - jx - 0.5))), i1 = std::min(nx - 1, int(std::floor(std::max({a[0], b[0], c[0]}) - jx - 0.5)));
    const int j0 = std::max(0, int(std::ceil(std::min({a[1], b[1], c[1]}) - jy - 0.5))), j1 = std::min(ny - 1, int(std::floor(std::max({a[1], b[1], c[1]}) - jy - 0.5)));
    for (int j = j0; j <= j1; j++) for (int i = i0; i <= i1; i++) {
      const double px = i + 0.5 + jx, py = j + 0.5 + jy;
      const double l1 = ((b[0] - px) * (c[1] - py) - (c[0] - px) * (b[1] - py)) / det, l2 = ((c[0] - px) * (a[1] - py) - (a[0] - px) * (c[1] - py)) / det, l3 = 1 - l1 - l2;
      if (l1 < 0 || l2 < 0 || l3 < 0) continue;
      col[i + size_t(nx) * j].push_back(l1 * a[2] + l2 * b[2] + l3 * c[2]);
    }
  }
  for (int j = 0; j < ny; j++) for (int i = 0; i < nx; i++) {
    auto& z = col[i + size_t(nx) * j];
    if (z.size() < 2) continue;
    std::sort(z.begin(), z.end());
    for (size_t s = 0; s + 1 < z.size(); s += 2) {
      const int k0 = std::max(0, int(std::ceil(z[s] - 0.5))), k1 = std::min(nz - 1, int(std::floor(z[s + 1] - 0.5)));
      for (int k = k0; k <= k1; k++) occ[i + size_t(nx) * (j + size_t(ny) * k)] = 1;
    }
  }
  return occ;
}

FeaOut solveStress(const FeaIn& in, const std::function<void(const char*, double)>& progress, const std::atomic<bool>& cancel) {
  const auto t0 = std::chrono::steady_clock::now();
  FeaOut out;
  P3 mn{1e300, 1e300, 1e300}, mx{-1e300, -1e300, -1e300};
  for (size_t i = 0; i < in.V.size(); i++) { mn[i % 3] = std::min(mn[i % 3], double(in.V[i])); mx[i % 3] = std::max(mx[i % 3], double(in.V[i])); }
  double vol = 0;
  for (size_t t = 0; t + 2 < in.T.size(); t += 3) {
    const float *a = &in.V[3 * in.T[t]], *b = &in.V[3 * in.T[t + 1]], *c = &in.V[3 * in.T[t + 2]];
    vol += (double(a[0]) * (double(b[1]) * c[2] - double(b[2]) * c[1]) - double(a[1]) * (double(b[0]) * c[2] - double(b[2]) * c[0]) + double(a[2]) * (double(b[0]) * c[1] - double(b[1]) * c[0])) / 6;
  }
  vol = std::fabs(vol);
  if (!(vol > 0)) fail("The part has no volume to test.");
  const P3 size{mx[0] - mn[0], mx[1] - mn[1], mx[2] - mn[2]};
  double h0 = std::cbrt(vol / in.target);
  h0 = std::max(h0, std::cbrt(std::max(1e-9, size[0] * size[1] * size[2]) / 6e6));
  int n[3];
  double hs[3];
  for (int a = 0; a < 3; a++) { n[a] = std::max(1, int(std::lround(size[a] / h0))); hs[a] = size[a] > 0 ? size[a] / n[a] : h0; }
  const int nx = n[0], ny = n[1], nz = n[2];
  out.h = std::cbrt(hs[0] * hs[1] * hs[2]);
  progress("Building the mesh", 0.02);
  vector<float> Vs(in.V.size());
  for (size_t i = 0; i < Vs.size(); i++) Vs[i] = float((in.V[i] - mn[i % 3]) / hs[i % 3]);
  auto occ = voxelize(Vs, in.T, nx, ny, nz);
  const int NX = nx + 1, NY = ny + 1, NZ = nz + 1;
  auto gid = [&](int i, int j, int k) { return i + long(NX) * (j + long(NY) * k); };
  vector<unsigned char> adj(size_t(NX) * NY * NZ, 0);
  for (int k = 0; k < nz; k++) for (int j = 0; j < ny; j++) for (int i = 0; i < nx; i++)
    if (occ[i + size_t(nx) * (j + size_t(ny) * k)]) for (int c = 0; c < 8; c++) adj[gid(i + (c & 1), j + ((c >> 1) & 1), k + ((c >> 2) & 1))]++;
  auto nodesNear = [&](const vector<float>& tr) {
    std::unordered_set<long> set;
    const double lim = 0.9 * std::max({hs[0], hs[1], hs[2]});
    for (size_t t = 0; t + 8 < tr.size(); t += 9) {
      int lo[3], hi[3];
      for (int a = 0; a < 3; a++) {
        lo[a] = std::max(0, int(std::floor((std::min({tr[t + a], tr[t + 3 + a], tr[t + 6 + a]}) - lim - mn[a]) / hs[a])));
        hi[a] = std::min(n[a], int(std::ceil((std::max({tr[t + a], tr[t + 3 + a], tr[t + 6 + a]}) + lim - mn[a]) / hs[a])));
      }
      for (int k = lo[2]; k <= hi[2]; k++) for (int j = lo[1]; j <= hi[1]; j++) for (int i = lo[0]; i <= hi[0]; i++) {
        const long g = gid(i, j, k);
        if (!adj[g] || adj[g] == 8 || set.count(g)) continue;
        if (distPtTri({mn[0] + i * hs[0], mn[1] + j * hs[1], mn[2] + k * hs[2]}, &tr[t], &tr[t + 3], &tr[t + 6]) <= lim) set.insert(g);
      }
    }
    if (set.empty() && !tr.empty()) {  // tiny face: take the nearest surface node to its center
      P3 c{0, 0, 0};
      for (size_t i = 0; i < tr.size(); i++) c[i % 3] += tr[i] / (tr.size() / 3);
      long best = -1;
      double bd = 1e300;
      for (int k = 0; k < NZ; k++) for (int j = 0; j < NY; j++) for (int i = 0; i < NX; i++) {
        const long g = gid(i, j, k);
        if (!adj[g] || adj[g] == 8) continue;
        const double d = std::pow(mn[0] + i * hs[0] - c[0], 2) + std::pow(mn[1] + j * hs[1] - c[1], 2) + std::pow(mn[2] + k * hs[2] - c[2], 2);
        if (d < bd) { bd = d; best = g; }
      }
      if (best >= 0) set.insert(best);
    }
    return set;
  };
  std::unordered_set<long> fixedSet;
  vector<std::pair<vector<long>, P3>> loads;
  for (const auto& bc : in.bcs) {
    auto s = nodesNear(bc.tris);
    if (bc.fixed) fixedSet.insert(s.begin(), s.end());
    else loads.push_back({vector<long>(s.begin(), s.end()), bc.vec});
  }
  if (fixedSet.empty()) fail("Hold at least one face still so the part cannot fly away.");
  // keep only pieces that are held
  vector<int> comp(occ.size(), -1);
  vector<char> keep;
  long dropped = 0, kept = 0;
  for (size_t s = 0; s < occ.size(); s++) {
    if (!occ[s] || comp[s] >= 0) continue;
    const int id = int(keep.size());
    vector<size_t> st{s};
    comp[s] = id;
    bool touch = false;
    long cnt = 0;
    while (!st.empty()) {
      const size_t e = st.back();
      st.pop_back();
      cnt++;
      const int i = int(e % nx), j = int(e / nx % ny), k = int(e / (size_t(nx) * ny));
      if (!touch) for (int c = 0; c < 8; c++) if (fixedSet.count(gid(i + (c & 1), j + ((c >> 1) & 1), k + ((c >> 2) & 1)))) { touch = true; break; }
      const int nb[6][3] = {{i - 1, j, k}, {i + 1, j, k}, {i, j - 1, k}, {i, j + 1, k}, {i, j, k - 1}, {i, j, k + 1}};
      for (auto& q : nb) {
        if (q[0] < 0 || q[1] < 0 || q[2] < 0 || q[0] >= nx || q[1] >= ny || q[2] >= nz) continue;
        const size_t x = q[0] + size_t(nx) * (q[1] + size_t(ny) * q[2]);
        if (occ[x] && comp[x] < 0) { comp[x] = id; st.push_back(x); }
      }
    }
    keep.push_back(touch);
    (touch ? kept : dropped) += cnt;
  }
  if (!kept) fail("The part could not be meshed. Try a finer detail setting.");
  if (dropped) { out.warnings.push_back("Some of the part is not connected to a held face, so it was left out of the test."); for (size_t s = 0; s < occ.size(); s++) if (occ[s] && !keep[comp[s]]) occ[s] = 0; }
  // number the nodes
  vector<int> nodeOf(size_t(NX) * NY * NZ, -1);
  vector<int> edof;
  int nn = 0;
  for (int k = 0; k < nz; k++) for (int j = 0; j < ny; j++) for (int i = 0; i < nx; i++) {
    if (!occ[i + size_t(nx) * (j + size_t(ny) * k)]) continue;
    for (int c = 0; c < 8; c++) { int& q = nodeOf[gid(i + (c & 1), j + ((c >> 1) & 1), k + ((c >> 2) & 1))]; if (q < 0) q = nn++; edof.push_back(q); }
  }
  const long nel = long(edof.size() / 8), nd = nn * 3L;
  double Ku[576], S[8 * 144], K[576];
  brick(in.nu, hs, Ku, S);
  for (int i = 0; i < 576; i++) K[i] = Ku[i] * in.E;
  vector<char> fix(nd, 0);
  for (long g : fixedSet) { const int q = nodeOf[g]; if (q >= 0) fix[3 * q] = fix[3 * q + 1] = fix[3 * q + 2] = 1; }
  vector<double> f(nd, 0);
  for (const auto& L : loads) {
    vector<int> ns;
    for (long g : L.first) if (nodeOf[g] >= 0) ns.push_back(nodeOf[g]);
    if (ns.empty()) { out.warnings.push_back("A load face had no mesh points and was skipped."); continue; }
    for (int q : ns) for (int a = 0; a < 3; a++) f[3 * q + a] += L.second[a] / ns.size();
  }
  if (in.gravity) { const double fe = in.rho * hs[0] * hs[1] * hs[2] * 1e-9 * 9.81 / 8; for (int q : edof) f[3 * q + 2] -= fe; }
  double fnorm = 0;
  for (long d = 0; d < nd; d++) { if (fix[d]) f[d] = 0; fnorm += f[d] * f[d]; }
  fnorm = std::sqrt(fnorm);
  if (fnorm == 0) fail("Add a load: push or pull on a face, or turn on gravity.");
  vector<double> minv(nd, 0);
  for (long e = 0; e < nel; e++) for (int c = 0; c < 8; c++) for (int a = 0; a < 3; a++) minv[3L * edof[8 * e + c] + a] += K[(3 * c + a) * 25];
  for (long d = 0; d < nd; d++) minv[d] = fix[d] || minv[d] == 0 ? 0 : 1 / minv[d];

  Pool pool;
  const int NT = pool.threads();
  vector<vector<double>> acc(NT, vector<double>(nd));
  auto matvec = [&](const vector<double>& x, vector<double>& y) {
    pool.run(nel, [&](long a, long b, int t) {
      double* Y = acc[t].data();
      std::fill(acc[t].begin(), acc[t].end(), 0.0);
      double u[24], r[24];
      for (long e = a; e < b; e++) {
        const int* ed = &edof[8 * e];
        for (int c = 0; c < 8; c++) { const double* q = &x[3L * ed[c]]; u[3 * c] = q[0]; u[3 * c + 1] = q[1]; u[3 * c + 2] = q[2]; }
        for (int i = 0; i < 24; i++) r[i] = 0;
        for (int j = 0; j < 24; j++) { const double uj = u[j]; const double* k = &K[j * 24]; for (int i = 0; i < 24; i++) r[i] += k[i] * uj; }
        for (int c = 0; c < 8; c++) { double* q = &Y[3L * ed[c]]; q[0] += r[3 * c]; q[1] += r[3 * c + 1]; q[2] += r[3 * c + 2]; }
      }
    });
    const int used = NT == 1 || nel < NT ? 1 : NT;
    pool.run(nd, [&](long a, long b, int) { for (long d = a; d < b; d++) { double s = 0; for (int t = 0; t < used; t++) s += acc[t][d]; y[d] = fix[d] ? 0 : s; } });
  };
  vector<double> u(nd, 0), r(f), z(nd), p(nd), Ap(nd);
  double rz = 0;
  for (long d = 0; d < nd; d++) { z[d] = minv[d] * r[d]; p[d] = z[d]; rz += r[d] * z[d]; }
  const double tol = 1e-6;
  double rel = 1;
  int it = 0;
  const int est = std::max(200, 24 * std::max({nx, ny, nz}));
  vector<double> part(NT * 2);
  for (; it < 20000; it++) {
    matvec(p, Ap);
    std::fill(part.begin(), part.end(), 0.0);
    pool.run(nd, [&](long a, long b, int t) { double s = 0; for (long d = a; d < b; d++) s += p[d] * Ap[d]; part[t] = s; });
    double pAp = 0;
    for (double s : part) pAp += s;
    if (pAp <= 0) break;
    const double al = rz / pAp;
    std::fill(part.begin(), part.end(), 0.0);
    pool.run(nd, [&](long a, long b, int t) {
      double rr = 0, r2 = 0;
      for (long d = a; d < b; d++) { u[d] += al * p[d]; r[d] -= al * Ap[d]; rr += r[d] * r[d]; z[d] = minv[d] * r[d]; r2 += r[d] * z[d]; }
      part[2 * t] = rr; part[2 * t + 1] = r2;
    });
    double rr = 0, rz2 = 0;
    for (int t = 0; t < NT; t++) { rr += part[2 * t]; rz2 += part[2 * t + 1]; }
    rel = std::sqrt(rr) / fnorm;
    if (rel < tol) break;
    const double be = rz2 / rz;
    rz = rz2;
    pool.run(nd, [&](long a, long b, int) { for (long d = a; d < b; d++) p[d] = z[d] + be * p[d]; });
    if (it % 25 == 0) {
      if (cancel) fail("Stopped");
      const double conv = std::min(1.0, std::log10(std::max(rel, 1e-12)) / std::log10(tol));
      progress("Solving", 0.05 + 0.9 * std::max(conv * conv, std::min(0.9, double(it) / est)));
    }
  }
  if (rel > 1e-3) out.warnings.push_back("The solver did not fully settle, so results may be rough. The part may not be held well enough.");
  // stress at the brick corners (bending modes included), averaged at the nodes
  double D[36];
  dMat(in.nu, D);
  vector<double> vm(nn, 0);
  vector<int> cnt(nn, 0);
  for (long e = 0; e < nel; e++) {
    double ue[24];
    for (int c = 0; c < 8; c++) for (int a = 0; a < 3; a++) ue[3 * c + a] = u[3L * edof[8 * e + c] + a];
    for (int c = 0; c < 8; c++) {
      double ep[6], s[6];
      for (int i = 0; i < 6; i++) { double q = 0; for (int l = 0; l < 24; l++) q += S[c * 144 + i * 24 + l] * ue[l]; ep[i] = q; }
      for (int i = 0; i < 6; i++) { double q = 0; for (int k = 0; k < 6; k++) q += D[i * 6 + k] * ep[k]; s[i] = q * in.E; }
      vm[edof[8 * e + c]] += std::sqrt(0.5 * ((s[0] - s[1]) * (s[0] - s[1]) + (s[1] - s[2]) * (s[1] - s[2]) + (s[2] - s[0]) * (s[2] - s[0])) + 3 * (s[3] * s[3] + s[4] * s[4] + s[5] * s[5]));
      cnt[edof[8 * e + c]]++;
    }
  }
  int maxN = -1;
  for (int q = 0; q < nn; q++) {
    vm[q] /= std::max(1, cnt[q]);
    // idealized clamps give unrealistic spikes: skip them when looking for the peak
    if (!fix[3L * q] && vm[q] > out.maxStress) { out.maxStress = vm[q]; maxN = q; }
    out.maxMove = std::max(out.maxMove, std::sqrt(u[3L * q] * u[3L * q] + u[3L * q + 1] * u[3L * q + 1] + u[3L * q + 2] * u[3L * q + 2]));
  }
  const size_t nv = in.VD.size() / 3;
  out.stress.assign(nv, 0);
  out.move.assign(nv * 3, 0);
  for (size_t v = 0; v < nv; v++) {
    double g[3], fr[3];
    int i0[3];
    for (int a = 0; a < 3; a++) { g[a] = (in.VD[3 * v + a] - mn[a]) / hs[a]; i0[a] = std::max(0, std::min(n[a] - 1, int(std::floor(g[a])))); fr[a] = std::max(0.0, std::min(1.0, g[a] - i0[a])); }
    double ws = 0, s = 0, m[3] = {0, 0, 0};
    for (int c = 0; c < 8; c++) {
      const int q = nodeOf[gid(i0[0] + (c & 1), i0[1] + ((c >> 1) & 1), i0[2] + ((c >> 2) & 1))];
      if (q < 0) continue;
      const double w = (c & 1 ? fr[0] : 1 - fr[0]) * (c & 2 ? fr[1] : 1 - fr[1]) * (c & 4 ? fr[2] : 1 - fr[2]) + 1e-6;
      ws += w; s += w * vm[q];
      for (int a = 0; a < 3; a++) m[a] += w * u[3L * q + a];
    }
    if (ws == 0) {
      double bd = 1e300;
      int best = -1;
      for (int dk = -2; dk <= 3; dk++) for (int dj = -2; dj <= 3; dj++) for (int di = -2; di <= 3; di++) {
        const int i = i0[0] + di, j = i0[1] + dj, k = i0[2] + dk;
        if (i < 0 || j < 0 || k < 0 || i > nx || j > ny || k > nz) continue;
        const int q = nodeOf[gid(i, j, k)];
        if (q < 0) continue;
        const double d = (i - g[0]) * (i - g[0]) + (j - g[1]) * (j - g[1]) + (k - g[2]) * (k - g[2]);
        if (d < bd) { bd = d; best = q; }
      }
      if (best >= 0) { ws = 1; s = vm[best]; for (int a = 0; a < 3; a++) m[a] = u[3L * best + a]; }
    }
    if (ws > 0) { out.stress[v] = float(s / ws); for (int a = 0; a < 3; a++) out.move[3 * v + a] = float(m[a] / ws); }
  }
  for (long g = 0; g < long(nodeOf.size()); g++) if (nodeOf[g] == maxN && maxN >= 0) { out.maxAt = {mn[0] + (g % NX) * hs[0], mn[1] + (g / NX % NY) * hs[1], mn[2] + (g / (long(NX) * NY)) * hs[2]}; break; }
  out.elements = int(nel);
  out.nodes = nn;
  out.iterations = it;
  out.residual = rel;
  out.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  return out;
}
