// App-wide settings (stored with QSettings) and the Settings window.
#pragma once
#include <QDialog>
#include <QJsonObject>
#include <QMap>
#include <QObject>
#include <QColor>

class QAction;

struct Settings {
  // Units and grid
  QString units = "mm";       // "mm" or "in"
  double plateSize = 300;     // build plate width (mm)
  double gridMinor = 10;      // minor grid spacing (mm)
  int gridMajorEvery = 5;     // a major line every N minor lines
  double snapDefault = 1;     // move snap for new designs (mm)
  double snapAngle = 15;      // rotation snap (deg)
  // Mouse and keys
  QString mouse = "forge";    // forge | fusion | tinkercad | trackpad | custom
  QString orbitButton = "left", panButton = "middle";  // custom preset
  bool invertZoom = false;
  double zoomSpeed = 1.0;
  bool zoomToCursor = true;
  QMap<QString, QString> shortcuts;  // command id -> key sequence (overrides)
  // Look
  QString theme = "dark";     // dark | light
  QColor accent = QColor("#f28c28");
  QColor bgTop = QColor("#dfe7ef"), bgBottom = QColor("#f6f8fa");
  bool showEdges = true;
  double edgeWidth = 1.0;
  QString smoothness = "normal";  // coarse | normal | fine | ultra
  bool showViewCube = true;
  bool perspective = true;
  // Defaults
  QJsonObject shapeDims;      // kind -> dims (overrides the built-in sizes)
  QString material = "pla";
  int autosaveSeconds = 2;    // -1 = off
  QString printer = "p1s";
  QString exportQuality = "fine";

  static Settings& get();
  void load();
  void save() const;
  double deviation() const;   // display mesh deviation coefficient
  QJsonObject dimsFor(const QString& kind) const;
  QString lenUnit() const { return units == "in" ? "in" : "mm"; }
  double toDisplay(double mm) const { return units == "in" ? mm / 25.4 : mm; }
  double fromDisplay(double v) const { return units == "in" ? v * 25.4 : v; }
  QString len(double mm, int decimals = 2) const;  // "12.5 mm" or "0.49 in"
};

QJsonObject builtinDims(const QString& kind);

// Emits changed() whenever the settings window applies new values.
class SettingsBus : public QObject {
  Q_OBJECT
 public:
  static SettingsBus& I();
 signals:
  void changed();
};

class SettingsDialog : public QDialog {
  Q_OBJECT
 public:
  SettingsDialog(const QList<QAction*>& commands, QWidget* parent = nullptr);
 private:
  QList<QAction*> commands_;
};
