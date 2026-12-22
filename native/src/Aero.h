// Virtual wind tunnel: 3D lattice Boltzmann (D3Q19, BGK + Smagorinsky), a multi-threaded port of
// src/aero.js. The part is turned into grid cells; forces come from momentum exchange at its surface.
#pragma once
#include "Par.h"
#include <array>
#include <memory>
#include <string>
#include <vector>

class WindTunnel {
 public:
  struct Forces { double drag = 0, side = 0, lift = 0, cd = 0, cl = 0, areaMM2 = 0, progress = 0; bool settled = false; };
  // V, T: closed mesh in mm. wind: "+X" ... "-Z". quality: test | draft | normal | fine.
  // ground: the part stands on a smooth floor at its lowest point, so no air passes below it
  void setup(const std::vector<float>& V, const std::vector<unsigned>& T, const std::string& wind, const std::string& quality, double speed, bool ground, double re = 600);
  void step(int count);
  bool analyze();  // reads the flow; false when it became unstable
  Forces forces() const;

  std::array<double, 3> toLattice(const std::array<double, 3>& p) const;
  std::array<double, 3> toWorld(const std::array<double, 3>& l) const;
  std::array<double, 4> sample(const std::array<double, 3>& l) const;  // density, velocity
  double sampleRho(const std::array<double, 3>& l, bool* ok) const;     // averaged over time
  double cp(double rho) const;
  bool solid(int x, int y, int z) const { return x >= 0 && y >= 0 && z >= 0 && x < N[0] && y < N[1] && z < N[2] && occ_[at(x, y, z)]; }
  size_t at(int x, int y, int z) const { return x + size_t(N[0]) * (y + size_t(N[1]) * z); }
  double speedAt(size_t c) const;  // relative to the wind

  int N[3] = {0, 0, 0};
  double dx = 1, zCut = -1e300, u0 = 0.06, speed = 10, density = 1.225, re = 600;
  long steps = 0;
  int areaCells = 0;
  std::array<double, 3> ex{1, 0, 0}, ey{0, 1, 0}, ez{0, 0, 1};
  size_t cells() const { return size_t(N[0]) * N[1] * N[2]; }

 private:
  void sweep(double uin);
  std::unique_ptr<Pool> pool_;
  std::array<double, 3> o_{0, 0, 0};
  double charCells_ = 1, flowThrough_ = 1, rhoRef_ = 1;
  std::vector<unsigned char> occ_;
  std::vector<float> f_[2];  // 19 blocks of cells
  int cur_ = 0;
  bool ground_ = false;
  struct Link { unsigned cell; unsigned char i; };  // population i of this cell comes back from a wall
  std::vector<std::vector<Link>> links_;            // per z slice
  std::vector<float> rho_, ux_, uy_, uz_, rhoAvg_;
  struct Sample { long step; std::array<double, 3> f; };
  std::vector<Sample> hist_;
};
