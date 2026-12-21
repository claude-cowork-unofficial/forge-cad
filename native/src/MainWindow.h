// Main window: file bar, ribbon, browser, viewport, property panel, timeline, status bar.
#pragma once
#include <QMainWindow>
#include <QJsonObject>
#include <QMap>
#include <functional>
#include <gp_Trsf.hxx>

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
class Viewer;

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

 protected:
  void closeEvent(QCloseEvent* e) override;
  void keyPressEvent(QKeyEvent* e) override;
  void resizeEvent(QResizeEvent* e) override;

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
  QString savePath_;
  QString panelKey_;        // bodies the property panel was built for
  QString lastChip_;        // history step clicked last, for double-click
  qint64 lastChipMs_ = 0;
};
