// Forge CAD - app entry: ribbon, browser, timeline, viewport input, shortcuts, files.
import { A, on, emit, startKernel, rebuild, undo, redo, changed, pushUndo, featureById, deleteFeature, updateFeature, cursorIndex,
  bodyName, bodyColor, featureName, setLook, projectJSON, loadProject, newProject, importStep, exportStep, loadAutosave, forgetMeshes, KIND_NAMES } from './ui/app.js';
import { V, THREE, initView, syncBodies, styleBodies, pickBody, cubeHit, lookFrom, fitView, setOrtho, sceneBox, clearGroup, visOf, planeHit, geoOf, toScreen } from './ui/view.js';
import { h, $, toast, showMenu, panel, note, actions, check, fmt, seg } from './ui/dom.js';
import { icon } from './ui/icons.js';
import { T, cancelTool, startPlace, selectionPanel, commitTransform, translationMatrix, deleteSelection, duplicateSelection, groupSelection, toggleHole,
  extrudeTool, filletTool, chamferTool, shellTool, mirrorTool, patternTool, combineTool, hullTool, scaleTool, alignTool, sketchTool, measureTool, sectionTool, editFeature, dropToPlate, selectionBox } from './ui/tools.js';
import { SK, skMove, skDown, exitSketch, setTool, deleteSelected, undoSketch, endChain, typedDim, hideDim, updateEnt, sketchObjects, redraw as skRedraw } from './ui/sketcher.js';
import { stressTool, aeroTool } from './ui/sim.js';
import { H, initHandles, pickHandle, hoverHandle, clearHandles } from './ui/handles.js';
import { refreshBodyHandles } from './ui/bodyhandles.js';
import { skUp, skHover } from './ui/sketcher.js';
import { evalExpr } from './expr.js';
import { buildProfiles, arcCenter } from './sketchgeom.js';

// ---------------- ribbon ----------------
const TABS = {
  Create: [
    ['Shapes', Object.keys(KIND_NAMES).map((k) => [k, KIND_NAMES[k], () => startPlace(k), 'Add a ' + KIND_NAMES[k].toLowerCase()])],
    ['Holes', [['hole', 'Box hole', () => startPlace('box', true), 'Add a box-shaped hole'], ['hole', 'Round hole', () => startPlace('cylinder', true), 'Add a round hole']]],
    ['Sketch', [['sketch', 'Sketch', () => sketchTool(), 'Draw a 2D sketch on a plane or flat face']]],
    ['From sketch', [['extrude', 'Extrude', () => extrudeTool(), 'Pull a sketch into 3D'], ['revolve', 'Revolve', () => extrudeTool(null, true), 'Spin a sketch around an axis']]],
    ['Bring in', [['import', 'Import STEP', () => $('#fileStep').click(), 'Open a .step file as bodies']]],
  ],
  Modify: [
    ['Arrange', [['move', 'Move', () => setGizmo('translate'), 'Move with arrows (W)'], ['rotate', 'Rotate', () => setGizmo('rotate'), 'Rotate with rings (E)'], ['align', 'Align', () => alignTool(), 'Line up selected bodies'], ['import', 'Drop', () => needSel() && dropToPlate([...A.sel]), 'Drop the selection onto the build plate'], ['duplicate', 'Duplicate', () => needSel() && duplicateSelection(), 'Copy in place (Ctrl+D)']]],
    ['Shape', [['fillet', 'Fillet', () => filletTool(), 'Round edges'], ['chamfer', 'Chamfer', () => chamferTool(), 'Bevel edges'], ['shell', 'Shell', () => shellTool(), 'Hollow out a part'], ['scale', 'Scale', () => scaleTool(), 'Resize evenly']]],
    ['Combine', [['group', 'Group', () => groupSelection(), 'Merge shapes; holes cut (Ctrl+G)'], ['combine', 'Combine', () => combineTool(), 'Join, cut or intersect bodies'], ['hull', 'Hull', () => hullTool(), 'Wrap bodies in one tight skin'], ['hole', 'Solid/Hole', () => needSel() && toggleHole(), 'Switch between solid and hole (H)']]],
    ['Copy', [['mirror', 'Mirror', () => mirrorTool(), 'Mirror across a plane'], ['pattern', 'Pattern', () => patternTool(), 'Repeat in rows or a circle']]],
    ['Remove', [['delete', 'Delete', () => needSel() && deleteSelection(), 'Delete the selection (Del)']]],
  ],
  Inspect: [
    ['Inspect', [['measure', 'Measure', () => measureTool(), 'Distance between two points'], ['section', 'Section', () => sectionTool(), 'Cut the view open']]],
    ['View', [['fit', 'Fit all', () => fitView(), 'Zoom to fit (F)'], ['home', 'Home view', () => fitView(null, new THREE.Vector3(0.55, -0.85, 0.65)), 'Back to the start view'], ['ortho', 'Flat view', () => toggleOrtho(), 'Switch perspective / orthographic']]],
  ],
  Simulate: [
    ['Strength', [['stress', 'Stress test', () => stressTool(), 'See where a part is weak (red) or strong (green)']]],
    ['Air', [['wind', 'Wind tunnel', () => aeroTool(), 'Blow air over the part: drag, lift, pressure']]],
  ],
};
const SKETCH_TAB = [
  ['Draw', [['line', 'Line', () => setTool('line'), 'Line (L)'], ['rect', 'Rectangle', () => setTool('rect'), 'Corner rectangle (R)'], ['crect', 'Center rect', () => setTool('crect'), 'Rectangle from its center'], ['circle', 'Circle', () => setTool('circle'), 'Circle (C)'], ['arc', 'Arc', () => setTool('arc'), '3-point arc (A)'], ['poly', 'Polygon', () => setTool('poly'), 'Polygon (P)'], ['slot', 'Slot', () => setTool('slot'), 'Slot (S)']]],
  ['Edit', [['select', 'Select', () => setTool('select'), 'Drag points and curves with the mouse (Esc)'], ['cons', 'Construction', () => { SK.cons = !SK.cons; renderRibbon(); sketchPanel(); }, 'Draw helper lines that do not make shapes (X)'], ['undo', 'Undo', () => undoSketch(), 'Undo in sketch (Ctrl+Z)'], ['trash', 'Delete', () => deleteSelected(), 'Delete picked curve (Del)']]],
  ['Finish', [['finish', 'Finish', () => exitSketch(true), 'Finish the sketch'], ['cancel', 'Cancel', () => exitSketch(false), 'Throw away the changes']]],
];
let tab = 'Create';
function needSel() { if (!A.sel.size) { toast('Select something first.', true); return false; } return true; }
function renderTabs() {
  const t = $('#tabs');
  t.innerHTML = '';
  const names = SK.active ? ['Sketch'] : Object.keys(TABS);
  for (const n of names) t.append(h('button', { class: 'tab' + (n === 'Sketch' ? ' sk' : ''), role: 'tab', 'aria-selected': String(SK.active || n === tab), onclick: () => { tab = n; renderTabs(); renderRibbon(); } }, n));
}
function renderRibbon() {
  const r = $('#ribbon');
  r.innerHTML = '';
  const groups = SK.active ? SKETCH_TAB : TABS[tab];
  for (const [label, btns] of groups) {
    r.append(h('div', { class: 'grp' }, h('div', { class: 'btns' }, ...btns.map(([ic, text, fn, tip]) => {
      const pressed = SK.active ? ((['line', 'rect', 'crect', 'circle', 'arc', 'poly', 'slot', 'select'].includes(ic) && SK.tool === ic) || (ic === 'cons' && SK.cons)) : (ic === 'move' && V.gizmoMode === 'translate') || (ic === 'rotate' && V.gizmoMode === 'rotate');
      const shape = !SK.active && KIND_NAMES[ic] ? ic : (!SK.active && ic === 'hole' ? (text === 'Box hole' ? 'box' : 'cylinder') : null);
      return h('button', { class: 'rb', type: 'button', title: tip + (shape ? ' (click, or drag it onto the plate)' : ''), 'data-shape': shape || undefined, 'data-hole': ic === 'hole' && shape ? '1' : undefined, 'aria-pressed': String(!!pressed), onclick: () => { fn(); if (SK.active) { renderRibbon(); sketchPanel(); } else renderRibbon(); } }, h('span', { html: icon(ic) }), text);
    })), h('div', { class: 'gl', text: label })));
  }
}

