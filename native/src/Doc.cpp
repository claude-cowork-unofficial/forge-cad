#include "Doc.h"
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QtConcurrent>

const QMap<QString, QString> KIND_NAMES = {
    {"box", "Box"}, {"cylinder", "Cylinder"}, {"sphere", "Sphere"}, {"hemisphere", "Half sphere"}, {"cone", "Cone"},
    {"torus", "Torus"}, {"tube", "Tube"}, {"wedge", "Wedge"}, {"pyramid", "Pyramid"}, {"polygon", "Polygon"}};
const QStringList KIND_ORDER = {"box", "cylinder", "sphere", "hemisphere", "cone", "torus", "tube", "wedge", "pyramid", "polygon"};
const QMap<QString, QString> FEATURE_NAMES = {
    {"prim", "Shape"}, {"sketch", "Sketch"}, {"extrude", "Extrude"}, {"revolve", "Revolve"}, {"fillet", "Fillet"},
    {"chamfer", "Chamfer"}, {"shell", "Shell"}, {"draft", "Draft"}, {"mirror", "Mirror"}, {"pattern", "Pattern"},
    {"combine", "Combine"}, {"group", "Group"}, {"move", "Move"}, {"copy", "Copy"}, {"scale", "Scale"}, {"del", "Delete"},
    {"import", "Import"}, {"hull", "Hull"}, {"text", "Text"}, {"loft", "Loft"}, {"sweep", "Sweep"}, {"hole", "Hole"},
    {"thread", "Thread"}};
const QStringList PALETTE = {"#e0483a", "#ffa53a", "#f2c94c", "#7ad36b", "#2fbf9b", "#3a9bff", "#5b6cff",
                             "#9b6bff", "#ff5fa8", "#8d6e63", "#78909c", "#eceff1", "#37474f"};

App& App::I() {
  static App* a = new App();
  return *a;
}

App::App() {
  doc = newDoc();
  connect(&watcher_, &QFutureWatcher<RebuildOut>::finished, this, [this]() {
    RebuildOut r = watcher_.result();
    status.clear();
    for (const auto& s : r.status) status.insert(s.id, s);
    bodies = r.bodies;
    bodyIndex.clear();
    for (int i = 0; i < bodies.size(); i++) bodyIndex.insert(bodies[i].id, i);
    rebuildMs = r.ms;
    bool selGone = false;
    for (const auto& id : QSet<QString>(sel)) if (!bodyIndex.contains(id)) { sel.remove(id); selGone = true; }
    busy_ = false;
    emit busyChanged(false);
    emit rebuilt();
    if (selGone) emit selectionChanged();
    if (again_) { again_ = false; rebuild(); }
  });
  saveTimer_.setSingleShot(true);
  connect(&saveTimer_, &QTimer::timeout, this, &App::autosave);
}

QJsonObject App::newDoc() {
  return QJsonObject{{"format", "forgecad"}, {"version", 1}, {"name", "Untitled"}, {"features", QJsonArray()},
                     {"look", QJsonObject()}, {"params", QJsonArray()}, {"cursor", QJsonValue::Null}, {"nextId", 1},
                     {"settings", QJsonObject{{"snap", 1}}}};
}

QString App::uid(const QString& prefix) {
  int n = doc.value("nextId").toInt(1);
  doc["nextId"] = n + 1;
  return prefix + QString::number(n);
}

void App::pushUndo() {
  undoStack.push_back(doc);
  if (undoStack.size() > 200) undoStack.removeFirst();
  redoStack.clear();
}
void App::undo() {
  if (undoStack.isEmpty()) return;
  redoStack.push_back(doc);
  doc = undoStack.takeLast();
  selFeature.clear();
  changed();
}
void App::redo() {
  if (redoStack.isEmpty()) return;
  undoStack.push_back(doc);
  doc = redoStack.takeLast();
  changed();
}

int App::cursorIndex() const {
  QJsonArray f = features();
  QJsonValue c = doc.value("cursor");
  if (c.isNull() || c.isUndefined()) return f.size();
  int i = featureIndex(c.toString());
  return i < 0 ? f.size() : i + 1;
}

