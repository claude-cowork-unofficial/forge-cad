// 3D viewport: OpenCascade V3d/AIS rendered inside a QOpenGLWidget.
#pragma once
#include <QOpenGLWidget>
#include <QHash>
#include <QMap>
#include <QSet>
#include <functional>

#include <AIS_InteractiveContext.hxx>
#include <AIS_Shape.hxx>
#include <AIS_ViewController.hxx>
#include <AIS_ViewCube.hxx>
#include <AIS_Manipulator.hxx>
#include <V3d_View.hxx>
#include <V3d_Viewer.hxx>
#include <Graphic3d_ClipPlane.hxx>
#include <Graphic3d_WorldViewProjState.hxx>
#include <Bnd_Box.hxx>
#include <gp_Lin.hxx>
#include <gp_Pln.hxx>
#include <gp_Trsf.hxx>

class Overlay;
class PlateObj;

struct PickResult {
  QString bodyId;          // empty when nothing / not a body
  gp_Pnt point;
  bool hit = false;
  bool cube = false;       // the view cube
  bool manipulator = false;
};

class Viewer : public QOpenGLWidget, public AIS_ViewController {
  Q_OBJECT
 public:
  explicit Viewer(QWidget* parent = nullptr);
  ~Viewer() override;

  const Handle(V3d_View)& view() const { return view_; }
  const Handle(AIS_InteractiveContext)& context() const { return ctx_; }

  void syncBodies();             // show the bodies from App, keep unchanged ones
  void styleBodies();            // colors, holes, hidden, selection
  void applySettings();          // grid, background, mouse preset, view cube, edges
  void fitAll(const QStringList& ids = {});
  void fitBox(const Bnd_Box& box);   // animated
  void homeView();
  void setProjection(bool perspective);
  void redraw() { if (!view_.IsNull()) view_->Invalidate(); update(); }  // after the scene changes; update() alone keeps the old picture

  PickResult pick(const QPoint& pos);  // widget coordinates
  gp_Lin rayAt(const QPoint& pos) const;
  bool planeHit(const QPoint& pos, double z, gp_Pnt& out) const;
  QPoint toScreen(const gp_Pnt& p) const;

  // ghost shape shown while placing
  void setGhost(const TopoDS_Shape& s, const QColor& c, bool hole);
  void moveGhost(const gp_Trsf& t);
  void clearGhost();

  // move / rotate gizmo on the selection
  void setGizmo(const QString& mode);  // "", "translate", "rotate"
  QString gizmoMode() const { return gizmoMode_; }
  void refreshGizmo();

  // click edges or faces of one body; base is the body before the step being made, so picks stay
  // valid while the preview changes it. In edge mode a face click hands over the face.
  void startSubPick(const TopoDS_Shape& base, bool faces, std::function<void(const TopoDS_Shape&)> onPick);
  void setPicked(const QVector<TopoDS_Shape>& shapes);
  void stopSubPick();

  // click corners, edges or faces of every visible part (clicks only, so dragging still turns the view)
  struct SubPick { QString body; TopoDS_Shape shape; gp_Pnt point; };
  struct PickWhat { bool vertices = false, edges = false, faces = true; };
  void startPickAll(PickWhat what, std::function<void(const SubPick&)> onPick, std::function<void(const QPoint&)> onEmpty = {});
  void stopPickAll();
  bool detectSub(const QPoint& pos, SubPick& out);

  Overlay* overlay() const { return overlay_; }
  bool hitPlane(const QPoint& pos, const gp_Pln& pl, gp_Pnt& out) const;
  double axisParam(const QPoint& pos, const gp_Pnt& o, const gp_Dir& d) const;  // where along an axis the mouse points
  double pixelSize(const gp_Pnt& at) const;   // mm per pixel at that depth
  void lookAlong(const gp_Dir& toEye, const gp_Dir& up, const gp_Pnt& center, double height);  // animated
  Handle(Graphic3d_Camera) camera() const { return view_->Camera(); }
  void goTo(const Handle(Graphic3d_Camera)& cam);  // animated

