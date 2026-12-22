#include "Mesh.h"

#include <QDataStream>
#include <QFile>
#include <QMap>
#include <QTextStream>

#include <BRepBuilderAPI_Transform.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRep_Tool.hxx>
#include <Poly_Triangulation.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>
#include <gp_Trsf.hxx>

#include <algorithm>
#include <cmath>
#include <unordered_map>

TriMesh meshOf(const TopoDS_Shape& s, double linear, double angular) {
  BRepMesh_IncrementalMesh(s, linear, Standard_False, angular, Standard_True);
  TopTools_IndexedMapOfShape map;
  TopExp::MapShapes(s, TopAbs_FACE, map);
  TriMesh m;
  for (int fi = 1; fi <= map.Extent(); fi++) {
    const TopoDS_Face& f = TopoDS::Face(map(fi));
    TopLoc_Location loc;
    Handle(Poly_Triangulation) tri = BRep_Tool::Triangulation(f, loc);
    if (tri.IsNull()) continue;
    const gp_Trsf tr = loc.Transformation();
    const bool rev = f.Orientation() == TopAbs_REVERSED;
    const unsigned base = unsigned(m.verts());
    for (int i = 1; i <= tri->NbNodes(); i++) { const gp_Pnt p = tri->Node(i).Transformed(tr); m.V.insert(m.V.end(), {float(p.X()), float(p.Y()), float(p.Z())}); }
    std::vector<gp_XYZ> nn(tri->NbNodes(), gp_XYZ(0, 0, 0));
    for (int t = 1; t <= tri->NbTriangles(); t++) {
      int a, b, c;
      tri->Triangle(t).Get(a, b, c);
      if (rev) std::swap(b, c);
      m.T.insert(m.T.end(), {base + a - 1, base + b - 1, base + c - 1});
      m.face.push_back(fi - 1);
      const gp_XYZ A = tri->Node(a).Transformed(tr).XYZ(), n = (tri->Node(b).Transformed(tr).XYZ() - A).Crossed(tri->Node(c).Transformed(tr).XYZ() - A);
      nn[a - 1] += n; nn[b - 1] += n; nn[c - 1] += n;
    }
    for (auto& n : nn) { const double l = n.Modulus(); if (l > 0) n /= l; m.N.insert(m.N.end(), {float(n.X()), float(n.Y()), float(n.Z())}); }
  }
  return m;
}

TriMesh weld(const TriMesh& m) {
  TriMesh o;
  struct K { long long x, y, z; bool operator==(const K& k) const { return x == k.x && y == k.y && z == k.z; } };
  struct H { size_t operator()(const K& k) const { return size_t(k.x * 73856093LL ^ k.y * 19349663LL ^ k.z * 83492791LL); } };
  std::unordered_map<K, unsigned, H> map;
  map.reserve(m.verts());
  std::vector<unsigned> id(m.verts());
  const double q = 1e4;  // 0.0001 mm
  for (size_t i = 0; i < m.verts(); i++) {
    const K k{llround(m.V[3 * i] * q), llround(m.V[3 * i + 1] * q), llround(m.V[3 * i + 2] * q)};
    // look at the neighbouring cells too, or two copies of a point could land on either side of a border
    unsigned found = ~0u;
    auto it = map.find(k);
    if (it != map.end()) found = it->second;
    else for (int dx = -1; dx <= 1 && found == ~0u; dx++) for (int dy = -1; dy <= 1 && found == ~0u; dy++) for (int dz = -1; dz <= 1; dz++) {
      auto j = map.find(K{k.x + dx, k.y + dy, k.z + dz});
      if (j != map.end()) { found = j->second; break; }
    }
    if (found == ~0u) { found = unsigned(o.verts()); map.emplace(k, found); o.V.insert(o.V.end(), {m.V[3 * i], m.V[3 * i + 1], m.V[3 * i + 2]}); }
    id[i] = found;
  }
  for (size_t t = 0; t < m.tris(); t++) {
    const unsigned a = id[m.T[3 * t]], b = id[m.T[3 * t + 1]], c = id[m.T[3 * t + 2]];
    if (a == b || b == c || c == a) continue;
    o.T.insert(o.T.end(), {a, b, c});
    o.face.push_back(m.face.empty() ? 0 : m.face[t]);
  }
  return o;
}

