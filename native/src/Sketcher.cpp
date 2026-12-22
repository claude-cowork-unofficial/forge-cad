#include "Sketcher.h"
#include "Doc.h"
#include "Overlay.h"
#include "Settings.h"
#include "Theme.h"
#include "UiKit.h"
#include "Viewer.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QRegularExpression>
#include <QStyle>
#include <cmath>

using sk2::P2;

namespace {
QJsonArray J(const P2& p) { return QJsonArray{r4(p.x()), r4(p.y())}; }
double len(const P2& p) { return std::hypot(p.x(), p.y()); }
const QColor BLUE("#3b9cff"), GRAY("#9aa6b2");
double distLine(const P2& p, const P2& a, const P2& b) {
  const P2 d = b - a;
  return std::fabs((p.x() - a.x()) * d.y() - (p.y() - a.y()) * d.x()) / std::max(1e-12, len(d));
}
}  // namespace

QVector<QPair<QString, P2>> sketchui::handles(const QJsonObject& e) {
  const QString t = e.value("t").toString();
  auto p = [&](const char* k) { return sk2::pt(e.value(k)); };
  if (t == "line" || t == "slot") return {{"a", p("a")}, {"b", p("b")}};
  if (t == "arc") return {{"a", p("a")}, {"b", p("b")}, {"m", p("m")}};
  if (t == "circle") return {{"c", p("c")}, {"r", p("c") + P2(e.value("r").toDouble(), 0)}};
  if (t == "rect") { const P2 a = p("a"), b = p("b"); return {{"00", a}, {"10", P2(b.x(), a.y())}, {"11", b}, {"01", P2(a.x(), b.y())}}; }
  if (t == "poly") { const double w = e.value("rot").toDouble() * M_PI / 180, r = e.value("r").toDouble(); return {{"c", p("c")}, {"v", p("c") + P2(r * std::cos(w), r * std::sin(w))}}; }
  return {};
}

QVector<P2> sketchui::curve(const QJsonObject& e, double stepDeg) {
  QVector<P2> out;
  for (const auto& s : sk2::segments(e)) {
    const auto pts = sk2::segPoints(s, stepDeg);
    for (int i = 0; i < pts.size(); i++) if (out.isEmpty() || i > 0 || sk2::dist(out.last(), pts[i]) > 1e-9) out << pts[i];
  }
  return out;
}

QString sketchui::entName(const QJsonObject& e) {
  static const QMap<QString, QString> N{{"line", "Line"}, {"arc", "Arc"}, {"circle", "Circle"}, {"rect", "Rectangle"}, {"poly", "Polygon"}, {"slot", "Slot"}};
  return N.value(e.value("t").toString(), "Curve");
}

static QJsonObject applyHandle(QJsonObject e, const QString& key, const P2& p) {
  const QString t = e.value("t").toString();
  if (t == "line" || t == "arc" || t == "slot") e[key] = J(p);
  else if (t == "circle") { if (key == "c") e["c"] = J(p); else e["r"] = r4(std::max(0.01, sk2::dist(p, sk2::pt(e.value("c"))))); }
  else if (t == "rect") {
    P2 a = sk2::pt(e.value("a")), b = sk2::pt(e.value("b"));
    (key[0] == '0' ? a : b).setX(p.x());
    (key[1] == '0' ? a : b).setY(p.y());
    e["a"] = J(a);
    e["b"] = J(b);
  } else if (t == "poly") {
    if (key == "c") e["c"] = J(p);
    else { const P2 d = p - sk2::pt(e.value("c")); e["r"] = r4(std::max(0.01, len(d))); e["rot"] = r4(std::atan2(d.y(), d.x()) * 180 / M_PI); }
  }
  return e;
}
static QJsonObject moveEnt(QJsonObject e, const P2& d) {
  for (const char* k : {"a", "b", "m", "c"}) if (e.value(k).isArray()) e[k] = J(sk2::pt(e.value(k)) + d);
  return e;
}

Sketcher::Sketcher(Viewer* v, QObject* parent) : QObject(parent), v_(v) {
  box_ = new QWidget(v);
  box_->setObjectName("sizebox");
  auto* l = new QHBoxLayout(box_);
  l->setContentsMargins(8, 4, 6, 4);
  l->setSpacing(6);
  boxLabel_ = new QLabel;
  boxEdit_ = new QLineEdit;
  boxEdit_->setFixedWidth(110);
  l->addWidget(boxLabel_);
  l->addWidget(boxEdit_);
  box_->hide();
  boxEdit_->installEventFilter(this);
}