// ---------------- file bar ----------------
function renderFileBar() {
  const b = $('#filebar');
  b.innerHTML = '';
  const btn = (ic, text, fn, tip, dis) => h('button', { type: 'button', title: tip, onclick: fn, disabled: !!dis }, h('span', { html: icon(ic) }), text);
  b.append(
    btn('new', '', () => { if (A.doc.features.length && !confirmNew()) return; newProject(); toast('New design started. Ctrl+Z brings the old one back.'); }, 'New design'),
    btn('open', '', () => $('#fileOpen').click(), 'Open a project (Ctrl+O)'),
    btn('save', 'Save', saveProject, 'Save the project (Ctrl+S)'),
    btn('export', 'Export STEP', exportStepFile, 'Export real STEP (selected bodies, or all)'),
    btn('undo', '', undo, 'Undo (Ctrl+Z)', !A.undoStack.length),
    btn('redo', '', redo, 'Redo (Ctrl+Y)', !A.redoStack.length));
}
function confirmNew() { return true; }

// host bridge: native save dialog when running in the Forge CAD desktop app
const host = window.chrome && window.chrome.webview ? window.chrome.webview : null;
let hostReq = 0;
const hostWait = new Map();
if (host) host.addEventListener('message', (e) => { const m = e.data; const p = hostWait.get(m.id); if (p) { hostWait.delete(m.id); p(m); } });
function saveText(name, text, kind) {
  if (host) {
    return new Promise((resolve) => {
      const id = ++hostReq;
      hostWait.set(id, resolve);
      host.postMessage({ cmd: 'saveFile', id, name, text, kind });
    }).then((m) => { if (m.ok) toast('Saved ' + m.path); else if (m.error) toast(m.error, true); return m.ok; });
  }
  const a = document.createElement('a');
  a.href = URL.createObjectURL(new Blob([text], { type: 'application/octet-stream' }));
  a.download = name;
  document.body.append(a); a.click(); a.remove();
  setTimeout(() => URL.revokeObjectURL(a.href), 4000);
  toast('Saved ' + name + ' to your downloads.');
  return Promise.resolve(true);
}
const safeName = (s) => (s || 'Untitled').replace(/[^A-Za-z0-9 ._-]+/g, '').trim() || 'Untitled';
function saveProject() { saveText(safeName(A.doc.name) + '.forgecad', projectJSON(), 'project'); }
async function exportStepFile() {
  const solids = A.bodies.filter((b) => !b.hole && !(A.doc.look[b.id] && A.doc.look[b.id].hidden));
  let ids = [...A.sel].filter((id) => solids.some((b) => b.id === id));
  if (!ids.length) ids = solids.map((b) => b.id);
  if (!ids.length) { toast('Nothing to export yet.', true); return; }
  toast('Writing STEP...');
  try {
    const r = await exportStep(ids);
    for (const w of r.warnings) toast(w, true);
    const name = safeName(A.doc.name) + (ids.length === 1 && solids.length > 1 ? ' - ' + safeName(bodyName(ids[0])) : '') + '.step';
    await saveText(name, r.text, 'step');
  } catch (e) { toast('Export failed: ' + e.message, true); }
}
$('#fileOpen').addEventListener('change', async (e) => {
  const f = e.target.files[0]; e.target.value = '';
  if (!f) return;
  try { await loadProject(await f.text()); A.doc.name = A.doc.name || f.name.replace(/\.(forgecad|json)$/i, ''); $('#docname').value = A.doc.name; toast('Opened ' + f.name); setTimeout(() => fitView(), 400); } catch (err) { toast('Could not open: ' + err.message, true); }
});
$('#fileStep').addEventListener('change', async (e) => {
  const f = e.target.files[0]; e.target.value = '';
  if (!f) return;
  toast('Reading ' + f.name + '...');
  try { const n = await importStep(f.name, await f.text()); toast('Imported ' + n + ' bod' + (n === 1 ? 'y' : 'ies') + ' from ' + f.name); setTimeout(() => fitView(), 500); } catch (err) { toast('Could not read that STEP file: ' + err.message, true); }
});
$('#docname').addEventListener('change', () => { pushUndo(); A.doc.name = $('#docname').value.trim() || 'Untitled'; changed(); });
$('#docname').addEventListener('keydown', (e) => { e.stopPropagation(); if (e.key === 'Enter') e.target.blur(); });

