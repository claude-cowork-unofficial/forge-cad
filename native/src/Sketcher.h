// Sketch mode: drawing lines, rectangles, circles, arcs, polygons and slots on a plane with the
// mouse, snapping, typed sizes, and dragging points afterwards.
#pragma once
#include "Sketch2D.h"
#include <QJsonArray>
#include <QObject>
#include <QPoint>
#include <QSet>
#include <Graphic3d_Camera.hxx>

class QLabel;
class QLineEdit;
class QMouseEvent;
class QPainter;
class QWidget;
class Viewer;

class Sketcher : public QObject {
  Q_OBJECT
 public:
  explicit Sketcher(Viewer* v, QObject* parent);
  bool active() const { return active_; }
  void begin(const QJsonObject& plane, const QJsonArray& ents, const gp_Pnt* focus = nullptr);
  void end();  // leaves sketch mode and puts the camera back

  const QJsonArray& ents() const { return ents_; }
  const QJsonObject& planeJson() const { return planeJs_; }
  QString tool() const { return tool_; }
  void setTool(const QString& t);
  bool construction() const { return cons_; }
  void toggleConstruction();     // for new shapes, or for the selected ones
  int sides() const { return sides_; }
  void setSides(int n);
  void undo();
  void redo();
  void deleteSelected();
  bool escape();                 // stops the shape being drawn, then the tool; false = nothing to stop
  bool typeKey(const QString& text);  // digits open the size box
  int selected() const { return sel_.size() == 1 ? *sel_.begin() : -1; }
  void patchSelected(const QJsonObject& patch, bool newStep = true);
  int shapeCount() const { return int(region_.profiles.size()); }
  bool drawing() const { return !clicks_.isEmpty(); }
  void lookStraight();

 protected:
  bool eventFilter(QObject* o, QEvent* e) override;

 signals:
  void changed();       // curves changed
  void toolChanged();   // tool, selection or construction switch
  void hintChanged(const QString& text);

 private:
  struct Cursor { bool ok = false; sk2::P2 p; QString snap; };
  Cursor cursorAt(const QPoint& pos, int skip = -1);
  QVector<QJsonObject> draft() const;
  void place(const sk2::P2& p);
  void push(const QJsonObject& e);
  void step();                   // remember for undo
  void touch();                  // curves changed: rebuild shapes, redraw
  void endChain();
  void paint(QPainter& p);
  void showSizeBox(const QPoint& pos);
  void hideSizeBox();
  void typed(const QString& text);
  QString sizeLabel() const;
  QString liveSize() const;
  QPointF screen(const sk2::P2& p) const;
  int entAt(const QPoint& pos) const;
  bool handleAt(const QPoint& pos, int& ent, QString& key) const;
  bool onPress(QMouseEvent* e);
  bool onMove(QMouseEvent* e);
  bool onRelease(QMouseEvent* e);
  void onHover(QMouseEvent* e);
  void tellHint();

  Viewer* v_;
  bool active_ = false;
  QJsonObject planeJs_;
  sk2::Plane P_;
  QJsonArray ents_;
  sk2::Region region_;
  QString tool_ = "line";
  QVector<sk2::P2> clicks_;
  Cursor cur_;
  QSet<int> sel_;
  int hoverEnt_ = -1;
  bool cons_ = false;
  int sides_ = 6;
  QVector<QJsonArray> undo_, redo_;
  // dragging
  int dragEnt_ = -1;
  QString dragKey_;
  QJsonObject dragOrig_;
  QVector<QPair<QPair<int, QString>, int>> dragMates_;  // other points at the same place move along
  QJsonArray dragAll_;
  sk2::P2 dragFrom_;
  bool dragMoved_ = false;
  QPoint pressPos_, lastPos_;
  bool rightDown_ = false;
  QWidget* box_ = nullptr;
  QLabel* boxLabel_ = nullptr;
  QLineEdit* boxEdit_ = nullptr;
  Handle(Graphic3d_Camera) savedCam_;
};

namespace sketchui {
QVector<QPair<QString, sk2::P2>> handles(const QJsonObject& e);
QVector<sk2::P2> curve(const QJsonObject& e, double stepDeg = 4);  // points along the whole entity
QString entName(const QJsonObject& e);
}