MeshCheck checkMesh(const TriMesh& m) {
  MeshCheck r;
  std::unordered_map<unsigned long long, int> e;
  e.reserve(m.T.size());
  auto key = [](unsigned a, unsigned b) { return (static_cast<unsigned long long>(a) << 32) | b; };
  for (size_t t = 0; t < m.tris(); t++) {
    const unsigned* v = &m.T[3 * t];
    for (int k = 0; k < 3; k++) e[key(v[k], v[(k + 1) % 3])]++;
    const float *A = &m.V[3 * v[0]], *B = &m.V[3 * v[1]], *C = &m.V[3 * v[2]];
    r.volume += (double(A[0]) * (double(B[1]) * C[2] - double(B[2]) * C[1]) - double(A[1]) * (double(B[0]) * C[2] - double(B[2]) * C[0]) + double(A[2]) * (double(B[0]) * C[1] - double(B[1]) * C[0])) / 6;
  }
  for (const auto& kv : e) {
    const unsigned a = unsigned(kv.first >> 32), b = unsigned(kv.first & 0xffffffffu);
    auto it = e.find(key(b, a));
    const int back = it == e.end() ? 0 : it->second;
    if (kv.second > 1 || back > 1) { if (a < b || back == 0) r.nonManifold++; }
    else if (back == 0) r.open++;
  }
  return r;
}

TriMesh subdivide(const TriMesh& in, double maxLen, size_t maxTris) {
  TriMesh m = in;
  const double L2 = maxLen * maxLen;
  for (int pass = 0; pass < 12; pass++) {
    std::unordered_map<unsigned long long, int> mark;
    auto key = [](unsigned a, unsigned b) { return a < b ? (static_cast<unsigned long long>(a) << 32) | b : (static_cast<unsigned long long>(b) << 32) | a; };
    for (size_t t = 0; t < m.tris(); t++) for (int k = 0; k < 3; k++) {
      const unsigned a = m.T[3 * t + k], b = m.T[3 * t + (k + 1) % 3];
      const double dx = m.V[3 * a] - m.V[3 * b], dy = m.V[3 * a + 1] - m.V[3 * b + 1], dz = m.V[3 * a + 2] - m.V[3 * b + 2];
      if (dx * dx + dy * dy + dz * dz > L2) mark.emplace(key(a, b), -1);
    }
    if (mark.empty() || m.tris() > maxTris) break;
    auto mid = [&](unsigned a, unsigned b) -> int {
      auto it = mark.find(key(a, b));
      if (it == mark.end()) return -1;
      if (it->second >= 0) return it->second;
      it->second = int(m.verts());
      float n[3];
      double l = 0;
      for (int k = 0; k < 3; k++) { m.V.push_back((m.V[3 * a + k] + m.V[3 * b + k]) / 2); n[k] = m.N[3 * a + k] + m.N[3 * b + k]; l += n[k] * n[k]; }
      l = l > 0 ? std::sqrt(l) : 1;
      for (float v : n) m.N.push_back(float(v / l));
      return it->second;
    };
    std::vector<unsigned> T;
    std::vector<int> F;
    T.reserve(m.T.size() * 2);
    const std::vector<unsigned> old = m.T;
    for (size_t t = 0; t < old.size() / 3; t++) {
      const unsigned a = old[3 * t], b = old[3 * t + 1], c = old[3 * t + 2];
      const int ab = mid(a, b), bc = mid(b, c), ca = mid(c, a);
      const int f = m.face[t];
      auto out = [&](unsigned x, unsigned y, unsigned z) { T.insert(T.end(), {x, y, z}); F.push_back(f); };
      const int n = (ab >= 0) + (bc >= 0) + (ca >= 0);
      if (n == 0) out(a, b, c);
      else if (n == 3) { out(a, ab, ca); out(ab, b, bc); out(ca, bc, c); out(ab, bc, ca); }
      else if (n == 1) { if (ab >= 0) { out(a, ab, c); out(ab, b, c); } else if (bc >= 0) { out(b, bc, a); out(bc, c, a); } else { out(c, ca, b); out(ca, a, b); } }
      else if (ab < 0) { out(c, ca, bc); out(ca, a, b); out(ca, b, bc); }
      else if (bc < 0) { out(a, ab, ca); out(ab, b, c); out(ab, c, ca); }
      else { out(b, bc, ab); out(bc, c, a); out(bc, a, ab); }
    }
    m.T.swap(T);
    m.face.swap(F);
  }
  return m;
}