// Enter and Esc belong to the size box while it is open; the window must not see them as well
bool Sketcher::eventFilter(QObject* o, QEvent* e) {
  if (o == boxEdit_ && e->type() == QEvent::KeyPress) {
    const int k = static_cast<QKeyEvent*>(e)->key();
    if (k == Qt::Key_Return || k == Qt::Key_Enter) { typed(boxEdit_->text()); return true; }
    if (k == Qt::Key_Escape) { hideSizeBox(); v_->setFocus(); return true; }
  }
  return QObject::eventFilter(o, e);
}

void Sketcher::begin(const QJsonObject& plane, const QJsonArray& ents, const gp_Pnt* focus) {
  active_ = true;
  planeJs_ = plane;
  P_ = sk2::planeOf(plane);
  ents_ = ents;
  undo_.clear();
  redo_.clear();
  clicks_.clear();
  sel_.clear();
  cur_ = {};
  cons_ = false;
  dragEnt_ = hoverEnt_ = -1;
  tool_ = ents.isEmpty() ? "line" : "select";
  savedCam_ = new Graphic3d_Camera(v_->camera());
  gp_Pnt c = P_.o;
  double span = 120;
  if (focus) c = *focus;
  if (!ents.isEmpty()) {
    QRectF box;
    for (const auto& e : ents) for (const auto& q : sketchui::curve(e.toObject(), 30)) box = box.isNull() ? QRectF(q, QSizeF(1e-6, 1e-6)) : box.united(QRectF(q, QSizeF(1e-6, 1e-6)));
    c = P_.at(box.center());
    span = std::max({40.0, box.width() * 1.5, box.height() * 1.7});
  }
  v_->lookAlong(P_.n, P_.y, c, span);
  v_->toolPress = [this](QMouseEvent* e) { return onPress(e); };
  v_->toolMove = [this](QMouseEvent* e) { return onMove(e); };
  v_->toolRelease = [this](QMouseEvent* e) { return onRelease(e); };
  v_->toolHover = [this](QMouseEvent* e) { onHover(e); };
  v_->overlay()->setLayer("sketchmode", [this](QPainter& p) { paint(p); });
  touch();
  emit toolChanged();
  tellHint();
}

void Sketcher::end() {
  if (!active_) return;
  active_ = false;
  hideSizeBox();
  v_->toolPress = v_->toolMove = v_->toolRelease = nullptr;
  v_->toolHover = nullptr;
  v_->overlay()->removeLayer("sketchmode");
  v_->overlay()->clearTag();
  v_->unsetCursor();
  if (!savedCam_.IsNull()) v_->goTo(savedCam_);
  savedCam_.Nullify();
}

void Sketcher::lookStraight() {
  const Handle(Graphic3d_Camera) c = v_->camera();
  gp_Pnt mid;
  if (!v_->hitPlane(v_->rect().center(), gp_Pln(P_.o, P_.n), mid)) mid = P_.o;
  v_->lookAlong(P_.n, P_.y, mid, std::max(5.0, v_->pixelSize(mid) * v_->height()));
}

void Sketcher::step() { undo_.push_back(ents_); if (undo_.size() > 200) undo_.removeFirst(); redo_.clear(); }
void Sketcher::touch() {
  region_ = sk2::buildProfiles(ents_);
  emit changed();
  v_->overlay()->update();
}
void Sketcher::undo() {
  if (!clicks_.isEmpty() && tool_ != "line") { endChain(); return; }
  if (undo_.isEmpty()) return;
  redo_.push_back(ents_);
  ents_ = undo_.takeLast();
  sel_.clear();
  clicks_.clear();
  hideSizeBox();
  touch();
  emit toolChanged();
}
void Sketcher::redo() {
  if (redo_.isEmpty()) return;
  undo_.push_back(ents_);
  ents_ = redo_.takeLast();
  sel_.clear();
  clicks_.clear();
  touch();
  emit toolChanged();
}

