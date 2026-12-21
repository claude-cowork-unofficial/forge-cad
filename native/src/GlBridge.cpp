#ifdef _WIN32
// first, before OpenCascade headers pull in a cut-down windows.h without the GDI calls used below
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <OpenGl_Context.hxx>
#include <OpenGl_FrameBuffer.hxx>
#include <OpenGl_GraphicDriver.hxx>
#include <OpenGl_View.hxx>
#include <OpenGl_Window.hxx>
#include "GlBridge.h"
#include <Aspect_DisplayConnection.hxx>
#include <Aspect_NeutralWindow.hxx>

namespace {
Aspect_Drawable nativeWindow(Aspect_Drawable topLevel) {
#ifdef _WIN32
  if (HDC dc = wglGetCurrentDC())
    if (HWND w = WindowFromDC(dc)) return (Aspect_Drawable)w;
#endif
  return topLevel;
}
}  // namespace

Handle(Graphic3d_GraphicDriver) GlBridge::makeDriver() {
  Handle(Aspect_DisplayConnection) disp = new Aspect_DisplayConnection();
  Handle(OpenGl_GraphicDriver) driver = new OpenGl_GraphicDriver(disp, false);
  driver->ChangeOptions().buffersNoSwap = true;
  driver->ChangeOptions().buffersOpaqueAlpha = true;
  driver->ChangeOptions().useSystemBuffer = false;
  // Qt's picture is plain RGBA. Below OpenGL 4.4 (every Mac, Raspberry Pi) a smoothed picture can
  // only be copied between equal formats, so OpenCascade must not use its sRGB one.
  driver->ChangeOptions().sRGBDisable = true;
  return driver;
}

bool GlBridge::attach(const Handle(V3d_View)& view, Aspect_Drawable topLevel, int width, int height, bool coreProfile, bool& first) {
  Handle(OpenGl_Context) glCtx = new OpenGl_Context();
  if (!glCtx->Init(coreProfile)) return false;
  Handle(Aspect_NeutralWindow) w = Handle(Aspect_NeutralWindow)::DownCast(view->Window());
  first = w.IsNull();
  if (first) { w = new Aspect_NeutralWindow(); w->SetVirtual(true); }
  w->SetNativeHandle(nativeWindow(topLevel));
  w->SetSize(width, height);
  view->SetWindow(w, glCtx->RenderingContext());
  return true;
}

bool GlBridge::needsAttach(const Handle(V3d_View)& view, Aspect_Drawable topLevel) {
  return view->Window()->NativeHandle() != nativeWindow(topLevel);
}

bool GlBridge::beginFrame(const Handle(V3d_View)& view) {
  Handle(OpenGl_Context) glCtx = ((OpenGl_View*)view->View().get())->GlWindow()->GetGlContext();
  Handle(OpenGl_FrameBuffer) fbo = glCtx->DefaultFrameBuffer();
  if (fbo.IsNull()) { fbo = new OpenGl_FrameBuffer(); glCtx->SetDefaultFrameBuffer(fbo); }
  if (!fbo->InitWrapper(glCtx)) return false;
  Handle(Aspect_NeutralWindow) w = Handle(Aspect_NeutralWindow)::DownCast(view->Window());
  Graphic3d_Vec2i oldSize;
  w->Size(oldSize.x(), oldSize.y());
  const Graphic3d_Vec2i newSize = fbo->GetVPSize();
  if (newSize != oldSize) { w->SetSize(newSize.x(), newSize.y()); view->MustBeResized(); view->Invalidate(); }
  return true;
}
