#include "MainWindow.h"
#include "Doc.h"
#include "Mat.h"
#include "Overlay.h"
#include "Settings.h"
#include "Sketcher.h"
#include "Theme.h"
#include "UiKit.h"
#include "Viewer.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QColorDialog>
#include <QComboBox>
#include <QDateTime>
#include <QStyle>
#include <QCompleter>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QSlider>
#include <QSplitter>
#include <QStatusBar>
#include <QStringListModel>
#include <QTabBar>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <cmath>

#include <BRepBndLib.hxx>
#include <Bnd_Box.hxx>


MainWindow::MainWindow() {
  setWindowTitle("Forge CAD");
  setWindowIcon(QIcon(":/forge.png"));
  resize(1440, 900);
  buildCommands();

  auto* central = new QWidget;
  auto* v = new QVBoxLayout(central);
  v->setContentsMargins(0, 0, 0, 0);
  v->setSpacing(0);
  v->addWidget(buildFileBar());
  v->addWidget(buildRibbon());

  auto* split = new QSplitter(Qt::Horizontal);
  split->setHandleWidth(1);
  split->addWidget(buildBrowser());
  viewer_ = new Viewer;
  auto* mid = new QWidget;
  auto* mv = new QVBoxLayout(mid);
  mv->setContentsMargins(0, 0, 0, 0);
  mv->setSpacing(0);
  mv->addWidget(viewer_, 1);
  mv->addWidget(buildTimeline());
  split->addWidget(mid);
  auto* props = new QWidget;
  props->setObjectName("props");
  auto* pv = new QVBoxLayout(props);
  pv->setContentsMargins(0, 0, 0, 0);
  panelArea_ = new QScrollArea;
  panelArea_->setWidgetResizable(true);
  panelArea_->setFrameShape(QFrame::NoFrame);
  panelArea_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  panelArea_->setMinimumWidth(300);
  pv->addWidget(panelArea_);
  split->addWidget(props);
  split->setStretchFactor(0, 0);
  split->setStretchFactor(1, 1);
  split->setStretchFactor(2, 0);
  split->setSizes({220, 900, 320});
  v->addWidget(split, 1);
  setCentralWidget(central);

  // status bar
  hintLabel_ = new QLabel;
  busyLabel_ = new QLabel;
  unitsLabel_ = new QLabel;
  snapBox_ = new QComboBox;
  for (auto [val, txt] : QList<QPair<double, QString>>{{0, "Snap off"}, {0.1, "Snap 0.1"}, {0.5, "Snap 0.5"}, {1, "Snap 1"}, {2, "Snap 2"}, {5, "Snap 5"}, {10, "Snap 10"}})
    snapBox_->addItem(txt, val);
  connect(snapBox_, &QComboBox::currentIndexChanged, this, [this]() {
    QJsonObject s = App::I().doc.value("settings").toObject();
    s["snap"] = snapBox_->currentData().toDouble();
    App::I().doc["settings"] = s;
  });
  statusBar()->addWidget(hintLabel_, 1);
  statusBar()->addPermanentWidget(busyLabel_);
  statusBar()->addPermanentWidget(unitsLabel_);
  statusBar()->addPermanentWidget(snapBox_);

  sketcher_ = new Sketcher(viewer_, this);
  connect(sketcher_, &Sketcher::changed, this, [this]() { if (sketcher_->active() && !viewer_->overlay()->dragging()) QTimer::singleShot(0, this, [this]() { renderSketchInfo(); }); });
  connect(sketcher_, &Sketcher::toolChanged, this, [this]() { if (sketcher_->active()) QTimer::singleShot(0, this, [this]() { if (sketcher_->active()) { renderRibbon(); renderSketchPanel(); } }); });
  connect(sketcher_, &Sketcher::hintChanged, this, [this](const QString& t) { hint(t); });
  setupPartDrag();
  toast_ = new QLabel(viewer_);
  toast_->setObjectName("toast");
  toast_->setWordWrap(true);
  toast_->setMaximumWidth(560);
  toast_->hide();
  toastTimer_ = new QTimer(this);
  toastTimer_->setSingleShot(true);
  connect(toastTimer_, &QTimer::timeout, toast_, &QLabel::hide);

  App& A = App::I();
  connect(&A, &App::rebuilt, this, [this]() {
    viewer_->syncBodies();
    refreshTimeline();
    refreshBrowser();
    refreshSketches();
    if (!dialogOpen_) refreshPanel();
    refreshBodyHandles();
    if (auto fn = toolRebuilt_) fn();
    busyLabel_->setText(QString("Rebuilt in %1 ms").arg(App::I().rebuildMs));
  });
  connect(&A, &App::docChanged, this, [this]() { refreshTimeline(); refreshTitle(); });
  connect(&A, &App::selectionChanged, this, [this]() {
    viewer_->styleBodies();
    viewer_->refreshGizmo();
    if (!dialogOpen_) refreshPanel();
    refreshBrowser();
    refreshSketches();
    refreshBodyHandles();
  });
  connect(&A, &App::busyChanged, this, [this](bool b) { if (b) busyLabel_->setText("Working..."); });
  connect(&A, &App::loaded, this, [this]() {
    docName_->setText(App::I().doc.value("name").toString("Untitled"));
    double snap = App::I().doc.value("settings").toObject().value("snap").toDouble(1);
    int i = snapBox_->findData(snap);
    QSignalBlocker b(snapBox_);
    snapBox_->setCurrentIndex(i < 0 ? 3 : i);
  });

  connect(viewer_, &Viewer::bodyClicked, this, [this](const QString& id, bool add) { selectBody(id, add); });
  connect(viewer_, &Viewer::emptyClicked, this, [this](const QPoint& pos) {
    if (!tool_.isEmpty() || dialogOpen_) return;
    App& A = App::I();
    if (const QString sk = sketchAt(pos); !sk.isEmpty()) { A.sel.clear(); A.selFeature = sk; emit A.selectionChanged(); refreshTimeline(); return; }
    if (!A.sel.isEmpty() || !A.selFeature.isEmpty()) { A.sel.clear(); A.selFeature.clear(); emit A.selectionChanged(); refreshTimeline(); }
  });
  connect(viewer_, &Viewer::contextMenuAt, this, [this](const QString& id, const QPoint& p) { if (!id.isEmpty()) bodyMenu(p); });
  connect(viewer_, &Viewer::transformCommitted, this, [this](const QStringList& ids, const gp_Trsf& t) { commitTransform(ids, t); });
  connect(viewer_, &Viewer::hoverInfo, this, [this](const QString& t) { if (t.isEmpty()) hint({}); else hintLabel_->setText(t); });
  connect(&SettingsBus::I(), &SettingsBus::changed, this, [this]() { applySettings(); });

  QSettings q;
  restoreGeometry(q.value("geometry").toByteArray());
  applySettings();
  refreshPanel();
  refreshTimeline();
  refreshBrowser();
  updateCommandStates();
  hint({});
  viewer_->setFocus();
}

void MainWindow::boot() {
  App& A = App::I();
  bool restored = A.loadAutosave();
  if (!restored) A.rebuild();
  emit A.loaded();
  if (restored) {
    toast("Welcome back: your last design is restored.");
    QTimer::singleShot(700, this, [this]() { viewer_->fitAll(); });
  }
}

// ---------------- commands ----------------
QAction* MainWindow::addCommand(const QString& id, const QString& text, const QString& icon, const QString& tip, const QString& key,
                                std::function<void()> fn, bool checkable) {
  auto* a = new QAction(Theme::icon(icon), text, this);
  a->setObjectName(id);
  a->setProperty("iconName", icon);
  a->setProperty("defaultKey", key);
  a->setToolTip(tip);
  a->setCheckable(checkable);
  if (!key.isEmpty()) a->setShortcut(QKeySequence(key));
  a->setShortcutContext(Qt::WindowShortcut);
  connect(a, &QAction::triggered, this, [fn]() { fn(); });
  addAction(a);
  commands_.insert(id, a);
  commandList_ << a;
  return a;
}

