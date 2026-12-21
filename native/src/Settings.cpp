#include "Settings.h"
#include <QAction>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonDocument>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTableWidget>
#include <QVBoxLayout>
#include <cmath>

QJsonObject builtinDims(const QString& k) {
  if (k == "box") return {{"w", 20}, {"d", 20}, {"h", 20}, {"r", 0}};
  if (k == "cylinder") return {{"dia", 20}, {"h", 20}};
  if (k == "sphere" || k == "hemisphere") return {{"dia", 20}};
  if (k == "cone") return {{"dia1", 20}, {"dia2", 0}, {"h", 20}};
  if (k == "torus") return {{"dia", 20}, {"tube", 5}};
  if (k == "tube") return {{"od", 20}, {"id", 14}, {"h", 20}};
  if (k == "wedge" || k == "pyramid") return {{"w", 20}, {"d", 20}, {"h", 20}};
  if (k == "polygon") return {{"n", 6}, {"dia", 20}, {"h", 20}};
  return {{"w", 20}, {"d", 20}, {"h", 20}};
}

Settings& Settings::get() {
  static Settings s;
  static bool loaded = false;
  if (!loaded) { loaded = true; s.load(); }
  return s;
}

void Settings::load() {
  QSettings q;
  units = q.value("units", units).toString();
  plateSize = q.value("plateSize", plateSize).toDouble();
  gridMinor = q.value("gridMinor", gridMinor).toDouble();
  gridMajorEvery = q.value("gridMajorEvery", gridMajorEvery).toInt();
  snapDefault = q.value("snapDefault", snapDefault).toDouble();
  snapAngle = q.value("snapAngle", snapAngle).toDouble();
  mouse = q.value("mouse", mouse).toString();
  orbitButton = q.value("orbitButton", orbitButton).toString();
  panButton = q.value("panButton", panButton).toString();
  invertZoom = q.value("invertZoom", invertZoom).toBool();
  zoomSpeed = q.value("zoomSpeed", zoomSpeed).toDouble();
  zoomToCursor = q.value("zoomToCursor", zoomToCursor).toBool();
  shortcuts.clear();
  q.beginGroup("shortcuts");
  for (const auto& k : q.childKeys()) shortcuts[k] = q.value(k).toString();
  q.endGroup();
  theme = q.value("theme", theme).toString();
  accent = QColor(q.value("accent", accent.name()).toString());
  bgTop = QColor(q.value("bgTop", bgTop.name()).toString());
  bgBottom = QColor(q.value("bgBottom", bgBottom.name()).toString());
  showEdges = q.value("showEdges", showEdges).toBool();
  edgeWidth = q.value("edgeWidth", edgeWidth).toDouble();
  smoothness = q.value("smoothness", smoothness).toString();
  showViewCube = q.value("showViewCube", showViewCube).toBool();
  perspective = q.value("perspective", perspective).toBool();
  shapeDims = QJsonDocument::fromJson(q.value("shapeDims", "{}").toByteArray()).object();
  material = q.value("material", material).toString();
  autosaveSeconds = q.value("autosaveSeconds", autosaveSeconds).toInt();
  printer = q.value("printer", printer).toString();
  exportQuality = q.value("exportQuality", exportQuality).toString();
}

void Settings::save() const {
  QSettings q;
  q.setValue("units", units); q.setValue("plateSize", plateSize); q.setValue("gridMinor", gridMinor);
  q.setValue("gridMajorEvery", gridMajorEvery); q.setValue("snapDefault", snapDefault); q.setValue("snapAngle", snapAngle);
  q.setValue("mouse", mouse); q.setValue("orbitButton", orbitButton); q.setValue("panButton", panButton);
  q.setValue("invertZoom", invertZoom); q.setValue("zoomSpeed", zoomSpeed); q.setValue("zoomToCursor", zoomToCursor);
  q.remove("shortcuts");
  q.beginGroup("shortcuts");
  for (auto it = shortcuts.begin(); it != shortcuts.end(); ++it) q.setValue(it.key(), it.value());
  q.endGroup();
  q.setValue("theme", theme); q.setValue("accent", accent.name()); q.setValue("bgTop", bgTop.name()); q.setValue("bgBottom", bgBottom.name());
  q.setValue("showEdges", showEdges); q.setValue("edgeWidth", edgeWidth); q.setValue("smoothness", smoothness);
  q.setValue("showViewCube", showViewCube); q.setValue("perspective", perspective);
  q.setValue("shapeDims", QJsonDocument(shapeDims).toJson(QJsonDocument::Compact));
  q.setValue("material", material); q.setValue("autosaveSeconds", autosaveSeconds);
  q.setValue("printer", printer); q.setValue("exportQuality", exportQuality);
}

