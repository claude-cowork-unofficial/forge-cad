// Qt style sheets (dark and light) and recolorable SVG icons.
#pragma once
#include <QIcon>
#include <QString>
#include <QColor>

namespace Theme {
void apply();                                  // applies the current Settings theme to the app
QIcon icon(const QString& name, int size = 24);  // line icons follow the theme text color
QColor text();
QColor accent();
bool dark();
}