void MainWindow::buildCommands() {
  for (const auto& k : KIND_ORDER) addCommand("shape." + k, KIND_NAMES.value(k), k, "Add a " + KIND_NAMES.value(k).toLower() + ": click to place it on the plate or on a part", "", [this, k]() { startPlace(k, false); });
  addCommand("hole.box", "Box hole", "hole", "Add a box-shaped hole", "", [this]() { startPlace("box", true); });
  addCommand("hole.round", "Round hole", "hole", "Add a round hole", "", [this]() { startPlace("cylinder", true); });
  addCommand("import", "Import STEP", "import", "Open a .step file as bodies", "Ctrl+I", [this]() { importStep(); });
  addCommand("sketch", "Sketch", "sketch", "Draw lines and curves on a plane or a flat face", "S", [this]() { startSketch(); });
  addCommand("extrude", "Extrude", "extrude", "Pull a drawn shape into a solid, or push it in to cut", "X", [this]() { extrudeTool(); });
  addCommand("revolve", "Revolve", "revolve", "Spin a drawn shape around a line", "", [this]() { revolveTool(); });
  addCommand("loft", "Loft", "loft", "Blend from one sketch to another", "", [this]() { loftTool(); });
  addCommand("sweep", "Sweep", "sweep", "Move a shape or a pipe along a drawn path", "", [this]() { sweepTool(); });
  addCommand("text", "Text", "text", "Raised, engraved or separate letters in any font", "T", [this]() { textTool(); });
  addCommand("hull", "Hull", "hull", "Wrap the selected shapes in one tight skin", "", [this]() { hullTool(); });
  addCommand("holes", "Screw holes", "holetool", "Drill holes sized for screws, heads and heat-set inserts", "", [this]() { holeTool(); });
  addCommand("thread", "Thread", "thread", "Turn a round shaft or hole into a real screw thread", "", [this]() { threadTool(); });
  addCommand("draft", "Draft", "draft", "Tilt faces, for molds and easier printing", "", [this]() { edgeFaceTool("draft"); });
  addCommand("align", "Align", "align", "Line parts up by their sides or middles", "L", [this]() { alignTool(); });
  addCommand("measure", "Measure", "measure", "Sizes, distances and angles", "M", [this]() { measureTool(); });
  addCommand("section", "Section", "section", "Cut the view open to look inside", "", [this]() { sectionTool(); });
  addCommand("print", "3D print", "print", "Check, lay flat, find overhangs, save 3MF or STL", "", [this]() { printTool(); });
  addCommand("stress", "Stress test", "stress", "Load a part and see where it is weak", "", [this]() { stressTool(); });
  addCommand("wind", "Wind tunnel", "wind", "Blow air at your design: drag, lift and pressure", "", [this]() { windTool(); });
  addCommand("file.3mf", "Export 3MF", "print", "Save a 3MF with colors for your slicer", "", [this]() { exportMesh(true); });
  addCommand("file.stl", "Export STL", "export", "Save an STL mesh", "", [this]() { exportMesh(false); });
  // sketch mode
  auto skTool = [this](const QString& t, const QString& name, const QString& icon, const QString& tip, const QString& key) {
    addCommand("sk." + t, name, icon, tip, key, [this, t]() { sketcher_->setTool(t); }, true);
  };
  skTool("select", "Select", "select", "Move points and curves, or type exact sizes", "V");
  skTool("line", "Line", "line", "Connected lines", "L");
  skTool("rect", "Rectangle", "rect", "From corner to corner", "R");
  skTool("crect", "Center rect", "crect", "Rectangle from its middle", "");
  skTool("circle", "Circle", "circle", "From the center", "C");
  skTool("arc", "Arc", "arc", "Start, end, then a point it passes through", "A");
  skTool("poly", "Polygon", "poly", "With as many sides as you like", "P");
  skTool("slot", "Slot", "slot", "Long hole with round ends", "O");
  addCommand("sk.cons", "Guide line", "cons", "Lines that help you draw but are not part of the shape", "G", [this]() { sketcher_->toggleConstruction(); }, true);
  addCommand("sk.look", "Look straight", "ortho", "Face the sketch again", "", [this]() { sketcher_->lookStraight(); });
  addCommand("sk.extrude", "Extrude", "extrude", "Finish and pull the shape into a solid", "X", [this]() { finishSketch("extrude"); });
  addCommand("sk.revolve", "Revolve", "revolve", "Finish and spin the shape", "", [this]() { finishSketch("revolve"); });
  addCommand("sk.finish", "Finish", "finish", "Keep the sketch and go back", "", [this]() { finishSketch(); });
  addCommand("sk.cancel", "Cancel", "cancel", "Leave without keeping the changes", "", [this]() { cancelSketch(); });
  addCommand("move", "Move", "move", "Move with arrows", "W", [this]() { cancelTool(); viewer_->setGizmo(viewer_->gizmoMode() == "translate" ? "" : "translate"); renderRibbon(); refreshBodyHandles(); }, true);
  addCommand("rotate", "Rotate", "rotate", "Rotate with rings", "E", [this]() { cancelTool(); viewer_->setGizmo(viewer_->gizmoMode() == "rotate" ? "" : "rotate"); renderRibbon(); refreshBodyHandles(); }, true);
  addCommand("drop", "Drop", "import", "Drop the selection onto the build plate", "D", [this]() { dropToPlate(); });
  addCommand("duplicate", "Duplicate", "duplicate", "Copy in place", "Ctrl+D", [this]() { duplicateSelection(); });
  addCommand("group", "Group", "group", "Merge shapes; holes cut", "Ctrl+G", [this]() { groupSelection(); });
  addCommand("combine", "Combine", "combine", "Join, cut or intersect bodies", "", [this]() { combineTool(); });
  addCommand("solidhole", "Solid/Hole", "hole", "Switch between solid and hole", "H", [this]() { toggleHole(); });
  addCommand("mirror", "Mirror", "mirror", "Mirror across a plane", "", [this]() { mirrorTool(); });
  addCommand("pattern", "Pattern", "pattern", "Repeat in rows or a circle", "", [this]() { patternTool(); });
  addCommand("fillet", "Fillet", "fillet", "Round edges: click them, then set the size", "", [this]() { edgeFaceTool("fillet"); });
  addCommand("chamfer", "Chamfer", "chamfer", "Bevel edges: click them, then set the size", "", [this]() { edgeFaceTool("chamfer"); });
  addCommand("shell", "Shell", "shell", "Hollow out a part: click the faces to leave open", "", [this]() { edgeFaceTool("shell"); });
  addCommand("scale", "Scale", "scale", "Resize evenly", "", [this]() { scaleTool(); });
  addCommand("delete", "Delete", "delete", "Delete the selection", "Del", [this]() { if (sketcher_->active()) sketcher_->deleteSelected(); else deleteSelection(); });
  addCommand("fit", "Fit all", "fit", "Zoom to fit", "F", [this]() { viewer_->fitAll(selIds()); });
  addCommand("home", "Home view", "home", "Back to the start view", "Home", [this]() { viewer_->homeView(); });
  addCommand("ortho", "Flat view", "ortho", "Switch perspective / orthographic", "", [this]() {
    Settings::get().perspective = !Settings::get().perspective;
    Settings::get().save();
    viewer_->setProjection(Settings::get().perspective);
    renderRibbon();
  }, true);
  addCommand("params", "Parameters", "params", "Named values you can use in any size box", "", [this]() { cancelTool(); setPanel(paramsPanel()); });
  addCommand("file.new", "New design", "new", "Start a new design", "Ctrl+N", [this]() { newDesign(); });
  addCommand("file.open", "Open", "open", "Open a project", "Ctrl+O", [this]() { openProject(); });
  addCommand("file.save", "Save", "save", "Save the project", "Ctrl+S", [this]() { saveProject(); });
  addCommand("file.saveas", "Save as", "save", "Save the project under a new name", "Ctrl+Shift+S", [this]() { savePath_.clear(); saveProject(); });
  addCommand("file.step", "Export STEP", "export", "Export real STEP (selected bodies, or all)", "Ctrl+E", [this]() { exportStep(); });
  addCommand("undo", "Undo", "undo", "Undo", "Ctrl+Z", [this]() { if (sketcher_->active()) { sketcher_->undo(); return; } cancelTool(); App::I().undo(); });
  addCommand("redo", "Redo", "redo", "Redo", "Ctrl+Y", [this]() { if (sketcher_->active()) { sketcher_->redo(); return; } cancelTool(); App::I().redo(); });
  addCommand("settings", "Settings", "settings", "Units, grid, mouse, keys, look and defaults", "Ctrl+,", [this]() { openSettings(); });
  addCommand("search", "Find a command", "search", "Search every tool by name", "Ctrl+K", [this]() { search_->setFocus(); search_->selectAll(); });
  addCommand("selectall", "Select all", "select", "Select every body", "Ctrl+A", [this]() {
    App& A = App::I();
    A.sel.clear();
    for (const auto& b : A.bodies) if (!A.isHidden(b.id)) A.sel.insert(b.id);
    emit A.selectionChanged();
  });
  // a second key for redo on every system
  auto* redo2 = new QAction(this);
  redo2->setShortcut(QKeySequence("Ctrl+Shift+Z"));
  connect(redo2, &QAction::triggered, this, [this]() { command("redo")->trigger(); });
  addAction(redo2);
  applyShortcuts();
}

void MainWindow::applyShortcuts() {
  const auto& over = Settings::get().shortcuts;
  for (QAction* a : commandList_) {
    QString id = a->objectName();
    a->setShortcut(QKeySequence(over.contains(id) ? over.value(id) : a->property("defaultKey").toString()));
    QString key = a->shortcut().toString(QKeySequence::NativeText);
    QString tip = a->toolTip().section(" (", 0, 0);
    a->setToolTip(key.isEmpty() ? tip : tip + " (" + key + ")");
  }
}

void MainWindow::applySettings() {
  Theme::apply();
  for (QAction* a : commandList_) a->setIcon(Theme::icon(a->property("iconName").toString()));
  applyShortcuts();
  viewer_->applySettings();
  App::I().setAutosaveInterval(Settings::get().autosaveSeconds);
  unitsLabel_->setText(Settings::get().units == "in" ? "Inches" : "Millimeters");
  renderRibbon();
  refreshBrowser();
  if (!dialogOpen_) refreshPanel();
}

// ---------------- file bar ----------------
QWidget* MainWindow::buildFileBar() {
  auto* bar = new QWidget;
  bar->setObjectName("filebar");
  auto* l = new QHBoxLayout(bar);
  l->setContentsMargins(8, 4, 8, 4);
  l->setSpacing(2);
  auto* logo = new QLabel;
  logo->setPixmap(QIcon(":/forge.png").pixmap(22, 22));
  l->addWidget(logo);
  auto btn = [&](const QString& id, bool text) {
    auto* b = new QToolButton;
    b->setDefaultAction(commands_.value(id));
    b->setToolButtonStyle(text ? Qt::ToolButtonTextBesideIcon : Qt::ToolButtonIconOnly);
    b->setAutoRaise(true);
    l->addWidget(b);
  };
  btn("file.new", false); btn("file.open", false); btn("file.save", true); btn("file.step", true); btn("undo", false); btn("redo", false);
  l->addSpacing(12);
  docName_ = new QLineEdit("Untitled");
  docName_->setObjectName("docname");
  connect(docName_, &QLineEdit::editingFinished, this, [this]() {
    App& A = App::I();
    QString n = docName_->text().trimmed();
    if (n.isEmpty()) n = "Untitled";
    if (n == A.doc.value("name").toString()) return;
    A.pushUndo();
    A.doc["name"] = n;
    A.changed();
  });
  l->addWidget(docName_);
  l->addStretch(1);
  search_ = new QLineEdit;
  search_->setObjectName("search");
  search_->setPlaceholderText("Find a command (" + QKeySequence("Ctrl+K").toString(QKeySequence::NativeText) + ")");
  search_->addAction(Theme::icon("search", 16), QLineEdit::LeadingPosition);
  QStringList names;
  for (QAction* a : commandList_) if (!names.contains(a->text())) names << a->text();
  auto* comp = new QCompleter(names, search_);
  comp->setCaseSensitivity(Qt::CaseInsensitive);
  comp->setFilterMode(Qt::MatchContains);
  search_->setCompleter(comp);
  connect(comp, QOverload<const QString&>::of(&QCompleter::activated), this, [this](const QString& t) { runSearch(t); });
  connect(search_, &QLineEdit::returnPressed, this, [this]() { runSearch(search_->text()); });
  l->addWidget(search_);
  btn("settings", false);
  return bar;
}

void MainWindow::runSearch(const QString& text) {
  QString t = text.trimmed().toLower();
  if (t.isEmpty()) return;
  QAction* best = nullptr;
  for (QAction* a : commandList_) {
    QString n = a->text().toLower();
    if (n == t && a->isEnabled()) { best = a; break; }
    if (n.contains(t) && (!best || (!best->isEnabled() && a->isEnabled()))) best = a;
  }
  QTimer::singleShot(0, this, [this, best]() {
    search_->clear();
    viewer_->setFocus();
    if (!best) toast("No command matches that.", true);
    else if (!best->isEnabled()) toast(best->objectName().startsWith("sk.") ? "That tool works inside a sketch. Press Sketch first." : "Finish the sketch first.", true);
    else best->trigger();
  });
}

// ---------------- ribbon ----------------
QWidget* MainWindow::buildRibbon() {
  auto* w = new QWidget;
  auto* v = new QVBoxLayout(w);
  v->setContentsMargins(0, 0, 0, 0);
  v->setSpacing(0);
  tabs_ = new QTabBar;
  tabs_->setObjectName("tabs");
  tabs_->setDrawBase(false);
  tabs_->setExpanding(false);
  for (const char* t : {"Create", "Modify", "Inspect", "Simulate"}) tabs_->addTab(t);
  connect(tabs_, &QTabBar::currentChanged, this, [this](int i) { tab_ = tabs_->tabText(i); renderRibbon(); });
  auto* tabRow = new QWidget;
  tabRow->setObjectName("tabs");
  auto* tl = new QHBoxLayout(tabRow);
  tl->setContentsMargins(8, 0, 8, 0);
  tl->addWidget(tabs_);
  tl->addStretch(1);
  v->addWidget(tabRow);
  ribbon_ = new QWidget;
  ribbon_->setObjectName("ribbon");
  ribbonLay_ = new QHBoxLayout(ribbon_);
  ribbonLay_->setContentsMargins(8, 4, 8, 2);
  ribbonLay_->setSpacing(6);
  v->addWidget(ribbon_);
  return w;
}