int App::featureIndex(const QString& id) const {
  QJsonArray f = features();
  for (int i = 0; i < f.size(); i++) if (f[i].toObject().value("id").toString() == id) return i;
  return -1;
}
QJsonObject App::featureById(const QString& id) const {
  int i = featureIndex(id);
  return i < 0 ? QJsonObject() : features()[i].toObject();
}

void App::addFeature(const QJsonObject& f, const QJsonObject& lookPatch) {
  pushUndo();
  QJsonArray a = features();
  int at = cursorIndex();
  a.insert(at, f);
  doc["features"] = a;
  if (!doc.value("cursor").isNull()) doc["cursor"] = f.value("id");
  if (!lookPatch.isEmpty()) {
    QJsonObject l = look();
    for (auto it = lookPatch.begin(); it != lookPatch.end(); ++it) l[it.key()] = it.value();
    doc["look"] = l;
  }
  changed();
}

void App::updateFeature(const QString& id, const QJsonObject& patch, bool undoable) {
  int i = featureIndex(id);
  if (i < 0) return;
  if (undoable) pushUndo();
  QJsonArray a = features();
  QJsonObject f = a[i].toObject();
  for (auto it = patch.begin(); it != patch.end(); ++it) f[it.key()] = it.value();
  a[i] = f;
  doc["features"] = a;
  changed();
}

void App::replaceFeature(const QJsonObject& f) {
  int i = featureIndex(f.value("id").toString());
  if (i < 0) return;
  pushUndo();
  QJsonArray a = features();
  a[i] = f;
  doc["features"] = a;
  changed();
}

void App::deleteFeature(const QString& id) {
  int i = featureIndex(id);
  if (i < 0) return;
  pushUndo();
  QJsonArray a = features();
  a.removeAt(i);
  doc["features"] = a;
  if (doc.value("cursor").toString() == id) doc["cursor"] = i > 0 ? a[i - 1].toObject().value("id") : QJsonValue::Null;
  if (selFeature == id) selFeature.clear();
  changed();
}

void App::setLook(const QString& id, const QJsonObject& patch, bool undoable) {
  if (undoable) pushUndo();
  QJsonObject l = look();
  QJsonObject o = l.value(id).toObject();
  for (auto it = patch.begin(); it != patch.end(); ++it) {
    if (it.value().isNull()) o.remove(it.key());
    else o[it.key()] = it.value();
  }
  l[id] = o;
  doc["look"] = l;
  changed();
}

QSet<QString> App::refsOf(const QJsonObject& f) {
  QSet<QString> out;
  for (const char* k : {"bodies", "tools", "targets"})
    for (const auto& x : f.value(k).toArray()) out.insert(x.toString());
  for (const char* k : {"body", "target"})
    if (f.value(k).isString()) out.insert(f.value(k).toString());
  return out;
}

bool App::isReferenced(const QString& bodyId, const QString& exceptFeature) const {
  const QString src = bodyId.section('.', 0, 0);
  bool made = false;  // steps before the body cannot depend on it
  for (const auto& v : features()) {
    QJsonObject f = v.toObject();
    const QString id = f.value("id").toString();
    if (id == src) made = true;
    if (id == exceptFeature) continue;
    if (refsOf(f).contains(bodyId)) return true;
    // a cut or join without named parts works on whatever it touches, so it counts for every earlier part
    const QString op = f.value("op").toString();
    if (made && id != src && f.value("type").toString() != "combine" && (op == "cut" || op == "join" || op == "intersect") && f.value("targets").toArray().isEmpty()) return true;
  }
  return false;
}

QString App::bodyName(const QString& id) const {
  QJsonObject l = look().value(id).toObject();
  if (!l.value("name").toString().isEmpty()) return l.value("name").toString();
  QString base = id.section('.', 0, 0);
  QJsonObject f = featureById(base);
  QString num = QString(id).remove(QRegularExpression("^f"));
  QString type = f.value("type").toString();
  if (type == "prim" && base == id) return KIND_NAMES.value(f.value("kind").toString(), "Shape") + " " + num;
  if (type == "group" && base == id) return "Group " + num;
  if (type == "import") return f.value("name").toString("Imported") + (id == base ? QString() : " " + id.section('.', 1));
  if (type == "hull" && base == id) return "Hull " + num;
  if (type == "text" && base == id) return "Text " + num;
  return "Body " + num;
}