double Settings::deviation() const {
  if (smoothness == "coarse") return 0.004;
  if (smoothness == "fine") return 0.0007;
  if (smoothness == "ultra") return 0.0003;
  return 0.0015;
}

QJsonObject Settings::dimsFor(const QString& kind) const {
  QJsonObject d = builtinDims(kind);
  QJsonObject o = shapeDims.value(kind).toObject();
  for (auto it = o.begin(); it != o.end(); ++it) d[it.key()] = it.value();
  return d;
}

QString Settings::len(double mm, int decimals) const {
  double v = toDisplay(mm);
  QString s = QString::number(v, 'f', units == "in" ? decimals + 2 : decimals);
  if (s.contains('.')) { while (s.endsWith('0')) s.chop(1); if (s.endsWith('.')) s.chop(1); }
  if (s == "-0") s = "0";
  return s + " " + lenUnit();
}

SettingsBus& SettingsBus::I() {
  static SettingsBus b;
  return b;
}

// ---------- dialog ----------
namespace {
QDoubleSpinBox* dspin(double v, double lo, double hi, double step, int dec, const QString& suffix = {}) {
  auto* s = new QDoubleSpinBox;
  s->setRange(lo, hi); s->setSingleStep(step); s->setDecimals(dec); s->setValue(v);
  if (!suffix.isEmpty()) s->setSuffix(" " + suffix);
  return s;
}
QComboBox* combo(const QList<QPair<QString, QString>>& items, const QString& cur) {
  auto* c = new QComboBox;
  for (const auto& it : items) c->addItem(it.second, it.first);
  int i = c->findData(cur);
  c->setCurrentIndex(i < 0 ? 0 : i);
  return c;
}
QPushButton* colorButton(QColor* target, QWidget* parent) {
  auto* b = new QPushButton;
  auto paint = [b, target]() { b->setText(target->name()); b->setStyleSheet(QString("background:%1; color:%2; min-width:90px;").arg(target->name(), target->lightness() > 140 ? "#111" : "#fff")); };
  paint();
  QObject::connect(b, &QPushButton::clicked, parent, [=]() {
    QColor c = QColorDialog::getColor(*target, parent, "Pick a color");
    if (c.isValid()) { *target = c; paint(); }
  });
  return b;
}
QLabel* hint(const QString& t) {
  auto* l = new QLabel(t);
  l->setWordWrap(true);
  l->setObjectName("hint");
  return l;
}
}  // namespace

