#include "Viewer.h"
#include "Doc.h"
#include "GlBridge.h"
#include "Overlay.h"
#include "Settings.h"
#include "UiKit.h"

#include <QApplication>
#include <QMouseEvent>
#include <QNativeGestureEvent>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QPainter>
#include <QSurfaceFormat>
#include <QWheelEvent>
#include <cmath>

#include <AIS_AnimationCamera.hxx>
#include <BRepBndLib.hxx>
#include <BRep_Builder.hxx>
#include <TopoDS_Compound.hxx>
#include <StdSelect_BRepOwner.hxx>
#include <Graphic3d_ArrayOfSegments.hxx>
#include <Graphic3d_ArrayOfTriangles.hxx>
#include <Graphic3d_AspectFillArea3d.hxx>
#include <Graphic3d_AspectLine3d.hxx>
#include <Graphic3d_TransformPers.hxx>
#include <Prs3d_Drawer.hxx>
#include <Prs3d_LineAspect.hxx>
#include <Prs3d_ShadingAspect.hxx>
#include <SelectMgr_EntityOwner.hxx>
#include <StdSelect_ViewerSelector3d.hxx>
#include <V3d_AmbientLight.hxx>
#include <V3d_DirectionalLight.hxx>
#include <gp_Pln.hxx>
#include <IntAna_IntConicQuad.hxx>
#include <Graphic3d_ClipPlane.hxx>


namespace {
Quantity_Color qcolor(const QColor& c) { return Quantity_Color(c.redF(), c.greenF(), c.blueF(), Quantity_TOC_sRGB); }

Aspect_VKeyMouse mouseButtons(Qt::MouseButtons b) {
  Aspect_VKeyMouse k = Aspect_VKeyMouse_NONE;
  if (b & Qt::LeftButton) k |= Aspect_VKeyMouse_LeftButton;
  if (b & Qt::MiddleButton) k |= Aspect_VKeyMouse_MiddleButton;
  if (b & Qt::RightButton) k |= Aspect_VKeyMouse_RightButton;
  return k;
}
Aspect_VKeyFlags keyFlags(Qt::KeyboardModifiers m) {
  Aspect_VKeyFlags f = Aspect_VKeyFlags_NONE;
  if (m & Qt::ShiftModifier) f |= Aspect_VKeyFlags_SHIFT;
  if (m & Qt::ControlModifier) f |= Aspect_VKeyFlags_CTRL;
  if (m & Qt::AltModifier) f |= Aspect_VKeyFlags_ALT;
  if (m & Qt::MetaModifier) f |= Aspect_VKeyFlags_META;
  return f;
}
}  // namespace

// Tinkercad-style build plate: translucent square with minor/major grid lines and axis marks.
class PlateObj : public AIS_InteractiveObject {
  DEFINE_STANDARD_RTTI_INLINE(PlateObj, AIS_InteractiveObject)
 public:
  double size = 300, minor = 10;
  int every = 5;
  bool dark = true;
  void Compute(const Handle(PrsMgr_PresentationManager)&, const Handle(Prs3d_Presentation)& prs, const Standard_Integer) override {
    const double P = size / 2;
    Handle(Graphic3d_ArrayOfTriangles) quad = new Graphic3d_ArrayOfTriangles(4, 6);
    quad->AddVertex(gp_Pnt(-P, -P, -0.02)); quad->AddVertex(gp_Pnt(P, -P, -0.02));
    quad->AddVertex(gp_Pnt(P, P, -0.02)); quad->AddVertex(gp_Pnt(-P, P, -0.02));
    quad->AddEdges(1, 2, 3); quad->AddEdges(1, 3, 4);
    Handle(Graphic3d_AspectFillArea3d) fill = new Graphic3d_AspectFillArea3d();
    fill->SetInteriorStyle(Aspect_IS_SOLID);
    fill->SetShadingModel(Graphic3d_TypeOfShadingModel_Unlit);
    fill->SetInteriorColor(Quantity_ColorRGBA(Quantity_Color(0.61, 0.78, 0.95, Quantity_TOC_sRGB), 0.3f));
    fill->SetAlphaMode(Graphic3d_AlphaMode_Blend);
    fill->SetFaceCulling(Graphic3d_TypeOfBackfacingModel_DoubleSided);
    fill->SetPolygonOffsets(Aspect_POM_Fill, 1.0f, 1.0f);
    Handle(Graphic3d_Group) g = prs->NewGroup();
    g->SetGroupPrimitivesAspect(fill);
    g->AddPrimitiveArray(quad);

    int n = std::max(1, int(std::floor(P / minor)));
    Handle(Graphic3d_ArrayOfSegments) mi = new Graphic3d_ArrayOfSegments(8 * n + 8), ma = new Graphic3d_ArrayOfSegments(8 * n + 8);
    for (int i = -n; i <= n; i++) {
      double v = i * minor;
      if (i == 0) continue;
      auto arr = (i % every == 0) ? ma : mi;
      arr->AddVertex(gp_Pnt(v, -P, 0)); arr->AddVertex(gp_Pnt(v, P, 0));
      arr->AddVertex(gp_Pnt(-P, v, 0)); arr->AddVertex(gp_Pnt(P, v, 0));
    }
    ma->AddVertex(gp_Pnt(-P, 0, 0)); ma->AddVertex(gp_Pnt(0, 0, 0));
    ma->AddVertex(gp_Pnt(0, -P, 0)); ma->AddVertex(gp_Pnt(0, 0, 0));
    for (auto [arr, col, w] : {std::tuple(mi, Quantity_Color(0.36, 0.56, 0.77, Quantity_TOC_sRGB), 1.0f),
                               std::tuple(ma, Quantity_Color(0.18, 0.42, 0.66, Quantity_TOC_sRGB), 1.4f)}) {
      Handle(Graphic3d_Group) lg = prs->NewGroup();
      lg->SetGroupPrimitivesAspect(new Graphic3d_AspectLine3d(col, Aspect_TOL_SOLID, w));
      lg->AddPrimitiveArray(arr);
    }
    // red X and green Y axis marks
    Handle(Graphic3d_ArrayOfSegments) ax = new Graphic3d_ArrayOfSegments(2), ay = new Graphic3d_ArrayOfSegments(2);
    ax->AddVertex(gp_Pnt(0, 0, 0.01)); ax->AddVertex(gp_Pnt(P, 0, 0.01));
    ay->AddVertex(gp_Pnt(0, 0, 0.01)); ay->AddVertex(gp_Pnt(0, P, 0.01));
    Handle(Graphic3d_Group) gx = prs->NewGroup();
    gx->SetGroupPrimitivesAspect(new Graphic3d_AspectLine3d(Quantity_Color(0.9, 0.28, 0.3, Quantity_TOC_sRGB), Aspect_TOL_SOLID, 2.0f));
    gx->AddPrimitiveArray(ax);
    Handle(Graphic3d_Group) gy = prs->NewGroup();
    gy->SetGroupPrimitivesAspect(new Graphic3d_AspectLine3d(Quantity_Color(0.19, 0.64, 0.42, Quantity_TOC_sRGB), Aspect_TOL_SOLID, 2.0f));
    gy->AddPrimitiveArray(ay);
  }
  void ComputeSelection(const Handle(SelectMgr_Selection)&, const Standard_Integer) override {}
};

