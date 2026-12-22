#include "Theme.h"
#include "Settings.h"
#include <QApplication>
#include <QFile>
#include <QHash>
#include <QPainter>
#include <QPalette>
#include <QPixmap>
#include <QStyleFactory>
#include <QSvgRenderer>

namespace {
QHash<QString, QIcon> cache;
}

bool Theme::dark() { return Settings::get().theme != "light"; }
QColor Theme::accent() { return Settings::get().accent; }
QColor Theme::text() { return dark() ? QColor("#e6e9ed") : QColor("#1d232a"); }

QIcon Theme::icon(const QString& name, int size) {
  QString key = name + "|" + QString::number(size) + "|" + text().name();
  auto it = cache.find(key);
  if (it != cache.end()) return it.value();
  QFile f(":/icons/" + name + ".svg");
  if (!f.open(QIODevice::ReadOnly)) return QIcon();
  QByteArray svg = f.readAll();
  QIcon ic;
  for (int dpr : {1, 2}) {
    QByteArray s = svg;
    s.replace("currentColor", text().name().toUtf8());
    QSvgRenderer r(s);
    QPixmap pm(size * dpr, size * dpr);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    r.render(&p);
    p.end();
    pm.setDevicePixelRatio(dpr);
    ic.addPixmap(pm);
    // disabled look
    QByteArray sd = svg;
    sd.replace("currentColor", dark() ? "#6b737c" : "#a8b0b8");
    QSvgRenderer rd(sd);
    QPixmap pd(size * dpr, size * dpr);
    pd.fill(Qt::transparent);
    QPainter pp(&pd);
    pp.setOpacity(0.55);
    rd.render(&pp);
    pp.end();
    pd.setDevicePixelRatio(dpr);
    ic.addPixmap(pd, QIcon::Disabled);
  }
  cache.insert(key, ic);
  return ic;
}