// ---------------- browser (left) ----------------
function renderBrowser() {
  const bl = $('#bodyList');
  bl.innerHTML = '';
  if (!A.bodies.length) bl.append(h('div', { class: 'empty', text: 'No bodies yet. Add a shape from the right.' }));
  for (const b of A.bodies) {
    const hidden = !!(A.doc.look[b.id] && A.doc.look[b.id].hidden);
    bl.append(h('div', { class: 'item' + (A.sel.has(b.id) ? ' sel' : ''), onclick: (e) => { selectBody(b.id, e.shiftKey || e.ctrlKey); }, oncontextmenu: (e) => { e.preventDefault(); selectBody(b.id, false); bodyMenu(e.clientX, e.clientY); } },
      h('span', { class: 'sw' + (b.hole ? ' hole' : ''), style: { background: b.hole ? '' : bodyColor(b.id) } }),
      h('span', { class: 'nm', text: bodyName(b.id), style: { opacity: hidden ? 0.5 : 1 } }),
      h('button', { class: 'ib', type: 'button', title: hidden ? 'Show' : 'Hide', html: icon(hidden ? 'eyeoff' : 'eye'), onclick: (e) => { e.stopPropagation(); setLook(b.id, { hidden: !hidden }, false); } })));
  }
  const sl = $('#sketchList');
  sl.innerHTML = '';
  const sks = A.doc.features.slice(0, cursorIndex()).filter((f) => f.type === 'sketch');
  if (!sks.length) sl.append(h('div', { class: 'empty', text: 'No sketches.' }));
  for (const f of sks) {
    const hidden = !!(A.doc.look[f.id] && A.doc.look[f.id].hidden);
    sl.append(h('div', { class: 'item' + (A.selFeature === f.id ? ' sel' : ''), onclick: () => { A.selFeature = f.id; A.sel.clear(); emit('select'); }, ondblclick: () => editFeature(f) },
      h('span', { html: icon('sketch'), style: { width: '16px', height: '16px', display: 'inline-block', color: '#3b82d6' } }),
      h('span', { class: 'nm', text: featureName(f) + ' ' + f.id.slice(1) }),
      h('button', { class: 'ib', type: 'button', title: hidden ? 'Show' : 'Hide', html: icon(hidden ? 'eyeoff' : 'eye'), onclick: (e) => { e.stopPropagation(); setLook(f.id, { hidden: !hidden }, false); } })));
  }
  renderParams();
}
function renderParams() {
  const pl = $('#paramList');
  pl.innerHTML = '';
  if (!A.doc.params.length) pl.append(h('div', { class: 'empty', text: 'Name a number (like wall = 2) and type its name in any size box.' }));
  A.doc.params.forEach((p, i) => {
    const nm = h('input', { type: 'text', value: p.name, 'aria-label': 'Parameter name', spellcheck: 'false' });
    const ex = h('input', { type: 'text', value: p.expr, 'aria-label': 'Parameter value', spellcheck: 'false' });
    const commit = () => { pushUndo(); A.doc.params[i] = { name: nm.value.trim(), expr: ex.value.trim() }; changed(); };
    for (const el of [nm, ex]) { el.addEventListener('change', commit); el.addEventListener('keydown', (e) => { e.stopPropagation(); if (e.key === 'Enter') el.blur(); }); }
    const err = A.paramErrors[p.name];
    pl.append(h('div', { class: 'prm' }, nm, ex, h('button', { class: 'ib', type: 'button', title: 'Remove', html: icon('trash'), onclick: () => { pushUndo(); A.doc.params.splice(i, 1); changed(); } }),
      h('div', { class: 'val' + (err ? ' err' : ''), text: err ? err : '= ' + fmt(A.params[p.name] ?? NaN, 4) })));
  });
}
$('#addParam').addEventListener('click', () => {
  pushUndo();
  let n = 1; while (A.doc.params.some((p) => p.name === 'p' + n)) n++;
  A.doc.params.push({ name: 'p' + n, expr: '10' });
  changed();
});
$('#showAll').addEventListener('click', () => { pushUndo(); for (const id of Object.keys(A.doc.look)) if (A.doc.look[id].hidden) A.doc.look[id] = { ...A.doc.look[id], hidden: false }; changed(); });
function bodyMenu(x, y) {
  showMenu(x, y, [
    { label: 'Duplicate', fn: duplicateSelection }, { label: 'Solid / Hole', fn: toggleHole }, { label: 'Drop to plate', fn: () => dropToPlate([...A.sel]) },
    { label: 'Mirror...', fn: () => mirrorTool() }, { label: 'Pattern...', fn: () => patternTool() }, { label: 'Stress test...', fn: () => stressTool() },
    { label: 'Export as STEP', fn: exportStepFile }, '-', { label: 'Delete', fn: deleteSelection }]);
}