void MainWindow::renderRibbon() {
  if (!ribbonLay_) return;
  while (QLayoutItem* it = ribbonLay_->takeAt(0)) { if (it->widget()) it->widget()->deleteLater(); delete it; }
  QList<QPair<QString, QStringList>> groups;
  if (tab_ == "Sketch") {
    groups = {{"Draw", {"sk.line", "sk.rect", "sk.crect", "sk.circle", "sk.arc", "sk.poly", "sk.slot"}}, {"Change", {"sk.select", "sk.cons", "delete"}},
              {"View", {"sk.look", "fit"}}, {"Make", {"sk.extrude", "sk.revolve"}}, {"Done", {"sk.finish", "sk.cancel"}}};
  } else if (tab_ == "Create") {
    QStringList shapes;
    for (const auto& k : KIND_ORDER) shapes << "shape." + k;
    groups = {{"Shapes", shapes}, {"Holes", {"hole.box", "hole.round"}}, {"Draw", {"sketch", "extrude", "revolve", "loft", "sweep"}}, {"More", {"text", "hull", "import"}}};
  } else if (tab_ == "Modify") {
    groups = {{"Arrange", {"move", "rotate", "align", "drop", "duplicate"}}, {"Combine", {"group", "combine", "solidhole"}},
              {"Copy", {"mirror", "pattern"}}, {"Shape", {"fillet", "chamfer", "shell", "draft", "scale"}}, {"Screws", {"holes", "thread"}}, {"Remove", {"delete"}}};
  } else if (tab_ == "Inspect") {
    groups = {{"Look", {"measure", "section"}}, {"View", {"fit", "home", "ortho"}}, {"Design", {"params"}}};
  } else {
    groups = {{"Test", {"stress", "wind"}}, {"3D print", {"print", "file.3mf", "file.stl"}}};
  }
  if (sketcher_ && sketcher_->active()) {
    for (const char* t : {"select", "line", "rect", "crect", "circle", "arc", "poly", "slot"}) commands_["sk." + QString(t)]->setChecked(sketcher_->tool() == t);
    commands_["sk.cons"]->setChecked(sketcher_->construction());
  }
  commands_["move"]->setChecked(viewer_ && viewer_->gizmoMode() == "translate");
  commands_["rotate"]->setChecked(viewer_ && viewer_->gizmoMode() == "rotate");
  commands_["ortho"]->setChecked(!Settings::get().perspective);
  bool firstGroup = true;
  for (const auto& g : groups) {
    if (!firstGroup) {
      auto* sep = new QFrame;
      sep->setObjectName("grpsep");
      sep->setFixedWidth(1);
      ribbonLay_->addWidget(sep);
    }
    firstGroup = false;
    auto* box = new QWidget;
    auto* bv = new QVBoxLayout(box);
    bv->setContentsMargins(0, 0, 0, 0);
    bv->setSpacing(0);
    auto* row = new QHBoxLayout;
    row->setSpacing(1);
    for (const auto& id : g.second) {
      auto* b = new QToolButton;
      b->setDefaultAction(commands_.value(id));
      b->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
      b->setIconSize(QSize(24, 24));
      b->setAutoRaise(true);
      if (id.startsWith("shape.") || id.startsWith("hole.")) { b->installEventFilter(this); b->setProperty("dragShape", id); }
      row->addWidget(b);
    }
    bv->addLayout(row);
    auto* lab = new QLabel(g.first);
    lab->setObjectName("grplabel");
    lab->setAlignment(Qt::AlignCenter);
    bv->addWidget(lab);
    ribbonLay_->addWidget(box);
  }
  ribbonLay_->addStretch(1);
}

// ---------------- browser ----------------
QWidget* MainWindow::buildBrowser() {
  auto* w = new QWidget;
  w->setObjectName("side");
  auto* v = new QVBoxLayout(w);
  v->setContentsMargins(6, 6, 0, 6);
  tree_ = new QTreeWidget;
  tree_->setColumnCount(2);
  tree_->setHeaderHidden(true);
  tree_->header()->setStretchLastSection(false);
  tree_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
  tree_->header()->setSectionResizeMode(1, QHeaderView::Fixed);
  tree_->header()->resizeSection(1, 28);
  tree_->setSelectionMode(QAbstractItemView::NoSelection);
  tree_->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(tree_, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* it, int col) {
    QString id = it->data(0, Qt::UserRole).toString();
    QString kind = it->data(0, Qt::UserRole + 1).toString();
    if (kind == "body") {
      if (col == 1) { App::I().setLook(id, QJsonObject{{"hidden", App::I().isHidden(id) ? QJsonValue::Null : QJsonValue(true)}}); return; }
      selectBody(id, QApplication::keyboardModifiers() & (Qt::ShiftModifier | Qt::ControlModifier));
    } else if (kind == "params") { cancelTool(); setPanel(paramsPanel()); }
    else if (kind == "sketch") { if (!tool_.isEmpty() || dialogOpen_) return; App& A = App::I(); A.sel.clear(); A.selFeature = id; emit A.selectionChanged(); refreshTimeline(); }
  });
  connect(tree_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* it, int) {
    const QString kind = it->data(0, Qt::UserRole + 1).toString(), id = it->data(0, Qt::UserRole).toString();
    if (kind == "body") viewer_->fitAll({id});
    else if (kind == "sketch") QTimer::singleShot(0, this, [this, id]() { editFeature(id); });
  });
  connect(tree_, &QTreeWidget::customContextMenuRequested, this, [this](const QPoint& p) {
    QTreeWidgetItem* it = tree_->itemAt(p);
    if (!it || it->data(0, Qt::UserRole + 1).toString() != "body") return;
    QString id = it->data(0, Qt::UserRole).toString();
    if (!App::I().sel.contains(id)) selectBody(id, false);
    bodyMenu(tree_->viewport()->mapToGlobal(p));
  });
  v->addWidget(tree_);
  return w;
}

void MainWindow::refreshBrowser() {
  if (!tree_) return;
  App& A = App::I();
  tree_->clear();
  auto* bodies = new QTreeWidgetItem(tree_, {QString("Bodies (%1)").arg(A.bodies.size())});
  bodies->setFlags(Qt::ItemIsEnabled);
  QFont bf = bodies->font(0);
  bf.setBold(true);
  bodies->setFont(0, bf);
  for (const auto& b : A.bodies) {
    auto* it = new QTreeWidgetItem(bodies, {A.bodyName(b.id)});
    it->setData(0, Qt::UserRole, b.id);
    it->setData(0, Qt::UserRole + 1, "body");
    it->setIcon(0, QIcon(swatch(b.hole ? QColor("#a6b0bb") : QColor(A.bodyColor(b.id)))));
    it->setIcon(1, Theme::icon(A.isHidden(b.id) ? "eyeoff" : "eye", 16));
    it->setToolTip(1, A.isHidden(b.id) ? "Show" : "Hide");
    if (A.sel.contains(b.id)) { it->setBackground(0, Theme::accent()); it->setForeground(0, Qt::white); }
    if (b.hole) it->setText(0, it->text(0) + "  (hole)");
  }
  bodies->setExpanded(true);
  const auto sketches = sketchList();
  if (!sketches.isEmpty()) {
    auto* sk = new QTreeWidgetItem(tree_, {QString("Sketches (%1)").arg(sketches.size())});
    sk->setFlags(Qt::ItemIsEnabled);
    sk->setFont(0, bf);
    for (const auto& q : sketches) {
      auto* it = new QTreeWidgetItem(sk, {A.featureName(A.featureById(q.id))});
      it->setData(0, Qt::UserRole, q.id);
      it->setData(0, Qt::UserRole + 1, "sketch");
      it->setIcon(0, Theme::icon("sketch", 16));
      it->setToolTip(0, "Double-click to edit");
      if (A.selFeature == q.id) { it->setBackground(0, Theme::accent()); it->setForeground(0, Qt::white); }
    }
    sk->setExpanded(true);
  }
  auto* params = new QTreeWidgetItem(tree_, {QString("Parameters (%1)").arg(A.doc.value("params").toArray().size())});
  params->setIcon(0, Theme::icon("params", 16));
  params->setData(0, Qt::UserRole + 1, "params");
  params->setFont(0, bf);
}

// ---------------- timeline ----------------
QWidget* MainWindow::buildTimeline() {
  auto* area = new QScrollArea;
  area->setObjectName("timeline");
  area->setWidgetResizable(true);
  area->setFixedHeight(54);
  area->setFrameShape(QFrame::NoFrame);
  area->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
  area->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  timeline_ = new QWidget;
  timeline_->setObjectName("timeline");
  timelineLay_ = new QHBoxLayout(timeline_);
  timelineLay_->setContentsMargins(8, 6, 8, 6);
  timelineLay_->setSpacing(4);
  area->setWidget(timeline_);
  return area;
}

void MainWindow::refreshTimeline() {
  if (!timelineLay_) return;
  while (QLayoutItem* it = timelineLay_->takeAt(0)) { if (it->widget()) it->widget()->deleteLater(); delete it; }
  App& A = App::I();
  QJsonArray feats = A.features();
  int cur = A.cursorIndex();
  auto* lab = new QLabel("History");
  lab->setObjectName("hint");
  timelineLay_->addWidget(lab);
  if (feats.isEmpty()) {
    auto* e = new QLabel("Every step you make shows up here. Double-click a step to edit it.");
    e->setObjectName("hint");
    timelineLay_->addWidget(e);
  }
  static const QMap<QString, QString> ICON = {{"prim", "box"}, {"group", "group"}, {"move", "move"}, {"copy", "duplicate"}, {"scale", "scale"},
                                              {"del", "delete"}, {"mirror", "mirror"}, {"pattern", "pattern"}, {"combine", "combine"},
                                              {"import", "imported"}, {"fillet", "fillet"}, {"chamfer", "chamfer"}, {"shell", "shell"},
                                              {"sketch", "sketch"}, {"extrude", "extrude"}, {"revolve", "revolve"}, {"hull", "hull"}, {"draft", "draft"},
                                              {"text", "text"}, {"loft", "loft"}, {"sweep", "sweep"}, {"hole", "holetool"}, {"thread", "thread"}};
  for (int i = 0; i < feats.size(); i++) {
    QJsonObject f = feats[i].toObject();
    QString id = f.value("id").toString();
    auto* b = new QToolButton;
    QString type = f.value("type").toString();
    QString ic = type == "prim" ? (f.value("hole").toBool() ? "hole" : f.value("kind").toString()) : ICON.value(type, "box");
    b->setIcon(Theme::icon(ic, 18));
    b->setText(A.featureName(f));
    b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    b->setCheckable(true);
    b->setChecked(A.selFeature == id);
    FeatStatus st = A.status.value(id, FeatStatus{id, true, {}});
    b->setProperty("bad", !st.ok);
    b->setProperty("after", i >= cur);
    QString tip = A.featureName(f) + (f.value("suppressed").toBool() ? " (turned off)" : "");
    if (!st.ok) tip += "\n" + st.err;
    if (i >= cur) tip += "\n(after the rollback marker; not built)";
    b->setToolTip(tip + "\nDouble-click to edit, right-click for more");
    if (f.value("suppressed").toBool()) { QFont fo = b->font(); fo.setStrikeOut(true); b->setFont(fo); }
    b->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(b, &QToolButton::clicked, this, [this, id]() {
      App& A = App::I();
      // the row is rebuilt on every click, so the double-click has to be remembered here
      const qint64 now = QDateTime::currentMSecsSinceEpoch();
      const bool twice = lastChip_ == id && now - lastChipMs_ < QApplication::doubleClickInterval();
      lastChip_ = id;
      lastChipMs_ = twice ? 0 : now;
      if (twice) { A.selFeature = id; QTimer::singleShot(0, this, [this, id]() { editFeature(id); }); return; }
      A.selFeature = A.selFeature == id ? QString() : id;
      QJsonObject f = A.featureById(id);
      if (!tool_.isEmpty() || dialogOpen_) { A.selFeature.clear(); return; }
      if (f.value("type").toString() == "prim" && A.body(id)) { A.sel = {id}; emit A.selectionChanged(); }
      else if (f.value("type").toString() == "sketch") { A.sel.clear(); emit A.selectionChanged(); }
      refreshTimeline();
    });
    connect(b, &QToolButton::customContextMenuRequested, this, [this, id, b](const QPoint& p) { timelineMenu(id, b->mapToGlobal(p)); });
    b->setProperty("featureId", id);
    b->setObjectName("chip");
    timelineLay_->addWidget(b);
    if (i == cur - 1 && cur < feats.size()) {
      auto* mark = new QLabel("|  rolled back here");
      mark->setStyleSheet(QString("color:%1; font-weight:600;").arg(Theme::accent().name()));
      timelineLay_->addWidget(mark);
    }
  }
  timelineLay_->addStretch(1);
  // keep the newest step in sight
  if (feats.size() > lastSteps_)
    if (auto* area = qobject_cast<QScrollArea*>(timeline_->parentWidget()->parentWidget())) QTimer::singleShot(30, area, [area]() { area->horizontalScrollBar()->setValue(area->horizontalScrollBar()->maximum()); });
  lastSteps_ = feats.size();
}

