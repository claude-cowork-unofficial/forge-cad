#include "UiKit.h"
#include "Doc.h"
#include "Settings.h"
#include "Theme.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QFrame>
#include <QPainter>
#include <QRegularExpression>
#include <QStyle>
#include <QTimer>
#include <memory>

QString fmtNum(double v, int dec) {
  QString s = QString::number(v, 'f', dec);
  if (s.contains('.')) { while (s.endsWith('0')) s.chop(1); if (s.endsWith('.')) s.chop(1); }
  return s == "-0" ? "0" : s;
}

bool g_liveFields = false;  // true while a tool dialog is built: its fields preview as you type

// Numeric field: accepts numbers, units (10mm, 2in) and expressions with parameters.
QLineEdit* numEdit(const QJsonValue& val, bool length, std::function<void(QJsonValue)> onCommit, double minV) {
  const Settings& S = Settings::get();
  auto* e = new QLineEdit;
  if (val.isDouble()) e->setText(fmtNum(length ? S.toDisplay(val.toDouble()) : val.toDouble()));
  else e->setText(fieldText(val));
  e->setMinimumWidth(36);
  e->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
  e->setProperty("committed", e->text());
  auto commit = [e, length, onCommit, minV]() {
    const QString t = e->text().trimmed();
    if (t == e->property("committed").toString()) return;  // Enter and then losing focus must not commit twice
    const Settings& S2 = Settings::get();
    bool ok = true;
    QJsonValue v;
    try {
      static const QRegularExpression plain("^-?\\d*\\.?\\d+(e-?\\d+)?$", QRegularExpression::CaseInsensitiveOption);
      static const QRegularExpression letters("[A-Za-z_]");
      if (plain.match(t).hasMatch()) v = length ? S2.fromDisplay(t.toDouble()) : t.toDouble();
      else if (length && S2.units == "in" && !letters.match(t).hasMatch()) v = S2.fromDisplay(evalExpr(t, App::I().params));
      else v = parseField(t, App::I().params);
      double n = v.isDouble() ? v.toDouble() : evalExpr(v.toString().mid(1), App::I().params);
      if (n < minV) throw ExprError("too small");
    } catch (const std::exception&) { ok = false; }
    e->setProperty("bad", !ok);
    e->style()->unpolish(e);
    e->style()->polish(e);
    if (!ok) return;
    e->setProperty("committed", t);
    onCommit(v);
  };
  QObject::connect(e, &QLineEdit::editingFinished, e, commit);
  if (g_liveFields) {
    auto* wait = new QTimer(e);
    wait->setSingleShot(true);
    wait->setInterval(250);
    QObject::connect(e, &QLineEdit::textEdited, wait, [wait]() { wait->start(); });
    QObject::connect(wait, &QTimer::timeout, e, commit);
  }
  return e;
}

QWidget* withUnit(QWidget* w, const QString& unit) {
  if (unit.isEmpty()) return w;
  auto* box = new QWidget;
  auto* l = new QHBoxLayout(box);
  l->setContentsMargins(0, 0, 0, 0);
  l->setSpacing(4);
  l->addWidget(w, 1);
  auto* u = new QLabel(unit);
  u->setObjectName("hint");
  l->addWidget(u);
  return box;
}

QComboBox* comboBox(const Choices& items, const QString& cur, std::function<void(QString)> onChange) {
  auto* c = new QComboBox;
  for (const auto& it : items) c->addItem(it.second, it.first);
  int i = c->findData(cur);
  c->setCurrentIndex(i < 0 ? 0 : i);
  QObject::connect(c, &QComboBox::currentIndexChanged, c, [c, onChange]() { onChange(c->currentData().toString()); });
  return c;
}

QPixmap swatch(const QColor& c, int s) {
  QPixmap pm(s * 2, s * 2);
  pm.setDevicePixelRatio(2);
  pm.fill(Qt::transparent);
  QPainter p(&pm);
  p.setRenderHint(QPainter::Antialiasing);
  p.setBrush(c);
  p.setPen(QPen(QColor(0, 0, 0, 90), 1));
  p.drawEllipse(QRectF(1, 1, s - 2, s - 2));
  return pm;
}

