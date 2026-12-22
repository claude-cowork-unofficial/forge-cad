// Small widgets shared by the panels: number fields, option rows, panel frames.
#pragma once
#include "Expr.h"
#include <QFrame>
#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonValue>
#include <QLabel>
#include <QLineEdit>
#include <QList>
#include <QPair>
#include <QPixmap>
#include <QPushButton>
#include <QString>
#include <QStringList>
#include <QVBoxLayout>
#include <cmath>
#include <functional>
#include <Bnd_Box.hxx>
#include <gp_Dir.hxx>
#include <gp_Pnt.hxx>

inline double r4(double v) { return std::round(v * 10000.0) / 10000.0; }
inline double snapTo(double v, double step) { return step > 0 ? std::round(v / step) * step : v; }

QString fmtNum(double v, int dec = 4);

extern bool g_liveFields;  // true while a tool dialog is built: its fields preview as you type

using Choices = QList<QPair<QString, QString>>;  // value, label

// Numeric field: accepts numbers, units (10mm, 2in) and expressions with parameters.
QLineEdit* numEdit(const QJsonValue& val, bool length, std::function<void(QJsonValue)> onCommit, double minV = -1e300);
void setNum(QLineEdit* e, double v, bool length = true);     // shows the value and commits it
void showNum(QLineEdit* e, double v, bool length = true);    // shows the value only
QWidget* withUnit(QWidget* w, const QString& unit);
QWidget* lenEdit(const QJsonValue& val, std::function<void(QJsonValue)> onCommit, double minV = -1e300, QLineEdit** out = nullptr);
QComboBox* comboBox(const Choices& items, const QString& cur, std::function<void(QString)> onChange);
QWidget* optionRow(const Choices& items, const QString& cur, std::function<void(QString)> onChange);  // buttons side by side
QWidget* checkRow(const QString& text, bool on, std::function<void(bool)> onChange);
QPushButton* button(const QString& text, std::function<void()> fn, bool primary = false);
QPixmap swatch(const QColor& c, int s = 14);
QWidget* panelShell(const QString& icon, const QString& title, QVBoxLayout*& body);
QLabel* hintText(const QString& s);
QFrame* lineRule();

QJsonArray arr3(double a, double b, double c);
inline QJsonArray arr3(const gp_Pnt& p) { return arr3(p.X(), p.Y(), p.Z()); }
Bnd_Box boxOf(const QStringList& ids);
QStringList selIds();
double docSnap();
