// Web Worker hosting the OpenCascade kernel so the window stays responsive.
import initOC from 'replicad-opencascadejs';
import * as K from './kernel.js';

let ready = false;
const post = (m, t) => self.postMessage(m, t || []);

async function fetchWasm(base) {
  const res = await fetch(new URL('occ.wasm.gz', base));
  if (!res.ok) throw new Error('Could not load the CAD engine file (' + res.status + ')');
  const total = Number(res.headers.get('content-length')) || 7800000;
  const reader = res.body.getReader();
  const chunks = [];
  let got = 0;
  for (;;) {
    const { done, value } = await reader.read();
    if (done) break;
    chunks.push(value); got += value.length;
    post({ type: 'progress', stage: 'Loading CAD engine', frac: Math.min(0.95, got / total) });
  }
  post({ type: 'progress', stage: 'Unpacking CAD engine', frac: 0.97 });
  const ds = new Blob(chunks).stream().pipeThrough(new DecompressionStream('gzip'));
  return await new Response(ds).arrayBuffer();
}

self.onmessage = async (ev) => {
  const msg = ev.data;
  try {
    if (msg.cmd === 'init') {
      const bytes = await fetchWasm(msg.base);
      post({ type: 'progress', stage: 'Starting CAD engine', frac: 0.99 });
      const oc = await initOC({
        instantiateWasm(imports, receive) {
          WebAssembly.instantiate(bytes, imports).then((r) => receive(r.instance, r.module));
          return {};
        },
        print: () => {}, printErr: () => {},
      });
      K.setOC(oc);
      ready = true;
      post({ type: 'ready' });
      return;
    }
    if (!ready) throw new Error('The CAD engine is still starting');
    if (msg.cmd === 'rebuild') {
      const t0 = performance.now();
      const r = K.rebuild(msg.doc);
      post({ type: 'rebuilt', req: msg.req, bodies: r.bodies, status: r.status, ms: performance.now() - t0 }, r.transfer);
    } else if (msg.cmd === 'step') {
      const r = await K.exportStep(msg.ids, msg.names || {}, msg.colors || {});
      post({ type: 'step', req: msg.req, text: r.text, warnings: r.warnings });
    } else if (msg.cmd === 'addStep') {
      const n = await K.addStep(msg.key, msg.text);
      post({ type: 'added', req: msg.req, key: msg.key, count: n });
    } else if (msg.cmd === 'forget') {
      K.forgetSent();
      post({ type: 'forgot', req: msg.req });
    }
  } catch (e) {
    post({ type: 'error', req: msg.req, cmd: msg.cmd, message: String(e && e.message ? e.message : e) });
  }
};