void MainWindow::timelineMenu(const QString& id, const QPoint& pos) {
  App& A = App::I();
  QJsonObject f = A.featureById(id);
  QMenu m(this);
  m.addAction("Edit", this, [this, id]() { editFeature(id); });
  m.addAction("Rename", this, [this, id]() {
    App& A = App::I();
    bool ok = false;
    QString t = QInputDialog::getText(this, "Rename step", "Name", QLineEdit::Normal, A.featureName(A.featureById(id)), &ok);
    if (ok) A.updateFeature(id, QJsonObject{{"label", t.trimmed()}});
  });
  m.addAction(f.value("suppressed").toBool() ? "Turn on" : "Turn off", this, [id]() {
    App& A = App::I();
    A.updateFeature(id, QJsonObject{{"suppressed", !A.featureById(id).value("suppressed").toBool()}});
  });
  m.addAction("Roll back to here", this, [id]() {
    App& A = App::I();
    A.pushUndo();
    QJsonArray fs = A.features();
    A.doc["cursor"] = fs.last().toObject().value("id").toString() == id ? QJsonValue::Null : QJsonValue(id);
    A.changed();
  });
  if (!A.doc.value("cursor").isNull())
    m.addAction("Roll forward to the end", this, []() { App& A = App::I(); A.pushUndo(); A.doc["cursor"] = QJsonValue::Null; A.changed(); });
  m.addSeparator();
  m.addAction("Delete step", this, [id]() { App::I().deleteFeature(id); });
  m.exec(pos);
}

void MainWindow::refreshTitle() {
  QString n = App::I().doc.value("name").toString("Untitled");
  setWindowTitle(n + " - Forge CAD");
  if (!docName_->hasFocus()) docName_->setText(n);
}

void MainWindow::hint(const QString& text) {
  if (!text.isEmpty()) { hintLabel_->setText(text); return; }
  if (!tool_.isEmpty()) return;
  hintLabel_->setText(App::I().sel.isEmpty() ? "Drag a shape from the ribbon onto the plate, or press Sketch to draw your own. Middle-drag pans, scroll zooms."
                                             : "Drag the part to move it, its white squares to resize, the ring to turn. Del deletes, " + QKeySequence("Ctrl+D").toString(QKeySequence::NativeText) + " copies.");
}

void MainWindow::toast(const QString& msg, bool bad) {
  toast_->setText(msg);
  toast_->setProperty("bad", bad);
  toast_->style()->unpolish(toast_);
  toast_->style()->polish(toast_);
  toast_->setMinimumWidth(std::min(520, toast_->fontMetrics().horizontalAdvance(msg.section('\n', 0, 0)) + 40));
  toast_->adjustSize();
  toast_->move((viewer_->width() - toast_->width()) / 2, viewer_->height() - toast_->height() - 18);
  toast_->show();
  toast_->raise();
  toastTimer_->start(bad ? 6000 : 3200);
}

void MainWindow::resizeEvent(QResizeEvent* e) {
  QMainWindow::resizeEvent(e);
  if (toast_ && toast_->isVisible()) toast_->move((viewer_->width() - toast_->width()) / 2, viewer_->height() - toast_->height() - 18);
}

// ---------------- panels ----------------
void MainWindow::setPanel(QWidget* w) {
  QWidget* old = panelArea_->takeWidget();
  if (old) old->deleteLater();
  panelArea_->setWidget(w);
}


QWidget* MainWindow::emptyPanel() {
  QVBoxLayout* v;
  QWidget* w = panelShell("box", "Start building", v);
  v->addWidget(hintText("Drag a shape onto the plate, or click it and then click where it should go. "
                        "Turn shapes into holes and group them to cut. Press Sketch to draw your own shape."));
  auto* grid = new QWidget;
  auto* g = new QHBoxLayout(grid);
  g->setContentsMargins(0, 0, 0, 0);
  int n = 0;
  QVBoxLayout* col = nullptr;
  for (const auto& k : KIND_ORDER) {
    if (n % 5 == 0) { col = new QVBoxLayout; g->addLayout(col); }
    auto* b = new QToolButton;
    b->setDefaultAction(commands_.value("shape." + k));
    b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    col->addWidget(b);
    n++;
  }
  v->addWidget(grid);
  App& A = App::I();
  if (!A.bodies.isEmpty()) {
    double vol = 0;
    for (const auto& b : A.bodies) if (!b.hole) vol += b.props.volume;
    v->addWidget(hintText(QString("%1 bod" + QString(A.bodies.size() == 1 ? "y" : "ies") + ". Total volume %2 cm³.").arg(A.bodies.size()).arg(fmtNum(vol / 1000, 2))));
  }
  v->addStretch(1);
  return w;
}

void MainWindow::refreshPanel() {
  if (dialogOpen_ || !tool_.isEmpty()) return;
  int focused = -1;
  const QString skId = selIds().isEmpty() && App::I().featureById(App::I().selFeature).value("type").toString() == "sketch" ? App::I().selFeature : QString();
  const QString key = selIds().join(',') + skId;
  if (QWidget* w = panelArea_->widget(); w && panelKey_ == key) focused = w->findChildren<QLineEdit*>().indexOf(qobject_cast<QLineEdit*>(QApplication::focusWidget()));
  panelKey_ = key;
  setPanel(!skId.isEmpty() ? sketchPanel(skId) : App::I().sel.isEmpty() ? emptyPanel() : selectionPanel());
  if (focused >= 0) {
    auto edits = panelArea_->widget()->findChildren<QLineEdit*>();
    if (focused < edits.size()) { edits[focused]->setFocus(); edits[focused]->selectAll(); }
  }
  hint({});
}

QWidget* MainWindow::selectionPanel() {
  App& A = App::I();
  const Settings& S = Settings::get();
  QStringList ids = selIds();
  if (ids.isEmpty()) return emptyPanel();
  QVBoxLayout* v;
  QWidget* w;
  if (ids.size() == 1) {
    const QString id = ids[0];
    const BodyOut* b = A.body(id);
    w = panelShell(b && b->hole ? "hole" : "solid", A.bodyName(id), v);
    auto* name = new QLineEdit(A.bodyName(id));
    connect(name, &QLineEdit::editingFinished, this, [name, id]() {
      App& A = App::I();
      if (name->text().trimmed() != A.bodyName(id)) A.setLook(id, QJsonObject{{"name", name->text().trimmed()}});
    });
    auto* f0 = new QFormLayout;
    f0->addRow("Name", name);
    v->addLayout(f0);
  } else {
    w = panelShell("group", QString("%1 bodies selected").arg(ids.size()), v);
  }
  // solid / hole
  {
    auto* row = new QHBoxLayout;
    bool allHole = true;
    for (const auto& id : ids) allHole = allHole && A.isHole(id);
    auto* solid = new QPushButton("Solid");
    auto* hole = new QPushButton("Hole");
    solid->setProperty("primary", !allHole);
    hole->setProperty("primary", allHole);
    connect(solid, &QPushButton::clicked, this, [this]() { App& A = App::I(); bool any = false; for (const auto& id : selIds()) any |= A.isHole(id); if (any) toggleHole(); });
    connect(hole, &QPushButton::clicked, this, [this]() { App& A = App::I(); bool any = false; for (const auto& id : selIds()) any |= !A.isHole(id); if (any) toggleHole(); });
    row->addWidget(solid);
    row->addWidget(hole);
    v->addLayout(row);
  }
  // colors
  {
    auto* grid = new QWidget;
    auto* gl = new QGridLayout(grid);
    gl->setContentsMargins(0, 0, 0, 0);
    gl->setSpacing(3);
    for (int i = 0; i < PALETTE.size(); i++) {
      auto* c = new QToolButton;
      c->setIcon(QIcon(swatch(QColor(PALETTE[i]), 16)));
      c->setAutoRaise(true);
      c->setToolTip(PALETTE[i]);
      QString col = PALETTE[i];
      connect(c, &QToolButton::clicked, this, [col]() {
        App& A = App::I();
        A.pushUndo();
        QJsonObject l = A.look();
        for (const auto& id : selIds()) { QJsonObject o = l.value(id).toObject(); o["color"] = col; l[id] = o; }
        A.doc["look"] = l;
        A.changed();
      });
      gl->addWidget(c, i / 7, i % 7);
    }
    auto* more = new QToolButton;
    more->setText("...");
    more->setToolTip("Any color");
    connect(more, &QToolButton::clicked, this, [this]() {
      QColor c = QColorDialog::getColor(QColor(App::I().bodyColor(selIds().value(0))), this, "Body color");
      if (!c.isValid()) return;
      App& A = App::I();
      A.pushUndo();
      QJsonObject l = A.look();
      for (const auto& id : selIds()) { QJsonObject o = l.value(id).toObject(); o["color"] = c.name(); l[id] = o; }
      A.doc["look"] = l;
      A.changed();
    });
    gl->addWidget(more, 1, 6);
    gl->setColumnStretch(7, 1);
    v->addWidget(grid);
  }
  // exact shape: sizes, position and rotation
  if (ids.size() == 1) {
    const QString id = ids[0];
    QJsonObject f = A.featureById(id);
    // sizes stay editable when later steps use the shape (they rebuild on top of it); its place is
    // then changed by moving the part
    const bool editable = f.value("type").toString() == "prim" && A.featureIndex(id) < A.cursorIndex();
    const bool placeable = editable && !A.isReferenced(id, id);
    if (editable) {
      static const QList<QPair<QString, QString>> LABELS = {{"w", "Width"}, {"d", "Depth"}, {"h", "Height"}, {"r", "Round corners"}, {"dia", "Diameter"},
                                                           {"dia1", "Bottom diameter"}, {"dia2", "Top diameter"}, {"tube", "Tube"}, {"od", "Outer diameter"},
                                                           {"id", "Inner diameter"}, {"n", "Sides"}};
      auto* form = new QFormLayout;
      QJsonObject dims = f.value("dims").toObject();
      for (const auto& [key, label] : LABELS) {
        if (!dims.contains(key)) continue;
        bool isLen = key != "n";
        QString k = key;
        auto* e = numEdit(dims.value(key), isLen, [id, k](QJsonValue val) {
          App& A = App::I();
          QJsonObject f = A.featureById(id);
          QJsonObject d = f.value("dims").toObject();
          QJsonValue old = d.value(k);
          d[k] = val;
          QJsonObject patch{{"dims", d}};
          // keep the base on the plate when the height changes and the part is not tipped over
          QJsonArray rot = f.value("rot").toArray(), pos = f.value("pos").toArray();
          bool upright = std::fabs(rot.at(0).toDouble()) < 1e-9 && std::fabs(rot.at(1).toDouble()) < 1e-9;
          if (upright && val.isDouble() && old.isDouble() && pos.size() == 3) {
            QString kind = f.value("kind").toString();
            double dz = 0;
            if (k == "h") dz = (val.toDouble() - old.toDouble()) / 2;
            else if (k == "dia" && (kind == "sphere")) dz = (val.toDouble() - old.toDouble()) / 2;
            else if (k == "dia" && kind == "hemisphere") dz = (val.toDouble() - old.toDouble()) / 4;
            else if (k == "tube" && kind == "torus") dz = (val.toDouble() - old.toDouble()) / 2;
            if (dz != 0) { pos[2] = r4(pos[2].toDouble() + dz); patch["pos"] = pos; }
          }
          A.updateFeature(id, patch);
        }, key == "r" || key == "dia2" ? 0 : 1e-6);
        form->addRow(label, withUnit(e, isLen ? S.lenUnit() : ""));
      }
      auto trio = [&](const QString& key, bool isLen) {
        auto* row = new QWidget;
        auto* rl = new QHBoxLayout(row);
        rl->setContentsMargins(0, 0, 0, 0);
        rl->setSpacing(4);
        QJsonArray a = f.value(key).toArray();
        for (int i = 0; i < 3; i++) {
          auto* e = numEdit(a.at(i), isLen, [id, key, i](QJsonValue val) {
            App& A = App::I();
            QJsonArray a = A.featureById(id).value(key).toArray();
            while (a.size() < 3) a.append(0);
            a[i] = val;
            A.updateFeature(id, QJsonObject{{key, a}});
          });
          e->setToolTip(QString("XYZ").mid(i, 1));
          rl->addWidget(e);
        }
        return withUnit(row, isLen ? S.lenUnit() : "deg");
      };
      if (placeable) {
        form->addRow("Position", trio("pos", true));
        form->addRow("Rotation", trio("rot", false));
      }
      v->addLayout(form);
    }
  }
  // info
  Bnd_Box box = boxOf(ids);
  if (!box.IsVoid()) {
    double x0, y0, z0, x1, y1, z1;
    box.Get(x0, y0, z0, x1, y1, z1);
    double vol = 0, area = 0;
    for (const auto& id : ids) if (const BodyOut* b = A.body(id)) { if (!b->hole) vol += b->props.volume; area += b->props.area; }
    auto* info = new QFormLayout;
    info->addRow("Size", new QLabel(QString("%1 x %2 x %3").arg(fmtNum(S.toDisplay(x1 - x0), 2), fmtNum(S.toDisplay(y1 - y0), 2), S.len(z1 - z0))));
    info->addRow("Volume", new QLabel(QString("%1 cm³").arg(fmtNum(vol / 1000, 3))));
    info->addRow("Surface", new QLabel(QString("%1 cm²").arg(fmtNum(area / 100, 2))));
    v->addLayout(info);
  }
  // actions
  {
    auto* row = new QHBoxLayout;
    auto add = [&](const QString& cmd) {
      auto* b = new QToolButton;
      b->setDefaultAction(commands_.value(cmd));
      b->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
      row->addWidget(b);
    };
    add("duplicate");
    if (ids.size() > 1) add("group");
    add("mirror");
    add("pattern");
    add("delete");
    row->addStretch(1);
    v->addLayout(row);
  }
  v->addStretch(1);
  return w;
}

