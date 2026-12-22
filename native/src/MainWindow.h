// Main window: file bar, ribbon, browser, viewport, property panel, timeline, status bar.
#pragma once
#include <QMainWindow>
#include <QJsonObject>
#include <QMap>
#include <functional>
#include <QSet>
#include <QVector>
#include <TopoDS_Shape.hxx>
#include <gp_Trsf.hxx>
#include "Sketch2D.h"
#include <atomic>
#include <memory>

class QLabel;
class QLineEdit;
class QTabBar;
class QStackedWidget;
class QTreeWidget;
class QScrollArea;
class QHBoxLayout;
class QVBoxLayout;
class QComboBox;
class QAction;
class QTimer;
class QFormLayout;
class QPainter;
class Sketcher;
class Viewer;
struct StressState;
struct WindState;

class MainWindow : public QMainWindow {
  Q_OBJECT
 public:
  MainWindow();
  Viewer* viewer() const { return viewer_; }
  void toast(const QString& msg, bool bad = false);
  QList<QAction*> commands() const { return commandList_; }
  QAction* command(const QString& id) const { return commands_.value(id); }
  bool exportStepTo(const QString& path, QStringList* warnings = nullptr, QString* err = nullptr);
  void boot();
  // for the self test
  bool startDemo(const QString& what, const QString& body);  // "stress" or "wind"
  bool demoResult(double* a, double* b) const;
  void endDemo() { cancelTool(); }
  void beginSketchOn(const QJsonObject& plane) { openSketch(plane, {}); }
  void moveParts(const QStringList& ids, const gp_Trsf& t) { commitTransform(ids, t); }
  void finishSketchNow() { finishSketch(); }
  Sketcher* sketcher() const { return sketcher_; }

 protected:
  void closeEvent(QCloseEvent* e) override;
  void keyPressEvent(QKeyEvent* e) override;
  void resizeEvent(QResizeEvent* e) override;
  bool eventFilter(QObject* o, QEvent* e) override;

 private:
  // building
  QAction* addCommand(const QString& id, const QString& text, const QString& icon, const QString& tip, const QString& key,
                      std::function<void()> fn, bool checkable = false);
  void buildCommands();
  QWidget* buildFileBar();
  QWidget* buildRibbon();
  void renderRibbon();
  QWidget* buildBrowser();
  QWidget* buildTimeline();
  void applyShortcuts();
  void applySettings();

  // refresh
  void refreshBrowser();
  void refreshTimeline();
  void refreshPanel();
  void refreshTitle();
  void hint(const QString& text);

  // panels
  void setPanel(QWidget* w);
  QWidget* selectionPanel();
  QWidget* emptyPanel();
  QWidget* paramsPanel();

  // feature dialogs with live preview
  using Builder = std::function<void(QJsonObject& work, QFormLayout* form, std::function<void()> changed)>;
  void featureDialog(const QString& icon, const QString& title, QJsonObject feature, Builder build, const QString& editId = {},
                     const QString& okText = "OK");
  void endDialog();
  // set by a dialog while it is being built
  std::function<QString(const QJsonObject&)> dlgNotReady_;       // message when OK has to wait for a pick
  std::function<QJsonObject(const QJsonObject&)> dlgPreview_;    // what to show live instead of the real step
  void beginTool(const QString& name);          // a tool with its own panel; ends the one before
  void clearToolScene();                        // handles, drawings, picking, mouse hooks
  QVector<std::function<void()>> toolEnd_;      // run once when the tool or dialog closes
  std::function<void()> toolDemo_;
  std::function<void()> toolRebuilt_;           // run after the model was rebuilt while a tool is open

  // actions
  void startPlace(const QString& kind, bool hole);
  void cancelTool();
  void selectBody(const QString& id, bool additive);
  void commitTransform(const QStringList& ids, const gp_Trsf& t);
  void deleteSelection();
  void duplicateSelection();
  void groupSelection();
  void toggleHole();
  void dropToPlate();
  void mirrorTool();
  void patternTool();
  void combineTool();
  void scaleTool();
  void edgeFaceTool(const QString& type, const QString& editId = {});  // fillet, chamfer, shell
  void editFeature(const QString& id);

