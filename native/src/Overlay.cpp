#include "Overlay.h"
#include "Theme.h"
#include "Viewer.h"

#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <V3d_View.hxx>
#include <cmath>
#include <gp_Ax2.hxx>

Overlay::Overlay(Viewer* v) : QWidget(v), viewer_(v) {
  setAttribute(Qt::WA_TransparentForMouseEvents);
  setAttribute(Qt::WA_NoSystemBackground);
  setFocusPolicy(Qt::NoFocus);
}

void Overlay::setLayer(const QString& key, Layer fn) { layers_[key] = std::move(fn); update(); }
void Overlay::removeLayer(const QString& key) { if (layers_.remove(key)) update(); }
void Overlay::clearGroup(const QString& prefix) {
  for (const auto& k : layers_.keys()) if (k.startsWith(prefix)) layers_.remove(k);
  setHandles(prefix, {});
}
void Overlay::setHandles(const QString& group, const QVector<OHandle>& h) {
  QVector<OHandle> keep;
  for (const auto& x : handles_) if (x.group != group) keep << x;
  for (auto x : h) { x.group = group; keep << x; }
  if (keep.isEmpty() && handles_.isEmpty()) return;
  handles_ = keep;
  hot_ = -1;
  update();
}
void Overlay::setTag(const QPoint& pos, const QString& text) {
  if (tag_ == text && tagPos_ == pos) return;
  tag_ = text;
  tagPos_ = pos;
  update();
}
void Overlay::setLegend(const QString& title, const QVector<QPair<double, QColor>>& stops, const QString& left, const QString& right, const QString& note) {
  legendTitle_ = title; legendStops_ = stops; legendLeft_ = left; legendRight_ = right; legendNote_ = note;
  update();
}

void Overlay::syncCamera() {
  if (viewer_->view().IsNull()) return;
  const Handle(Graphic3d_Camera)& cam = viewer_->view()->Camera();
  mvp_ = cam->ProjectionMatrix() * cam->OrientationMatrix();
}
bool Overlay::project(const gp_Pnt& p, QPointF& out) const {
  const Graphic3d_Vec4d q = mvp_ * Graphic3d_Vec4d(p.X(), p.Y(), p.Z(), 1.0);
  const double w = q.w();
  if (!(w > 1e-9)) { out = QPointF(-1e5, -1e5); return false; }
  out = QPointF((q.x() / w * 0.5 + 0.5) * width(), (0.5 - q.y() / w * 0.5) * height());
  return true;
}

void Overlay::polyline(QPainter& p, const QVector<gp_Pnt>& pts, const QPen& pen) const {
  p.setPen(pen);
  QPolygonF poly;
  for (const auto& q : pts) {
    QPointF s;
    if (project(q, s)) poly << s;
    else { if (poly.size() > 1) p.drawPolyline(poly); poly.clear(); }
  }
  if (poly.size() > 1) p.drawPolyline(poly);
}

void Overlay::label(QPainter& p, const QPointF& at, const QString& text, const QColor& back, const QColor& fore) const {
  if (text.isEmpty()) return;
  QFont f = font();
  f.setPixelSize(12);
  f.setBold(true);
  p.setFont(f);
  const QStringList lines = text.split('\n');
  double w = 0;
  const QFontMetricsF fm(f);
  for (const auto& l : lines) w = std::max(w, fm.horizontalAdvance(l));
  QRectF r(at.x(), at.y(), w + 14, lines.size() * fm.height() + 8);
  r.moveLeft(std::max(4.0, std::min(r.left(), width() - r.width() - 4)));
  r.moveTop(std::max(4.0, std::min(r.top(), height() - r.height() - 4)));
  p.setPen(Qt::NoPen);
  p.setBrush(back);
  p.drawRoundedRect(r, 5, 5);
  p.setPen(fore);
  p.drawText(r.adjusted(7, 4, -7, -4), Qt::AlignLeft | Qt::AlignVCenter, text);
}

void Overlay::arrowEnds(const OHandle& h, QPointF& a, QPointF& b) const {
  a = at(h.p);
  // direction on screen, from a short step along the axis
  const double step = std::max(1e-3, viewer_->pixelSize(h.p) * 40);
  QPointF d = at(h.p.Translated(gp_Vec(h.dir) * step)) - a;
  const double L = std::hypot(d.x(), d.y());
  if (L < 1e-6) d = QPointF(0, -1); else d /= L;
  b = a + d * (h.size * std::max(0.55, std::min(1.0, L / 40)));  // shorter when it points at you, never gone
}
QVector<QPointF> Overlay::ringPoints(const OHandle& h) const {
  QVector<QPointF> out;
  const gp_Ax2 ax(h.p, h.dir);
  for (int i = 0; i <= 72; i++) {
    const double t = i * M_PI / 36;
    out << at(h.p.Translated(gp_Vec(ax.XDirection()) * (h.size * std::cos(t)) + gp_Vec(ax.YDirection()) * (h.size * std::sin(t))));
  }
  return out;
}