QString App::bodyColor(const QString& id) const {
  QJsonObject lk = look();
  QString c = lk.value(id).toObject().value("color").toString();
  if (!c.isEmpty()) return c;
  QString src = id.section('.', 0, 0);
  QJsonObject f = featureById(src);
  if (hasPreview && preview.value("id").toString() == src) f = preview;
  QString ft = f.value("type").toString();
  if ((ft == "copy" || ft == "mirror" || ft == "pattern") && id != src) {
    // copies take the color of the body they came from
    int i = id.section('.', 1, 1).toInt();
    QString from = f.value("bodies").toArray().at(i).toString();
    if (!from.isEmpty() && from != id) return bodyColor(from);
  }
  if (ft == "group" && id == src) {
    for (const auto& b : f.value("bodies").toArray()) {
      QString bid = b.toString();
      if (!lk.value(bid).toObject().value("hole").toBool()) return bodyColor(bid);
    }
  }
  quint32 h = 0;
  for (QChar ch : id) h = h * 31 + ch.unicode();
  return PALETTE[h % 10];
}

QString App::featureName(const QJsonObject& f) const {
  if (!f.value("label").toString().isEmpty()) return f.value("label").toString();
  QString t = f.value("type").toString();
  if (t == "prim") return (f.value("hole").toBool() ? "Hole " : "") + KIND_NAMES.value(f.value("kind").toString(), "Shape");
  if (t == "extrude" || t == "revolve") {
    QString op = f.value("op").toString("new");
    return FEATURE_NAMES.value(t) + (op == "cut" ? " (cut)" : op == "join" ? " (join)" : "");
  }
  if (t == "import") return "Import " + f.value("name").toString();
  if (t == "sketch") {  // numbered, so they can be told apart in lists
    int n = 0;
    for (const auto& v : features()) if (v.toObject().value("type").toString() == "sketch") { n++; if (v.toObject().value("id") == f.value("id")) break; }
    return "Sketch " + QString::number(std::max(1, n));
  }
  return FEATURE_NAMES.value(t, t);
}

QJsonArray App::effectiveFeatures() const {
  QJsonArray all = features(), out;
  int n = cursorIndex();
  for (int i = 0; i < n && i < all.size(); i++) out.append(all[i]);
  if (hasPreview) {
    if (!previewReplaceId.isEmpty()) {
      for (int i = 0; i < out.size(); i++)
        if (out[i].toObject().value("id").toString() == previewReplaceId) { out[i] = preview; break; }
    } else out.append(preview);
  }
  if (!stopAfter.isEmpty())
    for (int i = 0; i < out.size(); i++)
      if (out[i].toObject().value("id").toString() == stopAfter) { while (out.size() > i + 1) out.removeLast(); break; }
  return out;
}

void App::setPreview(const QJsonObject& f, const QString& replaceId) {
  preview = f; previewReplaceId = replaceId; hasPreview = true;
  rebuild();
}
void App::clearPreview() {
  if (!hasPreview) return;
  hasPreview = false; preview = {}; previewReplaceId.clear();
  rebuild();
}

void App::rebuild() {
  if (!ready) return;
  if (busy_) { again_ = true; return; }
  busy_ = true;
  emit busyChanged(true);
  params.clear(); paramErrors.clear();
  evalParams(doc.value("params").toArray(), params, paramErrors);
  QJsonArray feats;
  QMap<QString, QString> resolveErr;
  for (const auto& v : effectiveFeatures()) {
    QJsonObject f = v.toObject();
    try { feats.append(resolveDeep(f, params)); }
    catch (const std::exception& e) {
      resolveErr.insert(f.value("id").toString(), QString("Bad value: ") + e.what());
      feats.append(QJsonObject{{"id", f.value("id")}, {"type", f.value("type")}, {"suppressed", true}});
    }
  }
  QJsonObject lk = look();
  watcher_.setFuture(QtConcurrent::run([this, feats, lk, resolveErr]() {
    QMutexLocker lock(&kernelLock);
    RebuildOut r = kernel.rebuild(feats, lk);
    for (auto& s : r.status) if (resolveErr.contains(s.id)) { s.ok = false; s.err = resolveErr.value(s.id); }
    return r;
  }));
}