Viewer::Viewer(QWidget* parent) : QOpenGLWidget(parent) {
  viewer_ = new V3d_Viewer(GlBridge::makeDriver());
  Handle(V3d_DirectionalLight) sun = new V3d_DirectionalLight(gp_Dir(-0.35, 0.45, -1), Quantity_NOC_WHITE);
  sun->SetHeadlight(Standard_False);
  sun->SetIntensity(0.42f);
  Handle(V3d_DirectionalLight) head = new V3d_DirectionalLight(V3d_Zneg, Quantity_NOC_WHITE);
  head->SetHeadlight(Standard_True);
  head->SetIntensity(0.34f);
  Handle(V3d_AmbientLight) amb = new V3d_AmbientLight(Quantity_NOC_WHITE);
  amb->SetIntensity(0.68f);
  for (const Handle(V3d_Light)& l : {Handle(V3d_Light)(sun), Handle(V3d_Light)(head), Handle(V3d_Light)(amb)}) { viewer_->AddLight(l); viewer_->SetLightOn(l); }
  viewer_->SetDefaultViewProj(V3d_XposYnegZpos);
  ctx_ = new AIS_InteractiveContext(viewer_);
  ctx_->SetAutomaticHilight(Standard_True);
  ctx_->SetPixelTolerance(4);

  view_ = viewer_->CreateView();
  view_->SetImmediateUpdate(false);
  view_->ChangeRenderingParams().NbMsaaSamples = 4;
  view_->ChangeRenderingParams().ToShowStats = false;
  view_->Camera()->SetUp(gp_Dir(0, 0, 1));
  view_->Camera()->OrthogonalizeUp();

  cube_ = new AIS_ViewCube();
  cube_->SetSize(52);
  cube_->SetFontHeight(11);
  cube_->SetBoxColor(Quantity_Color(0.91, 0.93, 0.96, Quantity_TOC_sRGB));
  cube_->SetTransformPersistence(new Graphic3d_TransformPers(Graphic3d_TMF_TriedronPers, Aspect_TOTP_RIGHT_UPPER, Graphic3d_Vec2i(82, 82)));
  cube_->SetViewAnimation(ViewAnimation());
  cube_->SetFixedAnimationLoop(false);
  cube_->SetAutoStartAnimation(true);
  cube_->SetResetCamera(true);
  cube_->SetDrawAxes(false);

  plate_ = new PlateObj();

  // hover and selection look
  Handle(Prs3d_Drawer) hov = ctx_->HighlightStyle(Prs3d_TypeOfHighlight_Dynamic);
  hov->SetColor(qcolor(Settings::get().accent.lighter(115)));
  hov->SetDisplayMode(AIS_WireFrame);
  hov->SetZLayer(Graphic3d_ZLayerId_Top);
  Handle(Prs3d_Drawer) hovLocal = ctx_->HighlightStyle(Prs3d_TypeOfHighlight_LocalDynamic);
  hovLocal->SetColor(qcolor(Settings::get().accent));

  SetLockOrbitZUp(true);
  SetRotationMode(AIS_RotationMode_PickLast);
  SetShowRotateCenter(false);
  SetShowPanAnchorPoint(false);
  SetAllowDragging(false);
  ChangeMouseSelectionSchemes().Clear();
  ChangeMouseSelectionSchemes().Bind(Aspect_VKeyMouse_LeftButton, AIS_SelectionScheme_Replace);

  setMouseTracking(true);
  setFocusPolicy(Qt::StrongFocus);
  setUpdateBehavior(QOpenGLWidget::NoPartialUpdate);
  // the format is chosen in main()
  overlay_ = new Overlay(this);
  applyMouseMap();
}

Viewer::~Viewer() {
  makeCurrent();
  ctx_->RemoveAll(false);
  ctx_.Nullify();
  view_->Remove();
  view_.Nullify();
  viewer_.Nullify();
  doneCurrent();
}

// OpenCascade uploads geometry as soon as an object is shown, so the widget's context has to be
// current outside paintGL as well. macOS drops the data otherwise and the parts stay invisible.
void Viewer::useGl() {
  if (glOk_ && isValid() && QOpenGLContext::currentContext() != QOpenGLWidget::context()) makeCurrent();
}

Graphic3d_Vec2i Viewer::dev(const QPoint& p) const {
  const double r = devicePixelRatioF();
  return Graphic3d_Vec2i(int(p.x() * r), int(p.y() * r));
}

// Always hand over the top-level window: winId() of this widget would split off a native child
// window and blank everything around it.
void Viewer::initializeGL() {
  bool first = false;
  // Older graphics chips give less than what was asked for: a Raspberry Pi 5 stops at OpenGL 3.1,
  // which has no core profile. OpenCascade can draw with that too when it is told so.
  const QSurfaceFormat got = QOpenGLWidget::context()->format();
  coreProfile_ = got.profile() == QSurfaceFormat::CoreProfile && got.version() >= qMakePair(3, 2);
  setProperty("glinfo", QString("OpenGL %1.%2 %3, %4").arg(got.majorVersion()).arg(got.minorVersion()).arg(coreProfile_ ? "core" : "compatible",
              QString::fromLatin1(reinterpret_cast<const char*>(QOpenGLWidget::context()->functions()->glGetString(GL_RENDERER)))));
  glOk_ = GlBridge::attach(view_, (Aspect_Drawable)window()->winId(), int(width() * devicePixelRatioF()), int(height() * devicePixelRatioF()), coreProfile_, first);
  if (!glOk_) return;
  makeCurrent();  // attaching leaves another drawing target bound; put Qt's back
  if (first) {
    applySettings();
    ctx_->Display(plate_, 0, -1, false);
    ctx_->Display(cube_, 0, 0, false);
    homeView();
    syncBodies();
  }
}

