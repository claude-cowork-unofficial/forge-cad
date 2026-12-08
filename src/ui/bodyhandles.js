// Tinkercad-style handles on the selected body: drag corners/sides to resize, the top knob
// for height, the cone to lift, and the ring to spin it around Z.
import { A, featureById, refsOf, updateFeature, addFeature, uid, cursorIndex } from './app.js';
import { V, THREE, sceneBox, visOf, planeHit } from './view.js';
import { knob, setHandles, clearHandles, showTag, hideTag } from './handles.js';
import { commitTransform } from './tools.js';
import { fmt } from './dom.js';

const r4 = (v) => Math.round(v * 10000) / 10000;
const snapV = (v) => { const s = A.doc.settings.snap || 0; return s ? Math.round(v / s) * s : v; };

function freePrim(id) {
  const fi = A.doc.features.findIndex((f) => f.id === id);
  const f = A.doc.features[fi];
  if (!f || f.type !== 'prim' || fi >= cursorIndex()) return null;
  for (let k = fi + 1; k < A.doc.features.length; k++) if (refsOf(A.doc.features[k]).has(id)) return null;
  return f;
}
const num = (v, d) => (typeof v === 'number' ? v : d);

// new dims for a primitive whose bounding box goes from old size S0 to S1 (world axes, unrotated)
function resizedDims(f, S0, S1, axis) {
  const d = { ...f.dims };
  const fx = S1.x / S0.x, fy = S1.y / S0.y, fz = S1.z / S0.z;
  const fxy = axis === 'x' ? fx : axis === 'y' ? fy : axis === 'z' ? 1 : Math.max(fx, fy);
  switch (f.kind) {
    case 'box': case 'wedge': case 'pyramid': d.w = r4(S1.x); d.d = r4(S1.y); d.h = r4(S1.z); break;
    case 'cylinder': case 'polygon': d.dia = r4(num(d.dia, 20) * fxy); d.h = r4(S1.z); break;
    case 'tube': d.od = r4(num(d.od, 20) * fxy); d.id = r4(num(d.id, 14) * fxy); d.h = r4(S1.z); break;
    case 'cone': d.dia1 = r4(num(d.dia1, 20) * fxy); d.dia2 = r4(num(d.dia2, 0) * fxy); d.h = r4(S1.z); break;
    case 'sphere': d.dia = r4(num(d.dia, 20) * (axis === 'z' ? fz : fxy)); break;
    case 'hemisphere': d.dia = r4(num(d.dia, 20) * (axis === 'z' ? fz : fxy)); break;
    case 'torus': d.dia = r4(num(d.dia, 20) * fxy); d.tube = r4(num(d.tube, 5) * (axis === 'z' ? fz : fxy)); break;
  }
  return d;
}
const ROUND = new Set(['cylinder', 'polygon', 'tube', 'cone', 'sphere', 'hemisphere', 'torus']);