TriMesh exportMesh(const TopoDS_Shape& s, const QString& quality, MeshCheck* check) {
  // fine enough that round parts print round: the slicer sees chords of at most a few microns
  const double lin0 = quality == "ultra" ? 0.003 : quality == "normal" ? 0.02 : 0.006;
  const double ang0 = quality == "ultra" ? 0.05 : quality == "normal" ? 0.2 : 0.1;
  TriMesh best;
  MeshCheck bc;
  bc.open = 1 << 30;
  for (int attempt = 0; attempt < 4; attempt++) {
    // a copy without the coarser screen mesh; other settings if the first mesh is not closed
    TopoDS_Shape c = BRepBuilderAPI_Transform(s, gp_Trsf(), Standard_True).Shape();
    const double k = attempt == 0 ? 1 : attempt == 1 ? 0.5 : attempt == 2 ? 2.1 : 4.3;
    TriMesh m = weld(meshOf(c, lin0 * k, ang0 * (attempt == 0 ? 1 : 0.83)));
    MeshCheck q = checkMesh(m);
    if (q.open + q.nonManifold < bc.open + bc.nonManifold) { best = m; bc = q; }
    if (q.ok()) break;
  }
  if (check) *check = bc;
  return best;
}

bool writeStl(const QString& path, const QVector<MeshPart>& parts, QString* err) {
  QFile f(path);
  if (!f.open(QIODevice::WriteOnly)) { if (err) *err = "Could not write " + path; return false; }
  QByteArray head(80, ' ');
  head.replace(0, 9, "Forge CAD");
  f.write(head);
  quint32 n = 0;
  for (const auto& p : parts) n += quint32(p.mesh.tris());
  QByteArray buf;
  buf.reserve(int(4 + n * 50));
  QDataStream d(&buf, QIODevice::WriteOnly);
  d.setByteOrder(QDataStream::LittleEndian);
  d.setFloatingPointPrecision(QDataStream::SinglePrecision);
  d << n;
  for (const auto& p : parts) for (size_t t = 0; t < p.mesh.tris(); t++) {
    const float* v[3];
    for (int k = 0; k < 3; k++) v[k] = &p.mesh.V[3 * p.mesh.T[3 * t + k]];
    double a[3], b[3];
    for (int k = 0; k < 3; k++) { a[k] = v[1][k] - v[0][k]; b[k] = v[2][k] - v[0][k]; }
    double nx = a[1] * b[2] - a[2] * b[1], ny = a[2] * b[0] - a[0] * b[2], nz = a[0] * b[1] - a[1] * b[0];
    const double l = std::sqrt(nx * nx + ny * ny + nz * nz);
    if (l > 0) { nx /= l; ny /= l; nz /= l; }
    d << float(nx) << float(ny) << float(nz);
    for (const float* q : v) d << q[0] << q[1] << q[2];
    d << quint16(0);
  }
  return f.write(buf) == buf.size();
}