void Viewer::paintGL() {
  if (!glOk_ || view_->Window().IsNull()) {
    QPainter p(this);
    p.fillRect(rect(), QColor("#2a2f36"));
    p.setPen(Qt::white);
    p.drawText(rect(), Qt::AlignCenter, "The 3D view needs OpenGL 2.1 or newer, which this computer does not offer.\nUpdate the graphics driver and try again.");
    return;
  }
  if (GlBridge::needsAttach(view_, (Aspect_Drawable)window()->winId())) { initializeGL(); return; }
  if (!GlBridge::beginFrame(view_)) return;
  view_->InvalidateImmediate();
  FlushViewEvents(ctx_, view_, true);
  GlBridge::endFrame(view_);
  const Graphic3d_WorldViewProjState now = view_->Camera()->WorldViewProjState();
  if (now != lastCam_ || size() != lastSize_) { lastCam_ = now; lastSize_ = size(); overlay_->update(); }
}

void Viewer::resizeEvent(QResizeEvent* e) {
  QOpenGLWidget::resizeEvent(e);
  overlay_->setGeometry(rect());
  overlay_->lower();
  overlay_->update();
}

void Viewer::handleViewRedraw(const Handle(AIS_InteractiveContext)& ctx, const Handle(V3d_View)& view) {
  AIS_ViewController::handleViewRedraw(ctx, view);
  if (myToAskNextFrame) update();
}

void Viewer::OnSelectionChanged(const Handle(AIS_InteractiveContext)& ctx, const Handle(V3d_View)& view) {
  AIS_ViewController::OnSelectionChanged(ctx, view);
}

void Viewer::applyMouseMap() {
  const Settings& S = Settings::get();
  AIS_MouseGestureMap& m = ChangeMouseGestureMap();
  m.Clear();
  auto btn = [](const QString& b) { return b == "left" ? Aspect_VKeyMouse_LeftButton : b == "right" ? Aspect_VKeyMouse_RightButton : Aspect_VKeyMouse_MiddleButton; };
  if (S.mouse == "fusion") {
    m.Bind(Aspect_VKeyMouse_MiddleButton, AIS_MouseGesture_Pan);
    m.Bind(Aspect_VKeyMouse_MiddleButton | Aspect_VKeyFlags_SHIFT, AIS_MouseGesture_RotateOrbit);
    m.Bind(Aspect_VKeyMouse_LeftButton | Aspect_VKeyFlags_SHIFT, AIS_MouseGesture_RotateOrbit);
  } else if (S.mouse == "tinkercad") {
    m.Bind(Aspect_VKeyMouse_RightButton, AIS_MouseGesture_RotateOrbit);
    m.Bind(Aspect_VKeyMouse_MiddleButton, AIS_MouseGesture_Pan);
    m.Bind(Aspect_VKeyMouse_RightButton | Aspect_VKeyFlags_SHIFT, AIS_MouseGesture_Pan);
    m.Bind(Aspect_VKeyMouse_LeftButton, AIS_MouseGesture_RotateOrbit);
  } else if (S.mouse == "trackpad") {
    m.Bind(Aspect_VKeyMouse_LeftButton | Aspect_VKeyFlags_ALT, AIS_MouseGesture_RotateOrbit);
    m.Bind(Aspect_VKeyMouse_LeftButton, AIS_MouseGesture_RotateOrbit);
    m.Bind(Aspect_VKeyMouse_LeftButton | Aspect_VKeyFlags_SHIFT, AIS_MouseGesture_Pan);
    m.Bind(Aspect_VKeyMouse_RightButton, AIS_MouseGesture_Pan);
  } else if (S.mouse == "custom") {
    m.Bind(btn(S.orbitButton), AIS_MouseGesture_RotateOrbit);
    if (S.panButton != S.orbitButton) m.Bind(btn(S.panButton), AIS_MouseGesture_Pan);
    m.Bind(btn(S.orbitButton) | Aspect_VKeyFlags_SHIFT, AIS_MouseGesture_Pan);
  } else {  // forge
    m.Bind(Aspect_VKeyMouse_LeftButton, AIS_MouseGesture_RotateOrbit);
    m.Bind(Aspect_VKeyMouse_MiddleButton, AIS_MouseGesture_Pan);
    m.Bind(Aspect_VKeyMouse_RightButton, AIS_MouseGesture_Pan);
    m.Bind(Aspect_VKeyMouse_LeftButton | Aspect_VKeyFlags_SHIFT, AIS_MouseGesture_Pan);
  }
  // always there, because tools such as sketching need the plain left button
  const unsigned alt = Aspect_VKeyMouse_LeftButton | Aspect_VKeyFlags_ALT;
  if (!m.IsBound(alt)) m.Bind(alt, AIS_MouseGesture_RotateOrbit);
}

void Viewer::applySettings() {
  useGl();
  const Settings& S = Settings::get();
  // the dark theme has its own background unless the colors were changed in Settings
  const Settings defaults;
  const bool own = S.bgTop != defaults.bgTop || S.bgBottom != defaults.bgBottom;
  const QColor top = S.theme == "light" || own ? S.bgTop : QColor("#262c33"), bottom = S.theme == "light" || own ? S.bgBottom : QColor("#4a545f");
  view_->SetBgGradientColors(qcolor(top), qcolor(bottom), Aspect_GradientFillMethod_Vertical, false);
  plate_->size = S.plateSize;
  plate_->minor = S.gridMinor;
  plate_->every = std::max(1, S.gridMajorEvery);
  if (ctx_->IsDisplayed(plate_)) ctx_->Redisplay(plate_, false);
  if (S.showViewCube && !ctx_->IsDisplayed(cube_)) ctx_->Display(cube_, 0, 0, false);
  if (!S.showViewCube && ctx_->IsDisplayed(cube_)) ctx_->Erase(cube_, false);
  ctx_->HighlightStyle(Prs3d_TypeOfHighlight_Dynamic)->SetColor(qcolor(S.accent.lighter(115)));
  setProjection(S.perspective);
  applyMouseMap();
  styleBodies();
  redraw();
}

