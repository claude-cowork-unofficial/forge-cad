// Triangle meshes: triangulating shapes, checking them, refining them for smooth colors,
// and writing STL and 3MF.
#pragma once
#include <QByteArray>
#include <QColor>
#include <QString>
#include <QVector>
#include <TopoDS_Shape.hxx>
#include <vector>

struct TriMesh {
  std::vector<float> V, N;      // 3 per vertex
  std::vector<unsigned> T;      // 3 per triangle
  std::vector<int> face;        // face index per triangle (order of TopExp::MapShapes)
  size_t verts() const { return V.size() / 3; }
  size_t tris() const { return T.size() / 3; }
};

struct MeshCheck {
  int open = 0, nonManifold = 0;
  double volume = 0;
  bool ok() const { return open == 0 && nonManifold == 0 && volume > 0; }
};

// vertices are split per face so flat faces keep sharp normals
TriMesh meshOf(const TopoDS_Shape& s, double linear, double angular);
TriMesh weld(const TriMesh& m);  // shared vertices, no degenerate triangles; for export and checks
MeshCheck checkMesh(const TriMesh& welded);
TriMesh subdivide(const TriMesh& m, double maxLen, size_t maxTris = 400000);
// quality: normal | fine | ultra; returns a closed mesh or the best one found
TriMesh exportMesh(const TopoDS_Shape& s, const QString& quality, MeshCheck* check = nullptr);

struct MeshPart { QString name; QColor color; TriMesh mesh; };
bool writeStl(const QString& path, const QVector<MeshPart>& parts, QString* err);
bool write3mf(const QString& path, const QVector<MeshPart>& parts, double plateX, double plateY, QString* err);