static double segDist(const QPointF& p, const QPointF& a, const QPointF& b) {
  const QPointF d = b - a;
  const double l2 = d.x() * d.x() + d.y() * d.y();
  double t = l2 > 0 ? ((p.x() - a.x()) * d.x() + (p.y() - a.y()) * d.y()) / l2 : 0;
  t = std::max(0.0, std::min(1.0, t));
  return std::hypot(p.x() - a.x() - t * d.x(), p.y() - a.y() - t * d.y());
}

bool Overlay::crowded(const OHandle& h) const {
  if (h.needPx <= 0) return false;
  const QPointF d = at(h.p) - at(h.from);
  return std::hypot(d.x(), d.y()) < h.needPx;
}
// does the part's own box stand between the handle and the eye?
bool Overlay::behind(const OHandle& h) const {
  if (!h.boxed) return false;
  const Handle(Graphic3d_Camera)& cam = viewer_->view()->Camera();
  const gp_Vec d = cam->ProjectionType() == Graphic3d_Camera::Projection_Orthographic ? gp_Vec(cam->Direction()).Reversed() : gp_Vec(h.p, cam->Eye());
  double t0 = 1e-4, t1 = 1e9;
  for (int a = 1; a <= 3; a++) {
    const double o = h.p.Coord(a), v = d.Coord(a), eps = (h.hi.Coord(a) - h.lo.Coord(a)) * 0.02, lo = h.lo.Coord(a) + eps, hi = h.hi.Coord(a) - eps;
    if (std::fabs(v) < 1e-12) { if (o < lo || o > hi) return false; continue; }
    double p = (lo - o) / v, q = (hi - o) / v;
    if (p > q) std::swap(p, q);
    t0 = std::max(t0, p);
    t1 = std::min(t1, q);
  }
  return t0 < t1;
}

int Overlay::hit(const QPoint& pos) const {
  int best = -1;
  double bd = 1e9;
  for (int i = int(handles_.size()) - 1; i >= 0; i--) {
    const OHandle& h = handles_[i];
    if (crowded(h)) continue;
    double d = 1e9, reach = 0;
    if (h.kind == OHandle::Arrow) {
      QPointF a, b;
      arrowEnds(h, a, b);
      d = segDist(pos, a + (b - a) * 0.35, b);
      reach = 10;
    } else if (h.kind == OHandle::Ring) {
      const auto pts = ringPoints(h);
      for (int k = 0; k + 1 < pts.size(); k++) d = std::min(d, segDist(pos, pts[k], pts[k + 1]));
      d += 3;  // the other handles win where they overlap the ring
      reach = 10;
    } else {
      const QPointF c = at(h.p);
      d = std::hypot(c.x() - pos.x(), c.y() - pos.y());
      reach = h.size + 5;
      if (behind(h)) { d += 4; reach -= 1; }
    }
    if (d <= reach && d < bd) { bd = d; best = i; }
  }
  return best;
}

bool Overlay::press(QMouseEvent* e) {
  syncCamera();
  const int i = hit(e->position().toPoint());
  if (i < 0) return false;
  active_ = i;
  activeHandle_ = handles_[i];  // a copy: a tool may set new handles while dragging
  moved_ = false;
  pressPos_ = e->position().toPoint();
  if (activeHandle_.start) activeHandle_.start(e);
  update();
  return true;
}
void Overlay::drag(QMouseEvent* e) {
  if (active_ < 0) return;
  if (!moved_ && (e->position().toPoint() - pressPos_).manhattanLength() < 3) return;
  moved_ = true;
  if (auto fn = activeHandle_.move) fn(e);
}
void Overlay::release(QMouseEvent*) {
  if (active_ < 0) return;
  active_ = -1;
  auto fn = activeHandle_.end;
  const bool m = moved_;
  activeHandle_ = OHandle();
  clearTag();
  if (fn) fn(m);
  update();
}
bool Overlay::hover(const QPoint& pos) {
  const int i = hit(pos);
  if (i != hot_) { hot_ = i; update(); }
  if (i >= 0) { if (!handles_[i].tip.isEmpty()) setTag(pos, handles_[i].tip); viewer_->setCursor(handles_[i].cursor); hovering_ = true; }
  else if (hovering_) { hovering_ = false; clearTag(); viewer_->unsetCursor(); }
  return i >= 0;
}