void Viewer::setProjection(bool perspective) {
  view_->Camera()->SetProjectionType(perspective ? Graphic3d_Camera::Projection_Perspective : Graphic3d_Camera::Projection_Orthographic);
  redraw();
}

QString Viewer::bodyOf(const Handle(AIS_InteractiveObject)& o) const {
  for (auto it = shapes_.begin(); it != shapes_.end(); ++it)
    if (it.value() == o) return it.key();
  return {};
}

void Viewer::syncBodies() {
  useGl();
  if (view_.IsNull()) return;
  App& A = App::I();
  QSet<QString> keep;
  for (const auto& b : A.bodies) {
    keep.insert(b.id);
    auto it = shapes_.find(b.id);
    if (it != shapes_.end() && serials_.value(b.id) == b.serial) {
      if (it.value()->HasTransformation()) ctx_->ResetLocation(it.value());
      continue;
    }
    if (it != shapes_.end()) ctx_->Remove(it.value(), false);
    Handle(AIS_Shape) s = new AIS_Shape(b.shape);
    s->SetDisplayMode(AIS_Shaded);
    s->SetMaterial(Graphic3d_MaterialAspect(Graphic3d_NameOfMaterial_Plastified));
    s->Attributes()->SetFaceBoundaryDraw(Standard_True);
    s->Attributes()->SetFaceBoundaryUpperContinuity(GeomAbs_C3);  // no lines where a surface just closes on itself
    s->Attributes()->SetDeviationCoefficient(Settings::get().deviation());
    s->Attributes()->SetDeviationAngle(Settings::get().smoothness == "coarse" ? 0.35 : 0.2);
    shapes_.insert(b.id, s);
    serials_.insert(b.id, b.serial);
  }
  for (const auto& id : QStringList(shapes_.keys())) {
    if (!keep.contains(id)) { ctx_->Remove(shapes_[id], false); shapes_.remove(id); serials_.remove(id); }
  }
  styleBodies();
  refreshGizmo();
}

void Viewer::styleBodies() {
  useGl();
  if (ctx_.IsNull()) return;
  App& A = App::I();
  const Settings& S = Settings::get();
  for (auto it = shapes_.begin(); it != shapes_.end(); ++it) {
    const QString& id = it.key();
    Handle(AIS_Shape) s = it.value();
    bool hidden = A.isHidden(id) || masked_.contains(id);
    if (hidden) { if (ctx_->IsDisplayed(s)) ctx_->Erase(s, false); continue; }
    bool hole = A.isHole(id), sel = A.sel.contains(id);
    QColor c = hole ? QColor("#a6b0bb") : QColor(A.bodyColor(id));
    s->SetColor(qcolor(c));  // first, because it also paints the edges
    s->Attributes()->SetFaceBoundaryDraw(S.showEdges || sel || hole);
    s->Attributes()->SetFaceBoundaryAspect(new Prs3d_LineAspect(
        sel ? qcolor(S.accent) : Quantity_Color(0.11, 0.13, 0.15, Quantity_TOC_sRGB), Aspect_TOL_SOLID, sel ? S.edgeWidth + 1.6 : S.edgeWidth));
    if (!ctx_->IsDisplayed(s)) {
      ctx_->Display(s, AIS_Shaded, 0, false);  // always load selection, or it cannot be switched on again later
      if (!subBase_.IsNull()) ctx_->Deactivate(s);
    } else ctx_->Redisplay(s, false);
    ctx_->SetTransparency(s, faded_.contains(id) ? 0.85 : hole ? 0.6 : 0.0, false);
    if (pickAll_) activatePickAll(s);
    if (clipOn_) clipPart(id, s);
  }
  redraw();
}

void Viewer::homeView() {
  useGl();
  const Handle(Graphic3d_Camera)& cam = view_->Camera();
  const double dist = std::max(100.0, Settings::get().plateSize);
  const gp_Dir back(0.55, -0.85, 0.65);
  cam->SetUp(gp::DZ());
  cam->SetEyeAndCenter(gp_Pnt(back.XYZ() * dist), gp::Origin());
  cam->OrthogonalizeUp();
  fitAll();
}

void Viewer::fitAll(const QStringList& ids) {
  useGl();
  Bnd_Box box;
  for (auto it = shapes_.begin(); it != shapes_.end(); ++it) {
    if (!ids.isEmpty() && !ids.contains(it.key())) continue;
    if (App::I().isHidden(it.key())) continue;
    BRepBndLib::Add(it.value()->Shape(), box);
  }
  if (ids.isEmpty() && !sketchBox.IsVoid()) box.Add(sketchBox);
  if (box.IsVoid()) {
    double P = Settings::get().plateSize / 2 * 0.62;  // the middle of the plate, so new shapes are easy to see
    box.Update(-P, -P, 0, P, P, 10);
  }
  view_->FitAll(box, 0.15);
  redraw();
}

void Viewer::fitBox(const Bnd_Box& box) {
  useGl();
  Handle(Graphic3d_Camera) from = new Graphic3d_Camera(view_->Camera());
  view_->FitAll(box, 0.05, Standard_False);
  Handle(Graphic3d_Camera) to = new Graphic3d_Camera(view_->Camera());
  view_->Camera()->Copy(from);
  goTo(to);
}

gp_Lin Viewer::rayAt(const QPoint& pos) const {
  Graphic3d_Vec2i p = dev(pos);
  double X, Y, Z, Vx, Vy, Vz;
  view_->ConvertWithProj(p.x(), p.y(), X, Y, Z, Vx, Vy, Vz);
  return gp_Lin(gp_Pnt(X, Y, Z), gp_Dir(Vx, Vy, Vz));
}

bool Viewer::planeHit(const QPoint& pos, double z, gp_Pnt& out) const {
  gp_Lin ray = rayAt(pos);
  IntAna_IntConicQuad inter(ray, gp_Pln(gp_Pnt(0, 0, z), gp::DZ()), Precision::Angular());
  if (!inter.IsDone() || inter.IsParallel() || inter.NbPoints() < 1) return false;
  out = inter.Point(1);
  return true;
}

bool Viewer::hitPlane(const QPoint& pos, const gp_Pln& pl, gp_Pnt& out) const {
  IntAna_IntConicQuad inter(rayAt(pos), pl, Precision::Angular());
  if (!inter.IsDone() || inter.IsParallel() || inter.NbPoints() < 1) return false;
  out = inter.Point(1);
  return true;
}