  // helper objects with no selection; showing again under the same name replaces the old one
  void showExtra(const QString& key, const Handle(AIS_InteractiveObject)& o, bool onTop = false);
  void removeExtra(const QString& key);
  void clearExtras(const QString& prefix);
  Bnd_Box sketchBox;                         // visible sketches, for Fit all
  void setMasked(const QSet<QString>& ids);   // parts not drawn because something replaces them
  void setFaded(const QSet<QString>& ids);    // see-through parts
  void previewTransform(const QStringList& ids, const gp_Trsf& t);
  void setSection(bool on, const gp_Pln& pl = gp_Pln());

  bool partsLocked = false;   // a tool is open: parts cannot be dragged away by accident

  // called while parts are dragged: 0 = started, 1 = moved, 2 = dropped (true = handled, do not move)
  std::function<bool(int phase, const QPoint& pos, const QStringList& ids)> partDrag;

  // tool hooks: when set, the tool gets first chance at mouse events
  std::function<bool(QMouseEvent*)> toolPress, toolMove, toolRelease;
  std::function<void(QMouseEvent*)> toolHover;

  QImage screenshot();

 signals:
  void bodyClicked(const QString& id, bool additive);
  void emptyClicked(const QPoint& pos);
  void contextMenuAt(const QString& id, const QPoint& globalPos);
  void transformCommitted(const QStringList& ids, const gp_Trsf& t);
  void hoverInfo(const QString& text);

 protected:
  void initializeGL() override;
  void paintGL() override;
  void mousePressEvent(QMouseEvent* e) override;
  void mouseReleaseEvent(QMouseEvent* e) override;
  void mouseMoveEvent(QMouseEvent* e) override;
  void wheelEvent(QWheelEvent* e) override;
  bool event(QEvent* e) override;
  void resizeEvent(QResizeEvent* e) override;
  void handleViewRedraw(const Handle(AIS_InteractiveContext)& ctx, const Handle(V3d_View)& view) override;
  void OnSelectionChanged(const Handle(AIS_InteractiveContext)& ctx, const Handle(V3d_View)& view) override;

 private:
  void useGl();
  Graphic3d_Vec2i dev(const QPoint& p) const;
  void passPress(QMouseEvent* e);
  void passRelease(QMouseEvent* e);
  void passMove(QMouseEvent* e);
  void applyMouseMap();
  QString bodyOf(const Handle(AIS_InteractiveObject)& o) const;
  void dragBodiesTo(const QPoint& pos);

  Handle(V3d_Viewer) viewer_;
  Handle(V3d_View) view_;
  Handle(AIS_InteractiveContext) ctx_;
  Handle(AIS_ViewCube) cube_;
  Handle(PlateObj) plate_;
  Handle(AIS_Shape) ghost_;
  Handle(AIS_Manipulator) manip_;
  QString gizmoMode_;
  Handle(AIS_Shape) subBase_, subMarks_;
  bool subFaces_ = false;
  std::function<void(const TopoDS_Shape&)> subPick_;
  QHash<QString, Handle(AIS_Shape)> shapes_;
  QHash<QString, quint64> serials_;
  bool pickAll_ = false;
  PickWhat pickWhat_;
  std::function<void(const SubPick&)> onPickAll_;
  std::function<void(const QPoint&)> onPickEmpty_;
  void activatePickAll(const Handle(AIS_Shape)& s);
  Overlay* overlay_ = nullptr;
  Graphic3d_WorldViewProjState lastCam_;
  QSize lastSize_;
  QMap<QString, Handle(AIS_InteractiveObject)> extras_;
  QSet<QString> masked_, faded_;
  bool clipOn_ = false;
  gp_Pln clipPln_;
  QMap<QString, Handle(Graphic3d_ClipPlane)> clips_;
  void clipPart(const QString& id, const Handle(AIS_Shape)& s);
  bool coreProfile_ = true;
  bool glOk_ = false;

  // interaction state
  enum class Drag { None, Pending, Bodies, Manip, Tool, Handle, View };
  Drag drag_ = Drag::None;
  QPoint pressPos_;
  Qt::MouseButton pressButton_ = Qt::NoButton;
  QString pressBody_;
  gp_Pnt dragStart_;
  double dragZ_ = 0;
  gp_Trsf dragTrsf_;
  QStringList dragIds_;
  gp_Trsf manipStart_;
};
