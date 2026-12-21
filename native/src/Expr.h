// Safe math-expression evaluator (port of src/expr.js).
#pragma once
#include <QString>
#include <QMap>
#include <QJsonValue>
#include <QJsonArray>
#include <stdexcept>

using Params = QMap<QString, double>;

struct ExprError : std::runtime_error { using std::runtime_error::runtime_error; };

double evalExpr(const QString& src, const Params& params = {});
// Evaluate the parameter table [{name, expr}] in order.
void evalParams(const QJsonArray& list, Params& values, QMap<QString, QString>& errors);
// Strings that start with "=" are expressions; resolve them anywhere in the value.
QJsonValue resolveDeep(const QJsonValue& v, const Params& params);
// Text typed into a field -> stored value (number, or "=expr" string). Throws on bad input.
QJsonValue parseField(const QString& text, const Params& params);
QString fieldText(const QJsonValue& v);