QWidget* MainWindow::paramsPanel() {
  QVBoxLayout* v;
  QWidget* w = panelShell("params", "Parameters", v);
  v->addWidget(hintText("Give a value a name, like wall = 2.4. Then type wall (or wall * 2) into any size box. "
                        "Change it here and every step that uses it updates."));
  App& A = App::I();
  QJsonArray list = A.doc.value("params").toArray();
  auto* form = new QFormLayout;
  for (int i = 0; i < list.size(); i++) {
    QJsonObject p = list[i].toObject();
    auto* row = new QWidget;
    auto* rl = new QHBoxLayout(row);
    rl->setContentsMargins(0, 0, 0, 0);
    auto* name = new QLineEdit(p.value("name").toString());
    name->setMaximumWidth(110);
    auto* expr = new QLineEdit(p.value("expr").isDouble() ? fmtNum(p.value("expr").toDouble()) : p.value("expr").toString());
    QString err = A.paramErrors.value(p.value("name").toString());
    if (!err.isEmpty()) { expr->setProperty("bad", true); expr->setToolTip(err); }
    else if (A.params.contains(p.value("name").toString())) expr->setToolTip("= " + fmtNum(A.params.value(p.value("name").toString())));
    auto* del = new QToolButton;
    del->setIcon(Theme::icon("trash", 16));
    del->setAutoRaise(true);
    rl->addWidget(name);
    rl->addWidget(new QLabel("="));
    rl->addWidget(expr, 1);
    rl->addWidget(del);
    auto commit = [this, i, name, expr]() {
      App& A = App::I();
      QJsonArray list = A.doc.value("params").toArray();
      if (i >= list.size()) return;
      QJsonObject p = list[i].toObject();
      if (p.value("name").toString() == name->text().trimmed() && (p.value("expr").isDouble() ? fmtNum(p.value("expr").toDouble()) : p.value("expr").toString()) == expr->text().trimmed()) return;
      A.pushUndo();
      p["name"] = name->text().trimmed();
      p["expr"] = expr->text().trimmed();
      list[i] = p;
      A.doc["params"] = list;
      A.changed();
      QTimer::singleShot(50, this, [this]() { setPanel(paramsPanel()); });
    };
    connect(name, &QLineEdit::editingFinished, this, commit);
    connect(expr, &QLineEdit::editingFinished, this, commit);
    connect(del, &QToolButton::clicked, this, [this, i]() {
      App& A = App::I();
      A.pushUndo();
      QJsonArray list = A.doc.value("params").toArray();
      list.removeAt(i);
      A.doc["params"] = list;
      A.changed();
      setPanel(paramsPanel());
    });
    form->addRow(row);
  }
  v->addLayout(form);
  auto* add = new QPushButton("Add a parameter");
  connect(add, &QPushButton::clicked, this, [this]() {
    App& A = App::I();
    QJsonArray list = A.doc.value("params").toArray();
    QString name = "p" + QString::number(list.size() + 1);
    A.pushUndo();
    list.append(QJsonObject{{"name", name}, {"expr", "10"}});
    A.doc["params"] = list;
    A.changed();
    setPanel(paramsPanel());
  });
  v->addWidget(add, 0, Qt::AlignLeft);
  auto* done = new QPushButton("Done");
  connect(done, &QPushButton::clicked, this, [this]() { refreshPanel(); });
  v->addWidget(done, 0, Qt::AlignLeft);
  v->addStretch(1);
  return w;
}

// ---------------- feature dialogs ----------------
void MainWindow::beginTool(const QString& name) {
  cancelTool();
  viewer_->setGizmo("");
  tool_ = name;
  viewer_->partsLocked = true;
  viewer_->overlay()->clearGroup("body");
  renderRibbon();
}

void MainWindow::clearToolScene() {
  viewer_->partsLocked = false;
  viewer_->stopSubPick();
  viewer_->stopPickAll();
  viewer_->toolHover = nullptr;
  viewer_->toolPress = nullptr;
  viewer_->toolMove = nullptr;
  viewer_->toolRelease = nullptr;
  viewer_->unsetCursor();
  viewer_->overlay()->clearGroup("tool");
  viewer_->overlay()->clearTag();
  viewer_->clearExtras("tool");
  toolRebuilt_ = nullptr;
  toolDemo_ = nullptr;
  const auto end = toolEnd_;
  toolEnd_.clear();
  for (const auto& fn : end) fn();
}

void MainWindow::featureDialog(const QString& icon, const QString& title, QJsonObject feature, Builder build, const QString& editId, const QString& okText) {
  cancelTool();
  dialogOpen_ = true;
  viewer_->partsLocked = true;
  viewer_->setGizmo("");
  viewer_->overlay()->clearGroup("body");
  dlgNotReady_ = [](const QJsonObject& w) -> QString {
    for (const char* k : {"edges", "faces"})
      if (w.value(k).isArray() && w.value(k).toArray().isEmpty()) return QString("Click at least one %1 on the part first.").arg(QString(k).chopped(1));
    return {};
  };
  dlgPreview_ = nullptr;
  auto work = std::make_shared<QJsonObject>(feature);
  QVBoxLayout* v;
  QWidget* w = panelShell(icon, title, v);
  auto* form = new QFormLayout;
  auto* status = hintText("");
  auto changed = [this, work, editId, status]() {
    status->setText("");
    // nothing picked yet: show the part as it is instead of an error
    if (dlgNotReady_ && !dlgNotReady_(*work).isEmpty()) { App::I().clearPreview(); return; }
    App::I().setPreview(dlgPreview_ ? dlgPreview_(*work) : *work, editId);
  };
  App::I().stopAfter = editId;  // look at the part as it was at this step
  if (!editId.isEmpty()) App::I().rebuild();
  g_liveFields = true;
  build(*work, form, changed);
  g_liveFields = false;
  v->addLayout(form);
  v->addWidget(status);
  auto* row = new QHBoxLayout;
  auto* cancel = new QPushButton("Cancel");
  auto* ok = new QPushButton(okText);
  ok->setProperty("primary", true);
  ok->setObjectName("okbtn");
  row->addStretch(1);
  row->addWidget(cancel);
  row->addWidget(ok);
  v->addLayout(row);
  v->addStretch(1);
  // show build problems of the preview
  connect(&App::I(), &App::rebuilt, status, [work, status]() {
    FeatStatus st = App::I().status.value(work->value("id").toString(), FeatStatus{});
    status->setText(st.ok ? "" : st.err);
    status->setStyleSheet(st.ok ? "" : "color:#e5484d;");
  });
  connect(cancel, &QPushButton::clicked, this, [this]() { App::I().clearPreview(); endDialog(); });
  connect(ok, &QPushButton::clicked, this, [this, work, editId]() {
    App& A = App::I();
    if (QString m = dlgNotReady_ ? dlgNotReady_(*work) : QString(); !m.isEmpty()) { toast(m, true); return; }
    const FeatStatus st = A.status.value(work->value("id").toString(), FeatStatus{});
    if (!st.ok) { toast(st.err, true); return; }  // keep the dialog open so it can be corrected
    const bool unseen = dlgPreview_ && dlgPreview_(*work) != *work;  // the real step was not built yet
    const QJsonObject f = *work;
    const QString id = f.value("id").toString();
    A.hasPreview = false;
    A.preview = {};
    A.previewReplaceId.clear();
    A.stopAfter.clear();
    if (editId.isEmpty()) A.addFeature(f);
    else A.replaceFeature(f);
    A.selFeature.clear();
    if (editId.isEmpty() && f.value("op").toString("new") == "new" && A.body(id)) A.sel = {id};
    endDialog();
    emit A.selectionChanged();
    if (unseen) {
      toast("Cutting the real thread. This takes a few seconds.");
      auto conn = std::make_shared<QMetaObject::Connection>();
      *conn = connect(&A, &App::rebuilt, this, [this, id, conn]() {
        if (!App::I().status.contains(id)) return;
        disconnect(*conn);
        const FeatStatus s = App::I().status.value(id);
        toast(s.ok ? "Thread done." : s.err, !s.ok);
      });
    }
  });
  setPanel(w);
  changed();
}

void MainWindow::endDialog() {
  dialogOpen_ = false;
  dlgNotReady_ = nullptr;
  dlgPreview_ = nullptr;
  if (!App::I().stopAfter.isEmpty()) { App::I().stopAfter.clear(); App::I().rebuild(); }
  clearToolScene();
  refreshPanel();
  refreshBodyHandles();
  hint({});
}

void MainWindow::updateCommandStates() {
  const bool sk = sketcher_ && sketcher_->active();
  static const QSet<QString> BOTH{"delete", "undo", "redo", "fit", "settings", "search", "ortho", "file.save", "file.saveas"};
  for (QAction* a : commandList_) {
    const QString id = a->objectName();
    a->setEnabled(BOTH.contains(id) || id.startsWith("sk.") == sk);
  }
}

// a shape button can be dragged straight onto the plate
bool MainWindow::eventFilter(QObject* o, QEvent* e) {
  if (e->type() == QEvent::MouseButtonPress) {
    auto* m = static_cast<QMouseEvent*>(e);
    if (m->button() == Qt::LeftButton) { ribbonPress_ = o; ribbonPressPos_ = m->globalPosition().toPoint(); ribbonDrag_ = false; }
  } else if (e->type() == QEvent::MouseMove && ribbonPress_ == o) {
    auto* m = static_cast<QMouseEvent*>(e);
    if (!ribbonDrag_ && (m->globalPosition().toPoint() - ribbonPressPos_).manhattanLength() > 10) {
      ribbonDrag_ = true;
      if (auto* b = qobject_cast<QToolButton*>(o)) b->setDown(false);
      const QString id = o->property("dragShape").toString();
      if (id == "hole.box") startPlace("box", true);
      else if (id == "hole.round") startPlace("cylinder", true);
      else startPlace(id.mid(6), false);
    }
    if (ribbonDrag_) {
      const QPoint p = viewer_->mapFromGlobal(m->globalPosition().toPoint());
      if (viewer_->rect().contains(p) && viewer_->toolHover) {
        QMouseEvent me(QEvent::MouseMove, QPointF(p), m->globalPosition(), Qt::NoButton, m->buttons(), m->modifiers());
        viewer_->toolHover(&me);
      }
      return true;
    }
  } else if (e->type() == QEvent::MouseButtonRelease && ribbonPress_ == o) {
    ribbonPress_ = nullptr;
    if (ribbonDrag_) {
      ribbonDrag_ = false;
      auto* m = static_cast<QMouseEvent*>(e);
      const QPoint p = viewer_->mapFromGlobal(m->globalPosition().toPoint());
      if (viewer_->rect().contains(p) && viewer_->toolPress) {
        QMouseEvent me(QEvent::MouseButtonPress, QPointF(p), m->globalPosition(), Qt::LeftButton, Qt::LeftButton, m->modifiers());
        auto fn = viewer_->toolPress;
        fn(&me);
      } else cancelTool();
      if (auto* b = qobject_cast<QToolButton*>(o)) b->setDown(false);
      return true;
    }
  }
  return QMainWindow::eventFilter(o, e);
}

