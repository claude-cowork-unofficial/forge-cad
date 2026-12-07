// Web Worker running the stress solver.
import { solveStress } from './fea.js';

self.onmessage = (ev) => {
  const m = ev.data;
  try {
    const r = solveStress(m, (p) => self.postMessage({ type: 'progress', ...p }));
    self.postMessage({ type: 'done', result: r }, [r.vVM.buffer, r.vU.buffer]);
  } catch (e) {
    self.postMessage({ type: 'error', message: String(e && e.message ? e.message : e) });
  }
};
