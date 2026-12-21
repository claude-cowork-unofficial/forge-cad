// Feature evaluation with prefix caching (port of src/kernel.js) on top of OpenCascade.
#pragma once
#include <QString>
#include <QStringList>
#include <QHash>
#include <QMap>
#include <QJsonArray>
#include <QJsonObject>
#include <QVector>
#include <memory>
#include <TopoDS_Shape.hxx>
#include <Bnd_Box.hxx>
#include <gp_Pnt.hxx>

struct BodyProps {
  double xmin = 0, ymin = 0, zmin = 0, xmax = 0, ymax = 0, zmax = 0;
  double volume = 0, area = 0;
  gp_Pnt com;
};

struct Body {
  TopoDS_Shape shape;
  QString src;
  bool hole = false;
  QString from;
  std::shared_ptr<BodyProps> props;  // computed lazily, shared while the shape is unchanged
  quint64 serial = 0;                 // display id; 0 = not assigned yet
  Body withShape(const TopoDS_Shape& s) const { Body b = *this; b.shape = s; b.props.reset(); b.serial = 0; return b; }
};

// Insertion-ordered map of bodies (the web version relies on JS Map order).
class BodyMap {
 public:
  bool contains(const QString& id) const { return map_.contains(id); }
  const Body& get(const QString& id) const { return map_.find(id).value(); }
  Body* find(const QString& id) { auto it = map_.find(id); return it == map_.end() ? nullptr : &it.value(); }
  void set(const QString& id, const Body& b) {
    if (!map_.contains(id)) order_.append(id);
    map_.insert(id, b);
  }
  void remove(const QString& id) { if (map_.remove(id)) order_.removeAll(id); }
  const QStringList& ids() const { return order_; }
  int size() const { return order_.size(); }
 private:
  QStringList order_;
  QHash<QString, Body> map_;
};

struct SketchRec { QJsonObject plane; QJsonArray ents; };

struct FeatStatus { QString id; bool ok = true; QString err; };

struct BodyOut {
  QString id, src;
  bool hole = false;
  TopoDS_Shape shape;
  BodyProps props;
  quint64 serial = 0;  // changes whenever the shape changes
};

struct RebuildOut {
  QVector<BodyOut> bodies;
  QVector<FeatStatus> status;
  double ms = 0;
};

class Kernel {
 public:
  RebuildOut rebuild(const QJsonArray& features, const QJsonObject& look);
  // STEP files referenced by import features; returns the number of solids read.
  int addStepFile(const QString& key, const QByteArray& text, QString* err = nullptr);
  bool hasStepFile(const QString& key) const { return imports_.contains(key); }
  bool exportStep(const QString& path, const QStringList& ids, const QMap<QString, QString>& names,
                  const QMap<QString, QString>& colors, QStringList& warnings, QString* err);
  TopoDS_Shape bodyShape(const QString& id) const;
  // the body as it was right after a step (empty id = before the first step)
  TopoDS_Shape bodyShapeAfter(const QString& featureId, const QString& bodyId) const;
  void resetCache() { cache_.clear(); }

  static TopoDS_Shape makePrim(const QString& kind, const QJsonObject& dims);
  // references that survive edits: edges by middle point and curve type, faces by center and normal
  static QJsonObject edgeRef(const TopoDS_Shape& edge);
  static QJsonObject faceRef(const TopoDS_Shape& body, const TopoDS_Shape& face);
  static QVector<TopoDS_Shape> findEdges(const TopoDS_Shape& body, const QJsonArray& refs);
  static QVector<TopoDS_Shape> findFaces(const TopoDS_Shape& body, const QJsonArray& refs);
  static QVector<TopoDS_Shape> edgesOfFace(const TopoDS_Shape& face);  // without seams
  static bool isValid(const TopoDS_Shape& s);
  static BodyProps props(const TopoDS_Shape& s);

 private:
  struct State { BodyMap bodies; QHash<QString, SketchRec> sketches; };
  struct CacheEntry { QString key; State st; FeatStatus status; };
  void evalFeature(const QJsonObject& f, State& st, const QJsonObject& look);
  QVector<CacheEntry> cache_;
  QHash<QString, QVector<TopoDS_Shape>> imports_;
  quint64 serialNext_ = 1;
};