// ---------------- timeline ----------------
const FICON = { prim: null, sketch: 'sketch', extrude: 'extrude', revolve: 'revolve', fillet: 'fillet', chamfer: 'chamfer', shell: 'shell', draft: 'draft', mirror: 'mirror', pattern: 'pattern', combine: 'combine', group: 'group', move: 'move', copy: 'copy', scale: 'scale', del: 'delete', import: 'imported', hull: 'hull' };
function renderTimeline() {
  const ctl = $('#tlctl');
  ctl.innerHTML = '';
  const n = A.doc.features.length;
  const setCur = (c) => { pushUndo(); A.doc.cursor = c >= n ? null : Math.max(0, c); A.selFeature = null; changed(); };
  const b = (ic, tip, fn) => h('button', { type: 'button', title: tip, html: icon(ic), onclick: fn });
  ctl.append(b('first', 'Roll back to the start', () => setCur(0)), b('prev', 'Step back', () => setCur(cursorIndex() - 1)), b('next', 'Step forward', () => setCur(cursorIndex() + 1)), b('last', 'Go to the end', () => setCur(n)));
  const tl = $('#tl');
  tl.innerHTML = '';
  if (!n) { tl.append(h('span', { class: 'tlempty', text: 'Timeline: every step you make lands here. Click one to change it later.' })); return; }
  const cur = cursorIndex();
  const editing = T.active && T.active.f && A.preview && A.preview.replaceId;
  A.doc.features.forEach((f, i) => {
    if (i === cur) tl.append(marker());
    const st = A.status.get(f.id);
    const ic = f.type === 'prim' ? (f.hole ? 'hole' : f.kind) : FICON[f.type] || 'box';
    const chip = h('div', { class: 'chip' + (A.selFeature === f.id ? ' sel' : '') + (st && !st.ok ? ' err' : '') + (f.suppressed ? ' sup' : '') + (i >= cur ? ' after' : '') + (editing === f.id ? ' edit' : ''), role: 'button', tabindex: '0', title: featureName(f) + (st && !st.ok ? ' - ' + st.err : ''),
      onclick: () => { A.selFeature = f.id; emit('select'); }, ondblclick: () => editFeature(f),
      oncontextmenu: (e) => { e.preventDefault(); A.selFeature = f.id; emit('select'); featureMenu(f, e.clientX, e.clientY); }, html: icon(ic) });
    tl.append(chip);
  });
  if (cur === n) tl.append(marker());
  function marker() {
    const m = h('div', { class: 'marker', title: 'Drag to roll back the timeline' });
    m.addEventListener('pointerdown', (e) => {
      e.preventDefault();
      const chips = [...tl.querySelectorAll('.chip')];
      const move = (ev) => {
        let idx = chips.length;
        for (let i = 0; i < chips.length; i++) { const r = chips[i].getBoundingClientRect(); if (ev.clientX < r.left + r.width / 2) { idx = i; break; } }
        if (idx !== cursorIndex()) { A.doc.cursor = idx >= chips.length ? null : idx; changed(); }
      };
      const up = () => { removeEventListener('pointermove', move); removeEventListener('pointerup', up); };
      pushUndo();
      addEventListener('pointermove', move); addEventListener('pointerup', up);
    });
    return m;
  }
}
function featureMenu(f, x, y) {
  const i = A.doc.features.indexOf(f);
  showMenu(x, y, [
    { label: 'Edit...', fn: () => editFeature(f) },
    { label: 'Rename...', fn: () => renameFeature(f) },
    { label: f.suppressed ? 'Turn back on' : 'Turn off (suppress)', fn: () => updateFeature(f.id, { suppressed: !f.suppressed }) },
    { label: 'Roll back to here', fn: () => { pushUndo(); A.doc.cursor = i + 1 >= A.doc.features.length ? null : i + 1; changed(); } },
    '-', { label: 'Delete step', fn: () => deleteFeature(f.id) }]);
}
function renameFeature(f) {
  const inp = h('input', { type: 'text', value: featureName(f), 'aria-label': 'Step name' });
  inp.addEventListener('keydown', (e) => { e.stopPropagation(); if (e.key === 'Enter') ok(); });
  const ok = () => { updateFeature(f.id, { name: inp.value.trim() || undefined }); emit('panel'); };
  panel('params', 'Rename step', h('div', { class: 'row' }, h('label', { text: 'Name' }), inp), actions('OK', ok, () => emit('panel')));
  inp.focus(); inp.select();
}
function featurePanel(f) {
  const st = A.status.get(f.id);
  const i = A.doc.features.indexOf(f);
  const ic = f.type === 'prim' ? f.kind : FICON[f.type] || 'box';
  const used = new Set();
  for (const b of A.bodies) if (b.src === f.id || b.id === f.id || b.id.startsWith(f.id + '.')) used.add(b.id);
  panel(ic, featureName(f),
    note('Step ' + (i + 1) + ' of ' + A.doc.features.length + (f.suppressed ? ' (turned off)' : '') + (i >= cursorIndex() ? ' (rolled back, not used right now)' : '')),
    st && !st.ok ? note(st.err, true) : null,
    used.size ? note('Bodies: ' + [...used].map(bodyName).join(', ')) : null,
    h('div', { class: 'acts' }, h('button', { class: 'btn pri', type: 'button', onclick: () => editFeature(f) }, 'Edit'), h('button', { class: 'btn', type: 'button', onclick: () => renameFeature(f) }, 'Rename')),
    h('div', { class: 'acts' }, h('button', { class: 'btn', type: 'button', onclick: () => updateFeature(f.id, { suppressed: !f.suppressed }) }, f.suppressed ? 'Turn on' : 'Turn off'), h('button', { class: 'btn', type: 'button', onclick: () => deleteFeature(f.id) }, 'Delete')),
    h('div', { class: 'acts' }, h('button', { class: 'btn', type: 'button', onclick: () => { pushUndo(); A.doc.cursor = i + 1 >= A.doc.features.length ? null : i + 1; changed(); } }, 'Roll back to here'), h('button', { class: 'btn', type: 'button', onclick: () => { A.selFeature = null; emit('select'); } }, 'Close')));
}

