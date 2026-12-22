#include "Aero.h"
#include "Fea.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>

namespace {
constexpr int C[19][3] = {{0, 0, 0}, {1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}, {1, 1, 0}, {-1, -1, 0}, {1, -1, 0}, {-1, 1, 0}, {1, 0, 1}, {-1, 0, -1}, {1, 0, -1}, {-1, 0, 1}, {0, 1, 1}, {0, -1, -1}, {0, 1, -1}, {0, -1, 1}};
constexpr float W[19] = {1 / 3.f, 1 / 18.f, 1 / 18.f, 1 / 18.f, 1 / 18.f, 1 / 18.f, 1 / 18.f, 1 / 36.f, 1 / 36.f, 1 / 36.f, 1 / 36.f, 1 / 36.f, 1 / 36.f, 1 / 36.f, 1 / 36.f, 1 / 36.f, 1 / 36.f, 1 / 36.f, 1 / 36.f};
constexpr int OPP[19] = {0, 2, 1, 4, 3, 6, 5, 8, 7, 10, 9, 12, 11, 14, 13, 16, 15, 18, 17};
constexpr int MZ[19] = {0, 1, 2, 3, 4, 6, 5, 7, 8, 9, 10, 13, 14, 11, 12, 17, 18, 15, 16};  // direction seen in a floor mirror
using P3 = std::array<double, 3>;
double dot(const P3& a, const P3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
P3 cross(const P3& a, const P3& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
}  // namespace

void WindTunnel::setup(const std::vector<float>& V0, const std::vector<unsigned>& T0, const std::string& wind, const std::string& quality, double sp, bool ground, double re0) {
  if (V0.empty() || T0.empty()) throw std::runtime_error("There is no part to test.");
  if (!pool_) pool_ = std::make_unique<Pool>();
  speed = sp;
  re = re0;
  const double s = wind.size() == 2 && wind[0] == '-' ? -1 : 1;
  const char ax = wind.size() == 2 ? wind[1] : 'X';
  ex = {ax == 'X' ? s : 0.0, ax == 'Y' ? s : 0.0, ax == 'Z' ? s : 0.0};
  ez = ax == 'Z' ? P3{1, 0, 0} : P3{0, 0, 1};
  ey = cross(ez, ex);
  std::vector<float> V = V0;
  const std::vector<unsigned>& T = T0;
  ground_ = ground && ax != 'Z';
  P3 mn{1e300, 1e300, 1e300}, mx{-1e300, -1e300, -1e300};
  for (size_t i = 0; i < V.size(); i += 3) {
    const P3 p{V[i], V[i + 1], V[i + 2]};
    const P3 q{dot(p, ex), dot(p, ey), dot(p, ez)};
    for (int a = 0; a < 3; a++) { V[i + a] = float(q[a]); mn[a] = std::min(mn[a], q[a]); mx[a] = std::max(mx[a], q[a]); }
  }
  const P3 ext{mx[0] - mn[0], mx[1] - mn[1], mx[2] - mn[2]};
  const double chr = std::max({ext[1], ext[2], ext[0] * 0.35, 1e-3});
  // room around the part; on the ground the air can only pass on three sides, as if it were twice as tall
  const double room = ground_ ? std::max({ext[1], 2 * ext[2], ext[0] * 0.35, 1e-3}) : chr;
  const int across = quality == "test" ? 12 : quality == "draft" ? 20 : quality == "fine" ? 42 : 30;
  const double budget = quality == "test" ? 90000 : quality == "draft" ? 350000 : quality == "fine" ? 1800000 : 900000;
  dx = chr / across;
  auto dims = [&](double d) { N[0] = int(std::ceil((ext[0] + 4.2 * room) / d)); N[1] = int(std::ceil((ext[1] + 2.4 * room) / d)); N[2] = int(std::ceil((ext[2] + (ground_ ? 1.2 : 2.4) * room) / d)); return double(N[0]) * N[1] * N[2]; };
  while (dims(dx) > budget) dx *= 1.04;
  charCells_ = chr / dx;
  o_ = {mn[0] - 1.2 * room, (mn[1] + mx[1]) / 2 - N[1] * dx / 2, ground_ ? mn[2] : (mn[2] + mx[2]) / 2 - N[2] * dx / 2};
  zCut = ground_ ? 0 : -1e300;
  for (size_t i = 0; i < V.size(); i++) V[i] = float((V[i] - o_[i % 3]) / dx);
  occ_ = voxelize(V, T, N[0], N[1], N[2]);
  std::vector<char> front(size_t(N[1]) * N[2], 0);
  long solidCells = 0;
  for (int z = 0; z < N[2]; z++) for (int y = 0; y < N[1]; y++) for (int x = 0; x < N[0]; x++) if (occ_[at(x, y, z)] && z + 0.5 > zCut) { front[y + size_t(N[1]) * z] = 1; solidCells++; }
  areaCells = int(std::count(front.begin(), front.end(), 1));
  if (!solidCells) throw std::runtime_error("The part is too thin to show up in the wind tunnel. Use a higher detail.");
  const size_t n = cells();
  for (auto& f : f_) { f.resize(n * 19); for (int i = 0; i < 19; i++) std::fill(f.begin() + i * n, f.begin() + (i + 1) * n, W[i]); }
  cur_ = 0;
  steps = 0;
  links_.assign(N[2], {});
  for (int z = 0; z < N[2]; z++) for (int y = 0; y < N[1]; y++) for (int x = 0; x < N[0]; x++) {
    if (occ_[at(x, y, z)]) continue;
    for (int i = 1; i < 19; i++) if (solid(x - C[i][0], y - C[i][1], ground_ && z - C[i][2] < 0 ? 0 : z - C[i][2])) links_[z].push_back({unsigned(at(x, y, z)), static_cast<unsigned char>(i)});
  }
  rho_.assign(n, 1); ux_.assign(n, 0); uy_.assign(n, 0); uz_.assign(n, 0); rhoAvg_.assign(n, 1);
  rhoRef_ = 1;
  hist_.clear();
  flowThrough_ = N[0] / u0;
}

void WindTunnel::sweep(double uin) {
  const size_t n = cells();
  const int nx = N[0], ny = N[1], nz = N[2];
  const float* src = f_[cur_].data();
  float* dst = f_[cur_ ^ 1].data();
  float inlet[19];
  for (int i = 0; i < 19; i++) { const float cu = float(C[i][0] * uin); inlet[i] = W[i] * (1 + 3 * cu + 4.5f * cu * cu - 1.5f * float(uin * uin)); }
  // the last stretch of the tunnel is thicker air that calms the wake before it leaves
  const float tauAir = float(0.5 + 3 * u0 * charCells_ / re);
  std::vector<float> tauRow(nx, tauAir);
  const int calm = std::max(4, nx / 9);
  for (int x = nx - calm; x < nx; x++) { const float s = float(x - (nx - calm) + 1) / calm; tauRow[x] = tauAir + std::max(0.f, 1.f - tauAir) * s * s; }
  const float csm = 18.f * 1.41421356f * 0.16f * 0.16f;
  pool_->run(nz, [&](long z0, long z1, int) {
    for (long z = z0; z < z1; z++) {
      // pull: copy shifted rows
      for (int y = 0; y < ny; y++) {
        const size_t row = at(0, y, int(z));
        // what comes back in at the exit: still air pressure, moving with the flow just before it
        float outlet[19];
        {
          float r = 0, ux = 0, uy = 0, uz = 0;
          for (int i = 0; i < 19; i++) { const float v = src[i * n + row + nx - 2]; r += v; ux += v * C[i][0]; uy += v * C[i][1]; uz += v * C[i][2]; }
          ux /= r; uy /= r; uz /= r;
          const float uu = 1 - 1.5f * (ux * ux + uy * uy + uz * uz);
          for (int i = 0; i < 19; i++) { const float cu = 3 * (ux * C[i][0] + uy * C[i][1] + uz * C[i][2]); outlet[i] = W[i] * (uu + cu + 0.5f * cu * cu); }
        }
        for (int i = 0; i < 19; i++) {
          float* d = dst + i * n + row;
          const int sy = y - C[i][1];
          int sz = int(z) - C[i][2], from = i;
          if (sz < 0 && ground_) { sz = 0; from = MZ[i]; }  // slides off the smooth floor like off a mirror
          if (sy < 0 || sy >= ny || sz < 0 || sz >= nz) {
            for (int x = 0; x < nx; x++) d[x] = inlet[i];
            if (C[i][0] < 0) d[nx - 1] = outlet[i];
            continue;
          }
          const float* q = src + from * n + at(0, sy, sz);
          if (C[i][0] == 0) std::memcpy(d, q, nx * sizeof(float));
          else if (C[i][0] > 0) { d[0] = inlet[i]; std::memcpy(d + 1, q, (nx - 1) * sizeof(float)); }
          else { std::memcpy(d, q + 1, (nx - 1) * sizeof(float)); d[nx - 1] = outlet[i]; }
        }
      }
      for (const Link& l : links_[z]) dst[l.i * n + l.cell] = src[OPP[l.i] * n + l.cell];
      // collide, a row at a time so the compiler can use wide instructions
      for (int y = 0; y < ny; y++) {
        const size_t row = at(0, y, int(z));
        float* f[19];
        for (int i = 0; i < 19; i++) f[i] = dst + i * n + row;
        const unsigned char* oc = &occ_[row];
        const float* tr = tauRow.data();
        for (int x = 0; x < nx; x++) {
          const float f0 = f[0][x], f1 = f[1][x], f2 = f[2][x], f3 = f[3][x], f4 = f[4][x], f5 = f[5][x], f6 = f[6][x], f7 = f[7][x], f8 = f[8][x], f9 = f[9][x], f10 = f[10][x], f11 = f[11][x], f12 = f[12][x], f13 = f[13][x], f14 = f[14][x], f15 = f[15][x], f16 = f[16][x], f17 = f[17][x], f18 = f[18][x];
          float r = f0 + f1 + f2 + f3 + f4 + f5 + f6 + f7 + f8 + f9 + f10 + f11 + f12 + f13 + f14 + f15 + f16 + f17 + f18;
          r = r > 0.2f ? r : 0.2f;
          const float ir = 1 / r;
          float ux = (f1 - f2 + f7 - f8 + f9 - f10 + f11 - f12 + f13 - f14) * ir;
          float uy = (f3 - f4 + f7 - f8 - f9 + f10 + f15 - f16 + f17 - f18) * ir;
          float uz = (f5 - f6 + f11 - f12 - f13 + f14 + f15 - f16 - f17 + f18) * ir;
          const float lu2 = ux * ux + uy * uy + uz * uz;
          const float lim = lu2 > 0.1225f ? 0.35f / std::sqrt(lu2) : 1.f;
          ux *= lim; uy *= lim; uz *= lim;
          const float uu = 1 - 1.5f * (ux * ux + uy * uy + uz * uz), a = r * W[1], b = r * W[7];
          const float x3 = 3 * ux, y3 = 3 * uy, z3 = 3 * uz;
          auto eq = [&](float w, float cu) { return w * (uu + cu + 0.5f * cu * cu); };  // cu already times 3
          const float e0 = r * W[0] * uu, e1 = eq(a, x3), e2 = eq(a, -x3), e3 = eq(a, y3), e4 = eq(a, -y3), e5 = eq(a, z3), e6 = eq(a, -z3);
          const float e7 = eq(b, x3 + y3), e8 = eq(b, -x3 - y3), e9 = eq(b, x3 - y3), e10 = eq(b, y3 - x3), e11 = eq(b, x3 + z3), e12 = eq(b, -x3 - z3), e13 = eq(b, x3 - z3), e14 = eq(b, z3 - x3), e15 = eq(b, y3 + z3), e16 = eq(b, -y3 - z3), e17 = eq(b, y3 - z3), e18 = eq(b, z3 - y3);
          const float d7 = f7 - e7, d8 = f8 - e8, d9 = f9 - e9, d10 = f10 - e10, d11 = f11 - e11, d12 = f12 - e12, d13 = f13 - e13, d14 = f14 - e14, d15 = f15 - e15, d16 = f16 - e16, d17 = f17 - e17, d18 = f18 - e18;
          const float pxx = f1 - e1 + f2 - e2 + d7 + d8 + d9 + d10 + d11 + d12 + d13 + d14;
          const float pyy = f3 - e3 + f4 - e4 + d7 + d8 + d9 + d10 + d15 + d16 + d17 + d18;
          const float pzz = f5 - e5 + f6 - e6 + d11 + d12 + d13 + d14 + d15 + d16 + d17 + d18;
          const float pxy = d7 + d8 - d9 - d10, pzx = d11 + d12 - d13 - d14, pyz = d15 + d16 - d17 - d18;
          const float Q = pxx * pxx + pyy * pyy + pzz * pzz + 2 * (pxy * pxy + pyz * pyz + pzx * pzx);
          const float t0 = tr[x], tau = 0.5f * (t0 + std::sqrt(t0 * t0 + csm * std::sqrt(Q) * ir));
          const float w = oc[x] ? 0.f : 1 / tau;
          f[0][x] = f0 - (f0 - e0) * w; f[1][x] = f1 - (f1 - e1) * w; f[2][x] = f2 - (f2 - e2) * w; f[3][x] = f3 - (f3 - e3) * w; f[4][x] = f4 - (f4 - e4) * w;
          f[5][x] = f5 - (f5 - e5) * w; f[6][x] = f6 - (f6 - e6) * w; f[7][x] = f7 - d7 * w; f[8][x] = f8 - d8 * w; f[9][x] = f9 - d9 * w; f[10][x] = f10 - d10 * w;
          f[11][x] = f11 - d11 * w; f[12][x] = f12 - d12 * w; f[13][x] = f13 - d13 * w; f[14][x] = f14 - d14 * w; f[15][x] = f15 - d15 * w; f[16][x] = f16 - d16 * w; f[17][x] = f17 - d17 * w; f[18][x] = f18 - d18 * w;
        }
        for (int x = 0; x < nx; x++) if (oc[x]) for (int i = 0; i < 19; i++) f[i][x] = W[i];
      }
    }
  });
  cur_ ^= 1;
}

void WindTunnel::step(int count) {
  for (int s = 0; s < count; s++) { sweep(u0 * std::min(1.0, (steps + 1) / 300.0)); steps++; }
}

bool WindTunnel::analyze() {
  const size_t n = cells();
  const float* f = f_[cur_].data();
  const int NT = pool_->threads();
  std::vector<std::array<double, 5>> part(NT, {0, 0, 0, 0, 0});
  std::vector<char> badT(NT, 0);
  const float kk = steps < 400 ? 1.f : 0.15f;
  pool_->run(N[2], [&](long z0, long z1, int t) {
    auto& P = part[t];
    for (long z = z0; z < z1; z++) {
      for (size_t c = at(0, 0, int(z)); c < at(0, 0, int(z)) + size_t(N[0]) * N[1]; c++) {
        if (occ_[c]) { rho_[c] = 1; ux_[c] = uy_[c] = uz_[c] = 0; continue; }
        float r = 0, x = 0, y = 0, q = 0;
        for (int i = 0; i < 19; i++) { const float v = f[i * n + c]; r += v; x += v * C[i][0]; y += v * C[i][1]; q += v * C[i][2]; }
        const float ir = 1 / std::max(r, 0.2f);
        rho_[c] = r; ux_[c] = x * ir; uy_[c] = y * ir; uz_[c] = q * ir;
        rhoAvg_[c] += (r - rhoAvg_[c]) * kk;
        if (!(r > 0.3f && r < 3)) badT[t] = 1;
        if (c % N[0] == 2) { P[3] += r; P[4] += 1; }
      }
      if (z + 0.5 > zCut)
        for (const Link& l : links_[z]) {
          const int j = OPP[l.i];  // the direction that runs into the wall
          const double v = 2.0 * (f[j * n + l.cell] - W[j]);
          for (int a = 0; a < 3; a++) P[a] += v * C[j][a];
        }
    }
  });
  std::array<double, 3> F{0, 0, 0};
  double r = 0, m = 0;
  bool bad = false;
  for (int t = 0; t < NT; t++) { for (int a = 0; a < 3; a++) F[a] += part[t][a]; r += part[t][3]; m += part[t][4]; bad = bad || badT[t]; }
  if (!std::isfinite(F[0] + F[1] + F[2])) bad = true;
  rhoRef_ = m > 0 ? r / m : 1;
  hist_.push_back({steps, F});
  if (hist_.size() > 400) hist_.erase(hist_.begin());
  return !bad;
}

WindTunnel::Forces WindTunnel::forces() const {
  Forces o;
  const double settle = flowThrough_ * 1.2;
  std::vector<const Sample*> use;
  for (const auto& h : hist_) if (h.step > settle) use.push_back(&h);
  o.settled = use.size() >= 5;
  if (use.size() < 3) { use.clear(); for (size_t i = hist_.size() > 3 ? hist_.size() - 3 : 0; i < hist_.size(); i++) use.push_back(&hist_[i]); }
  else use.erase(use.begin(), use.end() - std::max<size_t>(3, size_t(use.size() * 0.6)));
  P3 avg{0, 0, 0};
  for (auto* h : use) for (int a = 0; a < 3; a++) avg[a] += h->f[a] / use.size();
  const double dm = dx / 1000, scale = density * dm * dm * (speed / u0) * (speed / u0), q = 0.5 * u0 * u0;
  const double raw = avg[0] / (q * areaCells), blk = double(areaCells) / (double(N[1]) * N[2]);
  const double corr = 1 / (1 + 1.5 * std::max(0.0, raw) * blk);  // walls of the tunnel squeeze the air a little
  o.drag = avg[0] * scale * corr; o.side = avg[1] * scale * corr; o.lift = avg[2] * scale * corr;
  o.cd = raw * corr; o.cl = avg[2] * corr / (q * areaCells);
  o.areaMM2 = areaCells * dx * dx;
  o.progress = std::min(1.0, steps / (settle + flowThrough_ * 0.6));
  return o;
}

P3 WindTunnel::toLattice(const P3& p) const { return {(dot(p, ex) - o_[0]) / dx, (dot(p, ey) - o_[1]) / dx, (dot(p, ez) - o_[2]) / dx}; }
P3 WindTunnel::toWorld(const P3& l) const {
  const P3 q{l[0] * dx + o_[0], l[1] * dx + o_[1], l[2] * dx + o_[2]};
  return {q[0] * ex[0] + q[1] * ey[0] + q[2] * ez[0], q[0] * ex[1] + q[1] * ey[1] + q[2] * ez[1], q[0] * ex[2] + q[1] * ey[2] + q[2] * ez[2]};
}
std::array<double, 4> WindTunnel::sample(const P3& l) const {
  const double g[3] = {l[0] - 0.5, l[1] - 0.5, l[2] - 0.5};
  const int i0[3] = {int(std::floor(g[0])), int(std::floor(g[1])), int(std::floor(g[2]))};
  std::array<double, 4> o{0, 0, 0, 0};
  double ws = 0;
  for (int c = 0; c < 8; c++) {
    const int x = i0[0] + (c & 1), y = i0[1] + ((c >> 1) & 1), z = i0[2] + ((c >> 2) & 1);
    if (x < 0 || y < 0 || z < 0 || x >= N[0] || y >= N[1] || z >= N[2]) continue;
    const size_t q = at(x, y, z);
    if (occ_[q]) continue;
    double w = 1e-6, p = 1;
    for (int a = 0; a < 3; a++) { const double fr = g[a] - i0[a]; p *= (c >> a) & 1 ? fr : 1 - fr; }
    w += p;
    o[0] += w * rho_[q]; o[1] += w * ux_[q]; o[2] += w * uy_[q]; o[3] += w * uz_[q];
    ws += w;
  }
  if (ws > 0) for (double& v : o) v /= ws; else o[0] = 1;
  return o;
}
double WindTunnel::sampleRho(const P3& l, bool* ok) const {
  const double g[3] = {l[0] - 0.5, l[1] - 0.5, l[2] - 0.5};
  const int i0[3] = {int(std::floor(g[0])), int(std::floor(g[1])), int(std::floor(g[2]))};
  double s = 0, ws = 0;
  for (int c = 0; c < 8; c++) {
    const int x = i0[0] + (c & 1), y = i0[1] + ((c >> 1) & 1), z = i0[2] + ((c >> 2) & 1);
    if (x < 0 || y < 0 || z < 0 || x >= N[0] || y >= N[1] || z >= N[2]) continue;
    const size_t q = at(x, y, z);
    if (occ_[q]) continue;
    double p = 1;
    for (int a = 0; a < 3; a++) { const double fr = g[a] - i0[a]; p *= (c >> a) & 1 ? fr : 1 - fr; }
    s += (p + 1e-6) * rhoAvg_[q];
    ws += p + 1e-6;
  }
  if (ok) *ok = ws > 0;
  return ws > 0 ? s / ws : 1;
}
double WindTunnel::cp(double rho) const {
  const double ui = u0 * std::min(1.0, steps / 300.0);
  return ui > 1e-6 ? (rho - rhoRef_) / 3 / (0.5 * ui * ui) : 0;
}
double WindTunnel::speedAt(size_t c) const { return std::sqrt(double(ux_[c]) * ux_[c] + double(uy_[c]) * uy_[c] + double(uz_[c]) * uz_[c]) / u0; }