void Theme::apply() {
  cache.clear();
  qApp->setStyle(QStyleFactory::create("Fusion"));
  const bool d = dark();
  const QString A = accent().name();
  const QString bg = d ? "#1e2227" : "#f3f5f7";       // window
  const QString panel = d ? "#262b31" : "#ffffff";    // panels
  const QString ribbon = d ? "#2d333a" : "#eef1f4";
  const QString line = d ? "#3a4149" : "#d5dbe1";
  const QString txt = text().name();
  const QString dim = d ? "#9aa3ad" : "#5b6570";
  const QString field = d ? "#1a1e22" : "#ffffff";
  const QString hover = d ? "#38404a" : "#e2e7ec";

  QPalette pal;
  pal.setColor(QPalette::Window, QColor(bg));
  pal.setColor(QPalette::WindowText, QColor(txt));
  pal.setColor(QPalette::Base, QColor(field));
  pal.setColor(QPalette::AlternateBase, QColor(panel));
  pal.setColor(QPalette::Text, QColor(txt));
  pal.setColor(QPalette::Button, QColor(ribbon));
  pal.setColor(QPalette::ButtonText, QColor(txt));
  pal.setColor(QPalette::Highlight, QColor(A));
  pal.setColor(QPalette::HighlightedText, QColor("#ffffff"));
  pal.setColor(QPalette::ToolTipBase, QColor(panel));
  pal.setColor(QPalette::ToolTipText, QColor(txt));
  pal.setColor(QPalette::PlaceholderText, QColor(dim));
  pal.setColor(QPalette::Disabled, QPalette::Text, QColor(dim));
  pal.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(dim));
  qApp->setPalette(pal);

  QString css = QString(R"(
QMainWindow, QDialog { background: %1; }
QWidget { color: %5; font-size: 13px; }
QToolTip { background: %2; color: %5; border: 1px solid %4; padding: 4px 6px; }
#filebar { background: %3; border-bottom: 1px solid %4; }
#filebar QToolButton { padding: 4px 8px; border-radius: 5px; }
#filebar QToolButton:hover { background: %8; }
#docname { background: transparent; border: 1px solid transparent; border-radius: 4px; padding: 3px 6px; font-weight: 600; min-width: 180px; }
#docname:hover, #docname:focus { border-color: %4; background: %7; }
#search { background: %7; border: 1px solid %4; border-radius: 14px; padding: 4px 10px; min-width: 220px; }
#tabs { background: %3; }
#tabs::tab { background: transparent; color: %6; padding: 6px 16px; border: none; border-bottom: 2px solid transparent; font-weight: 600; }
#tabs::tab:selected { color: %5; border-bottom: 2px solid %9; }
#tabs::tab:hover { color: %5; }
#ribbon { background: %3; border-bottom: 1px solid %4; }
#ribbon QToolButton { border-radius: 6px; padding: 3px 4px; min-width: 54px; font-size: 12px; }
#ribbon QToolButton:hover { background: %8; }
#ribbon QToolButton:checked { background: %9; color: #fff; }
#ribbon #grplabel { color: %6; font-size: 11px; }
#ribbon #grpsep { background: %4; }
#side, #props { background: %2; }
#side QTreeWidget, #props QScrollArea { background: %2; border: none; }
QTreeWidget::item { padding: 3px 2px; border-radius: 4px; }
QTreeWidget::item:selected { background: %9; color: #fff; }
QTreeWidget::item:hover:!selected { background: %8; }
#panelTitle { font-size: 15px; font-weight: 700; }
#hint { color: %6; }
#timeline { background: %2; border-top: 1px solid %4; }
#timeline QToolButton { border: 1px solid %4; border-radius: 6px; padding: 3px 6px; background: %3; }
#timeline QToolButton:checked { border-color: %9; background: %8; }
#timeline QToolButton[bad="true"] { border-color: #e5484d; }
#timeline QToolButton[after="true"] { color: %6; }
QStatusBar { background: %3; border-top: 1px solid %4; color: %6; }
QStatusBar QLabel { color: %6; padding: 0 6px; }
QLineEdit, QSpinBox, QDoubleSpinBox, QComboBox, QKeySequenceEdit { background: %7; border: 1px solid %4; border-radius: 5px; padding: 4px 6px; selection-background-color: %9; }
QLineEdit:focus, QSpinBox:focus, QDoubleSpinBox:focus, QComboBox:focus { border-color: %9; }
QLineEdit[bad="true"] { border-color: #e5484d; }
QPushButton { background: %3; border: 1px solid %4; border-radius: 6px; padding: 6px 14px; }
QPushButton:hover { background: %8; }
QPushButton[primary="true"] { background: %9; color: #fff; border-color: %9; font-weight: 600; }
QPushButton:disabled, QPushButton[primary="true"]:disabled { color: %6; background: %3; border-color: %4; }
QListWidget#settingsNav { background: %2; border: 1px solid %4; border-radius: 6px; }
QListWidget#settingsNav::item { padding: 8px; }
QListWidget#settingsNav::item:selected { background: %9; color: #fff; }
QTableWidget { background: %7; gridline-color: %4; border: 1px solid %4; }
QHeaderView::section { background: %3; border: none; border-right: 1px solid %4; padding: 4px; }
QMenu { background: %2; border: 1px solid %4; padding: 4px; }
QMenu::item { padding: 6px 18px; border-radius: 4px; }
QMenu::item:selected { background: %9; color: #fff; }
QScrollBar:vertical { background: transparent; width: 10px; }
QScrollBar::handle:vertical { background: %4; border-radius: 4px; min-height: 30px; }
QScrollBar::add-line, QScrollBar::sub-line { height: 0; width: 0; }
QSplitter::handle { background: %4; }
QPushButton#opt { padding: 5px 4px; }
QPushButton#opt:checked { background: %9; color: #fff; border-color: %9; }
#big { font-size: 19px; font-weight: 700; }
#sizebox { background: %2; border: 1px solid %9; border-radius: 7px; }
QPlainTextEdit { background: %7; border: 1px solid %4; border-radius: 5px; }
QPlainTextEdit:focus { border-color: %9; }
QProgressBar { background: %7; border: none; border-radius: 4px; }
QProgressBar::chunk { background: %9; border-radius: 4px; }
#toast { background: %2; border: 1px solid %4; border-radius: 8px; padding: 8px 14px; }
#toast[bad="true"] { border-color: #e5484d; }
QCheckBox::indicator:checked { background: %9; border: 1px solid %9; border-radius: 3px; }
QCheckBox::indicator:unchecked { background: %7; border: 1px solid %4; border-radius: 3px; }
)")
                    .arg(bg, panel, ribbon, line, txt, dim, field, hover, A);
  qApp->setStyleSheet(css);
}