void Sketcher::setTool(const QString& t) {
  tool_ = t;
  clicks_.clear();
  sel_.clear();
  hideSizeBox();
  v_->overlay()->clearTag();
  v_->setCursor(t == "select" ? Qt::ArrowCursor : Qt::CrossCursor);
  v_->overlay()->update();
  emit toolChanged();
  tellHint();
}
void Sketcher::toggleConstruction() {
  if (!sel_.isEmpty()) {
    step();
    bool all = true;
    for (int i : sel_) all = all && ents_[i].toObject().value("cons").toBool();
    for (int i : sel_) { QJsonObject e = ents_[i].toObject(); if (all) e.remove("cons"); else e["cons"] = true; ents_[i] = e; }
    touch();
  } else cons_ = !cons_;
  emit toolChanged();
}
void Sketcher::setSides(int n) { sides_ = std::max(3, std::min(60, n)); v_->overlay()->update(); }

void Sketcher::deleteSelected() {
  if (sel_.isEmpty()) return;
  step();
  QJsonArray keep;
  for (int i = 0; i < ents_.size(); i++) if (!sel_.contains(i)) keep.append(ents_[i]);
  ents_ = keep;
  sel_.clear();
  touch();
  emit toolChanged();
}
void Sketcher::patchSelected(const QJsonObject& patch, bool newStep) {
  const int i = selected();
  if (i < 0) return;
  if (newStep) step();
  QJsonObject e = ents_[i].toObject();
  for (auto it = patch.begin(); it != patch.end(); ++it) e[it.key()] = it.value();
  ents_[i] = e;
  touch();
}

bool Sketcher::escape() {
  if (box_->isVisible()) { hideSizeBox(); v_->setFocus(); return true; }
  if (!clicks_.isEmpty()) { endChain(); return true; }
  if (!sel_.isEmpty()) { sel_.clear(); v_->overlay()->update(); emit toolChanged(); return true; }
  if (tool_ != "select") { setTool("select"); return true; }
  return false;
}
void Sketcher::endChain() { clicks_.clear(); hideSizeBox(); v_->overlay()->clearTag(); v_->overlay()->update(); tellHint(); }

QPointF Sketcher::screen(const P2& p) const { return v_->overlay()->at(P_.at(p)); }

// Where the mouse is on the sketch plane, pulled onto nearby points, the grid, and straight lines
Sketcher::Cursor Sketcher::cursorAt(const QPoint& pos, int skip) {
  Cursor c;
  gp_Pnt hit;
  if (!v_->hitPlane(pos, gp_Pln(P_.o, P_.n), hit)) return c;
  c.ok = true;
  c.p = P_.to2(hit);
  v_->overlay()->syncCamera();
  double bd = 11;
  bool found = false;
  auto tryPt = [&](const P2& q, const QString& name) {
    const QPointF s = screen(q);
    const double d = std::hypot(s.x() - pos.x(), s.y() - pos.y());
    if (d < bd) { bd = d; c.p = q; c.snap = name; found = true; }
  };
  for (const auto& q : clicks_) tryPt(q, "End point");
  for (int i = 0; i < ents_.size(); i++) {
    if (i == skip) continue;
    const QJsonObject e = ents_[i].toObject();
    for (const auto& q : sk2::snapPoints(e)) tryPt(q, "Point");
    if (e.value("t").toString() == "line") tryPt((sk2::pt(e.value("a")) + sk2::pt(e.value("b"))) / 2, "Middle");
  }
  tryPt(P2(0, 0), "Center");
  if (found) return c;
  const double s = docSnap();
  const P2 raw = c.p;
  c.p = P2(snapTo(raw.x(), s), snapTo(raw.y(), s));
  if ((tool_ == "line" && !clicks_.isEmpty()) || ((tool_ == "slot" || tool_ == "arc") && clicks_.size() == 1)) {
    const P2 a = clicks_.last(), d = c.p - a;
    const double ang = std::fabs(std::atan2(d.y(), d.x()) * 180 / M_PI);
    if (d.y() != 0 && (ang < 3 || ang > 177)) c.p.setY(a.y());
    else if (d.x() != 0 && std::fabs(ang - 90) < 3) c.p.setX(a.x());
    if (len(c.p - a) > 1e-9) { if (std::fabs(c.p.y() - a.y()) < 1e-9) c.snap = "Horizontal"; else if (std::fabs(c.p.x() - a.x()) < 1e-9) c.snap = "Vertical"; }
  }
  return c;
}