// ---------------- sketch panel ----------------
function duo(label, p, onChange) {
  const ins = p.map((v, i) => {
    const inp = h('input', { type: 'text', value: String(Math.round(v * 10000) / 10000), 'aria-label': label + ' ' + 'XY'[i] });
    inp.addEventListener('change', () => { try { onChange(ins.map((x) => evalExpr(x.value, A.params))); } catch (e) { inp.classList.add('bad'); } });
    inp.addEventListener('keydown', (e) => { e.stopPropagation(); if (e.key === 'Enter') inp.blur(); });
    return inp;
  });
  return h('div', { class: 'row' }, h('label', { text: label }), h('div', { class: 'trio', style: { gridTemplateColumns: '1fr 1fr' } }, ...ins));
}
function one(label, v, onChange, unit = 'mm') {
  const inp = h('input', { type: 'text', value: String(Math.round(v * 10000) / 10000), 'aria-label': label });
  inp.addEventListener('change', () => { try { onChange(evalExpr(inp.value, A.params)); } catch (e) { inp.classList.add('bad'); } });
  inp.addEventListener('keydown', (e) => { e.stopPropagation(); if (e.key === 'Enter') inp.blur(); });
  return h('div', { class: 'row' }, h('label', { text: label }), h('div', { class: 'unit' }, inp, h('span', { text: unit })));
}
function entEditor(i) {
  const e = SK.ents[i];
  const up = (patch) => updateEnt(i, { ...e, ...patch });
  const rows = [h('h4', { text: 'Selected: ' + { line: 'Line', rect: 'Rectangle', circle: 'Circle', arc: 'Arc', poly: 'Polygon', slot: 'Slot' }[e.t] })];
  if (e.t === 'line') rows.push(duo('Start', e.a, (v) => up({ a: v })), duo('End', e.b, (v) => up({ b: v })), one('Length', Math.hypot(e.b[0] - e.a[0], e.b[1] - e.a[1]), (L) => { const dx = e.b[0] - e.a[0], dy = e.b[1] - e.a[1], l = Math.hypot(dx, dy) || 1; up({ b: [e.a[0] + dx / l * L, e.a[1] + dy / l * L] }); }));
  if (e.t === 'rect') { const w = Math.abs(e.b[0] - e.a[0]), hh = Math.abs(e.b[1] - e.a[1]); rows.push(duo('Corner', [Math.min(e.a[0], e.b[0]), Math.min(e.a[1], e.b[1])], (v) => up({ a: v, b: [v[0] + w, v[1] + hh] })), one('Width', w, (v) => { const x0 = Math.min(e.a[0], e.b[0]); up({ a: [x0, Math.min(e.a[1], e.b[1])], b: [x0 + v, Math.max(e.a[1], e.b[1])] }); }), one('Height', hh, (v) => { const y0 = Math.min(e.a[1], e.b[1]); up({ a: [Math.min(e.a[0], e.b[0]), y0], b: [Math.max(e.a[0], e.b[0]), y0 + v] }); })); }
  if (e.t === 'circle') rows.push(duo('Center', e.c, (v) => up({ c: v })), one('Diameter', e.r * 2, (v) => up({ r: v / 2 })));
  if (e.t === 'arc') { const c = arcCenter(e.a, e.m, e.b); rows.push(duo('Start', e.a, (v) => up({ a: v })), duo('End', e.b, (v) => up({ b: v })), duo('Through', e.m, (v) => up({ m: v })), c ? note('Radius ' + fmt(Math.hypot(e.a[0] - c[0], e.a[1] - c[1]), 3) + ' mm') : null); }
  if (e.t === 'poly') rows.push(duo('Center', e.c, (v) => up({ c: v })), one('Diameter', e.r * 2, (v) => up({ r: v / 2 })), one('Sides', e.n, (v) => up({ n: Math.max(3, Math.round(v)) }), ''), one('Rotation', e.rot || 0, (v) => up({ rot: v }), 'deg'));
  if (e.t === 'slot') rows.push(duo('End 1', e.a, (v) => up({ a: v })), duo('End 2', e.b, (v) => up({ b: v })), one('Width', e.w, (v) => up({ w: v })));
  rows.push(check('Construction (helper only)', e.cons, (v) => up({ cons: v || undefined })));
  rows.push(h('div', { class: 'acts' }, h('button', { class: 'btn', type: 'button', onclick: () => deleteSelected() }, 'Delete curve')));
  return rows;
}
function sketchPanel() {
  if (!SK.active) return;
  const names = { line: 'Line', rect: 'Rectangle', crect: 'Center rectangle', circle: 'Circle', arc: 'Arc', poly: 'Polygon', slot: 'Slot', select: 'Select' };
  const tips = { line: 'Click to place points; click the first point to close. Type a length and press Enter. Right-click or Esc ends the line.', rect: 'Click two corners, or click one and type width, height then Enter.', crect: 'Click the center, then a corner (or type width, height).', circle: 'Click the center, then the edge (or type the diameter).', arc: 'Click the start, the end, then a point the arc passes through.', poly: 'Click the center, then a corner (or type the diameter).', slot: 'Click one end, the other end, then set the width.', select: 'Drag the orange dots to reshape a curve, or drag a curve to move it. Click a curve to see its numbers.' };
  const nprof = buildProfiles(SK.ents).profiles.length;
  panel('sketch', 'Sketch: ' + names[SK.tool],
    note(tips[SK.tool]),
    SK.tool === 'poly' ? one('Sides', SK.polyN, (v) => { SK.polyN = Math.max(3, Math.round(v)); }, '') : null,
    check('Construction lines (helpers)', SK.cons, (v) => { SK.cons = v; renderRibbon(); }),
    h('div', { class: 'stats' }, h('div', { text: 'Curves' }), h('div', { text: String(SK.ents.length) }), h('div', { text: 'Closed shapes' }), h('div', { text: String(nprof) })),
    ...(SK.sel >= 0 && SK.ents[SK.sel] ? entEditor(SK.sel) : []),
    h('h4', { text: 'Snap grid' }),
    seg(null, [[0, 'Off'], [0.1, '0.1'], [0.5, '0.5'], [1, '1'], [5, '5']], A.doc.settings.snap, (v) => { A.doc.settings.snap = Number(v); }),
    h('div', { class: 'acts' }, h('button', { class: 'btn', type: 'button', onclick: () => exitSketch(false) }, 'Cancel'), h('button', { class: 'btn pri', type: 'button', onclick: () => exitSketch(true) }, 'Finish sketch')));
}

