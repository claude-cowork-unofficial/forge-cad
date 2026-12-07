import initOC from "replicad-opencascadejs";
import * as K from "../src/kernel.js";
import { solveStress } from "../src/fea.js";
const oc = await initOC(); K.setOC(oc);
const r=K.rebuild({features:[{id:'b',type:'prim',kind:'box',dims:{w:100,d:10,h:10},pos:[50,0,5],rot:[0,0,0]}]});
const m=r.bodies[0].mesh;
const faceTris=(fi)=>{const f=m.faces[fi]; const out=[]; for(let t=f.start;t<f.start+f.count;t++){const i=m.triangles[t]; out.push(m.vertices[3*i],m.vertices[3*i+1],m.vertices[3*i+2]);} return Float32Array.from(out);};
const fx0=m.faces.findIndex(f=>f.n[0]<-0.99), fx1=m.faces.findIndex(f=>f.n[0]>0.99);
for (const target of [4000, 15000, 40000]) {
const res=solveStress({V:m.vertices,T:m.triangles,E:3500,nu:0.35,rho:1240,gravity:false,target,
 bcs:[{kind:'fixed',tris:faceTris(fx0)},{kind:'load',tris:faceTris(fx1),vec:[0,0,-10]}]}, p=>{});
console.log('target',target,'el',res.elements,'h',res.h.toFixed(2),'it',res.iterations,'ms',res.ms,'maxU',res.maxU.toFixed(4),'(expect 1.143)','maxVM',res.maxVM.toFixed(2),'p995',res.peakVM.toFixed(2),'(beam 6.0)', res.warnings);
}
// cylinder under gravity test (just runs)
