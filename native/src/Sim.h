// Materials and color ramps shared by the stress test, the wind tunnel and print prep.
#pragma once
#include <QColor>
#include <QPair>
#include <QString>
#include <QVector>

struct Material { const char* id; const char* name; double E, nu, strength, rho; };  // MPa, -, MPa, kg/m3
extern const QVector<Material> MATERIALS;
const Material& materialById(const QString& id);

using Ramp = QVector<QPair<double, QColor>>;
extern const Ramp STRESS_RAMP, FLOW_RAMP;
void rampColor(const Ramp& r, double t, float out[3]);