// ---------------- panel routing ----------------
function refreshPanel() {
  if (T.active) return;
  if (SK.active) { sketchPanel(); return; }
  if (A.selFeature) { const f = featureById(A.selFeature); if (f) { featurePanel(f); return; } A.selFeature = null; }
  selectionPanel();
}
on('panel', () => { refreshPanel(); renderTimeline(); hint(); updateGizmo(); });
on('tool', () => { hint(); updateGizmo(); });
on('select', () => { styleBodies(); renderBrowser(); renderTimeline(); refreshPanel(); updateGizmo(); hint(); });
on('undo', () => renderFileBar());
on('sketchStart', () => { renderTabs(); renderRibbon(); V.controls.mouseButtons.LEFT = -1; updateGizmo(); SK.onChange = () => { if (!T.active) sketchPanelSoon(); }; sketchPanel(); hint(); });
on('sketchEnd', () => { V.controls.mouseButtons.LEFT = THREE.MOUSE.ROTATE; renderTabs(); renderRibbon(); hint(); drawPassiveSketches(); });
let spT = null;
function sketchPanelSoon() { clearTimeout(spT); spT = setTimeout(sketchPanel, 60); }
on('loaded', () => { $('#docname').value = A.doc.name || 'Untitled'; cancelTool(true); if (SK.active) exitSketch(false); });
on('error', (e) => toast(e.message, true));
on('busy', (b) => { V.canvas.style.cursor = b ? 'progress' : ''; });
on('doc', () => { renderBrowser(); renderTimeline(); renderFileBar(); hint(); });
on('rebuilt', async () => {
  const missing = syncBodies();
  if (missing.length) { await forgetMeshes(); rebuild(); return; }
  renderBrowser(); renderTimeline(); drawPassiveSketches(); updateGizmo();
  if (!T.active && !SK.active) refreshPanel();
  V.dirty = true;
});

function drawPassiveSketches() {
  // sketches stay visible (thin) until hidden; the active sketch draws itself
  const g = V.passiveSketches || (V.passiveSketches = new THREE.Group());
  if (!g.parent) V.scene.add(g);
  clearGroup(g);
  for (const f of A.doc.features.slice(0, cursorIndex())) {
    if (f.type !== 'sketch' || f.suppressed) continue;
    if (SK.active && SK.featureId === f.id) continue;
    if (A.doc.look[f.id] && A.doc.look[f.id].hidden) continue;
    g.add(sketchObjects(f.plane, f.ents, { passive: true, sel: A.selFeature === f.id ? -2 : undefined }));
  }
  V.dirty = true;
}

// ---------------- gizmo ----------------
function setGizmo(mode) {
  if (!A.sel.size) { toast('Select something to move first.', true); }
  V.gizmoMode = V.gizmoMode === mode ? null : mode;
  updateGizmo(); renderRibbon();
}
function updateGizmo() {
  refreshBodyHandles(!SK.active && !T.active && !V.gizmoMode);
  const g = V.gizmo;
  const ids = [...A.sel].filter((id) => A.bodyById.has(id));
  if (!ids.length || !V.gizmoMode || SK.active || T.active) { g.detach(); V.dirty = true; return; }
  const box = sceneBox(ids);
  if (box.isEmpty()) { g.detach(); return; }
  V.pivot.position.copy(box.getCenter(new THREE.Vector3()));
  V.pivot.rotation.set(0, 0, 0);
  V.pivot.updateMatrixWorld();
  g.setMode(V.gizmoMode);
  g.setTranslationSnap(A.doc.settings.snap || null);
  g.setRotationSnap(THREE.MathUtils.degToRad(15));
  g.attach(V.pivot);
  V.dirty = true;
}
V.onGizmoCommit = (M) => commitTransform([...A.sel], M);

// ---------------- hint ----------------
function hint() {
  let t = '';
  if (SK.active) t = 'Sketching. Draw with left-click; right-drag pans, wheel zooms. Press Finish when done.';
  else if (T.active && T.active.hint) t = T.active.hint;
  else if (!A.bodies.length) t = 'Pick a shape on the right, then click the blue plate to place it.';
  $('#hint').textContent = t;
}

// ---------------- selection ----------------
function selectBody(id, add) {
  A.selFeature = null;
  if (add) { if (A.sel.has(id)) A.sel.delete(id); else A.sel.add(id); }
  else { A.sel.clear(); if (id) A.sel.add(id); }
  emit('select');
}