QVector<QJsonObject> Sketcher::draft() const {
  if (!cur_.ok || clicks_.isEmpty()) return {};
  const P2 q = cur_.p, a = clicks_[0];
  auto mk = [this](QJsonObject o) { if (cons_) o["cons"] = true; return QVector<QJsonObject>{o}; };
  const QJsonObject guide{{"t", "line"}, {"a", J(a)}, {"b", J(q)}, {"cons", true}};
  if (tool_ == "line") return mk({{"t", "line"}, {"a", J(clicks_.last())}, {"b", J(q)}});
  if (tool_ == "rect") return mk({{"t", "rect"}, {"a", J(a)}, {"b", J(q)}});
  if (tool_ == "crect") return mk({{"t", "rect"}, {"a", J(a * 2 - q)}, {"b", J(q)}});
  if (tool_ == "circle") return mk({{"t", "circle"}, {"c", J(a)}, {"r", r4(len(q - a))}});
  if (tool_ == "poly") return mk({{"t", "poly"}, {"c", J(a)}, {"r", r4(len(q - a))}, {"n", sides_}, {"rot", r4(std::atan2(q.y() - a.y(), q.x() - a.x()) * 180 / M_PI)}});
  if (tool_ == "arc") { if (clicks_.size() == 1) return {guide}; return mk({{"t", "arc"}, {"a", J(a)}, {"b", J(clicks_[1])}, {"m", J(q)}}); }
  if (tool_ == "slot") {
    if (clicks_.size() == 1) return {guide};
    const double w = 2 * distLine(q, a, clicks_[1]);
    if (w > 1e-6) return mk({{"t", "slot"}, {"a", J(a)}, {"b", J(clicks_[1])}, {"w", r4(w)}});
  }
  return {};
}

void Sketcher::push(const QJsonObject& e) { step(); ents_.append(e); touch(); }

static bool tooSmall(const QJsonObject& e) {
  const QString t = e.value("t").toString();
  if (t == "circle" || t == "poly") return e.value("r").toDouble() < 1e-3;
  const P2 a = sk2::pt(e.value("a")), b = sk2::pt(e.value("b"));
  if (t == "rect") return std::fabs(a.x() - b.x()) < 1e-3 || std::fabs(a.y() - b.y()) < 1e-3;
  return len(a - b) < 1e-3;
}

void Sketcher::place(const P2& p) {
  cur_.ok = true;
  cur_.p = p;
  const int need = tool_ == "arc" || tool_ == "slot" ? 2 : 1;
  if (tool_ == "line") {
    if (!clicks_.isEmpty()) {
      if (len(p - clicks_.last()) < 1e-6) { endChain(); return; }
      const P2 first = clicks_[0];
      push(draft()[0]);
      if (clicks_.size() > 1 && len(p - first) < 1e-6) { endChain(); return; }  // the loop is closed
    }
    clicks_ << p;
  } else if (clicks_.size() < need) {
    if (clicks_.isEmpty() || len(p - clicks_.last()) > 1e-6) clicks_ << p;
  } else {
    const auto d = draft();
    if (d.isEmpty() || tooSmall(d[0])) return;
    push(d[0]);
    clicks_.clear();
  }
  hideSizeBox();
  tellHint();
  v_->overlay()->update();
}

// ---------- mouse ----------
int Sketcher::entAt(const QPoint& pos) const {
  int best = -1;
  double bd = 8;
  for (int i = 0; i < ents_.size(); i++) {
    const auto pts = sketchui::curve(ents_[i].toObject());
    for (int k = 0; k + 1 < pts.size(); k++) {
      const QPointF a = screen(pts[k]), b = screen(pts[k + 1]), d = b - a, q = QPointF(pos) - a;
      const double l2 = d.x() * d.x() + d.y() * d.y();
      const double t = l2 > 0 ? std::max(0.0, std::min(1.0, (q.x() * d.x() + q.y() * d.y()) / l2)) : 0;
      const double r = std::hypot(q.x() - t * d.x(), q.y() - t * d.y());
      if (r < bd) { bd = r; best = i; }
    }
  }
  return best;
}
bool Sketcher::handleAt(const QPoint& pos, int& ent, QString& key) const {
  double bd = 10;
  bool ok = false;
  for (int i = 0; i < ents_.size(); i++)
    for (const auto& h : sketchui::handles(ents_[i].toObject())) {
      const QPointF s = screen(h.second);
      double d = std::hypot(s.x() - pos.x(), s.y() - pos.y());
      if (sel_.contains(i)) d -= 2;
      if (d < bd) { bd = d; ent = i; key = h.first; ok = true; }
    }
  return ok;
}