QJsonArray arr3(double a, double b, double c) { return QJsonArray{r4(a), r4(b), r4(c)}; }

Bnd_Box boxOf(const QStringList& ids) {
  Bnd_Box box;
  for (const auto& id : ids)
    if (const BodyOut* b = App::I().body(id)) box.Update(b->props.xmin, b->props.ymin, b->props.zmin, b->props.xmax, b->props.ymax, b->props.zmax);
  return box;
}

QStringList selIds() {
  QStringList out;
  for (const auto& b : App::I().bodies) if (App::I().sel.contains(b.id)) out << b.id;
  return out;
}

QWidget* panelShell(const QString& icon, const QString& title, QVBoxLayout*& body) {
  auto* w = new QWidget;
  auto* v = new QVBoxLayout(w);
  v->setContentsMargins(14, 12, 14, 12);
  v->setSpacing(10);
  auto* head = new QHBoxLayout;
  auto* ic = new QLabel;
  ic->setPixmap(Theme::icon(icon, 22).pixmap(22, 22));
  auto* t = new QLabel(title);
  t->setObjectName("panelTitle");
  t->setWordWrap(true);
  head->addWidget(ic);
  head->addWidget(t, 1);
  v->addLayout(head);
  body = v;
  return w;
}
QLabel* hintText(const QString& s) {
  auto* l = new QLabel(s);
  l->setObjectName("hint");
  l->setWordWrap(true);
  return l;
}

void setNum(QLineEdit* e, double v, bool length) {
  if (!e) return;
  e->setText(fmtNum(length ? Settings::get().toDisplay(v) : v));
  emit e->editingFinished();
}
void showNum(QLineEdit* e, double v, bool length) {
  if (!e) return;
  e->setText(fmtNum(length ? Settings::get().toDisplay(v) : v));
  e->setProperty("committed", e->text());
}

QWidget* lenEdit(const QJsonValue& val, std::function<void(QJsonValue)> onCommit, double minV, QLineEdit** out) {
  auto* e = numEdit(val, true, std::move(onCommit), minV);
  if (out) *out = e;
  return withUnit(e, Settings::get().lenUnit());
}

QWidget* optionRow(const Choices& items, const QString& cur, std::function<void(QString)> onChange) {
  auto* w = new QWidget;
  auto* l = new QHBoxLayout(w);
  l->setContentsMargins(0, 0, 0, 0);
  l->setSpacing(4);
  auto* g = new QButtonGroup(w);
  for (const auto& it : items) {
    auto* b = new QPushButton(it.second);
    b->setObjectName("opt");
    b->setCheckable(true);
    b->setChecked(it.first == cur);
    b->setProperty("value", it.first);
    g->addButton(b);
    l->addWidget(b, 1);
    const QString v = it.first;
    QObject::connect(b, &QPushButton::clicked, w, [onChange, v]() { onChange(v); });
  }
  return w;
}

QWidget* checkRow(const QString& text, bool on, std::function<void(bool)> onChange) {
  auto* c = new QCheckBox(text);
  c->setChecked(on);
  QObject::connect(c, &QCheckBox::toggled, c, [onChange](bool b) { onChange(b); });
  return c;
}

QPushButton* button(const QString& text, std::function<void()> fn, bool primary) {
  auto* b = new QPushButton(text);
  if (primary) b->setProperty("primary", true);
  QObject::connect(b, &QPushButton::clicked, b, [fn]() { fn(); });
  return b;
}

QFrame* lineRule() {
  auto* f = new QFrame;
  f->setObjectName("grpsep");
  f->setFrameShape(QFrame::HLine);
  return f;
}

double docSnap() { return App::I().doc.value("settings").toObject().value("snap").toDouble(1); }