// ---------------- viewport input ----------------
function viewInput() {
  const cv = V.canvas;
  let down = null, drag = null;
  cv.addEventListener('pointerdown', (ev) => {
    cv.focus();
    const dir = cubeHit(ev);
    if (dir) { if (dir !== 'none') lookFrom(dir); ev.stopImmediatePropagation(); return; }
    if (V.gizmo.axis !== null && V.gizmo.object) return;
    down = { x: ev.clientX, y: ev.clientY, button: ev.button, moved: false };
    if (ev.button === 0 && !SK.active) {
      const hItem = pickHandle(ev);
      if (hItem) { V.controls.enabled = false; H.drag = hItem; down.handle = true; hItem.start(ev); ev.stopImmediatePropagation(); return; }
    }
    if (SK.active) { if (ev.button === 0) { if (skDown(ev)) { V.controls.enabled = false; down.skDrag = true; } } else if (ev.button === 2) down.sketchRight = true; return; }
    if (T.active) return;
    if (ev.button !== 0) return;
    const hit = pickBody(ev);
    if (hit) {
      V.controls.enabled = false;
      if (!A.sel.has(hit.id)) selectBody(hit.id, ev.shiftKey || ev.ctrlKey);
      else if (ev.shiftKey || ev.ctrlKey) { selectBody(hit.id, true); down.noDrag = true; }
      down.hit = hit;
    }
  }, { capture: true });
  cv.addEventListener('pointermove', (ev) => {
    if (down && Math.hypot(ev.clientX - down.x, ev.clientY - down.y) > 4) down.moved = true;
    if (H.drag) { H.drag.move(ev); return; }
    if (SK.active) { skMove(ev); return; }
    if (down && down.hit && down.moved && !down.noDrag && !T.active) {
      if (!drag) {
        const ids = [...A.sel].filter((id) => A.bodyById.has(id));
        drag = { ids, z: down.hit.point.z, p0: down.hit.point.clone() };
        V.gizmo.detach();
        clearHandles();
      }
      const p = planeHit(ev, new THREE.Plane(new THREE.Vector3(0, 0, 1), -drag.z));
      if (p) {
        const s = A.doc.settings.snap || 0;
        const d = p.clone().sub(drag.p0);
        if (s) { d.x = Math.round(d.x / s) * s; d.y = Math.round(d.y / s) * s; }
        d.z = 0;
        drag.d = d;
        for (const id of drag.ids) { const v = visOf(id); if (v) { v.group.matrixAutoUpdate = true; v.group.position.copy(d); } }
        $('#hint').textContent = 'Moving ' + fmt(d.x, 2) + ', ' + fmt(d.y, 2) + ' mm. Drop on the bin to delete.';
        showTrash(true, overTrash(ev));
        V.dirty = true;
      }
      return;
    }
    if (!down && hoverHandle(ev)) return;
    if (T.active && T.active.hover && !down) T.active.hover(ev);
  });
  const up = (ev) => {
    V.controls.enabled = true;
    if (!down) return;
    const d0 = down;
    down = null;
    if (H.drag) { const it = H.drag; H.drag = null; it.end(ev); return; }
    if (drag) {
      const dd = drag; drag = null; hint();
      const bin = overTrash(ev);
      showTrash(false);
      if (bin) { syncBodies(); deleteSelection(); return; }
      if (dd.d && dd.d.lengthSq() > 0) commitTransform(dd.ids, translationMatrix([dd.d.x, dd.d.y, 0])); else { syncBodies(); }
      return;
    }
    if (SK.active) { if (d0.skDrag) { skUp(ev); return; } if (d0.sketchRight && !d0.moved) endChain(); return; }
    if (d0.moved) return;
    if (T.active && T.active.click && d0.button === 0) { T.active.click(ev); return; }
    if (T.active) return;
    if (!d0.hit && d0.button === 0) { if (A.sel.size || A.selFeature) { A.sel.clear(); A.selFeature = null; emit('select'); } }
  };
  cv.addEventListener('pointerup', up);
  cv.addEventListener('pointercancel', up);
  cv.addEventListener('contextmenu', (ev) => { ev.preventDefault(); if (!SK.active && !T.active && !(down && down.moved)) { const hit = pickBody(ev); if (hit) { if (!A.sel.has(hit.id)) selectBody(hit.id, false); bodyMenu(ev.clientX, ev.clientY); } } });
  cv.addEventListener('dblclick', (ev) => {
    if (SK.active) { endChain(); return; }
    if (T.active) return;
    const hit = pickBody(ev);
    if (hit) { const b = A.bodyById.get(hit.id); const f = b && featureById(b.src || hit.id); if (f && f.type !== 'prim') { A.selFeature = f.id; emit('select'); } }
  });
}

function showTrash(on, hot) {
  const t = $('#trash');
  t.style.display = on ? 'flex' : 'none';
  t.classList.toggle('hot', !!hot);
}
function overTrash(ev) {
  const r = $('#trash').getBoundingClientRect();
  if (!r.width) { const v = V.container.getBoundingClientRect(); return ev.clientX > v.right - 150 && ev.clientY > v.bottom - 110; }
  return ev.clientX >= r.left - 10 && ev.clientX <= r.right + 10 && ev.clientY >= r.top - 10 && ev.clientY <= r.bottom + 10;
}
// drag a shape button from the ribbon or the Shapes panel straight onto the plate
function panelDrag() {
  let pending = null;
  document.addEventListener('pointerdown', (e) => {
    const b = e.target.closest && e.target.closest('[data-shape]');
    if (!b || e.button !== 0) return;
    pending = { kind: b.dataset.shape, hole: b.dataset.hole === '1', x: e.clientX, y: e.clientY, started: false };
  }, true);
  addEventListener('pointermove', (e) => {
    if (!pending) return;
    if (!pending.started && Math.hypot(e.clientX - pending.x, e.clientY - pending.y) > 6) { pending.started = true; startPlace(pending.kind, pending.hole); V.canvas.style.cursor = 'copy'; }
    if (pending.started && T.active && T.active.kind === 'place') T.active.hover(e);
  });
  addEventListener('pointerup', (e) => {
    const p = pending; pending = null;
    if (!p || !p.started) return;
    V.canvas.style.cursor = '';
    const r = V.canvas.getBoundingClientRect();
    const inside = e.clientX >= r.left && e.clientX <= r.right && e.clientY >= r.top && e.clientY <= r.bottom;
    if (inside && T.active && T.active.kind === 'place') T.active.click(e); else cancelTool();
    // swallow the click that follows so the button does not start a second placement
    addEventListener('click', (c) => { c.stopPropagation(); c.preventDefault(); }, { capture: true, once: true });
  });
}

