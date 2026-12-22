// Linear static stress solver on a grid of 8-node bricks with extra bending modes (port of
// src/fea.js, multi-threaded). Units: mm, N, MPa.
#pragma once
#include <array>
#include <atomic>
#include <functional>
#include <string>
#include <vector>

struct FeaBc { bool fixed = true; std::vector<float> tris; std::array<double, 3> vec{0, 0, 0}; };  // tris: 9 floats each
struct FeaIn {
  std::vector<float> V;
  std::vector<unsigned> T;
  std::vector<float> VD;  // points to report results at
  std::vector<FeaBc> bcs;
  double E = 3000, nu = 0.36, rho = 1240;
  bool gravity = false;
  int target = 15000;
};
struct FeaOut {
  std::vector<float> stress, move;  // per VD point: von Mises MPa, displacement xyz mm
  double maxStress = 0, maxMove = 0, h = 0, residual = 0, seconds = 0;
  std::array<double, 3> maxAt{0, 0, 0};
  int elements = 0, nodes = 0, iterations = 0;
  std::vector<std::string> warnings;
};
// throws std::runtime_error with a message for the user
FeaOut solveStress(const FeaIn& in, const std::function<void(const char*, double)>& progress, const std::atomic<bool>& cancel);

// closed mesh -> grid cells (centers at min + (i + 0.5) * h); mesh coordinates already in cell units
std::vector<unsigned char> voxelize(const std::vector<float>& V, const std::vector<unsigned>& T, int nx, int ny, int nz);
