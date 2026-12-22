// Drawing layer over the 3D view: sketch curves, size tags, legends and the handles that are
// dragged with the mouse. It never takes mouse events itself; the viewer asks it first.
#pragma once
#include <QColor>
#include <QMap>
#include <QMouseEvent>
#include <QPointF>
#include <QVector>
#include <QWidget>
#include <functional>
#include <gp_Dir.hxx>
#include <gp_Pnt.hxx>
#include <Graphic3d_Mat4d.hxx>

class QPainter;
class Viewer;

struct OHandle {
  enum Kind { Dot, Square, Arrow, Ring, Move };
  Kind kind = Dot;
  QString group = "tool";
  gp_Pnt p;
  gp_Dir dir{0, 0, 1};       // arrow direction, ring normal
  double size = 7;           // pixels (radius of a dot, half side of a square, length of an arrow); ring: mm
  QColor color{255, 255, 255};
  QString tip;               // shown while hovering
  Qt::CursorShape cursor = Qt::PointingHandCursor;
  // handles around a part: its box dims the ones behind it, and crowded ones stay away
  bool boxed = false;
  gp_Pnt lo, hi, from;
  double needPx = 0;         // hidden while closer than this to "from" on the screen
  std::function<void(QMouseEvent*)> start, move;
  std::function<void(bool moved)> end;   // after a drag, or a plain click (moved = false)
};

class Overlay : public QWidget {
  Q_OBJECT
 public:
  explicit Overlay(Viewer* v);
  using Layer = std::function<void(QPainter&)>;

  void setLayer(const QString& key, Layer fn);
  void removeLayer(const QString& key);
  void clearGroup(const QString& prefix);     // layers starting with prefix and handles of that group
  void setHandles(const QString& group, const QVector<OHandle>& h);
  void setTag(const QPoint& pos, const QString& text);  // small label beside the cursor
  void clearTag() { setTag({}, {}); }
  void setLegend(const QString& title, const QVector<QPair<double, QColor>>& stops, const QString& left, const QString& right, const QString& note = {});
  void clearLegend() { legendStops_.clear(); update(); }

  // projection of the frame being drawn
  void syncCamera();
  bool project(const gp_Pnt& p, QPointF& out) const;
  QPointF at(const gp_Pnt& p) const { QPointF q; project(p, q); return q; }
  void polyline(QPainter& p, const QVector<gp_Pnt>& pts, const QPen& pen) const;
  void label(QPainter& p, const QPointF& at, const QString& text, const QColor& back = QColor(24, 28, 33, 225), const QColor& fore = Qt::white) const;

  // mouse, called by the viewer
  bool press(QMouseEvent* e);
  void drag(QMouseEvent* e);
  void release(QMouseEvent* e);
  bool hover(const QPoint& pos);   // true over a handle
  bool dragging() const { return active_ >= 0; }

 protected:
  void paintEvent(QPaintEvent* e) override;

 private:
  int hit(const QPoint& pos) const;
  bool crowded(const OHandle& h) const;
  bool behind(const OHandle& h) const;
  void arrowEnds(const OHandle& h, QPointF& a, QPointF& b) const;
  QVector<QPointF> ringPoints(const OHandle& h) const;
  Viewer* viewer_;
  QMap<QString, Layer> layers_;
  QVector<OHandle> handles_;
  OHandle activeHandle_;
  int hot_ = -1, active_ = -1;
  bool moved_ = false, hovering_ = false;
  QPoint pressPos_, tagPos_;
  QString tag_;
  QString legendTitle_, legendLeft_, legendRight_, legendNote_;
  QVector<QPair<double, QColor>> legendStops_;
  Graphic3d_Mat4d mvp_;
};