export function refreshBodyHandles(enabled) {
  clearHandles('body');
  const ids = [...A.sel].filter((id) => A.bodyById.has(id));
  if (!enabled || ids.length !== 1) return;
  const id = ids[0];
  const box = sceneBox(ids);
  if (box.isEmpty()) return;
  const f = freePrim(id);
  const exact = f && [0, 1, 2].every((i) => Number(f.rot[i]) === 0) && Object.values(f.dims).every((v) => typeof v === 'number');
  const mn = box.min.clone(), mx = box.max.clone();
  const c = box.getCenter(new THREE.Vector3());
  const items = [];
  const v = () => visOf(id);
  const preview = (M) => { const vv = v(); if (vv) { vv.group.matrixAutoUpdate = false; vv.group.matrix.copy(M); vv.group.matrixWorldNeedsUpdate = true; V.dirty = true; } };
  const reset = () => { const vv = v(); if (vv) { vv.group.matrixAutoUpdate = true; vv.group.position.set(0, 0, 0); vv.group.rotation.set(0, 0, 0); vv.group.scale.set(1, 1, 1); vv.group.updateMatrix(); } };
  const S0 = box.getSize(new THREE.Vector3());

  // resize knobs on the bottom: corners (white) and sides (black)
  const plane = new THREE.Plane(new THREE.Vector3(0, 0, 1), -mn.z);
  const resizeKnob = (sx, sy) => {
    const p = new THREE.Vector3(sx === 0 ? c.x : sx < 0 ? mn.x : mx.x, sy === 0 ? c.y : sy < 0 ? mn.y : mx.y, mn.z);
    const corner = sx !== 0 && sy !== 0;
    const k = knob(p, corner ? 0xffffff : 0x2b3036, 'cube', corner ? 0.9 : 0.8);
    let S1 = null, anchor = null;
    Object.assign(k, {
      tag: 'body', cursor: corner ? 'nwse-resize' : 'ew-resize',
      start() { anchor = new THREE.Vector3(sx === 0 ? c.x : sx < 0 ? mx.x : mn.x, sy === 0 ? c.y : sy < 0 ? mx.y : mn.y, mn.z); },
      move(ev) {
        const h = planeHit(ev, plane);
        if (!h) return;
        S1 = S0.clone();
        if (sx) S1.x = Math.max(0.2, snapV(Math.abs(h.x - anchor.x)));
        if (sy) S1.y = Math.max(0.2, snapV(Math.abs(h.y - anchor.y)));
        if (!exact || (f && ROUND.has(f.kind))) {
          // keep proportions for curved shapes and for non-editable bodies
          const fac = sx && sy ? Math.max(S1.x / S0.x, S1.y / S0.y) : sx ? S1.x / S0.x : S1.y / S0.y;
          S1.x = S0.x * fac; S1.y = S0.y * fac;
          if (!exact || (f && (f.kind === 'sphere' || f.kind === 'hemisphere'))) S1.z = S0.z * fac;
        }
        const M = new THREE.Matrix4().makeTranslation(anchor.x, anchor.y, anchor.z)
          .multiply(new THREE.Matrix4().makeScale(S1.x / S0.x, S1.y / S0.y, S1.z / S0.z))
          .multiply(new THREE.Matrix4().makeTranslation(-anchor.x, -anchor.y, -anchor.z));
        preview(M);
        showTag(ev, fmt(S1.x, 2) + ' x ' + fmt(S1.y, 2) + ' x ' + fmt(S1.z, 2) + ' mm' + (exact ? '' : '  (even scale)'));
      },
      end() { hideTag(); if (S1) commitResize(S1, anchor, sx && sy ? 'xy' : sx ? 'x' : 'y'); else reset(); },
    });
    return k;
  };
  const commitResize = (S1, anchor, axis) => {
    if (Math.abs(S1.x - S0.x) + Math.abs(S1.y - S0.y) + Math.abs(S1.z - S0.z) < 1e-9) { reset(); return; }
    if (exact) {
      const dims = resizedDims(f, S0, S1, axis);
      // new center: scale the old center about the anchor
      const k = new THREE.Vector3(S1.x / S0.x, S1.y / S0.y, S1.z / S0.z);
      const nc = c.clone().sub(anchor).multiply(k).add(anchor);
      // curved shapes keep their own proportions, so recompute from the fixed side
      updateFeature(id, { dims, pos: [r4(nc.x), r4(nc.y), r4(nc.z)] });
    } else {
      const fac = Math.max(0.05, Math.max(S1.x / S0.x, S1.y / S0.y, S1.z / S0.z) > 1 ? Math.max(S1.x / S0.x, S1.y / S0.y, S1.z / S0.z) : Math.min(S1.x / S0.x, S1.y / S0.y, S1.z / S0.z));
      addFeature({ id: uid(), type: 'scale', bodies: [id], s: r4(fac), center: [r4(anchor.x), r4(anchor.y), r4(anchor.z)] });
    }
  };
  for (const [sx, sy] of [[-1, -1], [1, -1], [1, 1], [-1, 1], [0, -1], [1, 0], [0, 1], [-1, 0]]) items.push(resizeKnob(sx, sy));

  // height knob on top
  const top = knob(new THREE.Vector3(c.x, c.y, mx.z), 0xffffff, 'cube', 0.9);
  {
    let S1 = null, vplane = null, z0 = 0;
    Object.assign(top, {
      tag: 'body', cursor: 'ns-resize',
      start(ev) {
        const n = V.camera.getWorldDirection(new THREE.Vector3()); n.z = 0;
        if (n.lengthSq() < 1e-6) n.set(0, 1, 0);
        vplane = new THREE.Plane().setFromNormalAndCoplanarPoint(n.normalize(), new THREE.Vector3(c.x, c.y, mx.z));
        const h = planeHit(ev, vplane); z0 = h ? h.z : mx.z;
      },
      move(ev) {
        const h = planeHit(ev, vplane);
        if (!h) return;
        S1 = S0.clone();
        S1.z = Math.max(Math.max(0.2, S0.z * 0.05), snapV(S0.z + h.z - z0));
        if (!exact || (f && (f.kind === 'sphere' || f.kind === 'hemisphere'))) { const fac = S1.z / S0.z; S1.x = S0.x * fac; S1.y = S0.y * fac; }
        const a = new THREE.Vector3(c.x, c.y, mn.z);
        preview(new THREE.Matrix4().makeTranslation(a.x, a.y, a.z).multiply(new THREE.Matrix4().makeScale(S1.x / S0.x, S1.y / S0.y, S1.z / S0.z)).multiply(new THREE.Matrix4().makeTranslation(-a.x, -a.y, -a.z)));
        showTag(ev, 'Height ' + fmt(S1.z, 2) + ' mm' + (exact ? '' : '  (even scale)'));
      },
      end() { hideTag(); if (S1) commitResize(S1, new THREE.Vector3(c.x, c.y, mn.z), 'z'); else reset(); },
    });
  }
  items.push(top);

  // lift cone above the top
  const lift = knob(new THREE.Vector3(c.x, c.y, mx.z), 0x1b2026, 'cone', 1.1);
  {
    const base = new THREE.Vector3(c.x, c.y, mx.z);
    lift.rescale = (s) => { lift.obj.position.copy(base).add(new THREE.Vector3(0, 0, s * 4)); lift.obj.rotation.set(Math.PI / 2, 0, 0); };
    let dz = 0, vplane = null, z0 = 0;
    Object.assign(lift, {
      tag: 'body', cursor: 'ns-resize', anchor: base,
      start(ev) {
        const n = V.camera.getWorldDirection(new THREE.Vector3()); n.z = 0;
        if (n.lengthSq() < 1e-6) n.set(0, 1, 0);
        vplane = new THREE.Plane().setFromNormalAndCoplanarPoint(n.normalize(), base);
        const h = planeHit(ev, vplane); z0 = h ? h.z : base.z; dz = 0;
      },
      move(ev) {
        const h = planeHit(ev, vplane);
        if (!h) return;
        dz = snapV(h.z - z0);
        preview(new THREE.Matrix4().makeTranslation(0, 0, dz));
        showTag(ev, 'Raise ' + fmt(dz, 2) + ' mm  (bottom at ' + fmt(mn.z + dz, 2) + ')');
      },
      end() { hideTag(); if (dz) commitTransform([id], [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, dz, 1]); else reset(); },
    });
  }
  items.push(lift);

  // spin ring around Z
  const R = Math.hypot(S0.x, S0.y) / 2 + Math.max(2, Math.hypot(S0.x, S0.y) * 0.08);
  {
    const ringG = new THREE.Group();
    const ring = new THREE.Mesh(new THREE.TorusGeometry(R, 1, 6, 96), new THREE.MeshBasicMaterial({ color: 0x2f80ed, depthTest: false, transparent: true, opacity: 0.75 }));
    ring.renderOrder = 21;
    ringG.add(ring);
    ringG.position.set(c.x, c.y, mn.z + 0.01);
    let ang0 = 0, ang = 0;
    const hplane = new THREE.Plane(new THREE.Vector3(0, 0, 1), -mn.z);
    const it = {
      obj: ringG, tag: 'body', cursor: 'grab', anchor: ringG.position,
      rescale(s) { ring.geometry.dispose(); ring.geometry = new THREE.TorusGeometry(R, s * 0.22, 6, 96); },
      setHot(on) { ring.material.color.set(on ? 0xf28c28 : 0x2f80ed); },
      start(ev) { const h = planeHit(ev, hplane); ang0 = h ? Math.atan2(h.y - c.y, h.x - c.x) : 0; ang = 0; },
      move(ev) {
        const h = planeHit(ev, hplane);
        if (!h) return;
        let a = (Math.atan2(h.y - c.y, h.x - c.x) - ang0) * 180 / Math.PI;
        while (a > 180) a -= 360; while (a < -180) a += 360;
        ang = ev.shiftKey ? Math.round(a) : Math.round(a / 15) * 15;
        const r = ang * Math.PI / 180;
        preview(new THREE.Matrix4().makeTranslation(c.x, c.y, 0).multiply(new THREE.Matrix4().makeRotationZ(r)).multiply(new THREE.Matrix4().makeTranslation(-c.x, -c.y, 0)));
        showTag(ev, 'Turn ' + ang + '°' + (ev.shiftKey ? '' : '  (hold Shift for 1° steps)'));
      },
      end() {
        hideTag();
        if (!ang) { reset(); return; }
        const M = new THREE.Matrix4().makeTranslation(c.x, c.y, 0).multiply(new THREE.Matrix4().makeRotationZ(ang * Math.PI / 180)).multiply(new THREE.Matrix4().makeTranslation(-c.x, -c.y, 0));
        commitTransform([id], M);
      },
    };
    items.push(it);
  }
  setHandles(items);
  void featureById;
}
