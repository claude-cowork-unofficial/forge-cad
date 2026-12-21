#include "Expr.h"
#include <QJsonObject>
#include <QRegularExpression>
#include <cmath>
#include <vector>

namespace {
struct Tok { char t; double v = 0; QString id; };  // t: 'n' number, 'i' identifier, or operator char

std::vector<Tok> tokenize(const QString& s) {
  std::vector<Tok> out;
  int i = 0, n = s.size();
  while (i < n) {
    QChar c = s[i];
    if (c.isSpace()) { i++; continue; }
    if (c.isDigit() || c == '.') {
      int j = i;
      while (j < n && (s[j].isDigit() || s[j] == '.')) j++;
      if (j < n && s[j] == 'e' && j + 1 < n && (s[j + 1] == '-' || s[j + 1] == '+' || s[j + 1].isDigit()) &&
          !(j + 2 < n && s[j + 2].isLetter())) {
        j++;
        if (s[j] == '-' || s[j] == '+') j++;
        while (j < n && s[j].isDigit()) j++;
      }
      bool ok = false;
      double v = s.mid(i, j - i).toDouble(&ok);
      if (!ok) throw ExprError("Bad number");
      out.push_back({'n', v, {}});
      i = j;
      continue;
    }
    if (c.isLetter() || c == '_') {
      int j = i;
      while (j < n && (s[j].isLetterOrNumber() || s[j] == '_')) j++;
      out.push_back({'i', 0, s.mid(i, j - i)});
      i = j;
      continue;
    }
    if (QString("+-*/^%(),").contains(c)) { out.push_back({char(c.toLatin1()), 0, {}}); i++; continue; }
    throw ExprError(QString("Unexpected \"%1\"").arg(c).toStdString());
  }
  return out;
}

double unitFactor(const QString& u, bool& ok) {
  ok = true;
  if (u == "mm" || u == "deg") return 1;
  if (u == "cm") return 10;
  if (u == "m") return 1000;
  if (u == "in") return 25.4;
  if (u == "ft") return 304.8;
  ok = false;
  return 1;
}

struct Parser {
  const std::vector<Tok>& t;
  const Params& params;
  size_t p = 0;
  const Tok* peek() const { return p < t.size() ? &t[p] : nullptr; }
  bool is(char c) const { return peek() && peek()->t == c; }
  void eat(char c) {
    if (!is(c)) throw ExprError(std::string("Expected ") + c);
    p++;
  }
  double expr() {
    double v = term();
    while (is('+') || is('-')) {
      char op = t[p++].t;
      double r = term();
      v = op == '+' ? v + r : v - r;
    }
    return v;
  }
  double term() {
    double v = power();
    while (is('*') || is('/') || is('%')) {
      char op = t[p++].t;
      double r = power();
      v = op == '*' ? v * r : op == '/' ? v / r : std::fmod(v, r);
    }
    return v;
  }
  double power() {
    double b = unary();
    if (is('^')) { p++; return std::pow(b, power()); }
    return b;
  }
  double unary() {
    if (is('-')) { p++; return -unary(); }
    if (is('+')) { p++; return unary(); }
    return atom();
  }
  double callFn(const QString& f, const std::vector<double>& a) {
    const double D = M_PI / 180.0;
    auto need = [&](size_t k) { if (a.size() < k) throw ExprError(("Function " + f + " needs more values").toStdString()); };
    if (f == "sin") { need(1); return std::sin(a[0] * D); }
    if (f == "cos") { need(1); return std::cos(a[0] * D); }
    if (f == "tan") { need(1); return std::tan(a[0] * D); }
    if (f == "asin") { need(1); return std::asin(a[0]) / D; }
    if (f == "acos") { need(1); return std::acos(a[0]) / D; }
    if (f == "atan") { need(1); return std::atan(a[0]) / D; }
    if (f == "sqrt") { need(1); return std::sqrt(a[0]); }
    if (f == "abs") { need(1); return std::fabs(a[0]); }
    if (f == "round") { need(1); return std::floor(a[0] + 0.5); }
    if (f == "floor") { need(1); return std::floor(a[0]); }
    if (f == "ceil") { need(1); return std::ceil(a[0]); }
    if (f == "log") { need(1); return std::log10(a[0]); }
    if (f == "ln") { need(1); return std::log(a[0]); }
    if (f == "pow") { need(2); return std::pow(a[0], a[1]); }
    if (f == "min" || f == "max") {
      need(1);
      double v = a[0];
      for (double x : a) v = f == "min" ? std::min(v, x) : std::max(v, x);
      return v;
    }
    throw ExprError(("Unknown function " + f).toStdString());
  }
  double atom() {
    const Tok* k = peek();
    if (!k) throw ExprError("Unexpected end");
    if (k->t == 'n') {
      p++;
      double v = k->v;
      if (peek() && peek()->t == 'i') {
        bool ok;
        double f = unitFactor(peek()->id, ok);
        if (ok) { v *= f; p++; }
      }
      return v;
    }
    if (k->t == '(') { p++; double v = expr(); eat(')'); return v; }
    if (k->t == 'i') {
      p++;
      if (is('(')) {
        p++;
        std::vector<double> args;
        if (!is(')')) {
          args.push_back(expr());
          while (is(',')) { p++; args.push_back(expr()); }
        }
        eat(')');
        return callFn(k->id, args);
      }
      if (params.contains(k->id)) return params.value(k->id);
      if (k->id == "pi" || k->id == "PI") return M_PI;
      if (k->id == "e") return M_E;
      throw ExprError(("Unknown name \"" + k->id + "\"").toStdString());
    }
    throw ExprError(std::string("Unexpected ") + k->t);
  }
};
}  // namespace