double Viewer::axisParam(const QPoint& pos, const gp_Pnt& o, const gp_Dir& d) const {
  const gp_Lin ray = rayAt(pos);
  const gp_Vec u(d), v(ray.Direction()), w(ray.Location(), o);
  const double b = u.Dot(v), den = 1 - b * b;
  if (den < 1e-3) {  // looking straight along the axis: up on the screen means further out
    const QPoint c = toScreen(o);
    return (c.y() - pos.y()) * pixelSize(o);
  }
  return (b * v.Dot(w) - u.Dot(w)) / den;
}

double Viewer::pixelSize(const gp_Pnt& at) const {
  const Handle(Graphic3d_Camera)& cam = view_->Camera();
  if (cam->ProjectionType() == Graphic3d_Camera::Projection_Orthographic) return cam->Scale() / std::max(1, height());
  const double depth = std::max(1e-3, gp_Vec(cam->Eye(), at).Dot(gp_Vec(cam->Direction())));
  return 2 * depth * std::tan(cam->FOVy() * M_PI / 360) / std::max(1, height());
}

void Viewer::goTo(const Handle(Graphic3d_Camera)& cam) {
  Handle(Graphic3d_Camera) from = new Graphic3d_Camera(view_->Camera()), to = new Graphic3d_Camera(view_->Camera());
  to->SetEyeAndCenter(cam->Eye(), cam->Center());
  to->SetUp(cam->Up());
  to->SetScale(cam->Scale());
  const Handle(AIS_AnimationCamera)& an = ViewAnimation();
  an->SetView(view_);
  an->SetCameraStart(from);
  an->SetCameraEnd(to);
  an->SetOwnDuration(0.35);
  an->StartTimer(0, 1, Standard_True, Standard_False);
  redraw();
}

void Viewer::lookAlong(const gp_Dir& toEye, const gp_Dir& up, const gp_Pnt& center, double height) {
  Handle(Graphic3d_Camera) c = new Graphic3d_Camera(view_->Camera());
  const double dist = height / (2 * std::tan(c->FOVy() * M_PI / 360));
  c->SetEyeAndCenter(center.Translated(gp_Vec(toEye) * dist), center);
  c->SetUp(up);
  c->SetScale(height);
  goTo(c);
}

void Viewer::showExtra(const QString& key, const Handle(AIS_InteractiveObject)& o, bool onTop) {
  useGl();
  const Handle(AIS_InteractiveObject) old = extras_.value(key);
  if (!old.IsNull() && old != o) ctx_->Remove(old, false);
  extras_[key] = o;
  if (onTop) o->SetZLayer(Graphic3d_ZLayerId_Top);
  if (ctx_->IsDisplayed(o)) ctx_->Redisplay(o, false);
  else ctx_->Display(o, 0, -1, false);
  redraw();
}
void Viewer::removeExtra(const QString& key) {
  if (!extras_.contains(key)) return;
  useGl();
  ctx_->Remove(extras_.take(key), false);
  redraw();
}
void Viewer::clearExtras(const QString& prefix) { for (const auto& k : extras_.keys()) if (k.startsWith(prefix)) removeExtra(k); }
void Viewer::setMasked(const QSet<QString>& ids) { if (masked_ != ids) { masked_ = ids; styleBodies(); } }
void Viewer::setFaded(const QSet<QString>& ids) { if (faded_ != ids) { faded_ = ids; styleBodies(); } }

void Viewer::previewTransform(const QStringList& ids, const gp_Trsf& t) {
  useGl();
  for (const auto& id : ids) if (shapes_.contains(id)) ctx_->SetLocation(shapes_[id], TopLoc_Location(t));
  redraw();
}

// Every part has its own cutting plane, so the cut face can be a darker shade of the part's color.
void Viewer::clipPart(const QString& id, const Handle(AIS_Shape)& s) {
  Handle(Graphic3d_ClipPlane)& c = clips_[id];
  if (c.IsNull()) {
    c = new Graphic3d_ClipPlane(clipPln_);
    c->SetCapping(Standard_True);
  } else c->SetEquation(clipPln_);
  const QColor q = App::I().isHole(id) ? QColor("#7d858e") : QColor(App::I().bodyColor(id)).darker(150);
  Graphic3d_MaterialAspect m(Graphic3d_NameOfMaterial_Plastified);
  m.SetColor(qcolor(q));
  c->SetCappingMaterial(m);
  c->SetCappingColor(qcolor(q));
  s->RemoveClipPlane(c);
  s->AddClipPlane(c);
}

void Viewer::setSection(bool on, const gp_Pln& pl) {
  useGl();
  if (!on && !clipOn_) return;
  clipOn_ = on;
  clipPln_ = pl;
  for (auto it = shapes_.begin(); it != shapes_.end(); ++it) {
    if (on) clipPart(it.key(), it.value());
    else if (clips_.contains(it.key())) it.value()->RemoveClipPlane(clips_[it.key()]);
  }
  if (!on) clips_.clear();
  for (const auto& s : shapes_) if (ctx_->IsDisplayed(s)) ctx_->RecomputeSelectionOnly(s);
  if (pickAll_) for (const auto& s : shapes_) activatePickAll(s);
  redraw();
}

QPoint Viewer::toScreen(const gp_Pnt& p) const {
  Standard_Integer x, y;
  view_->Convert(p.X(), p.Y(), p.Z(), x, y);
  const double r = devicePixelRatioF();
  return QPoint(int(x / r), int(y / r));
}

PickResult Viewer::pick(const QPoint& pos) {
  PickResult r;
  Graphic3d_Vec2i p = dev(pos);
  Handle(StdSelect_ViewerSelector3d) sel = ctx_->MainSelector();
  sel->Pick(p.x(), p.y(), view_);
  for (int i = 1; i <= sel->NbPicked(); i++) {
    Handle(SelectMgr_EntityOwner) owner = sel->Picked(i);
    if (owner.IsNull()) continue;
    Handle(AIS_InteractiveObject) obj = Handle(AIS_InteractiveObject)::DownCast(owner->Selectable());
    if (obj.IsNull() || obj == ghost_) continue;
    r.hit = true;
    r.point = sel->PickedPoint(i);
    if (obj == cube_) { r.cube = true; return r; }
    if (!manip_.IsNull() && obj == manip_) { r.manipulator = true; return r; }
    r.bodyId = bodyOf(obj);
    if (!r.bodyId.isEmpty()) return r;
  }
  r.hit = false;
  return r;
}

