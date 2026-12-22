// 2D sketch geometry: entities (JSON, same as the web version) -> segments, loops, profiles.
#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QPointF>
#include <QVector>
#include <gp_Dir.hxx>
#include <gp_Pnt.hxx>
#include <gp_Vec.hxx>

namespace sk2 {
using P2 = QPointF;

struct Seg { char t = 'L'; P2 a, m, b; double r = 0; };  // 'L' line a-b, 'A' arc a-(m)-b, 'C' circle center a, radius r
struct Loop { QVector<Seg> segs; QVector<int> ents; QVector<P2> poly; double area = 0; };
// inner: the inside of a hole. It is only used when picked, so "all shapes" keeps its holes open.
struct Profile { int outer = -1; QVector<int> holes; double area = 0; bool inner = false; };
struct Region { QVector<Loop> loops; QVector<Profile> profiles; };

struct Plane {
  gp_Pnt o;
  gp_Dir x{1, 0, 0}, y{0, 1, 0}, n{0, 0, 1};
  gp_Pnt at(const P2& p) const { return o.Translated(gp_Vec(x) * p.x() + gp_Vec(y) * p.y()); }
  P2 to2(const gp_Pnt& p) const { gp_Vec d(o, p); return P2(d.Dot(gp_Vec(x)), d.Dot(gp_Vec(y))); }
};
Plane planeOf(const QJsonObject& pl);
QJsonObject planeJson(const gp_Pnt& o, const gp_Dir& x, const gp_Dir& n);
QJsonObject standardPlane(const QString& name, double off = 0);
QJsonObject facePlane(const gp_Pnt& c, const gp_Dir& n);

P2 pt(const QJsonValue& v);
QJsonArray js(const P2& p);
bool arcCenter(const P2& a, const P2& m, const P2& b, P2& c);
QVector<P2> tessArc(const P2& a, const P2& m, const P2& b, double maxStepDeg = 6);
QVector<P2> polyVerts(const QJsonObject& e);
QVector<Seg> segments(const QJsonObject& e, bool* closed = nullptr);
QVector<P2> segPoints(const Seg& s, double stepDeg = 6);  // open polyline (a circle repeats its first point)
double polyArea(const QVector<P2>& p);
bool pointIn(const P2& p, const QVector<P2>& poly);
Region buildProfiles(const QJsonArray& ents);
int profileAt(const Region& r, const P2& p);  // innermost profile containing p, or -1
double distTo(const QJsonObject& e, const P2& p);
QVector<P2> snapPoints(const QJsonObject& e);
double dist(const P2& a, const P2& b);
}  // namespace sk2