// ---------------- keyboard ----------------
function keys() {
  const dimIn = $('#diminput');
  dimIn.addEventListener('keydown', (e) => {
    e.stopPropagation();
    if (e.key === 'Enter') { if (typedDim(dimIn.value)) { dimIn.value = ''; V.canvas.focus(); } else dimIn.classList.add('bad'); }
    else if (e.key === 'Escape') { dimIn.value = ''; hideDim(); V.canvas.focus(); }
    else dimIn.classList.remove('bad');
  });
  addEventListener('keydown', (e) => {
    const tag = (document.activeElement && document.activeElement.tagName) || '';
    if (tag === 'INPUT' || tag === 'SELECT' || tag === 'TEXTAREA') return;
    const ctrl = e.ctrlKey || e.metaKey;
    const k = e.key.toLowerCase();
    if (SK.active) {
      if ($('#dimbox').style.display === 'flex' && /^[0-9.\-(]$/.test(e.key) && !ctrl) { dimIn.focus(); return; }
      if (ctrl && k === 'z') { e.preventDefault(); undoSketch(); return; }
      if (e.key === 'Escape') { if (SK.clicks.length) endChain(); else setTool('select'); renderRibbon(); sketchPanel(); return; }
      if (e.key === 'Delete' || e.key === 'Backspace') { deleteSelected(); return; }
      const map = { l: 'line', r: 'rect', c: 'circle', a: 'arc', p: 'poly', s: 'slot' };
      if (!ctrl && map[k]) { setTool(map[k]); renderRibbon(); sketchPanel(); return; }
      if (!ctrl && k === 'x') { SK.cons = !SK.cons; renderRibbon(); sketchPanel(); return; }
      if (e.key === 'Enter') { exitSketch(true); return; }
      return;
    }
    if (ctrl && k === 'z') { e.preventDefault(); if (e.shiftKey) redo(); else undo(); return; }
    if (ctrl && k === 'y') { e.preventDefault(); redo(); return; }
    if (ctrl && k === 's') { e.preventDefault(); saveProject(); return; }
    if (ctrl && k === 'o') { e.preventDefault(); $('#fileOpen').click(); return; }
    if (ctrl && k === 'd') { e.preventDefault(); if (A.sel.size) duplicateSelection(); return; }
    if (ctrl && k === 'g') { e.preventDefault(); groupSelection(); return; }
    if (ctrl && k === 'a') { e.preventDefault(); A.sel = new Set(A.bodies.map((b) => b.id)); emit('select'); return; }
    if (e.key === 'Escape') { if (T.active) cancelTool(); else if (A.sel.size || A.selFeature) { A.sel.clear(); A.selFeature = null; emit('select'); } V.gizmoMode = null; updateGizmo(); renderRibbon(); return; }
    if (e.key === 'Enter' && T.active && T.active.ok) { T.active.ok(); return; }
    if (T.active) return;
    if (e.key === 'Delete' || e.key === 'Backspace') { if (A.sel.size) deleteSelection(); else if (A.selFeature) deleteFeature(A.selFeature); return; }
    if (k === 'w') { setGizmo('translate'); return; }
    if (k === 'e') { setGizmo('rotate'); return; }
    if (k === 'f') { fitView(A.sel.size ? [...A.sel] : null); return; }
    if (k === 'h' && A.sel.size) { toggleHole(); return; }
    if (k === 'd' && A.sel.size) { dropToPlate([...A.sel]); return; }
    const nudge = { arrowleft: [-1, 0, 0], arrowright: [1, 0, 0], arrowup: [0, 1, 0], arrowdown: [0, -1, 0] }[k];
    if (nudge && A.sel.size) {
      e.preventDefault();
      const s = (e.shiftKey ? 10 : 1) * (A.doc.settings.snap || 1);
      const d = ctrl ? [0, 0, nudge[1] * s] : nudge.map((v) => v * s);
      commitTransform([...A.sel], translationMatrix(d));
    }
  });
}

// ---------------- view bar ----------------
let ortho = false;
function toggleOrtho() { ortho = !ortho; setOrtho(ortho); renderVbar(); }
function renderVbar() {
  const vb = $('#vbar');
  vb.innerHTML = '';
  vb.append(
    h('button', { type: 'button', title: 'Home view', html: icon('home'), onclick: () => fitView(null, new THREE.Vector3(0.55, -0.85, 0.65)) }),
    h('button', { type: 'button', title: 'Fit all (F)', html: icon('fit'), onclick: () => fitView(A.sel.size ? [...A.sel] : null) }),
    h('button', { type: 'button', title: 'Flat (orthographic) view', 'aria-pressed': String(ortho), html: icon('ortho'), onclick: toggleOrtho }),
    h('button', { type: 'button', title: 'Show or hide the build plate', 'aria-pressed': String(V.plate.visible), html: icon('grid'), onclick: () => { V.plate.visible = !V.plate.visible; V.dirty = true; renderVbar(); } }));
}

// ---------------- boot ----------------
async function boot() {
  initView($('#view'));
  initHandles();
  panelDrag();
  renderTabs(); renderRibbon(); renderFileBar(); renderBrowser(); renderTimeline(); renderVbar();
  viewInput(); keys();
  shapesPanelSafe();
  try {
    await startKernel((p) => { $('#loadmsg').textContent = p.stage + '...'; $('#loadbar').style.width = Math.round(p.frac * 100) + '%'; });
  } catch (e) {
    $('#loadmsg').textContent = 'The CAD engine could not start: ' + e.message;
    return;
  }
  $('#loadbar').style.width = '100%';
  const restored = await loadAutosave();
  rebuild();
  $('#loading').style.display = 'none';
  if (restored) { toast('Welcome back: your last design is restored.'); setTimeout(() => fitView(null, new THREE.Vector3(0.55, -0.85, 0.65)), 600); }
  $('#docname').value = A.doc.name || 'Untitled';
  hint();
}
function shapesPanelSafe() { try { refreshPanel(); } catch (e) { console.error(e); } }
window.__forge = { A, V, T, SK, H, emit, geoOf, toScreen };
boot();
void [deleteFeature, featureById, skRedraw, clearGroup];