double evalExpr(const QString& src, const Params& params) {
  auto toks = tokenize(src);
  Parser P{toks, params};
  double v = P.expr();
  if (P.p < toks.size()) throw ExprError("Unexpected text at the end");
  if (!std::isfinite(v)) throw ExprError("Not a finite number");
  return v;
}

void evalParams(const QJsonArray& list, Params& values, QMap<QString, QString>& errors) {
  static const QRegularExpression nameRe("^[A-Za-z_][A-Za-z_0-9]*$");
  for (const auto& it : list) {
    QJsonObject o = it.toObject();
    QString name = o.value("name").toString();
    if (!nameRe.match(name).hasMatch()) { errors[name] = "Bad name"; continue; }
    try {
      QJsonValue e = o.value("expr");
      values[name] = e.isDouble() ? e.toDouble() : evalExpr(e.toString(), values);
    } catch (const std::exception& ex) { errors[name] = ex.what(); }
  }
}

QJsonValue resolveDeep(const QJsonValue& v, const Params& params) {
  if (v.isString()) {
    QString s = v.toString();
    return s.startsWith('=') ? QJsonValue(evalExpr(s.mid(1), params)) : v;
  }
  if (v.isArray()) {
    QJsonArray a;
    for (const auto& x : v.toArray()) a.append(resolveDeep(x, params));
    return a;
  }
  if (v.isObject()) {
    QJsonObject o = v.toObject(), out;
    for (auto it = o.begin(); it != o.end(); ++it) out.insert(it.key(), resolveDeep(it.value(), params));
    return out;
  }
  return v;
}

QJsonValue parseField(const QString& text, const Params& params) {
  static const QRegularExpression plain("^-?\\d*\\.?\\d+(e-?\\d+)?$", QRegularExpression::CaseInsensitiveOption);
  QString s = text.trimmed();
  if (plain.match(s).hasMatch()) return s.toDouble();
  evalExpr(s, params);
  return "=" + s;
}

QString fieldText(const QJsonValue& v) {
  if (v.isString()) { QString s = v.toString(); return s.startsWith('=') ? s.mid(1) : s; }
  if (v.isDouble()) return QString::number(std::round(v.toDouble() * 10000) / 10000, 'g', 12);
  return {};
}
