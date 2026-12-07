import initOC from "replicad-opencascadejs";
import * as K from "../src/kernel.js";
const oc = await initOC(); K.setOC(oc);
const base=[{id:'a',type:'prim',kind:'box',dims:{w:20,d:20,h:20,r:3},pos:[0,0,10],rot:[0,0,0]},{id:'p',type:'pattern',bodies:['a'],kind:'lin',axis:'X',count:3,step:30}];
for (const sm of ['coarse','normal']) { K.resetCache(); const t0=Date.now();
const r=K.rebuild({features:[...base,{id:'h',type:'hull',bodies:['a','p.0.1','p.0.2'],smooth:sm}]});
console.log(sm, Date.now()-t0,'ms', r.bodies.map(b=>b.id+':'+b.volume.toFixed(1)+' faces '+(b.mesh?b.mesh.faces.length:'')), r.status.filter(s=>!s.ok));
const st=await K.exportStep(['h'],{},{}); console.log(' step faces', (st.text.match(/ADVANCED_FACE/g)||[]).length, st.warnings); }