bool Sketcher::onPress(QMouseEvent* e) {
  pressPos_ = e->position().toPoint();
  if (e->button() == Qt::RightButton) { rightDown_ = true; if (!clicks_.isEmpty()) endChain(); return false; }
  if (e->button() != Qt::LeftButton || (e->modifiers() & Qt::AltModifier)) return false;
  if (v_->pick(pressPos_).cube) return false;
  v_->overlay()->syncCamera();
  if (tool_ == "select") {
    int i = -1;
    QString key;
    const bool onHandle = handleAt(pressPos_, i, key);
    if (!onHandle) i = entAt(pressPos_);
    const bool add = e->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier);
    if (i < 0) { if (!sel_.isEmpty() && !add) { sel_.clear(); emit toolChanged(); } v_->overlay()->update(); return true; }
    if (add) { if (sel_.contains(i)) sel_.remove(i); else sel_.insert(i); }
    else if (!sel_.contains(i) || sel_.size() == 1) sel_ = {i};
    emit toolChanged();
    dragEnt_ = i;
    dragKey_ = onHandle && !add ? key : QString();
    dragOrig_ = ents_[i].toObject();
    dragAll_ = ents_;
    dragMoved_ = false;
    dragMates_.clear();
    if (!dragKey_.isEmpty()) {
      P2 at;
      for (const auto& h : sketchui::handles(dragOrig_)) if (h.first == dragKey_) at = h.second;
      for (int k = 0; k < ents_.size(); k++) {
        if (k == i) continue;
        const QString t = ents_[k].toObject().value("t").toString();
        if (t != "line" && t != "arc") continue;
        for (const auto& h : sketchui::handles(ents_[k].toObject())) if (h.first != "m" && sk2::dist(h.second, at) < 1e-6) dragMates_ << qMakePair(qMakePair(k, h.first), 0);
      }
    }
    gp_Pnt hit;
    if (v_->hitPlane(pressPos_, gp_Pln(P_.o, P_.n), hit)) dragFrom_ = P_.to2(hit);
    v_->overlay()->update();
    return true;
  }
  const Cursor c = cursorAt(pressPos_);
  if (c.ok) place(c.p);
  return true;
}

bool Sketcher::onMove(QMouseEvent* e) {
  const QPoint pos = e->position().toPoint();
  if (dragEnt_ < 0) {
    // press, drag and release draws a shape in one go
    onHover(e);
    return true;
  }
  if (!dragMoved_ && (pos - pressPos_).manhattanLength() < 4) return true;
  if (!dragMoved_) { step(); dragMoved_ = true; }
  if (!dragKey_.isEmpty()) {
    int skip = dragEnt_;
    const Cursor c = cursorAt(pos, skip);
    if (!c.ok) return true;
    cur_ = c;
    ents_[dragEnt_] = applyHandle(dragOrig_, dragKey_, c.p);
    for (const auto& m : dragMates_) ents_[m.first.first] = applyHandle(dragAll_[m.first.first].toObject(), m.first.second, c.p);
  } else {
    gp_Pnt hit;
    if (!v_->hitPlane(pos, gp_Pln(P_.o, P_.n), hit)) return true;
    const P2 p = P_.to2(hit);
    const double s = docSnap();
    const P2 d(snapTo(p.x() - dragFrom_.x(), s), snapTo(p.y() - dragFrom_.y(), s));
    for (int i : sel_) ents_[i] = moveEnt(dragAll_[i].toObject(), d);
  }
  touch();
  v_->overlay()->setTag(pos, liveSize());
  return true;
}

bool Sketcher::onRelease(QMouseEvent* e) {
  const QPoint pos = e->position().toPoint();
  if (dragEnt_ >= 0) {
    dragEnt_ = -1;
    v_->overlay()->clearTag();
    if (dragMoved_) emit toolChanged();
    return true;
  }
  if (tool_ != "select" && !clicks_.isEmpty() && e->button() == Qt::LeftButton && (pos - pressPos_).manhattanLength() > 12) {
    const Cursor c = cursorAt(pos);
    if (c.ok) place(c.p);
  }
  return true;
}

