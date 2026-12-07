// Safe math-expression evaluator for parameters and numeric fields.
// Supports + - * / ^ %, parentheses, numbers with optional unit (mm, cm, m, in, deg),
// named parameters, and a few functions. No eval().

const FUNCS = {
  sin: (d) => Math.sin(d * Math.PI / 180),
  cos: (d) => Math.cos(d * Math.PI / 180),
  tan: (d) => Math.tan(d * Math.PI / 180),
  asin: (v) => Math.asin(v) * 180 / Math.PI,
  acos: (v) => Math.acos(v) * 180 / Math.PI,
  atan: (v) => Math.atan(v) * 180 / Math.PI,
  sqrt: Math.sqrt, abs: Math.abs, round: Math.round, floor: Math.floor, ceil: Math.ceil,
  min: Math.min, max: Math.max, pow: Math.pow, log: Math.log10, ln: Math.log,
};
const CONSTS = { pi: Math.PI, PI: Math.PI, e: Math.E };
const UNITS = { mm: 1, cm: 10, m: 1000, in: 25.4, ft: 304.8, deg: 1 };

function tokenize(src) {
  const toks = [];
  let i = 0;
  while (i < src.length) {
    const c = src[i];
    if (/\s/.test(c)) { i++; continue; }
    if (/[0-9.]/.test(c)) {
      let j = i;
      while (j < src.length && /[0-9.]/.test(src[j])) j++;
      if (src[j] === 'e' && /[-+0-9]/.test(src[j + 1] || '') && !/[a-z]/i.test(src[j + 2] || '0')) {
        j++; if (src[j] === '-' || src[j] === '+') j++;
        while (j < src.length && /[0-9]/.test(src[j])) j++;
      }
      const num = parseFloat(src.slice(i, j));
      if (isNaN(num)) throw new Error('Bad number');
      toks.push({ t: 'n', v: num });
      i = j; continue;
    }
    if (/[A-Za-z_]/.test(c)) {
      let j = i;
      while (j < src.length && /[A-Za-z_0-9]/.test(src[j])) j++;
      toks.push({ t: 'id', v: src.slice(i, j) });
      i = j; continue;
    }
    if ('+-*/^%(),'.includes(c)) { toks.push({ t: c }); i++; continue; }
    throw new Error('Unexpected "' + c + '"');
  }
  return toks;
}

export function evalExpr(src, params = {}) {
  if (typeof src === 'number') return src;
  const toks = tokenize(String(src));
  let p = 0;
  const peek = () => toks[p];
  const eat = (t) => { if (!toks[p] || toks[p].t !== t) throw new Error('Expected ' + t); return toks[p++]; };
  function expr() {
    let v = term();
    while (peek() && (peek().t === '+' || peek().t === '-')) {
      const op = toks[p++].t; const r = term();
      v = op === '+' ? v + r : v - r;
    }
    return v;
  }
  function term() {
    let v = power();
    while (peek() && (peek().t === '*' || peek().t === '/' || peek().t === '%')) {
      const op = toks[p++].t; const r = power();
      v = op === '*' ? v * r : op === '/' ? v / r : v % r;
    }
    return v;
  }
  function power() {
    const b = unary();
    if (peek() && peek().t === '^') { p++; return Math.pow(b, power()); }
    return b;
  }
  function unary() {
    if (peek() && peek().t === '-') { p++; return -unary(); }
    if (peek() && peek().t === '+') { p++; return unary(); }
    return atom();
  }
  function atom() {
    const t = peek();
    if (!t) throw new Error('Unexpected end');
    if (t.t === 'n') {
      p++;
      let v = t.v;
      if (peek() && peek().t === 'id' && UNITS[peek().v] !== undefined) v *= UNITS[toks[p++].v];
      return v;
    }
    if (t.t === '(') { p++; const v = expr(); eat(')'); return v; }
    if (t.t === 'id') {
      p++;
      if (peek() && peek().t === '(') {
        const fn = FUNCS[t.v];
        if (!fn) throw new Error('Unknown function ' + t.v);
        p++;
        const args = [];
        if (peek() && peek().t !== ')') {
          args.push(expr());
          while (peek() && peek().t === ',') { p++; args.push(expr()); }
        }
        eat(')');
        return fn(...args);
      }
      if (Object.prototype.hasOwnProperty.call(params, t.v)) return params[t.v];
      if (CONSTS[t.v] !== undefined) return CONSTS[t.v];
      throw new Error('Unknown name "' + t.v + '"');
    }
    throw new Error('Unexpected ' + t.t);
  }
  const v = expr();
  if (p < toks.length) throw new Error('Unexpected ' + (toks[p].v || toks[p].t));
  if (!isFinite(v)) throw new Error('Not a finite number');
  return v;
}

// Evaluate the user parameter table in order; returns {values, errors}
export function evalParams(list) {
  const values = {}; const errors = {};
  for (const prm of list || []) {
    if (!/^[A-Za-z_][A-Za-z_0-9]*$/.test(prm.name || '')) { errors[prm.name] = 'Bad name'; continue; }
    try { values[prm.name] = evalExpr(prm.expr, values); } catch (e) { errors[prm.name] = e.message; }
  }
  return { values, errors };
}

// Values stored as strings beginning with "=" are expressions. Resolve them deeply.
export function resolveDeep(obj, params) {
  if (typeof obj === 'string') return obj.startsWith('=') ? evalExpr(obj.slice(1), params) : obj;
  if (Array.isArray(obj)) return obj.map((v) => resolveDeep(v, params));
  if (obj && typeof obj === 'object') {
    const out = {};
    for (const k of Object.keys(obj)) out[k] = resolveDeep(obj[k], params);
    return out;
  }
  return obj;
}

// Turn text typed into a numeric field into a stored value (number or "=expr").
export function parseField(text, params) {
  const s = String(text).trim();
  if (/^-?\d*\.?\d+(e-?\d+)?$/i.test(s)) return parseFloat(s);
  evalExpr(s, params); // throws if bad
  return '=' + s;
}
export function fieldText(v) {
  if (typeof v === 'string' && v.startsWith('=')) return v.slice(1);
  if (typeof v === 'number') return String(Math.round(v * 10000) / 10000);
  return String(v ?? '');
}
