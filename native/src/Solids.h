// Builders for the shapes behind sketch-based and hardware features. All throw std::runtime_error
// with a message meant for the user.
#pragma once
#include "Sketch2D.h"
#include <QStringList>
#include <TopoDS_Shape.hxx>
#include <gp_Ax1.hxx>
#include <gp_Ax3.hxx>

namespace solids {
// profile indices to use; empty = all
QVector<TopoDS_Shape> profileFaces(const sk2::Plane& P, const sk2::Region& R, const QVector<int>& which);
TopoDS_Shape extrude(const TopoDS_Shape& face, const gp_Vec& v);
TopoDS_Shape revolve(const TopoDS_Shape& face, const gp_Ax1& ax, double deg);
TopoDS_Shape hull(const QVector<TopoDS_Shape>& shapes, const QString& smooth);
QVector<TopoDS_Shape> textFaces(const QString& text, const QString& family, bool bold, bool italic, double size, const QString& align, const sk2::Plane& P, double turnDeg);

struct LoftSection { sk2::Plane plane; sk2::Region region; };
TopoDS_Shape loft(const QVector<LoftSection>& s, bool ruled);
// profile: null = round pipe of the given diameter (hollow when wall > 0)
TopoDS_Shape sweep(const sk2::Plane& pathPlane, const QJsonArray& pathEnts, const LoftSection* profile, double dia, double wall, bool center);

struct HoleSpec {
  QString kind = "simple";  // simple | cbore | csink | insert | thread
  double d = 3.4, depth = 10, headD = 6.5, headH = 3.4, pitch = 0.5, major = 3, loosen = 0.1;
  bool through = true, tip = true;
};
QVector<TopoDS_Shape> holeCutters(const HoleSpec& h, const gp_Pnt& p, const gp_Dir& out, const TopoDS_Shape& body);

struct CylInfo { gp_Ax3 ax; double r = 0, z0 = 0, z1 = 0; bool hole = false; };  // z range along ax
bool cylinderOf(const TopoDS_Shape& body, const TopoDS_Shape& face, CylInfo& out);
// Turns a shaft or a bore into a thread. length 0 = all of it. The result is checked against the
// exact volume, and the cut is repeated from another start angle if it did not come out right.
TopoDS_Shape cutThread(const TopoDS_Shape& body, const CylInfo& c, double pitch, double loosen, double length, bool fromTop, bool left);

struct Screw { const char* name; double d, pitch, clear, tap, headD, headH, sinkD, insertD, insertL; };
extern const QVector<Screw> SCREWS;
}  // namespace solids