void Sketcher::onHover(QMouseEvent* e) {
  const QPoint pos = e->position().toPoint();
  lastPos_ = pos;
  v_->overlay()->syncCamera();
  if (tool_ == "select") {
    int i = -1;
    QString key;
    const bool h = handleAt(pos, i, key);
    if (!h) i = entAt(pos);
    v_->setCursor(h ? Qt::OpenHandCursor : i >= 0 ? Qt::SizeAllCursor : Qt::ArrowCursor);
    if (i != hoverEnt_) { hoverEnt_ = i; v_->overlay()->update(); }
    return;
  }
  v_->setCursor(Qt::CrossCursor);
  cur_ = cursorAt(pos);
  if (!box_->isVisible()) v_->overlay()->setTag(pos, liveSize());
  v_->overlay()->update();
}

// ---------- typed sizes ----------
QString Sketcher::sizeLabel() const {
  if (clicks_.isEmpty()) return {};
  if (tool_ == "line") return "Length, angle";
  if (tool_ == "rect" || tool_ == "crect") return "Width, height";
  if (tool_ == "circle" || tool_ == "poly") return "Diameter";
  if (tool_ == "slot") return clicks_.size() == 1 ? "Length" : "Width";
  if (tool_ == "arc") return clicks_.size() == 1 ? "Distance" : QString();
  return {};
}
QString Sketcher::liveSize() const {
  const Settings& S = Settings::get();
  auto describe = [&](const QJsonObject& e) -> QString {
    const QString t = e.value("t").toString();
    const P2 a = sk2::pt(e.value("a")), b = sk2::pt(e.value("b"));
    if (t == "line") { double w = std::atan2(b.y() - a.y(), b.x() - a.x()) * 180 / M_PI; return S.len(len(b - a)) + "  " + fmtNum(w, 1) + QChar(0x00B0); }
    if (t == "rect") return S.len(std::fabs(b.x() - a.x())) + " x " + S.len(std::fabs(b.y() - a.y()));
    if (t == "circle" || t == "poly") return QString(QChar(0x00D8)) + " " + S.len(2 * e.value("r").toDouble());
    if (t == "slot") return S.len(len(b - a)) + ", width " + S.len(e.value("w").toDouble());
    if (t == "arc") { P2 c; if (sk2::arcCenter(a, sk2::pt(e.value("m")), b, c)) return "Radius " + S.len(sk2::dist(a, c)); }
    return {};
  };
  if (dragEnt_ >= 0) return describe(ents_[dragEnt_].toObject());
  const auto d = draft();
  if (!d.isEmpty()) return describe(d[0]) + (cur_.snap.isEmpty() ? QString() : "\n" + cur_.snap);
  return cur_.snap;
}
bool Sketcher::typeKey(const QString& text) {
  if (!active_ || sizeLabel().isEmpty() || box_->isVisible()) return false;
  static const QRegularExpression first("^[0-9.(\\-]$");
  if (!first.match(text).hasMatch()) return false;
  showSizeBox(lastPos_);
  boxEdit_->setText(text);
  return true;
}
void Sketcher::showSizeBox(const QPoint& pos) {
  boxLabel_->setText(sizeLabel());
  box_->adjustSize();
  box_->move(std::min(v_->width() - box_->width() - 6, pos.x() + 18), std::min(v_->height() - box_->height() - 6, pos.y() + 18));
  boxEdit_->setProperty("bad", false);
  box_->show();
  box_->raise();
  boxEdit_->setFocus();
  v_->overlay()->clearTag();
}
void Sketcher::hideSizeBox() { if (box_->isVisible()) { box_->hide(); v_->setFocus(); } }