void App::changed() {
  rebuild();
  emit docChanged();
  // do not restart a running timer, or steady editing would keep putting the save off
  if (autosaveMs_ > 0 && !saveTimer_.isActive()) saveTimer_.start(autosaveMs_);
}

QByteArray App::projectJson() const {
  QJsonObject out = doc;
  QJsonObject steps;
  for (const auto& v : features()) {
    QJsonObject f = v.toObject();
    if (f.value("type").toString() == "import") {
      QString k = f.value("key").toString();
      if (stepFiles.contains(k)) steps.insert(k, QString::fromUtf8(stepFiles.value(k)));
    }
  }
  out["stepFiles"] = steps;
  return QJsonDocument(out).toJson(QJsonDocument::Compact);
}

bool App::loadProject(const QByteArray& text, QString* err, bool silent) {
  QJsonParseError pe;
  QJsonDocument jd = QJsonDocument::fromJson(text, &pe);
  QJsonObject data = jd.object();
  if (jd.isNull() || !data.value("features").isArray()) { if (err) *err = "This is not a Forge CAD project file."; return false; }
  QJsonObject steps = data.value("stepFiles").toObject();
  data.remove("stepFiles");
  QJsonObject d = newDoc();
  for (auto it = data.begin(); it != data.end(); ++it) d[it.key()] = it.value();
  {
    QMutexLocker lock(&kernelLock);
    for (auto it = steps.begin(); it != steps.end(); ++it) {
      QByteArray t = it.value().toString().toUtf8();
      stepFiles.insert(it.key(), t);
      kernel.addStepFile(it.key(), t);
    }
  }
  if (!silent) pushUndo();
  doc = d;
  sel.clear(); selFeature.clear(); hasPreview = false;
  changed();
  emit selectionChanged();
  emit loaded();
  return true;
}

void App::newProject() {
  pushUndo();
  doc = newDoc();
  sel.clear(); selFeature.clear(); hasPreview = false;
  changed();
  emit selectionChanged();
  emit loaded();
}

int App::importStep(const QString& name, const QByteArray& text, QString* err) {
  QString key = "k" + QString::number(QDateTime::currentMSecsSinceEpoch(), 36) + QString::number(QRandomGenerator::global()->bounded(1 << 20), 36);
  int n;
  {
    QMutexLocker lock(&kernelLock);
    n = kernel.addStepFile(key, text, err);
  }
  if (!n) return 0;
  stepFiles.insert(key, text);
  QString nm = name;
  nm.remove(QRegularExpression("\\.(step|stp)$", QRegularExpression::CaseInsensitiveOption));
  addFeature(QJsonObject{{"id", uid()}, {"type", "import"}, {"key", key}, {"name", nm}});
  return n;
}

bool App::exportStep(const QString& path, const QStringList& ids, QStringList& warnings, QString* err) {
  QMap<QString, QString> names, colors;
  for (const auto& id : ids) { names[id] = bodyName(id); colors[id] = bodyColor(id); }
  QMutexLocker lock(&kernelLock);
  return kernel.exportStep(path, ids, names, colors, warnings, err);
}

QString App::autosavePath() const {
  QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
  QDir().mkpath(dir);
  return dir + "/autosave.forgecad";
}
void App::autosave() {
  if (autosaveMs_ < 0) return;
  QFile f(autosavePath());
  if (f.open(QIODevice::WriteOnly)) f.write(projectJson());
}
bool App::loadAutosave() {
  QFile f(autosavePath());
  if (!f.open(QIODevice::ReadOnly)) return false;
  QByteArray t = f.readAll();
  if (t.isEmpty()) return false;
  QString err;
  bool ok = loadProject(t, &err, true);
  undoStack.clear();
  return ok;
}
void App::setAutosaveInterval(int seconds) { autosaveMs_ = seconds < 0 ? -1 : std::max(1, seconds) * 1000; }
