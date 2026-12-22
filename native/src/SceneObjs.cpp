#include "SceneObjs.h"

#include <Graphic3d_ArrayOfSegments.hxx>
#include <Graphic3d_ArrayOfTriangles.hxx>
#include <Graphic3d_AspectFillArea3d.hxx>
#include <Graphic3d_AspectLine3d.hxx>
#include <Graphic3d_Group.hxx>
#include <Prs3d_Presentation.hxx>

static Graphic3d_Vec4ub rgb(const std::vector<float>& C, size_t i, float a) {
  auto b = [](float v) { return Standard_Byte(std::max(0.f, std::min(255.f, v * 255.f + 0.5f))); };
  return Graphic3d_Vec4ub(b(C[3 * i]), b(C[3 * i + 1]), b(C[3 * i + 2]), b(a));
}

void MeshObj::Compute(const Handle(PrsMgr_PresentationManager)&, const Handle(Prs3d_Presentation)& prs, const Standard_Integer) {
  const size_t nv = V.size() / 3;
  if (!nv || T.empty()) return;
  Handle(Graphic3d_ArrayOfTriangles) arr = new Graphic3d_ArrayOfTriangles(int(nv), int(T.size()), !unlit, true);
  for (size_t i = 0; i < nv; i++) {
    const int k = arr->AddVertex(V[3 * i], V[3 * i + 1], V[3 * i + 2]);
    if (!unlit) arr->SetVertexNormal(k, N[3 * i], N[3 * i + 1], N[3 * i + 2]);
    arr->SetVertexColor(k, rgb(C, i, alpha));
  }
  for (unsigned t : T) arr->AddEdge(int(t) + 1);
  Handle(Graphic3d_AspectFillArea3d) a = new Graphic3d_AspectFillArea3d();
  a->SetInteriorStyle(Aspect_IS_SOLID);
  a->SetShadingModel(unlit ? Graphic3d_TypeOfShadingModel_Unlit : Graphic3d_TypeOfShadingModel_Phong);
  a->SetFaceCulling(Graphic3d_TypeOfBackfacingModel_DoubleSided);
  a->SetInteriorColor(Quantity_ColorRGBA(Quantity_Color(1, 1, 1, Quantity_TOC_RGB), alpha));
  if (alpha < 1) a->SetAlphaMode(Graphic3d_AlphaMode_Blend);
  Graphic3d_MaterialAspect m(Graphic3d_NameOfMaterial_Plastified);
  m.SetColor(Quantity_NOC_WHITE);
  a->SetFrontMaterial(m);
  a->SetBackMaterial(m);
  Handle(Graphic3d_Group) g = prs->NewGroup();
  g->SetGroupPrimitivesAspect(a);
  g->AddPrimitiveArray(arr);
}

void LinesObj::Compute(const Handle(PrsMgr_PresentationManager)&, const Handle(Prs3d_Presentation)& prs, const Standard_Integer) {
  const size_t n = P.size() / 3;
  if (n < 2) return;
  Handle(Graphic3d_ArrayOfSegments) arr = new Graphic3d_ArrayOfSegments(int(n), 0, true);
  for (size_t i = 0; i < n; i++) {
    const int k = arr->AddVertex(P[3 * i], P[3 * i + 1], P[3 * i + 2]);
    arr->SetVertexColor(k, rgb(C, i, 1));
  }
  Handle(Graphic3d_Group) g = prs->NewGroup();
  g->SetGroupPrimitivesAspect(new Graphic3d_AspectLine3d(Quantity_Color(1, 1, 1, Quantity_TOC_RGB), Aspect_TOL_SOLID, width));
  g->AddPrimitiveArray(arr);
}
