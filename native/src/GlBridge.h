// The only place that touches OpenCascade's raw OpenGL headers. They clash with the system
// OpenGL headers that Qt includes on macOS, so no Qt header may be included in GlBridge.cpp.
#pragma once
#include <Aspect_Drawable.hxx>
#include <Graphic3d_GraphicDriver.hxx>
#include <V3d_View.hxx>

namespace GlBridge {
Handle(Graphic3d_GraphicDriver) makeDriver();
// Attach the view to the OpenGL context that is current now. first = the view had no window yet.
bool attach(const Handle(V3d_View)& view, Aspect_Drawable topLevel, int w, int h, bool coreProfile, bool& first);
bool needsAttach(const Handle(V3d_View)& view, Aspect_Drawable topLevel);
// Point the view at the framebuffer that is bound now and follow its size.
bool beginFrame(const Handle(V3d_View)& view);
void endFrame(const Handle(V3d_View)& view);
}