void Viewer::setGhost(const TopoDS_Shape& s, const QColor& c, bool hole) {
  useGl();
  clearGhost();
  ghost_ = new AIS_Shape(s);
  ghost_->SetDisplayMode(AIS_Shaded);
  ghost_->SetMaterial(Graphic3d_MaterialAspect(Graphic3d_NameOfMaterial_Plastified));
  ghost_->SetColor(qcolor(hole ? QColor("#a6b0bb") : c));
  ghost_->SetTransparency(0.45);
  ctx_->Display(ghost_, AIS_Shaded, -1, false);
  ctx_->Erase(ghost_, false);
}
void Viewer::moveGhost(const gp_Trsf& t) {
  useGl();
  if (ghost_.IsNull()) return;
  if (!ctx_->IsDisplayed(ghost_)) ctx_->Display(ghost_, AIS_Shaded, -1, false);
  ctx_->SetLocation(ghost_, TopLoc_Location(t));
  redraw();
}
void Viewer::clearGhost() {
  useGl();
  if (!ghost_.IsNull()) { ctx_->Remove(ghost_, false); ghost_.Nullify(); redraw(); }
}

void Viewer::setGizmo(const QString& mode) {
  gizmoMode_ = mode;
  refreshGizmo();
}

void Viewer::refreshGizmo() {
  useGl();
  if (!manip_.IsNull()) { manip_->Detach(); ctx_->Remove(manip_, false); manip_.Nullify(); }
  App& A = App::I();
  if (gizmoMode_.isEmpty() || A.sel.isEmpty()) { redraw(); return; }
  Handle(AIS_ManipulatorObjectSequence) seq = new AIS_ManipulatorObjectSequence();
  for (const auto& id : A.sel) if (shapes_.contains(id) && !A.isHidden(id)) seq->Append(shapes_[id]);
  if (seq->IsEmpty()) { redraw(); return; }
  manip_ = new AIS_Manipulator();
  manip_->SetPart(AIS_MM_Scaling, Standard_False);
  manip_->SetPart(AIS_MM_TranslationPlane, Standard_False);
  if (gizmoMode_ == "translate") manip_->SetPart(AIS_MM_Rotation, Standard_False);
  else manip_->SetPart(AIS_MM_Translation, Standard_False);
  manip_->SetModeActivationOnDetection(Standard_True);
  AIS_Manipulator::OptionsForAttach opt;
  opt.SetAdjustPosition(Standard_True);
  opt.SetAdjustSize(Standard_False);
  opt.SetEnableModes(Standard_True);
  // constant size on screen, drawn over the part
  manip_->SetZoomPersistence(Standard_True);
  manip_->SetSize(Standard_ShortReal(95 * devicePixelRatioF()));
  manip_->SetZLayer(Graphic3d_ZLayerId_Topmost);
  manip_->Attach(seq, opt);
  redraw();
}

void Viewer::startSubPick(const TopoDS_Shape& base, bool faces, std::function<void(const TopoDS_Shape&)> onPick) {
  useGl();
  stopSubPick();
  setGizmo("");
  subFaces_ = faces;
  subPick_ = onPick;
  for (const auto& s : shapes_) ctx_->Deactivate(s);
  subBase_ = new AIS_Shape(base);
  subBase_->SetDisplayMode(AIS_WireFrame);
  Handle(Prs3d_LineAspect) thin = new Prs3d_LineAspect(Quantity_Color(1, 1, 1, Quantity_TOC_sRGB), Aspect_TOL_SOLID, 1.0);
  for (const Handle(Prs3d_Drawer)& d : {subBase_->Attributes()}) { d->SetWireAspect(thin); d->SetLineAspect(thin); d->SetFreeBoundaryAspect(thin); d->SetUnFreeBoundaryAspect(thin); d->SetSeenLineAspect(thin); }
  Handle(Prs3d_Drawer) hot = new Prs3d_Drawer();
  hot->SetColor(qcolor(Settings::get().accent.lighter(125)));
  hot->SetZLayer(Graphic3d_ZLayerId_Top);
  hot->SetDisplayMode(AIS_WireFrame);
  Handle(Prs3d_LineAspect) thick = new Prs3d_LineAspect(qcolor(Settings::get().accent.lighter(125)), Aspect_TOL_SOLID, 4.0);
  hot->SetWireAspect(thick); hot->SetLineAspect(thick); hot->SetFreeBoundaryAspect(thick); hot->SetUnFreeBoundaryAspect(thick); hot->SetSeenLineAspect(thick);
  subBase_->SetDynamicHilightAttributes(hot);
  // faces stay active in edge mode: they hide the edges behind them, and clicking one takes its whole outline
  ctx_->Display(subBase_, AIS_WireFrame, AIS_Shape::SelectionMode(TopAbs_FACE), false);
  if (!faces) ctx_->Activate(subBase_, AIS_Shape::SelectionMode(TopAbs_EDGE));
  redraw();
}

void Viewer::setPicked(const QVector<TopoDS_Shape>& shapes) {
  useGl();
  if (!subMarks_.IsNull()) { ctx_->Remove(subMarks_, false); subMarks_.Nullify(); }
  if (!shapes.isEmpty()) {
    BRep_Builder bb;
    TopoDS_Compound all;
    bb.MakeCompound(all);
    for (const auto& s : shapes) bb.Add(all, s);
    subMarks_ = new AIS_Shape(all);
    const Quantity_Color c = qcolor(Settings::get().accent);
    subMarks_->SetColor(c);
    subMarks_->SetWidth(4.0);
    subMarks_->SetZLayer(Graphic3d_ZLayerId_Top);
    if (subFaces_) subMarks_->SetTransparency(0.45);
    ctx_->Display(subMarks_, subFaces_ ? AIS_Shaded : AIS_WireFrame, -1, false);
  }
  redraw();
}

void Viewer::stopSubPick() {
  useGl();
  if (subBase_.IsNull()) return;
  setPicked({});
  ctx_->ClearDetected(false);
  ctx_->Remove(subBase_, false);
  subBase_.Nullify();
  subPick_ = nullptr;
  for (const auto& s : shapes_) if (ctx_->IsDisplayed(s)) ctx_->Activate(s, 0);
  redraw();
}

