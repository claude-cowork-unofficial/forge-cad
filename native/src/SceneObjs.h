// Objects shown in the 3D view besides the parts: colored meshes (stress, pressure, overhangs,
// speed slices) and colored line bundles (sketches, flow lines).
#pragma once
#include <AIS_InteractiveObject.hxx>
#include <vector>

class MeshObj : public AIS_InteractiveObject {
  DEFINE_STANDARD_RTTI_INLINE(MeshObj, AIS_InteractiveObject)
 public:
  std::vector<float> V, N, C;   // position, normal, color (0..1) per vertex
  std::vector<unsigned> T;
  float alpha = 1;
  bool unlit = false;
  void Compute(const Handle(PrsMgr_PresentationManager)&, const Handle(Prs3d_Presentation)& prs, const Standard_Integer) override;
  void ComputeSelection(const Handle(SelectMgr_Selection)&, const Standard_Integer) override {}
};

class LinesObj : public AIS_InteractiveObject {
  DEFINE_STANDARD_RTTI_INLINE(LinesObj, AIS_InteractiveObject)
 public:
  std::vector<float> P, C;      // two points per segment; color per point
  float width = 1.6f;
  void Compute(const Handle(PrsMgr_PresentationManager)&, const Handle(Prs3d_Presentation)& prs, const Standard_Integer) override;
  void ComputeSelection(const Handle(SelectMgr_Selection)&, const Standard_Integer) override {}
};