void Overlay::paintEvent(QPaintEvent*) {
  syncCamera();
  QPainter p(this);
  p.setRenderHint(QPainter::Antialiasing);
  for (auto it = layers_.cbegin(); it != layers_.cend(); ++it) { p.save(); it.value()(p); p.restore(); }
  for (int i = 0; i < handles_.size(); i++) {
    const OHandle& h = handles_[i];
    const bool hot = i == hot_ || i == active_;
    if (crowded(h)) continue;
    p.setOpacity(!hot && behind(h) ? 0.28 : 1);
    const QColor c = hot ? Theme::accent() : h.color;
    const QPen edge(QColor(20, 24, 28), 1.4);
    if (h.kind == OHandle::Arrow) {
      QPointF a, b;
      arrowEnds(h, a, b);
      const QPointF d = (b - a) / std::max(1e-6, std::hypot(b.x() - a.x(), b.y() - a.y())), n(-d.y(), d.x());
      const QPointF base = b - d * 14;
      p.setPen(QPen(QColor(20, 24, 28), 6.5, Qt::SolidLine, Qt::RoundCap));
      p.drawLine(a, base);
      p.setPen(QPen(c, 4, Qt::SolidLine, Qt::RoundCap));
      p.drawLine(a, base);
      p.setPen(edge);
      p.setBrush(c);
      p.drawPolygon(QPolygonF{b, base + n * 7.5, base - n * 7.5});
    } else if (h.kind == OHandle::Ring) {
      const QPolygonF pts(ringPoints(h));
      p.setBrush(Qt::NoBrush);
      p.setPen(QPen(QColor(20, 24, 28, 150), hot ? 5.5 : 4));
      p.drawPolyline(pts);
      p.setPen(QPen(c, hot ? 3.5 : 2.2));
      p.drawPolyline(pts);
    } else {
      const QPointF q = at(h.p);
      const double r = h.size + (hot ? 1.5 : 0);
      p.setPen(edge);
      p.setBrush(c);
      if (h.kind == OHandle::Square) p.drawRect(QRectF(q.x() - r, q.y() - r, 2 * r, 2 * r));
      else p.drawEllipse(q, r, r);
      if (h.kind == OHandle::Move) {  // four small arrows
        p.setPen(QPen(QColor(20, 24, 28), 1.6));
        for (int k = 0; k < 4; k++) {
          const QPointF d(k == 0 ? 1 : k == 1 ? -1 : 0, k == 2 ? 1 : k == 3 ? -1 : 0), n(-d.y(), d.x());
          const QPointF t = q + d * (r - 2.5);
          p.drawLine(q, t);
          p.drawLine(t, t - d * 3 + n * 2.6);
          p.drawLine(t, t - d * 3 - n * 2.6);
        }
      }
    }
  }
  p.setOpacity(1);
  if (!tag_.isEmpty()) label(p, QPointF(tagPos_) + QPointF(16, 14), tag_);
  if (!legendStops_.isEmpty()) {
    const QRectF box(14, height() - (legendNote_.isEmpty() ? 74 : 92), 270, legendNote_.isEmpty() ? 60 : 78);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(24, 28, 33, 225));
    p.drawRoundedRect(box, 7, 7);
    QFont f = font();
    f.setPixelSize(12);
    f.setBold(true);
    p.setFont(f);
    p.setPen(Qt::white);
    p.drawText(box.adjusted(10, 7, -10, 0), Qt::AlignLeft | Qt::AlignTop, legendTitle_);
    QLinearGradient g(box.left() + 10, 0, box.right() - 10, 0);
    for (const auto& s : legendStops_) g.setColorAt(s.first, s.second);
    p.setPen(Qt::NoPen);
    p.setBrush(g);
    p.drawRoundedRect(QRectF(box.left() + 10, box.top() + 26, box.width() - 20, 10), 3, 3);
    f.setBold(false);
    f.setPixelSize(11);
    p.setFont(f);
    p.setPen(QColor(215, 221, 227));
    const QRectF ends(box.left() + 10, box.top() + 39, box.width() - 20, 16);
    p.drawText(ends, Qt::AlignLeft | Qt::AlignVCenter, legendLeft_);
    p.drawText(ends, Qt::AlignRight | Qt::AlignVCenter, legendRight_);
    if (!legendNote_.isEmpty()) p.drawText(ends.translated(0, 17), Qt::AlignLeft | Qt::AlignVCenter, legendNote_);
  }
}