void Sketcher::typed(const QString& text) {
  if (clicks_.isEmpty()) { hideSizeBox(); return; }
  const Settings& S = Settings::get();
  QVector<double> v;
  static const QRegularExpression split("[,;x]"), letters("[A-Za-z_]");
  try {
    for (const QString& part : text.split(split, Qt::SkipEmptyParts)) {
      double n = evalExpr(part.trimmed(), App::I().params);
      if (S.units == "in" && !letters.match(part).hasMatch() && !(tool_ == "line" && v.size() == 1)) n = S.fromDisplay(n);
      v << n;
    }
  } catch (const std::exception&) { v.clear(); }
  if (v.isEmpty() || !std::isfinite(v[0])) {
    boxEdit_->setProperty("bad", true);
    boxEdit_->style()->unpolish(boxEdit_);
    boxEdit_->style()->polish(boxEdit_);
    return;
  }
  const P2 a = clicks_.last(), d = cur_.p - a;
  const double L = len(d);
  const P2 u = L > 1e-9 ? d / L : P2(1, 0);
  P2 p = a;
  if (tool_ == "line" || (clicks_.size() == 1 && (tool_ == "slot" || tool_ == "arc"))) {
    p = v.size() > 1 ? a + P2(std::cos(v[1] * M_PI / 180), std::sin(v[1] * M_PI / 180)) * v[0] : a + u * v[0];
  } else if (tool_ == "rect" || tool_ == "crect") {
    const double w = v[0], h = v.size() > 1 ? v[1] : v[0], k = tool_ == "crect" ? 0.5 : 1;
    p = a + P2((d.x() < 0 ? -1 : 1) * w * k, (d.y() < 0 ? -1 : 1) * h * k);
  } else if (tool_ == "circle" || tool_ == "poly") p = a + u * (v[0] / 2);
  else if (tool_ == "slot") { const P2 t = clicks_[1] - clicks_[0]; const double l = std::max(1e-9, len(t)); p = clicks_[1] + P2(-t.y(), t.x()) / l * (v[0] / 2); }
  hideSizeBox();
  place(p);
  v_->setFocus();
}

void Sketcher::tellHint() {
  static const QMap<QString, QStringList> H{
      {"line", {"Click where the line starts.", "Click the next point, or type a length and press Enter. Right-click or Esc ends the chain."}},
      {"rect", {"Click one corner.", "Click the opposite corner, or type width, height and press Enter."}},
      {"crect", {"Click the center.", "Click a corner, or type width, height and press Enter."}},
      {"circle", {"Click the center.", "Click the edge, or type the diameter and press Enter."}},
      {"poly", {"Click the center.", "Click a corner, or type the diameter and press Enter."}},
      {"arc", {"Click where the arc starts.", "Click where it ends.", "Click a point the arc passes through."}},
      {"slot", {"Click the first end.", "Click the second end, or type the length.", "Move out to set the width and click, or type it."}},
      {"select", {"Drag points or curves to change them. Del deletes. Click a curve to type exact sizes."}}};
  const QStringList l = H.value(tool_);
  if (!l.isEmpty()) emit hintChanged(l[std::min<int>(int(clicks_.size()), int(l.size()) - 1)] + "   Alt+drag turns the view.");
}