void Viewer::activatePickAll(const Handle(AIS_Shape)& s) {
  if (!ctx_->IsDisplayed(s)) return;
  ctx_->Deactivate(s);
  if (pickWhat_.faces) ctx_->Activate(s, AIS_Shape::SelectionMode(TopAbs_FACE));
  if (pickWhat_.edges) ctx_->Activate(s, AIS_Shape::SelectionMode(TopAbs_EDGE));
  if (pickWhat_.vertices) ctx_->Activate(s, AIS_Shape::SelectionMode(TopAbs_VERTEX));
}

void Viewer::startPickAll(PickWhat what, std::function<void(const SubPick&)> onPick, std::function<void(const QPoint&)> onEmpty) {
  useGl();
  setGizmo("");
  pickAll_ = true;
  pickWhat_ = what;
  onPickAll_ = std::move(onPick);
  onPickEmpty_ = std::move(onEmpty);
  ChangeMouseSelectionSchemes().Clear();
  for (const auto& s : shapes_) activatePickAll(s);
  redraw();
}

void Viewer::stopPickAll() {
  if (!pickAll_) return;
  useGl();
  pickAll_ = false;
  onPickAll_ = nullptr;
  onPickEmpty_ = nullptr;
  ChangeMouseSelectionSchemes().Bind(Aspect_VKeyMouse_LeftButton, AIS_SelectionScheme_Replace);
  ctx_->ClearDetected(false);
  for (const auto& s : shapes_) if (ctx_->IsDisplayed(s)) { ctx_->Deactivate(s); ctx_->Activate(s, 0); }
  redraw();
}

bool Viewer::detectSub(const QPoint& pos, SubPick& out) {
  useGl();
  const Graphic3d_Vec2i p = dev(pos);
  ctx_->MoveTo(p.x(), p.y(), view_, false);
  if (!ctx_->HasDetected()) return false;
  Handle(StdSelect_BRepOwner) o = Handle(StdSelect_BRepOwner)::DownCast(ctx_->DetectedOwner());
  if (o.IsNull() || !o->HasShape()) return false;
  out.body = bodyOf(Handle(AIS_InteractiveObject)::DownCast(o->Selectable()));
  if (out.body.isEmpty()) return false;
  out.shape = o->Shape();
  out.point = ctx_->MainSelector()->NbPicked() ? ctx_->MainSelector()->PickedPoint(1) : gp_Pnt();
  return true;
}

QImage Viewer::screenshot() { return grabFramebuffer(); }

// ---------- input ----------
void Viewer::passPress(QMouseEvent* e) {
  if (UpdateMouseButtons(dev(e->position().toPoint()), mouseButtons(e->buttons()), keyFlags(e->modifiers()), false)) update();
}
void Viewer::passRelease(QMouseEvent* e) {
  if (UpdateMouseButtons(dev(e->position().toPoint()), mouseButtons(e->buttons()), keyFlags(e->modifiers()), false)) update();
}
void Viewer::passMove(QMouseEvent* e) {
  if (UpdateMousePosition(dev(e->position().toPoint()), mouseButtons(e->buttons()), keyFlags(e->modifiers()), false)) update();
}

void Viewer::mousePressEvent(QMouseEvent* e) {
  useGl();
  setFocus();
  pressPos_ = e->position().toPoint();
  pressButton_ = e->button();
  if (drag_ == Drag::View) { passPress(e); return; }  // second button during a view drag
  if (e->button() == Qt::LeftButton && !(e->modifiers() & Qt::AltModifier) && overlay_->press(e)) { drag_ = Drag::Handle; return; }
  if (auto fn = toolPress; fn && fn(e)) { drag_ = Drag::Tool; return; }
  if (!subBase_.IsNull() && e->button() == Qt::LeftButton && !(e->modifiers() & Qt::AltModifier)) {
    const Graphic3d_Vec2i p = dev(pressPos_);
    ctx_->MoveTo(p.x(), p.y(), view_, false);
    Handle(StdSelect_BRepOwner) o = ctx_->HasDetected() ? Handle(StdSelect_BRepOwner)::DownCast(ctx_->DetectedOwner()) : Handle(StdSelect_BRepOwner)();
    if (!o.IsNull() && o->HasShape() && o->Selectable() == subBase_) {
      drag_ = Drag::Tool;
      auto fn = subPick_;
      if (fn) fn(o->Shape());
      return;
    }
  } else if (e->button() == Qt::LeftButton && !(e->modifiers() & Qt::AltModifier) && !pickAll_) {
    Graphic3d_Vec2i p = dev(pressPos_);
    ctx_->MoveTo(p.x(), p.y(), view_, false);
    if (!manip_.IsNull() && manip_->HasActiveMode()) {
      manip_->StartTransform(p.x(), p.y(), view_);
      manipStart_ = gp_Trsf();
      dragTrsf_ = gp_Trsf();
      drag_ = Drag::Manip;
      return;
    }
    PickResult r = pick(pressPos_);
    if (!r.bodyId.isEmpty() && !partsLocked) {
      drag_ = Drag::Pending;
      pressBody_ = r.bodyId;
      dragZ_ = r.point.Z();
      dragStart_ = r.point;
      return;
    }
  }
  drag_ = Drag::View;
  passPress(e);
}

void Viewer::dragBodiesTo(const QPoint& pos) {
  gp_Pnt p;
  if (!planeHit(pos, dragZ_, p)) return;
  double snap = App::I().doc.value("settings").toObject().value("snap").toDouble(1);
  gp_Vec d(snapTo(p.X() - dragStart_.X(), snap), snapTo(p.Y() - dragStart_.Y(), snap), 0);
  dragTrsf_.SetTranslation(d);
  for (const auto& id : dragIds_)
    if (shapes_.contains(id)) ctx_->SetLocation(shapes_[id], TopLoc_Location(dragTrsf_));
  if (!manip_.IsNull()) ctx_->SetLocation(manip_, TopLoc_Location(dragTrsf_));
  emit hoverInfo(QString("Moving  X %1  Y %2").arg(Settings::get().len(d.X()), Settings::get().len(d.Y())));
  redraw();
}