void MainWindow::mirrorTool() {
  QStringList ids = selIds();
  if (ids.isEmpty()) { toast("Select the bodies to mirror first.", true); return; }
  QJsonObject f{{"id", App::I().uid()}, {"type", "mirror"}, {"bodies", QJsonArray::fromStringList(ids)}, {"plane", "YZ"}, {"off", 0}, {"keep", true}, {"join", false}};
  featureDialog("mirror", "Mirror", f, [](QJsonObject& w, QFormLayout* form, std::function<void()> changed) {
    auto* wp = &w;
    form->addRow("Mirror plane", comboBox({{"YZ", "Left / right (YZ)"}, {"XZ", "Front / back (XZ)"}, {"XY", "Up / down (XY)"}}, w.value("plane").toString(),
                                          [wp, changed](QString v) { (*wp)["plane"] = v; changed(); }));
    form->addRow("Plane at", withUnit(numEdit(w.value("off"), true, [wp, changed](QJsonValue v) { (*wp)["off"] = v; changed(); }), Settings::get().lenUnit()));
    auto* join = new QCheckBox("Join the copy to the original");
    join->setChecked(w.value("join").toBool());
    QObject::connect(join, &QCheckBox::toggled, join, [wp, changed](bool b) { (*wp)["join"] = b; changed(); });
    form->addRow(join);
  });
}

void MainWindow::patternTool() {
  QStringList ids = selIds();
  if (ids.isEmpty()) { toast("Select the bodies to repeat first.", true); return; }
  Bnd_Box box = boxOf(ids);
  double x0, y0, z0, x1, y1, z1;
  box.Get(x0, y0, z0, x1, y1, z1);
  QJsonObject f{{"id", App::I().uid()}, {"type", "pattern"}, {"bodies", QJsonArray::fromStringList(ids)}, {"kind", "lin"}, {"count", 3},
                {"axis", "X"}, {"step", r4((x1 - x0) * 1.5)}, {"angle", 360}, {"center", arr3(0, 0, 0)}, {"axis2", ""}, {"count2", 2},
                {"step2", r4((y1 - y0) * 1.5)}, {"join", false}};
  featureDialog("pattern", "Pattern", f, [this](QJsonObject& w, QFormLayout* form, std::function<void()> changed) {
    auto* wp = &w;
    auto rebuildForm = std::make_shared<std::function<void()>>();
    *rebuildForm = [this, wp, form, changed, rebuildForm]() {
      g_liveFields = true;
      while (form->rowCount()) form->removeRow(0);
      form->addRow("Type", comboBox({{"lin", "Rows"}, {"circ", "Circle"}}, wp->value("kind").toString(), [wp, changed, rebuildForm, this](QString v) {
        (*wp)["kind"] = v; changed(); QTimer::singleShot(0, this, [rebuildForm]() { (*rebuildForm)(); });
      }));
      form->addRow("Count", numEdit(wp->value("count"), false, [wp, changed](QJsonValue v) { (*wp)["count"] = v; changed(); }, 2));
      bool circ = wp->value("kind").toString() == "circ";
      form->addRow(circ ? "Around axis" : "Direction", comboBox({{"X", "X"}, {"Y", "Y"}, {"Z", "Z"}}, wp->value("axis").toString(circ ? "Z" : "X"),
                                                                 [wp, changed](QString v) { (*wp)["axis"] = v; changed(); }));
      if (circ) {
        form->addRow("Total angle", withUnit(numEdit(wp->value("angle"), false, [wp, changed](QJsonValue v) { (*wp)["angle"] = v; changed(); }), "deg"));
      } else {
        form->addRow("Spacing", withUnit(numEdit(wp->value("step"), true, [wp, changed](QJsonValue v) { (*wp)["step"] = v; changed(); }), Settings::get().lenUnit()));
        form->addRow("Second row", comboBox({{"", "None"}, {"X", "X"}, {"Y", "Y"}, {"Z", "Z"}}, wp->value("axis2").toString(), [wp, changed, rebuildForm, this](QString v) {
          (*wp)["axis2"] = v; changed(); QTimer::singleShot(0, this, [rebuildForm]() { (*rebuildForm)(); });
        }));
        if (!wp->value("axis2").toString().isEmpty()) {
          form->addRow("Count 2", numEdit(wp->value("count2"), false, [wp, changed](QJsonValue v) { (*wp)["count2"] = v; changed(); }, 2));
          form->addRow("Spacing 2", withUnit(numEdit(wp->value("step2"), true, [wp, changed](QJsonValue v) { (*wp)["step2"] = v; changed(); }), Settings::get().lenUnit()));
        }
      }
      auto* join = new QCheckBox("Join the copies into one body");
      join->setChecked(wp->value("join").toBool());
      QObject::connect(join, &QCheckBox::toggled, join, [wp, changed](bool b) { (*wp)["join"] = b; changed(); });
      form->addRow(join);
      g_liveFields = false;
    };
    (*rebuildForm)();
  });
}

void MainWindow::combineTool() {
  QStringList ids = selIds();
  if (ids.size() < 2) { toast("Select two or more bodies: the first one is kept, the others are the tools.", true); return; }
  QJsonArray tools;
  for (int i = 1; i < ids.size(); i++) tools.append(ids[i]);
  QJsonObject f{{"id", App::I().uid()}, {"type", "combine"}, {"target", ids[0]}, {"tools", tools}, {"op", "join"}, {"keep", false}};
  featureDialog("combine", "Combine", f, [ids](QJsonObject& w, QFormLayout* form, std::function<void()> changed) {
    auto* wp = &w;
    QList<QPair<QString, QString>> items;
    for (const auto& id : ids) items << qMakePair(id, App::I().bodyName(id));
    form->addRow("Keep", comboBox(items, w.value("target").toString(), [wp, ids, changed](QString t) {
      (*wp)["target"] = t;
      QJsonArray tools;
      for (const auto& id : ids) if (id != t) tools.append(id);
      (*wp)["tools"] = tools;
      changed();
    }));
    form->addRow("Operation", comboBox({{"join", "Join"}, {"cut", "Cut away"}, {"intersect", "Keep only the overlap"}}, w.value("op").toString(),
                                       [wp, changed](QString v) { (*wp)["op"] = v; changed(); }));
    auto* keep = new QCheckBox("Keep the tool bodies");
    QObject::connect(keep, &QCheckBox::toggled, keep, [wp, changed](bool b) { (*wp)["keep"] = b; changed(); });
    form->addRow(keep);
  });
}

void MainWindow::scaleTool() {
  QStringList ids = selIds();
  if (ids.isEmpty()) { toast("Select the bodies to scale first.", true); return; }
  Bnd_Box box = boxOf(ids);
  double x0, y0, z0, x1, y1, z1;
  box.Get(x0, y0, z0, x1, y1, z1);
  QJsonObject f{{"id", App::I().uid()}, {"type", "scale"}, {"bodies", QJsonArray::fromStringList(ids)}, {"s", 2}, {"center", arr3((x0 + x1) / 2, (y0 + y1) / 2, z0)}};
  featureDialog("scale", "Scale", f, [](QJsonObject& w, QFormLayout* form, std::function<void()> changed) {
    auto* wp = &w;
    form->addRow("Factor", withUnit(numEdit(w.value("s"), false, [wp, changed](QJsonValue v) { (*wp)["s"] = v; changed(); }, 1e-6), "x"));
    form->addRow(new QLabel("Scales the same amount in every direction around the bottom center, so curved faces stay exact."));
  });
}

void MainWindow::edgeFaceTool(const QString& type, const QString& editId) {
  cancelTool();
  App& A = App::I();
  const bool draft = type == "draft", faces = type == "shell" || draft;
  const QString sizeKey = type == "fillet" ? "r" : type == "chamfer" ? "d" : draft ? "angle" : "t";
  const QString listKey = faces ? "faces" : "edges";
  QJsonObject f;
  QString prev;  // the step right before this one
  QJsonArray feats = A.features();
  if (!editId.isEmpty()) {
    f = A.featureById(editId);
    int i = A.featureIndex(editId);
    if (i > 0) prev = feats[i - 1].toObject().value("id").toString();
  } else {
    QStringList ids = selIds();
    if (ids.isEmpty()) for (const auto& b : A.bodies) if (!b.hole && !A.isHidden(b.id)) ids << b.id;
    if (ids.size() != 1) { toast(ids.isEmpty() ? "Add a part first." : "Select the one part to work on first.", true); return; }
    int cur = A.cursorIndex();
    if (cur > 0) prev = feats[cur - 1].toObject().value("id").toString();
    f = QJsonObject{{"id", A.uid()}, {"type", type}, {"body", ids[0]}, {listKey, QJsonArray()}, {sizeKey, type == "shell" ? 2 : 2}};
  }
  TopoDS_Shape base;
  {
    QMutexLocker lock(&A.kernelLock);
    base = A.kernel.bodyShapeAfter(prev, f.value("body").toString());
  }
  if (base.IsNull()) { toast("The part for this step is not available. Check the steps before it.", true); return; }
  BodyProps bp = Kernel::props(base);
  const double maxSize = draft ? 45 : std::max(0.5, std::min({bp.xmax - bp.xmin, bp.ymax - bp.ymin, bp.zmax - bp.zmin}) / 2);
  if (editId.isEmpty() && draft) { f["angle"] = 5; f["z"] = r4(bp.zmin); }
  if (editId.isEmpty() && maxSize < 4) f[sizeKey] = r4(std::max(0.2, maxSize / 4));
  const QString title = (editId.isEmpty() ? QString() : QString("Edit ")) + (type == "fillet" ? "Fillet" : type == "chamfer" ? "Chamfer" : draft ? "Draft" : "Shell");
  auto picked = std::make_shared<QVector<TopoDS_Shape>>();
  try { *picked = faces ? Kernel::findFaces(base, f.value(listKey).toArray()) : Kernel::findEdges(base, f.value(listKey).toArray()); } catch (...) {}
  A.sel.clear();
  emit A.selectionChanged();
  featureDialog(type, title, f, [this, base, faces, draft, sizeKey, listKey, maxSize, picked, type](QJsonObject& w, QFormLayout* form, std::function<void()> changed) {
    auto* wp = &w;
    form->addRow(hintText(draft ? "Click the faces to tilt. They stay the same size at the height below. Click again to take one back."
                                : faces ? "Click the faces to leave open. Click again to take one back." : "Click the edges to change, or click a face to take all of its edges. Click again to take one back."));
    auto* count = new QLabel;
    auto showCount = [count, picked, faces]() {
      const int n = picked->size();
      count->setText(n == 0 ? "None yet" : QString("%1 %2%3").arg(n).arg(faces ? "face" : "edge").arg(n == 1 ? "" : "s"));
    };
    showCount();
    auto* row = new QWidget;
    auto* rl = new QHBoxLayout(row);
    rl->setContentsMargins(0, 0, 0, 0);
    rl->addWidget(count, 1);
    auto* clear = new QPushButton("Clear");
    rl->addWidget(clear);
    form->addRow("Picked", row);
    auto* edit = numEdit(w.value(sizeKey), !draft, [wp, sizeKey, changed](QJsonValue v) { (*wp)[sizeKey] = v; changed(); }, draft ? -60 : 1e-3);
    form->addRow(type == "fillet" ? "Radius" : type == "chamfer" ? "Size" : draft ? "Angle" : "Wall", withUnit(edit, draft ? "deg" : Settings::get().lenUnit()));
    // drag to change the size without typing
    auto* slide = new QSlider(Qt::Horizontal);
    slide->setRange(draft ? -200 : 1, 200);
    slide->setValue(int(std::lround(w.value(sizeKey).toDouble(2) / maxSize * 200)));
    slide->setToolTip("Drag to change the size");
    QObject::connect(slide, &QSlider::valueChanged, slide, [edit, maxSize, draft](int v) {
      const double q = std::round(v / 200.0 * maxSize * 10) / 10;
      if (draft) { if (q != 0) setNum(edit, q, false); }
      else setNum(edit, std::max(0.1, q));
    });
    form->addRow("", slide);
    if (draft) form->addRow("Same size at Z", lenEdit(w.value("z"), [wp, changed](QJsonValue v) { (*wp)["z"] = v; changed(); }));
    auto apply = [this, wp, base, faces, listKey, picked, showCount, changed]() {
      QJsonArray refs;
      for (const auto& s : *picked) refs.append(faces ? Kernel::faceRef(base, s) : Kernel::edgeRef(s));
      (*wp)[listKey] = refs;
      showCount();
      viewer_->setPicked(*picked);
      changed();
    };
    QObject::connect(clear, &QPushButton::clicked, clear, [picked, apply]() { picked->clear(); apply(); });
    viewer_->startSubPick(base, faces, [picked, faces, apply](const TopoDS_Shape& s) {
      auto find = [picked](const TopoDS_Shape& x) { for (int i = 0; i < picked->size(); i++) if (picked->at(i).IsSame(x)) return i; return -1; };
      if (!faces && s.ShapeType() == TopAbs_FACE) {
        const auto edges = Kernel::edgesOfFace(s);
        bool all = !edges.isEmpty();
        for (const auto& e : edges) all = all && find(e) >= 0;
        for (const auto& e : edges) { int i = find(e); if (all && i >= 0) picked->removeAt(i); else if (!all && i < 0) picked->push_back(e); }
      } else {
        int i = find(s);
        if (i >= 0) picked->removeAt(i); else picked->push_back(s);
      }
      apply();
    });
    viewer_->setPicked(*picked);
  }, editId, editId.isEmpty() ? "OK" : "Save");
  hint(faces ? "Click faces on the part. Drag empty space to turn the view. Enter finishes, Esc cancels." : "Click edges on the part. Drag empty space to turn the view. Enter finishes, Esc cancels.");
}