// ---------- drawing ----------
void Sketcher::paint(QPainter& p) {
  Overlay* o = v_->overlay();
  // grid, as fine as fits
  gp_Pnt mid;
  if (!v_->hitPlane(v_->rect().center(), gp_Pln(P_.o, P_.n), mid)) mid = P_.o;
  const double px = v_->pixelSize(mid);
  double cell = std::pow(10, std::ceil(std::log10(px * 9)));
  if (cell / 2 > px * 9) cell /= 2;
  const P2 c = P_.to2(mid);
  const int n = std::min(150, int(std::ceil(std::max(v_->width(), v_->height()) * px * 0.75 / cell)));
  const int cx = int(std::round(c.x() / cell)), cy = int(std::round(c.y() / cell));
  auto line = [&](const P2& a, const P2& b, const QPen& pen) { QPointF s, t; if (o->project(P_.at(a), s) && o->project(P_.at(b), t)) { p.setPen(pen); p.drawLine(s, t); } };
  const bool dk = Theme::dark();
  const QColor mi = dk ? QColor(160, 190, 220, 38) : QColor(60, 100, 150, 45), ma = dk ? QColor(160, 190, 220, 85) : QColor(60, 100, 150, 100);
  p.setRenderHint(QPainter::Antialiasing, false);
  for (int i = -n; i <= n; i++) {
    const int gx = cx + i, gy = cy + i;
    line(P2(gx * cell, (cy - n) * cell), P2(gx * cell, (cy + n) * cell), QPen(gx % 5 ? mi : ma, 1));
    line(P2((cx - n) * cell, gy * cell), P2((cx + n) * cell, gy * cell), QPen(gy % 5 ? mi : ma, 1));
  }
  p.setRenderHint(QPainter::Antialiasing, true);
  const double ax = 60 * px;
  line(P2(0, 0), P2(ax, 0), QPen(QColor("#e5484d"), 2.4));
  line(P2(0, 0), P2(0, ax), QPen(QColor("#30a46c"), 2.4));
  // closed shapes
  for (const auto& pr : region_.profiles) {
    QPainterPath path;
    path.setFillRule(Qt::OddEvenFill);
    auto add = [&](int li) { QPolygonF q; for (const auto& s : region_.loops[li].poly) q << screen(s); path.addPolygon(q); path.closeSubpath(); };
    add(pr.outer);
    for (int h : pr.holes) add(h);
    p.fillPath(path, QColor(59, 156, 255, 52));
  }
  auto draw = [&](const QJsonObject& e, const QPen& pen) {
    QVector<gp_Pnt> pts;
    for (const auto& q : sketchui::curve(e)) pts << P_.at(q);
    o->polyline(p, pts, pen);
  };
  const QColor acc = Theme::accent();
  for (int i = 0; i < ents_.size(); i++) {
    const QJsonObject e = ents_[i].toObject();
    const bool s = sel_.contains(i), hv = tool_ == "select" && i == hoverEnt_;
    QPen pen(s ? acc : e.value("cons").toBool() ? GRAY : BLUE, s ? 3.4 : hv ? 3.2 : 2.3);
    pen.setCapStyle(Qt::RoundCap);
    if (e.value("cons").toBool()) pen.setDashPattern({4, 3});
    draw(e, pen);
  }
  for (const auto& e : draft()) {
    QPen pen(e.value("cons").toBool() ? GRAY : acc, 2.4);
    if (e.value("cons").toBool()) pen.setDashPattern({4, 3});
    draw(e, pen);
  }
  // points
  const bool sel = tool_ == "select";
  p.setPen(QPen(QColor(20, 24, 28), 1.2));
  for (int i = 0; i < ents_.size(); i++)
    for (const auto& h : sketchui::handles(ents_[i].toObject())) {
      if (!sel && (h.first == "r" || h.first == "m" || h.first == "v")) continue;
      p.setBrush(sel_.contains(i) ? acc : sel ? QColor(255, 255, 255) : BLUE);
      const double r = sel ? 4.5 : 3;
      p.drawEllipse(screen(h.second), r, r);
    }
  for (const auto& q : clicks_) { p.setBrush(acc); p.drawEllipse(screen(q), 4, 4); }
  if (cur_.ok && !sel) {
    const QPointF s = screen(cur_.p);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(cur_.snap.isEmpty() ? QColor(230, 235, 240) : acc, 1.8));
    if (cur_.snap.isEmpty()) p.drawEllipse(s, 3, 3); else p.drawRect(QRectF(s.x() - 6, s.y() - 6, 12, 12));
  }
  // the selected curve shows its size
  if (const int i = selected(); i >= 0 && dragEnt_ < 0) {
    const QJsonObject e = ents_[i].toObject();
    const auto pts = sketchui::curve(e);
    const QString t = e.value("t").toString();
    const Settings& S = Settings::get();
    if (!pts.isEmpty()) {
      const P2 a = sk2::pt(e.value("a")), b = sk2::pt(e.value("b"));
      if (t == "rect") {
        o->label(p, screen(P2((a.x() + b.x()) / 2, std::min(a.y(), b.y()))) + QPointF(-20, 10), S.len(std::fabs(a.x() - b.x())));
        o->label(p, screen(P2(std::max(a.x(), b.x()), (a.y() + b.y()) / 2)) + QPointF(10, -10), S.len(std::fabs(a.y() - b.y())));
      } else if (t == "circle" || t == "poly") o->label(p, screen(sk2::pt(e.value("c"))) + QPointF(8, 8), QString(QChar(0x00D8)) + " " + S.len(2 * e.value("r").toDouble()));
      else if (t == "line" || t == "slot") o->label(p, screen((a + b) / 2) + QPointF(10, 8), S.len(len(a - b)));
      else if (t == "arc") { P2 cc; if (sk2::arcCenter(a, sk2::pt(e.value("m")), b, cc)) o->label(p, screen(sk2::pt(e.value("m"))) + QPointF(10, 8), "R " + S.len(sk2::dist(a, cc))); }
    }
  }
}