SettingsDialog::SettingsDialog(const QList<QAction*>& commands, QWidget* parent) : QDialog(parent), commands_(commands) {
  setWindowTitle("Settings");
  resize(760, 540);
  auto* S = new Settings(Settings::get());  // working copy
  setProperty("work", QVariant::fromValue<void*>(S));
  auto* nav = new QListWidget;
  nav->addItems({"Units and grid", "Mouse and keys", "Look", "Defaults"});
  nav->setFixedWidth(170);
  nav->setObjectName("settingsNav");
  auto* pages = new QStackedWidget;

  // Units and grid
  {
    auto* w = new QWidget;
    auto* f = new QFormLayout(w);
    auto* units = combo({{"mm", "Millimeters (mm)"}, {"in", "Inches (in)"}}, S->units);
    auto* plate = dspin(S->plateSize, 50, 2000, 10, 0, "mm");
    auto* minor = dspin(S->gridMinor, 0.5, 100, 0.5, 1, "mm");
    auto* major = new QSpinBox; major->setRange(1, 50); major->setValue(S->gridMajorEvery);
    auto* snap = combo({{"0", "Off"}, {"0.1", "0.1 mm"}, {"0.5", "0.5 mm"}, {"1", "1 mm"}, {"2", "2 mm"}, {"5", "5 mm"}, {"10", "10 mm"}}, QString::number(S->snapDefault));
    auto* ang = combo({{"1", "1 degree"}, {"5", "5 degrees"}, {"15", "15 degrees"}, {"30", "30 degrees"}, {"45", "45 degrees"}, {"90", "90 degrees"}}, QString::number(S->snapAngle));
    f->addRow("Units", units);
    f->addRow(hint("Sizes in every box show in these units. You can always type another unit, like 10mm or 2in."));
    f->addRow("Build plate size", plate);
    f->addRow("Grid spacing", minor);
    f->addRow("Bold line every", major);
    f->addRow("Move snap", snap);
    f->addRow("Turn snap", ang);
    connect(units, &QComboBox::currentIndexChanged, this, [=]() { S->units = units->currentData().toString(); });
    connect(plate, &QDoubleSpinBox::valueChanged, this, [=](double v) { S->plateSize = v; });
    connect(minor, &QDoubleSpinBox::valueChanged, this, [=](double v) { S->gridMinor = v; });
    connect(major, &QSpinBox::valueChanged, this, [=](int v) { S->gridMajorEvery = v; });
    connect(snap, &QComboBox::currentIndexChanged, this, [=]() { S->snapDefault = snap->currentData().toDouble(); });
    connect(ang, &QComboBox::currentIndexChanged, this, [=]() { S->snapAngle = ang->currentData().toDouble(); });
    pages->addWidget(w);
  }
  // Mouse and keys
  {
    auto* w = new QWidget;
    auto* v = new QVBoxLayout(w);
    auto* f = new QFormLayout;
    auto* preset = combo({{"forge", "Forge CAD: left drag turns, middle or right drag pans"},
                          {"fusion", "Fusion 360: middle drag pans, Shift + middle drag turns"},
                          {"tinkercad", "Tinkercad: right drag turns, middle drag pans"},
                          {"trackpad", "Trackpad: two fingers pan, pinch zooms, Option/Alt + drag turns"},
                          {"custom", "Custom"}}, S->mouse);
    auto* orbit = combo({{"left", "Left button"}, {"middle", "Middle button"}, {"right", "Right button"}}, S->orbitButton);
    auto* pan = combo({{"left", "Left button"}, {"middle", "Middle button"}, {"right", "Right button"}}, S->panButton);
    auto* inv = new QCheckBox("Flip the scroll direction for zoom"); inv->setChecked(S->invertZoom);
    auto* cur = new QCheckBox("Zoom toward the mouse pointer"); cur->setChecked(S->zoomToCursor);
    auto* speed = dspin(S->zoomSpeed, 0.2, 4, 0.1, 1, "x");
    f->addRow("Mouse style", preset);
    f->addRow("Turn the view with", orbit);
    f->addRow("Pan the view with", pan);
    f->addRow("Zoom speed", speed);
    f->addRow(inv);
    f->addRow(cur);
    auto sync = [=]() { bool c = preset->currentData().toString() == "custom"; orbit->setEnabled(c); pan->setEnabled(c); };
    sync();
    connect(preset, &QComboBox::currentIndexChanged, this, [=]() { S->mouse = preset->currentData().toString(); sync(); });
    connect(orbit, &QComboBox::currentIndexChanged, this, [=]() { S->orbitButton = orbit->currentData().toString(); });
    connect(pan, &QComboBox::currentIndexChanged, this, [=]() { S->panButton = pan->currentData().toString(); });
    connect(inv, &QCheckBox::toggled, this, [=](bool b) { S->invertZoom = b; });
    connect(cur, &QCheckBox::toggled, this, [=](bool b) { S->zoomToCursor = b; });
    connect(speed, &QDoubleSpinBox::valueChanged, this, [=](double x) { S->zoomSpeed = x; });
    v->addLayout(f);
    v->addWidget(new QLabel("Keyboard shortcuts (click a box, then press the new keys):"));
    auto* tbl = new QTableWidget(commands_.size(), 2);
    tbl->setHorizontalHeaderLabels({"Command", "Keys"});
    tbl->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    tbl->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    tbl->verticalHeader()->hide();
    for (int i = 0; i < commands_.size(); i++) {
      QAction* a = commands_[i];
      auto* it = new QTableWidgetItem(a->text().remove('&'));
      it->setFlags(Qt::ItemIsEnabled);
      tbl->setItem(i, 0, it);
      auto* ed = new QKeySequenceEdit(a->shortcut());
      tbl->setCellWidget(i, 1, ed);
      QString id = a->objectName();
      connect(ed, &QKeySequenceEdit::keySequenceChanged, this, [=](const QKeySequence& k) { S->shortcuts[id] = k.toString(QKeySequence::PortableText); });
    }
    v->addWidget(tbl, 1);
    auto* reset = new QPushButton("Reset all shortcuts");
    connect(reset, &QPushButton::clicked, this, [=]() {
      S->shortcuts.clear();
      for (int i = 0; i < commands_.size(); i++)
        if (auto* ed = qobject_cast<QKeySequenceEdit*>(tbl->cellWidget(i, 1))) {
          QSignalBlocker b(ed);
          ed->setKeySequence(QKeySequence(commands_[i]->property("defaultKey").toString()));
        }
    });
    v->addWidget(reset, 0, Qt::AlignLeft);
    pages->addWidget(w);
  }
  // Look
  {
    auto* w = new QWidget;
    auto* f = new QFormLayout(w);
    auto* theme = combo({{"dark", "Dark"}, {"light", "Light"}}, S->theme);
    auto* smooth = combo({{"coarse", "Coarse (fastest)"}, {"normal", "Normal"}, {"fine", "Fine"}, {"ultra", "Ultra (slowest)"}}, S->smoothness);
    auto* edges = new QCheckBox("Show edge lines on parts"); edges->setChecked(S->showEdges);
    auto* ew = dspin(S->edgeWidth, 0.5, 4, 0.5, 1, "px");
    auto* cube = new QCheckBox("Show the view cube"); cube->setChecked(S->showViewCube);
    auto* persp = combo({{"1", "Perspective"}, {"0", "Flat (orthographic)"}}, S->perspective ? "1" : "0");
    f->addRow("Theme", theme);
    f->addRow("Accent color", colorButton(&S->accent, this));
    f->addRow("Background top", colorButton(&S->bgTop, this));
    f->addRow("Background bottom", colorButton(&S->bgBottom, this));
    f->addRow("Curve smoothness", smooth);
    f->addRow(edges);
    f->addRow("Edge line width", ew);
    f->addRow(cube);
    f->addRow("Camera", persp);
    connect(theme, &QComboBox::currentIndexChanged, this, [=]() {
      S->theme = theme->currentData().toString();
    });
    connect(smooth, &QComboBox::currentIndexChanged, this, [=]() { S->smoothness = smooth->currentData().toString(); });
    connect(edges, &QCheckBox::toggled, this, [=](bool b) { S->showEdges = b; });
    connect(ew, &QDoubleSpinBox::valueChanged, this, [=](double x) { S->edgeWidth = x; });
    connect(cube, &QCheckBox::toggled, this, [=](bool b) { S->showViewCube = b; });
    connect(persp, &QComboBox::currentIndexChanged, this, [=]() { S->perspective = persp->currentData().toString() == "1"; });
    pages->addWidget(w);
  }
  // Defaults
  {
    auto* w = new QWidget;
    auto* v = new QVBoxLayout(w);
    auto* f = new QFormLayout;
    auto* mat = combo({{"pla", "PLA"}, {"petg", "PETG"}, {"abs", "ABS"}, {"asa", "ASA"}, {"tpu", "TPU 95A"}, {"nylon", "Nylon"},
                       {"pc", "Polycarbonate"}, {"al6061", "Aluminum 6061-T6"}, {"steel", "Mild steel"}, {"ss304", "Stainless 304"},
                       {"ti", "Titanium Ti-6Al-4V"}}, S->material);
    auto* save = combo({{"-1", "Off"}, {"2", "Every change (2 s)"}, {"10", "Every 10 seconds"}, {"30", "Every 30 seconds"},
                        {"60", "Every minute"}, {"300", "Every 5 minutes"}}, QString::number(S->autosaveSeconds));
    auto* printer = combo({{"p1s", "Bambu Lab P1S / X1C (256 x 256 x 256)"}, {"a1", "Bambu Lab A1 (256 x 256 x 256)"},
                           {"a1mini", "Bambu Lab A1 mini (180 x 180 x 180)"}, {"mk4", "Prusa MK4 (250 x 210 x 220)"},
                           {"ender3", "Creality Ender 3 (220 x 220 x 250)"}}, S->printer);
    auto* q = combo({{"normal", "Normal"}, {"fine", "Fine"}, {"ultra", "Super fine"}}, S->exportQuality);
    f->addRow("Material for stress tests", mat);
    f->addRow("Auto-save", save);
    f->addRow("3D printer", printer);
    f->addRow("STL / 3MF smoothness", q);
    connect(mat, &QComboBox::currentIndexChanged, this, [=]() { S->material = mat->currentData().toString(); });
    connect(save, &QComboBox::currentIndexChanged, this, [=]() { S->autosaveSeconds = save->currentData().toInt(); });
    connect(printer, &QComboBox::currentIndexChanged, this, [=]() { S->printer = printer->currentData().toString(); });
    connect(q, &QComboBox::currentIndexChanged, this, [=]() { S->exportQuality = q->currentData().toString(); });
    v->addLayout(f);
    v->addWidget(new QLabel("Starting size for new shapes (mm):"));
    static const QMap<QString, QString> label = {{"w", "Width"}, {"d", "Depth"}, {"h", "Height"}, {"r", "Corner radius"}, {"dia", "Diameter"},
                                                 {"dia1", "Bottom diameter"}, {"dia2", "Top diameter"}, {"tube", "Tube"}, {"od", "Outer diameter"},
                                                 {"id", "Inner diameter"}, {"n", "Sides"}};
    static const QMap<QString, QString> kindName = {{"box", "Box"}, {"cylinder", "Cylinder"}, {"sphere", "Sphere"}, {"hemisphere", "Half sphere"},
                                                    {"cone", "Cone"}, {"torus", "Torus"}, {"tube", "Tube"}, {"wedge", "Wedge"}, {"pyramid", "Pyramid"}, {"polygon", "Polygon"}};
    auto* tbl = new QTableWidget;
    tbl->setColumnCount(3);
    tbl->setHorizontalHeaderLabels({"Shape", "Size", "Value"});
    tbl->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    tbl->verticalHeader()->hide();
    for (const auto& kind : {"box", "cylinder", "sphere", "hemisphere", "cone", "torus", "tube", "wedge", "pyramid", "polygon"}) {
      QJsonObject d = S->dimsFor(kind);
      for (auto it = d.begin(); it != d.end(); ++it) {
        int r = tbl->rowCount();
        tbl->insertRow(r);
        auto* a = new QTableWidgetItem(kindName.value(kind)); a->setFlags(Qt::ItemIsEnabled);
        auto* b = new QTableWidgetItem(label.value(it.key(), it.key())); b->setFlags(Qt::ItemIsEnabled);
        tbl->setItem(r, 0, a); tbl->setItem(r, 1, b);
        auto* sp = dspin(it.value().toDouble(), it.key() == "n" ? 3 : 0, 2000, 1, it.key() == "n" ? 0 : 2);
        tbl->setCellWidget(r, 2, sp);
        QString k = kind, key = it.key();
        connect(sp, &QDoubleSpinBox::valueChanged, this, [=](double x) {
          QJsonObject o = S->shapeDims.value(k).toObject();
          o[key] = x;
          S->shapeDims[k] = o;
        });
      }
    }
    v->addWidget(tbl, 1);
    pages->addWidget(w);
  }

  connect(nav, &QListWidget::currentRowChanged, pages, &QStackedWidget::setCurrentIndex);
  nav->setCurrentRow(0);
  auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Apply | QDialogButtonBox::Cancel);
  auto apply = [=]() {
    Settings::get() = *S;
    Settings::get().save();
    emit SettingsBus::I().changed();
  };
  connect(bb->button(QDialogButtonBox::Apply), &QPushButton::clicked, this, apply);
  connect(bb, &QDialogButtonBox::accepted, this, [=]() { apply(); accept(); });
  connect(bb, &QDialogButtonBox::rejected, this, &QDialog::reject);
  connect(this, &QDialog::finished, this, [S]() { delete S; });
  auto* top = new QHBoxLayout;
  top->addWidget(nav);
  top->addWidget(pages, 1);
  auto* lay = new QVBoxLayout(this);
  lay->addLayout(top, 1);
  lay->addWidget(bb);
}