void Viewer::mouseMoveEvent(QMouseEvent* e) {
  useGl();
  QPoint pos = e->position().toPoint();
  switch (drag_) {
    case Drag::Handle:
      overlay_->drag(e);
      return;
    case Drag::Tool:
      if (auto fn = toolMove) fn(e);
      return;
    case Drag::Manip: {
      Graphic3d_Vec2i p = dev(pos);
      gp_Trsf t;
      if (manip_->ObjectTransformation(p.x(), p.y(), view_, t)) {
        const Settings& S = Settings::get();
        double snap = App::I().doc.value("settings").toObject().value("snap").toDouble(1);
        if (gizmoMode_ == "translate") {
          gp_XYZ v = t.TranslationPart();
          t = gp_Trsf();
          t.SetTranslation(gp_Vec(snapTo(v.X(), snap), snapTo(v.Y(), snap), snapTo(v.Z(), snap)));
          emit hoverInfo(QString("Move  %1, %2, %3").arg(S.len(t.TranslationPart().X()), S.len(t.TranslationPart().Y()), S.len(t.TranslationPart().Z())));
        } else {
          gp_XYZ axis;
          double ang = 0;
          if (t.GetRotation(axis, ang) && axis.Modulus() > 1e-9) {
            double step = (e->modifiers() & Qt::ShiftModifier) ? 1.0 : S.snapAngle;
            double deg = snapTo(ang * 180 / M_PI, step);
            gp_Pnt c = manip_->Position().Location();
            gp_Trsf rt;
            rt.SetRotation(gp_Ax1(c, gp_Dir(axis)), deg * M_PI / 180);
            t = rt;
            emit hoverInfo(QString("Turn  %1 degrees").arg(deg));
          }
        }
        manip_->Transform(t);
        dragTrsf_ = t;
        redraw();
      }
      return;
    }
    case Drag::Pending:
      if ((pos - pressPos_).manhattanLength() > 4) {
        App& A = App::I();
        if (!A.sel.contains(pressBody_)) emit bodyClicked(pressBody_, false);
        dragIds_ = QStringList(A.sel.begin(), A.sel.end());
        dragTrsf_ = gp_Trsf();
        gp_Pnt p0;
        if (planeHit(pressPos_, dragZ_, p0)) dragStart_ = p0;
        drag_ = Drag::Bodies;
        if (partDrag) partDrag(0, pos, dragIds_);
        dragBodiesTo(pos);
      }
      return;
    case Drag::Bodies:
      dragBodiesTo(pos);
      if (partDrag) partDrag(1, pos, dragIds_);
      return;
    case Drag::View:
    case Drag::None:
      if (drag_ == Drag::None && overlay_->hover(pos)) return;
      if (auto fn = toolHover; fn && drag_ == Drag::None) fn(e);
      passMove(e);
      return;
  }
}

void Viewer::mouseReleaseEvent(QMouseEvent* e) {
  useGl();
  QPoint pos = e->position().toPoint();
  Drag d = drag_;
  if (e->buttons() == Qt::NoButton) drag_ = Drag::None;
  switch (d) {
    case Drag::Handle:
      overlay_->release(e);
      return;
    case Drag::Tool:
      if (auto fn = toolRelease) fn(e);
      return;
    case Drag::Manip: {
      manip_->StopTransform(Standard_True);
      QStringList ids(App::I().sel.begin(), App::I().sel.end());
      if (dragTrsf_.Form() != gp_Identity) emit transformCommitted(ids, dragTrsf_);
      emit hoverInfo({});
      return;
    }
    case Drag::Pending:
      emit bodyClicked(pressBody_, e->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier | Qt::MetaModifier));
      return;
    case Drag::Bodies:
      if (partDrag && partDrag(2, pos, dragIds_)) { emit hoverInfo({}); redraw(); return; }
      if (dragTrsf_.TranslationPart().Modulus() > 1e-9) emit transformCommitted(dragIds_, dragTrsf_);
      else for (const auto& id : dragIds_) if (shapes_.contains(id)) ctx_->ResetLocation(shapes_[id]);
      emit hoverInfo({});
      redraw();
      return;
    case Drag::View:
    case Drag::None: {
      bool click = (pos - pressPos_).manhattanLength() <= 4;
      PickResult r;
      if (click && pickAll_ && e->button() == Qt::LeftButton) {
        passRelease(e);
        SubPick sp;
        if (detectSub(pos, sp)) { if (auto fn = onPickAll_) fn(sp); }
        else { r = pick(pos); if (!r.cube) if (auto fn = onPickEmpty_) fn(pos); }
        return;
      }
      if (click) r = pick(pos);
      passRelease(e);
      if (click && !r.cube) {
        if (e->button() == Qt::RightButton) {
          if (!r.bodyId.isEmpty() && !App::I().sel.contains(r.bodyId)) emit bodyClicked(r.bodyId, false);
          emit contextMenuAt(r.bodyId, e->globalPosition().toPoint());
        } else if (e->button() == Qt::LeftButton && r.bodyId.isEmpty() && !r.manipulator) emit emptyClicked(pos);
      }
      return;
    }
  }
}

void Viewer::wheelEvent(QWheelEvent* e) {
  const Settings& S = Settings::get();
  Graphic3d_Vec2i p = dev(e->position().toPoint());
  if (S.mouse == "trackpad" && !e->pixelDelta().isNull() && !(e->modifiers() & Qt::ControlModifier)) {
    QPoint d = e->pixelDelta();
    view_->Pan(int(d.x() * devicePixelRatioF()), int(-d.y() * devicePixelRatioF()), 1.0, Standard_True);
    update();
    return;
  }
  double delta = double(e->angleDelta().y()) / 8.0 * S.zoomSpeed * (S.invertZoom ? -1 : 1);
  if (delta == 0) delta = double(e->pixelDelta().y()) / 2.0 * S.zoomSpeed * (S.invertZoom ? -1 : 1);
  bool ok = S.zoomToCursor ? UpdateZoom(Aspect_ScrollDelta(p, delta)) : UpdateZoom(Aspect_ScrollDelta(delta));
  if (ok) update();
}

bool Viewer::event(QEvent* e) {
  if (e->type() == QEvent::NativeGesture) {
    auto* g = static_cast<QNativeGestureEvent*>(e);
    if (g->gestureType() == Qt::ZoomNativeGesture) {
      if (UpdateZoom(Aspect_ScrollDelta(dev(g->position().toPoint()), g->value() * 100.0))) update();
      return true;
    }
  }
  return QOpenGLWidget::event(e);
}
