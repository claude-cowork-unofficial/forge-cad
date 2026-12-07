// DOM helpers: element builder, toast, menu, and dialog form fields.
import { A } from './app.js';
import { parseField, fieldText } from '../expr.js';
import { icon } from './icons.js';

export function h(tag, attrs, ...kids) {
  const el = document.createElement(tag);
  if (attrs) for (const [k, v] of Object.entries(attrs)) {
    if (v == null || v === false) continue;
    if (k === 'class') el.className = v;
    else if (k === 'html') el.innerHTML = v;
    else if (k === 'text') el.textContent = v;
    else if (k.startsWith('on')) el.addEventListener(k.slice(2), v);
    else if (k === 'style' && typeof v === 'object') Object.assign(el.style, v);
    else el.setAttribute(k, v === true ? '' : v);
  }
  for (const c of kids.flat()) if (c != null && c !== false) el.append(c.nodeType ? c : document.createTextNode(String(c)));
  return el;
}
export const $ = (s) => document.querySelector(s);

let toastT = null;
export function toast(msg, bad) {
  const t = $('#toast');
  t.textContent = msg;
  t.className = bad ? 'bad' : '';
  t.style.display = 'block';
  clearTimeout(toastT);
  toastT = setTimeout(() => { t.style.display = 'none'; }, bad ? 6000 : 3200);
}

export function showMenu(x, y, items) {
  const m = $('#menu');
  m.innerHTML = '';
  for (const it of items) {
    if (it === '-') { m.append(h('hr')); continue; }
    m.append(h('button', { role: 'menuitem', onclick: () => { hideMenu(); it.fn(); } }, it.label));
  }
  m.style.display = 'block';
  const r = m.getBoundingClientRect();
  m.style.left = Math.min(x, innerWidth - r.width - 8) + 'px';
  m.style.top = Math.min(y, innerHeight - r.height - 8) + 'px';
  setTimeout(() => document.addEventListener('pointerdown', onAway, { once: true }), 0);
}
function onAway(e) { if (!$('#menu').contains(e.target)) hideMenu(); else document.addEventListener('pointerdown', onAway, { once: true }); }
export function hideMenu() { $('#menu').style.display = 'none'; }

// ---------- panel / form ----------
export function panel(iconKey, title, ...body) {
  const p = $('#panel');
  p.innerHTML = '';
  p.append(h('div', { class: 'ph' }, h('span', { html: icon(iconKey) }), h('h2', { text: title })), h('div', { class: 'pb' }, ...body));
  return p;
}

// numeric field that accepts expressions and parameter names
export function num(label, value, onChange, unit = 'mm', opts = {}) {
  const inp = h('input', { type: 'text', value: fieldText(value), spellcheck: 'false', 'aria-label': label, inputmode: 'decimal' });
  const commit = (live) => {
    try {
      const v = parseField(inp.value, A.params);
      if (opts.min != null) { const n = typeof v === 'number' ? v : null; if (n != null && n < opts.min) throw new Error('too small'); }
      inp.classList.remove('bad');
      onChange(v, live);
    } catch (e) { inp.classList.add('bad'); }
  };
  inp.addEventListener('input', () => commit(true));
  inp.addEventListener('change', () => commit(false));
  inp.addEventListener('keydown', (e) => { if (e.key === 'Enter') { commit(false); inp.blur(); } e.stopPropagation(); });
  const wrap = unit ? h('div', { class: 'unit' }, inp, h('span', { text: unit })) : inp;
  return h('div', { class: 'row' }, h('label', { text: label }), wrap);
}
export function trio(label, vals, onChange, opts = {}) {
  const ins = vals.map((v, i) => {
    const inp = h('input', { type: 'text', value: fieldText(v), 'aria-label': label + ' ' + 'XYZ'[i], title: 'XYZ'[i], spellcheck: 'false' });
    const commit = (live) => {
      try { const out = ins.map((x) => parseField(x.value, A.params)); ins.forEach((x) => x.classList.remove('bad')); onChange(out, live); } catch (e) { inp.classList.add('bad'); }
    };
    inp.addEventListener('input', () => commit(true));
    inp.addEventListener('change', () => commit(false));
    inp.addEventListener('keydown', (e) => { if (e.key === 'Enter') { commit(false); inp.blur(); } e.stopPropagation(); });
    return inp;
  });
  void opts;
  return h('div', { class: 'row' }, h('label', { text: label }), h('div', { class: 'trio' }, ...ins));
}
export function sel(label, options, value, onChange) {
  const s = h('select', { 'aria-label': label, onchange: () => onChange(s.value) }, ...options.map(([v, t]) => h('option', { value: v, selected: String(v) === String(value) }, t)));
  s.addEventListener('keydown', (e) => e.stopPropagation());
  return h('div', { class: 'row' }, h('label', { text: label }), s);
}
export function seg(label, options, value, onChange) {
  const wrap = h('div', { class: 'seg', role: 'group', 'aria-label': label });
  const btns = options.map(([v, t]) => {
    const b = h('button', { type: 'button', 'aria-pressed': String(v === value), onclick: () => { btns.forEach((x) => x.setAttribute('aria-pressed', 'false')); b.setAttribute('aria-pressed', 'true'); onChange(v); } }, t);
    return b;
  });
  wrap.append(...btns);
  return label ? h('div', { class: 'row' }, h('label', { text: label }), wrap) : wrap;
}
export function check(label, checked, onChange) {
  const c = h('input', { type: 'checkbox', checked: !!checked, onchange: () => onChange(c.checked) });
  return h('label', { class: 'chk' }, c, label);
}
export function pick(label, text, active, onActivate, onClear) {
  const el = h('div', { class: 'pick' + (active ? ' on' : ''), role: 'button', tabindex: '0', onclick: (e) => { if (e.target.tagName !== 'BUTTON') onActivate(); } },
    h('span', { class: 'cnt', text }), onClear ? h('button', { type: 'button', onclick: (e) => { e.stopPropagation(); onClear(); } }, 'Clear') : null);
  return h('div', { class: 'row' }, h('label', { text: label }), el);
}
export function actions(okText, onOk, onCancel, okDisabled) {
  return h('div', { class: 'acts' },
    h('button', { class: 'btn', type: 'button', onclick: onCancel }, 'Cancel'),
    h('button', { class: 'btn pri', type: 'button', onclick: onOk, disabled: !!okDisabled, id: 'okbtn' }, okText));
}
export function note(text, bad) { return h('div', { class: 'note' + (bad ? ' bad' : ''), text }); }
export function fmt(v, d = 2) {
  if (!isFinite(v)) return '-';
  const a = Math.abs(v);
  if (a !== 0 && (a < 0.01 || a >= 1e6)) return v.toExponential(2);
  let s = v.toFixed(d);
  if (s.includes('.')) s = s.replace(/0+$/, '').replace(/\.$/, '');
  return s === '-0' ? '0' : s;
}