void MainWindow::editFeature(const QString& id) {
  App& A = App::I();
  QJsonObject f = A.featureById(id);
  QString t = f.value("type").toString();
  if (t == "prim") { if (A.body(id)) { A.sel = {id}; emit A.selectionChanged(); } return; }
  auto edit = [&](const QString& icon, const QString& title, Builder b) { featureDialog(icon, title, f, b, id, "Save"); };
  if (t == "mirror" || t == "pattern" || t == "combine" || t == "scale") {
    // reuse the tool dialogs on the stored feature
    QSet<QString> keepSel = A.sel;
    if (t == "mirror") {
      edit("mirror", "Edit mirror", [](QJsonObject& w, QFormLayout* form, std::function<void()> changed) {
        auto* wp = &w;
        form->addRow("Mirror plane", comboBox({{"YZ", "Left / right (YZ)"}, {"XZ", "Front / back (XZ)"}, {"XY", "Up / down (XY)"}}, w.value("plane").toString(),
                                              [wp, changed](QString v) { (*wp)["plane"] = v; changed(); }));
        form->addRow("Plane at", withUnit(numEdit(w.value("off"), true, [wp, changed](QJsonValue v) { (*wp)["off"] = v; changed(); }), Settings::get().lenUnit()));
      });
    } else if (t == "scale") {
      edit("scale", "Edit scale", [](QJsonObject& w, QFormLayout* form, std::function<void()> changed) {
        auto* wp = &w;
        form->addRow("Factor", withUnit(numEdit(w.value("s"), false, [wp, changed](QJsonValue v) { (*wp)["s"] = v; changed(); }, 1e-6), "x"));
      });
    } else if (t == "pattern") {
      edit("pattern", "Edit pattern", [](QJsonObject& w, QFormLayout* form, std::function<void()> changed) {
        auto* wp = &w;
        form->addRow("Count", numEdit(w.value("count"), false, [wp, changed](QJsonValue v) { (*wp)["count"] = v; changed(); }, 2));
        if (w.value("kind").toString() == "circ")
          form->addRow("Total angle", withUnit(numEdit(w.value("angle"), false, [wp, changed](QJsonValue v) { (*wp)["angle"] = v; changed(); }), "deg"));
        else
          form->addRow("Spacing", withUnit(numEdit(w.value("step"), true, [wp, changed](QJsonValue v) { (*wp)["step"] = v; changed(); }), Settings::get().lenUnit()));
      });
    } else {
      edit("combine", "Edit combine", [](QJsonObject& w, QFormLayout* form, std::function<void()> changed) {
        auto* wp = &w;
        form->addRow("Operation", comboBox({{"join", "Join"}, {"cut", "Cut away"}, {"intersect", "Keep only the overlap"}}, w.value("op").toString(),
                                           [wp, changed](QString v) { (*wp)["op"] = v; changed(); }));
      });
    }
    return;
  }
  if (t == "fillet" || t == "chamfer" || t == "shell" || t == "draft") { edgeFaceTool(t, id); return; }
  if (t == "sketch") { sketchOn_ = f.value("on").toString(); openSketch(f.value("plane").toObject(), id); return; }
  if (t == "extrude") { extrudeTool(id); return; }
  if (t == "revolve") { revolveTool(id); return; }
  if (t == "loft") { loftTool(id); return; }
  if (t == "sweep") { sweepTool(id); return; }
  if (t == "hull") { hullTool(id); return; }
  if (t == "text") { textTool(id); return; }
  if (t == "hole") { holeTool(id); return; }
  if (t == "thread") { threadTool(id); return; }
  if (t == "move") { toast("To change a move, select the part and move it again."); return; }
  toast("This step has nothing to set. You can turn it off, roll back or delete it.");
}

// ---------------- shape placement ----------------
void MainWindow::startPlace(const QString& kind, bool hole) {
  cancelTool();
  tool_ = "place";
  placeKind_ = kind;
  placeHole_ = hole;
  placeDims_ = Settings::get().dimsFor(kind);
  placeColor_ = PALETTE[QRandomGenerator::global()->bounded(9)];
  TopoDS_Shape ghost;
  try { ghost = Kernel::makePrim(kind, placeDims_); } catch (...) { return; }
  BodyProps bp = Kernel::props(ghost);
  const double halfH = (bp.zmax - bp.zmin) / 2;
  viewer_->setGhost(ghost, QColor(placeColor_), hole);
  hint("Click on the build plate or on top of a part to drop the " + (hole ? QString("hole") : KIND_NAMES.value(kind).toLower()) + ". Esc cancels.");
  QVBoxLayout* v;
  QWidget* w = panelShell(hole ? "hole" : kind, "Place a " + (hole ? QString("hole") : KIND_NAMES.value(kind).toLower()), v);
  v->addWidget(hintText("Click on the plate or on top of a part. You can change the size right after."));
  auto* c = new QPushButton("Cancel");
  connect(c, &QPushButton::clicked, this, [this]() { cancelTool(); });
  v->addWidget(c, 0, Qt::AlignLeft);
  v->addStretch(1);
  setPanel(w);
  auto placeAt = [this, halfH](const QPoint& pos, gp_Pnt& out) {
    PickResult r = viewer_->pick(pos);
    gp_Pnt p;
    double base = 0;
    double snap = App::I().doc.value("settings").toObject().value("snap").toDouble(1);
    auto sn = [snap](double v) { return snap > 0 ? std::round(v / snap) * snap : v; };
    if (!r.bodyId.isEmpty()) {
      p = r.point;
      // sit exactly on the top face; on a side face, snap the height too
      const BodyOut* b = App::I().body(r.bodyId);
      base = b && std::fabs(p.Z() - b->props.zmax) < 0.05 ? b->props.zmax : sn(p.Z());
    } else if (!viewer_->planeHit(pos, 0, p)) return false;
    out = gp_Pnt(sn(p.X()), sn(p.Y()), base + halfH);
    return true;
  };
  viewer_->toolHover = [this, placeAt](QMouseEvent* e) {
    gp_Pnt p;
    if (!placeAt(e->position().toPoint(), p)) return;
    gp_Trsf t;
    t.SetTranslation(gp_Vec(p.X(), p.Y(), p.Z()));
    viewer_->moveGhost(t);
  };
  viewer_->toolPress = [this, placeAt, kind, hole](QMouseEvent* e) {
    if (e->button() != Qt::LeftButton) return false;
    gp_Pnt p;
    if (!placeAt(e->position().toPoint(), p)) return true;
    App& A = App::I();
    QString id = A.uid();
    QJsonObject f{{"id", id}, {"type", "prim"}, {"kind", kind}, {"dims", placeDims_}, {"pos", arr3(p.X(), p.Y(), p.Z())}, {"rot", arr3(0, 0, 0)}, {"hole", hole}};
    QJsonObject look{{id, hole ? QJsonObject{{"hole", true}} : QJsonObject{{"color", placeColor_}}}};
    cancelTool();
    A.addFeature(f, look);
    A.sel = {id};
    emit A.selectionChanged();
    return true;
  };
  viewer_->toolRelease = [](QMouseEvent*) { return false; };
  viewer_->toolMove = [](QMouseEvent*) { return false; };
}

void MainWindow::cancelTool() {
  if (sketcher_ && sketcher_->active()) { cancelSketch(); return; }
  if (dialogOpen_) { App::I().clearPreview(); endDialog(); }
  if (tool_.isEmpty()) return;
  tool_.clear();
  viewer_->clearGhost();
  clearToolScene();
  renderRibbon();
  refreshPanel();
  refreshBodyHandles();
  hint({});
}

void MainWindow::selectBody(const QString& id, bool additive) {
  if (!tool_.isEmpty() || dialogOpen_) return;
  App& A = App::I();
  if (additive) { if (A.sel.contains(id)) A.sel.remove(id); else A.sel.insert(id); }
  else A.sel = {id};
  A.selFeature.clear();
  emit A.selectionChanged();
}