// ---------------- 3MF (a zip with an XML model inside) ----------------
namespace {
quint32 crc32(const QByteArray& b) {
  static quint32 table[256];
  static bool ready = false;
  if (!ready) { for (quint32 i = 0; i < 256; i++) { quint32 c = i; for (int k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1; table[i] = c; } ready = true; }
  quint32 c = 0xFFFFFFFFu;
  for (char ch : b) c = table[(c ^ quint8(ch)) & 255] ^ (c >> 8);
  return c ^ 0xFFFFFFFFu;
}
struct Zip {
  QByteArray out, dir;
  int count = 0;
  void add(const QByteArray& name, const QByteArray& data) {
    QByteArray z = qCompress(data, 6);
    z = z.mid(6, z.size() - 10);  // Qt adds a length and zlib framing; a zip wants the bare stream
    const quint32 crc = crc32(data), off = quint32(out.size());
    auto header = [&](QDataStream& d, bool central) {
      d.setByteOrder(QDataStream::LittleEndian);
      if (central) d << quint32(0x02014b50) << quint16(20); else d << quint32(0x04034b50);
      d << quint16(20) << quint16(0) << quint16(8) << quint16(0) << quint16(0x5b21) << crc << quint32(z.size()) << quint32(data.size()) << quint16(name.size()) << quint16(0);
      if (central) d << quint16(0) << quint16(0) << quint16(0) << quint32(0) << off;
    };
    { QByteArray h; QDataStream d(&h, QIODevice::WriteOnly); header(d, false); out += h + name + z; }
    { QByteArray h; QDataStream d(&h, QIODevice::WriteOnly); header(d, true); dir += h + name; }
    count++;
  }
  QByteArray finish() {
    QByteArray e;
    QDataStream d(&e, QIODevice::WriteOnly);
    d.setByteOrder(QDataStream::LittleEndian);
    d << quint32(0x06054b50) << quint16(0) << quint16(0) << quint16(count) << quint16(count) << quint32(dir.size()) << quint32(out.size()) << quint16(0);
    return out + dir + e;
  }
};
QString esc(QString s) { return s.toHtmlEscaped(); }
}  // namespace

bool write3mf(const QString& path, const QVector<MeshPart>& parts, double plateX, double plateY, QString* err) {
  // one filament per different color, in order of first use
  QVector<QColor> colors;
  QVector<int> slot;
  for (const auto& p : parts) { int i = colors.indexOf(p.color); if (i < 0) { i = colors.size(); colors << p.color; } slot << i; }
  QByteArray xml;
  QTextStream s(&xml);
  s << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<model unit=\"millimeter\" xml:lang=\"en-US\" xmlns=\"http://schemas.microsoft.com/3dmanufacturing/core/2015/02\">\n"
    << " <metadata name=\"Application\">Forge CAD</metadata>\n <resources>\n  <basematerials id=\"1\">\n";
  for (int i = 0; i < colors.size(); i++) s << "   <base name=\"Color " << i + 1 << "\" displaycolor=\"" << colors[i].name().toUpper() << "FF\"/>\n";
  s << "  </basematerials>\n";
  for (int i = 0; i < parts.size(); i++) {
    const auto& p = parts[i];
    s << "  <object id=\"" << i + 2 << "\" type=\"model\" name=\"" << esc(p.name) << "\" pid=\"1\" pindex=\"" << slot[i] << "\">\n   <mesh>\n    <vertices>\n";
    for (size_t v = 0; v < p.mesh.verts(); v++) s << "     <vertex x=\"" << QString::number(p.mesh.V[3 * v], 'f', 5) << "\" y=\"" << QString::number(p.mesh.V[3 * v + 1], 'f', 5) << "\" z=\"" << QString::number(p.mesh.V[3 * v + 2], 'f', 5) << "\"/>\n";
    s << "    </vertices>\n    <triangles>\n";
    for (size_t t = 0; t < p.mesh.tris(); t++) s << "     <triangle v1=\"" << p.mesh.T[3 * t] << "\" v2=\"" << p.mesh.T[3 * t + 1] << "\" v3=\"" << p.mesh.T[3 * t + 2] << "\"/>\n";
    s << "    </triangles>\n   </mesh>\n  </object>\n";
  }
  // the bodies stay together as one object with parts, so touching colors keep their place
  const int root = parts.size() + 2;
  s << "  <object id=\"" << root << "\" type=\"model\" name=\"" << esc(parts.size() == 1 ? parts[0].name : QString("Design")) << "\">\n   <components>\n";
  for (int i = 0; i < parts.size(); i++) s << "    <component objectid=\"" << i + 2 << "\"/>\n";
  s << "   </components>\n  </object>\n </resources>\n <build>\n  <item objectid=\"" << root << "\" transform=\"1 0 0 0 1 0 0 0 1 " << plateX / 2 << " " << plateY / 2 << " 0\"/>\n </build>\n</model>\n";
  s.flush();
  QByteArray cfg;
  QTextStream c(&cfg);
  c << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<config>\n  <object id=\"" << root << "\">\n    <metadata key=\"name\" value=\"" << esc(parts.size() == 1 ? parts[0].name : QString("Design")) << "\"/>\n    <metadata key=\"extruder\" value=\"" << (slot.isEmpty() ? 1 : slot[0] + 1) << "\"/>\n";
  for (int i = 0; i < parts.size(); i++) c << "    <part id=\"" << i + 2 << "\" subtype=\"normal_part\">\n      <metadata key=\"name\" value=\"" << esc(parts[i].name) << "\"/>\n      <metadata key=\"matrix\" value=\"1 0 0 0 0 1 0 0 0 0 1 0 0 0 0 1\"/>\n      <metadata key=\"extruder\" value=\"" << slot[i] + 1 << "\"/>\n    </part>\n";
  c << "  </object>\n</config>\n";
  c.flush();
  Zip z;
  z.add("[Content_Types].xml", "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">\n <Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>\n <Default Extension=\"model\" ContentType=\"application/vnd.ms-package.3dmanufacturing-3dmodel+xml\"/>\n <Default Extension=\"config\" ContentType=\"text/xml\"/>\n</Types>\n");
  z.add("_rels/.rels", "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">\n <Relationship Target=\"/3D/3dmodel.model\" Id=\"rel-1\" Type=\"http://schemas.microsoft.com/3dmanufacturing/2013/01/3dmodel\"/>\n</Relationships>\n");
  z.add("3D/3dmodel.model", xml);
  z.add("Metadata/model_settings.config", cfg);
  QFile f(path);
  const QByteArray all = z.finish();
  if (!f.open(QIODevice::WriteOnly) || f.write(all) != all.size()) { if (err) *err = "Could not write " + path; return false; }
  return true;
}