  // sketches (ToolsSketch.cpp)
  struct SketchInfo { QString id; sk2::Plane plane; QJsonArray ents; sk2::Region region; };
  QVector<SketchInfo> sketchList(const QString& beforeId = {}) const;
  bool sketchUsed(const QString& id) const;
  QString pickSketchId(const QVector<SketchInfo>& list, bool closedOnly) const;  // the obvious one
  QString sketchAt(const QPoint& pos) const;
  void refreshSketches();
  QWidget* sketchPanel(const QString& id);
  void startSketch();
  void openSketch(const QJsonObject& plane, const QString& editId, const gp_Pnt* focus = nullptr);
  void finishSketch(const QString& then = {});
  void cancelSketch();
  void renderSketchPanel();
  void renderSketchInfo();   // the closed-shape line and buttons only
  void extrudeTool(const QString& editId = {}, const QString& sketchId = {});
  void revolveTool(const QString& editId = {}, const QString& sketchId = {});
  void loftTool(const QString& editId = {});
  void sweepTool(const QString& editId = {}, const QString& sketchId = {});
  // parts (ToolsParts.cpp)
  void hullTool(const QString& editId = {});
  void textTool(const QString& editId = {});
  void holeTool(const QString& editId = {});
  void threadTool(const QString& editId = {});
  void alignTool();
  void commitTransforms(const QVector<QPair<QString, gp_Trsf>>& list);
  void refreshBodyHandles();
  void setupPartDrag();
  // looking and measuring (ToolsInspect.cpp)
  void measureTool();
  void sectionTool();
  void printTool();
  void exportMesh(bool threeMf);
  // simulation (ToolsSim.cpp)
  void stressTool();
  void windTool();
  void updateCommandStates();
  void timelineMenu(const QString& id, const QPoint& pos);
  void bodyMenu(const QPoint& pos);
  void newDesign();
  void openProject();
  void saveProject();
  void importStep();
  void exportStep();
  void openSettings();
  void runSearch(const QString& text);

  Viewer* viewer_ = nullptr;
  QTabBar* tabs_ = nullptr;
  QWidget* ribbon_ = nullptr;
  QHBoxLayout* ribbonLay_ = nullptr;
  QTreeWidget* tree_ = nullptr;
  QWidget* timeline_ = nullptr;
  QHBoxLayout* timelineLay_ = nullptr;
  QScrollArea* panelArea_ = nullptr;
  QLineEdit* docName_ = nullptr;
  QLineEdit* search_ = nullptr;
  QLabel* hintLabel_ = nullptr;
  QLabel* busyLabel_ = nullptr;
  QLabel* unitsLabel_ = nullptr;
  QComboBox* snapBox_ = nullptr;
  QLabel* toast_ = nullptr;
  QTimer* toastTimer_ = nullptr;
  QMap<QString, QAction*> commands_;
  QList<QAction*> commandList_;
  QString tab_ = "Create";
  QString tool_;            // active tool name ("" = none)
  QString placeKind_;
  bool placeHole_ = false;
  QJsonObject placeDims_;
  QString placeColor_;
  bool dialogOpen_ = false;
  Sketcher* sketcher_ = nullptr;
  QString sketchEditId_;
  QString sketchOn_;             // part whose face the new sketch lies on
  bool showAllSketches_ = false; // while a tool picks sketches
  QMap<QString, QByteArray> sketchKeys_;
  bool handleDrag_ = false;
  QObject* ribbonPress_ = nullptr;
  QPoint ribbonPressPos_;
  bool ribbonDrag_ = false;
  std::shared_ptr<StressState> stress_;
  std::shared_ptr<WindState> wind_;
  QString savePath_;
  QString panelKey_;        // bodies the property panel was built for
  QString lastChip_;        // history step clicked last, for double-click
  qint64 lastChipMs_ = 0;
  int lastSteps_ = 0;
};