void MainWindow::commitTransform(const QStringList& ids, const gp_Trsf& t) {
  if (ids.isEmpty()) return;
  App& A = App::I();
  M4 m = fromTrsf(t);
  // sketches drawn on a part and not used yet travel with it
  auto carrySketches = [&](QJsonArray& feats) {
    for (int i = 0; i < feats.size(); i++) {
      QJsonObject f = feats[i].toObject();
      if (f.value("type").toString() != "sketch" || !ids.contains(f.value("on").toString()) || sketchUsed(f.value("id").toString())) continue;
      const sk2::Plane p = sk2::planeOf(f.value("plane").toObject());
      f["plane"] = sk2::planeJson(p.o.Transformed(t), p.x.Transformed(t), p.n.Transformed(t));
      feats[i] = f;
    }
  };
  bool allPrims = true;
  for (const auto& id : ids) {
    QJsonObject f = A.featureById(id);
    if (f.value("type").toString() != "prim" || A.isReferenced(id, id) || A.featureIndex(id) >= A.cursorIndex()) { allPrims = false; break; }
  }
  if (allPrims) {
    A.pushUndo();
    QJsonArray feats = A.features();
    for (int i = 0; i < feats.size(); i++) {
      QJsonObject f = feats[i].toObject();
      if (!ids.contains(f.value("id").toString())) continue;
      QJsonArray pa = f.value("pos").toArray(), ra = f.value("rot").toArray();
      double pos[3] = {pa.at(0).toDouble(), pa.at(1).toDouble(), pa.at(2).toDouble()};
      double rot[3] = {ra.at(0).toDouble(), ra.at(1).toDouble(), ra.at(2).toDouble()};
      M4 nm = m4Mul(m, compose(pos, rot));
      double e[3];
      matEuler(nm, e);
      f["pos"] = arr3(nm[12], nm[13], nm[14]);
      f["rot"] = arr3(e[0], e[1], e[2]);
      feats[i] = f;
    }
    carrySketches(feats);
    A.doc["features"] = feats;
    A.changed();
    return;
  }
  QJsonArray feats = A.features();
  int cur = A.cursorIndex();
  if (cur > 0 && cur == feats.size()) {
    QJsonObject last = feats[cur - 1].toObject();
    QStringList lb;
    for (const auto& x : last.value("bodies").toArray()) lb << x.toString();
    QStringList a = lb, b = ids;
    a.sort(); b.sort();
    if (last.value("type").toString() == "move" && a == b) {
      M4 nm = m4Mul(m, m4FromJson(last.value("m").toArray()));
      A.updateFeature(last.value("id").toString(), QJsonObject{{"m", m4ToJson(nm)}});
      return;
    }
  }
  A.addFeature(QJsonObject{{"id", A.uid()}, {"type", "move"}, {"bodies", QJsonArray::fromStringList(ids)}, {"m", m4ToJson(m)}});
  QJsonArray after = A.features();
  carrySketches(after);
  if (after != A.features()) { A.doc["features"] = after; A.changed(); }
}

void MainWindow::deleteSelection() {
  App& A = App::I();
  QStringList ids = selIds();
  if (ids.isEmpty()) {
    if (!A.selFeature.isEmpty()) A.deleteFeature(A.selFeature);
    else toast("Select something first.", true);
    return;
  }
  A.pushUndo();
  QJsonArray feats = A.features();
  QStringList rest;
  for (const auto& id : ids) {
    QJsonObject f = A.featureById(id);
    QString t = f.value("type").toString();
    if ((t == "prim" || t == "import") && f.value("id").toString() == id && !A.isReferenced(id, id) && A.featureIndex(id) < A.cursorIndex() &&
        !(t == "import" && A.body(id + ".1"))) {
      for (int i = 0; i < feats.size(); i++) if (feats[i].toObject().value("id").toString() == id) { feats.removeAt(i); break; }
    } else rest << id;
  }
  A.doc["features"] = feats;
  A.sel.clear();
  if (!rest.isEmpty()) {
    QJsonObject del{{"id", A.uid()}, {"type", "del"}, {"bodies", QJsonArray::fromStringList(rest)}};
    feats = A.features();
    feats.insert(A.cursorIndex(), del);
    A.doc["features"] = feats;
    if (!A.doc.value("cursor").isNull()) A.doc["cursor"] = del.value("id");
  }
  A.changed();
  emit A.selectionChanged();
}

void MainWindow::duplicateSelection() {
  QStringList ids = selIds();
  if (ids.isEmpty()) { toast("Select something first.", true); return; }
  App& A = App::I();
  QString fid = A.uid();
  A.addFeature(QJsonObject{{"id", fid}, {"type", "copy"}, {"bodies", QJsonArray::fromStringList(ids)}, {"t", arr3(0, 0, 0)}});
  A.sel.clear();
  for (int i = 0; i < ids.size(); i++) A.sel.insert(fid + "." + QString::number(i));
  emit A.selectionChanged();
  toast("Copied in place. Drag it away.");
}

void MainWindow::groupSelection() {
  QStringList ids = selIds();
  if (ids.size() < 2) { toast("Select two or more shapes to group.", true); return; }
  App& A = App::I();
  QString fid = A.uid();
  A.addFeature(QJsonObject{{"id", fid}, {"type", "group"}, {"bodies", QJsonArray::fromStringList(ids)}});
  A.sel = {fid};
  emit A.selectionChanged();
}

void MainWindow::toggleHole() {
  QStringList ids = selIds();
  if (ids.isEmpty()) { toast("Select something first.", true); return; }
  App& A = App::I();
  bool anySolid = false;
  for (const auto& id : ids) anySolid |= !A.isHole(id);
  A.pushUndo();
  QJsonObject l = A.look();
  for (const auto& id : ids) {
    QJsonObject o = l.value(id).toObject();
    o["hole"] = anySolid;
    l[id] = o;
  }
  A.doc["look"] = l;
  A.changed();
}

void MainWindow::dropToPlate() {
  QStringList ids = selIds();
  if (ids.isEmpty()) { toast("Select something first.", true); return; }
  Bnd_Box box = boxOf(ids);
  double x0, y0, z0, x1, y1, z1;
  box.Get(x0, y0, z0, x1, y1, z1);
  if (std::fabs(z0) < 1e-6) { toast("Already on the plate."); return; }
  gp_Trsf t;
  t.SetTranslation(gp_Vec(0, 0, -z0));
  commitTransform(ids, t);
}

void MainWindow::bodyMenu(const QPoint& pos) {
  QMenu m(this);
  for (const char* id : {"duplicate", "group", "solidhole", "drop", "mirror", "pattern", "scale"}) m.addAction(commands_.value(id));
  m.addAction("Hide", this, []() { App& A = App::I(); A.pushUndo(); QJsonObject l = A.look(); for (const auto& id : selIds()) { QJsonObject o = l.value(id).toObject(); o["hidden"] = true; l[id] = o; } A.doc["look"] = l; A.sel.clear(); A.changed(); emit A.selectionChanged(); });
  m.addAction("Zoom to it", this, [this]() { viewer_->fitAll(selIds()); });
  m.addSeparator();
  m.addAction(commands_.value("delete"));
  m.exec(pos);
}

// ---------------- files ----------------
void MainWindow::newDesign() {
  cancelTool();
  App::I().newProject();
  savePath_.clear();
  viewer_->homeView();
  toast("New design started. Ctrl+Z brings the old one back.");
}

void MainWindow::openProject() {
  QString path = QFileDialog::getOpenFileName(this, "Open a Forge CAD project", QString(), "Forge CAD projects (*.forgecad *.json)");
  if (path.isEmpty()) return;
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly)) { toast("Could not open " + path, true); return; }
  QString err;
  cancelTool();
  if (!App::I().loadProject(f.readAll(), &err)) { toast("Could not open: " + err, true); return; }
  savePath_ = path;
  toast("Opened " + QFileInfo(path).fileName());
  QTimer::singleShot(600, this, [this]() { viewer_->fitAll(); });
}

static QString safeName(QString s) {
  s.remove(QRegularExpression("[^A-Za-z0-9 ._-]+"));
  s = s.trimmed();
  return s.isEmpty() ? "Untitled" : s;
}

void MainWindow::saveProject() {
  QString path = savePath_;
  if (path.isEmpty()) {
    path = QFileDialog::getSaveFileName(this, "Save project", safeName(App::I().doc.value("name").toString()) + ".forgecad", "Forge CAD projects (*.forgecad)");
    if (path.isEmpty()) return;
    if (!path.endsWith(".forgecad")) path += ".forgecad";
  }
  QFile f(path);
  if (!f.open(QIODevice::WriteOnly)) { toast("Could not save to " + path, true); return; }
  f.write(App::I().projectJson());
  savePath_ = path;
  toast("Saved " + QFileInfo(path).fileName());
}

void MainWindow::importStep() {
  QString path = QFileDialog::getOpenFileName(this, "Import STEP", QString(), "STEP files (*.step *.stp *.STEP *.STP)");
  if (path.isEmpty()) return;
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly)) { toast("Could not open " + path, true); return; }
  QString err;
  int n = App::I().importStep(QFileInfo(path).fileName(), f.readAll(), &err);
  if (!n) { toast("Could not read that STEP file: " + err, true); return; }
  toast(QString("Imported %1 bod%2 from %3").arg(n).arg(n == 1 ? "y" : "ies").arg(QFileInfo(path).fileName()));
  QTimer::singleShot(600, this, [this]() { viewer_->fitAll(); });
}

bool MainWindow::exportStepTo(const QString& path, QStringList* warnings, QString* err) {
  App& A = App::I();
  QStringList solids;
  for (const auto& b : A.bodies) if (!b.hole && !A.isHidden(b.id)) solids << b.id;
  QStringList ids;
  for (const auto& id : selIds()) if (solids.contains(id)) ids << id;
  if (ids.isEmpty()) ids = solids;
  if (ids.isEmpty()) { if (err) *err = "Nothing to export yet."; return false; }
  QStringList w;
  QString e;
  bool ok = A.exportStep(path, ids, w, &e);
  if (warnings) *warnings = w;
  if (err) *err = e;
  return ok;
}

void MainWindow::exportStep() {
  QString path = QFileDialog::getSaveFileName(this, "Export STEP", safeName(App::I().doc.value("name").toString()) + ".step", "STEP files (*.step)");
  if (path.isEmpty()) return;
  if (!path.endsWith(".step", Qt::CaseInsensitive) && !path.endsWith(".stp", Qt::CaseInsensitive)) path += ".step";
  QStringList warnings;
  QString err;
  if (!exportStepTo(path, &warnings, &err)) { toast("Export failed: " + err, true); return; }
  if (!warnings.isEmpty()) toast(warnings.join("\n"), true);
  else toast("Saved " + QFileInfo(path).fileName());
}

void MainWindow::openSettings() {
  SettingsDialog d(commandList_, this);
  d.exec();
}

// ---------------- keys and closing ----------------
void MainWindow::keyPressEvent(QKeyEvent* e) {
  App& A = App::I();
  if (sketcher_->active()) {
    if (e->key() == Qt::Key_Escape) { if (!sketcher_->escape()) toast("Press Finish to keep the sketch, or Cancel to leave it."); return; }
    if (e->key() == Qt::Key_Backspace) { sketcher_->deleteSelected(); return; }
    if ((e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) && !sketcher_->drawing()) { finishSketch(); return; }
    if (sketcher_->typeKey(e->text())) return;
  }
  if (e->key() == Qt::Key_Escape) {
    if (!tool_.isEmpty()) cancelTool();
    else if (dialogOpen_) { A.clearPreview(); endDialog(); }
    else if (!viewer_->gizmoMode().isEmpty()) { viewer_->setGizmo(""); renderRibbon(); refreshBodyHandles(); }
    else if (!A.sel.isEmpty() || !A.selFeature.isEmpty()) { A.sel.clear(); A.selFeature.clear(); emit A.selectionChanged(); refreshTimeline(); }
    return;
  }
  if ((e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) && (dialogOpen_ || !tool_.isEmpty())) {
    if (auto* ok = panelArea_->findChild<QPushButton*>("okbtn")) ok->click();
    return;
  }
  int dx = 0, dy = 0;
  if (e->key() == Qt::Key_Left) dx = -1;
  else if (e->key() == Qt::Key_Right) dx = 1;
  else if (e->key() == Qt::Key_Up) dy = 1;
  else if (e->key() == Qt::Key_Down) dy = -1;
  if ((dx || dy) && !A.sel.isEmpty() && !dialogOpen_ && tool_.isEmpty()) {
    double snap = A.doc.value("settings").toObject().value("snap").toDouble(1);
    double s = (e->modifiers() & Qt::ShiftModifier ? 10 : 1) * (snap > 0 ? snap : 1);
    gp_Trsf t;
    if (e->modifiers() & (Qt::ControlModifier | Qt::MetaModifier)) t.SetTranslation(gp_Vec(0, 0, dy * s));
    else t.SetTranslation(gp_Vec(dx * s, dy * s, 0));
    commitTransform(selIds(), t);
    return;
  }
  QMainWindow::keyPressEvent(e);
}

void MainWindow::closeEvent(QCloseEvent* e) {
  App::I().autosave();
  QSettings q;
  q.setValue("geometry", saveGeometry());
  e->accept();
}
