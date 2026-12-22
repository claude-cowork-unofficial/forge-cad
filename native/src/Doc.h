// Application state: the document (same JSON as the web version), undo/redo, selection,
// parameters, autosave, and the kernel running on a worker thread.
#pragma once
#include <QObject>
#include <QJsonObject>
#include <QJsonArray>
#include <QSet>
#include <QMap>
#include <QHash>
#include <QMutex>
#include <QTimer>
#include <QFutureWatcher>
#include "Kernel.h"
#include "Expr.h"

extern const QMap<QString, QString> KIND_NAMES;
extern const QStringList KIND_ORDER;
extern const QMap<QString, QString> FEATURE_NAMES;
extern const QStringList PALETTE;

class App : public QObject {
  Q_OBJECT
 public:
  static App& I();

  QJsonObject doc;
  QVector<QJsonObject> undoStack, redoStack;
  QSet<QString> sel;
  QString selFeature;
  bool hasPreview = false;
  QJsonObject preview;          // feature shown live while a tool dialog is open
  QString previewReplaceId;     // when editing an existing feature
  QString stopAfter;            // while an old step is edited: later steps are left out of the view
  QVector<BodyOut> bodies;
  QHash<QString, int> bodyIndex;
  QHash<QString, FeatStatus> status;
  Params params;
  QMap<QString, QString> paramErrors;
  QMap<QString, QByteArray> stepFiles;
  double rebuildMs = 0;
  bool ready = true;

  Kernel kernel;
  QMutex kernelLock;

  static QJsonObject newDoc();
  QString uid(const QString& prefix = "f");
  void pushUndo();
  void undo();
  void redo();
  int cursorIndex() const;
  void addFeature(const QJsonObject& f, const QJsonObject& look = {});
  void updateFeature(const QString& id, const QJsonObject& patch, bool undoable = true);
  void replaceFeature(const QJsonObject& f);
  void deleteFeature(const QString& id);
  void setLook(const QString& id, const QJsonObject& patch, bool undoable = true);
  void setFeatures(const QJsonArray& a) { doc["features"] = a; }
  QJsonArray features() const { return doc.value("features").toArray(); }
  QJsonObject look() const { return doc.value("look").toObject(); }
  QJsonObject featureById(const QString& id) const;
  int featureIndex(const QString& id) const;
  static QSet<QString> refsOf(const QJsonObject& f);
  bool isReferenced(const QString& bodyId, const QString& exceptFeature = {}) const;

  QString bodyName(const QString& id) const;
  QString bodyColor(const QString& id) const;
  bool isHidden(const QString& id) const { return look().value(id).toObject().value("hidden").toBool(); }
  bool isHole(const QString& id) const { int i = bodyIndex.value(id, -1); return i >= 0 && bodies[i].hole; }
  const BodyOut* body(const QString& id) const { int i = bodyIndex.value(id, -1); return i >= 0 ? &bodies[i] : nullptr; }
  QString featureName(const QJsonObject& f) const;

  void setPreview(const QJsonObject& f, const QString& replaceId = {});
  void clearPreview();
  void rebuild();
  void changed();  // after any document edit: rebuild + autosave later
  bool busy() const { return busy_; }

  QByteArray projectJson() const;
  bool loadProject(const QByteArray& text, QString* err, bool silent = false);
  void newProject();
  int importStep(const QString& name, const QByteArray& text, QString* err);
  bool exportStep(const QString& path, const QStringList& ids, QStringList& warnings, QString* err);

  QString autosavePath() const;
  void autosave();
  bool loadAutosave();
  void setAutosaveInterval(int seconds);

 signals:
  void docChanged();
  void rebuilt();
  void selectionChanged();
  void busyChanged(bool);
  void loaded();

 private:
  App();
  QJsonArray effectiveFeatures() const;
  bool busy_ = false, again_ = false;
  QFutureWatcher<RebuildOut> watcher_;
  QTimer saveTimer_;
  int autosaveMs_ = 1500;
};
