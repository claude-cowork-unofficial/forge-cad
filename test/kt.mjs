import initOC from "replicad-opencascadejs";
import * as K from "../src/kernel.js";
import * as R from "replicad";
const oc = await initOC(); K.setOC(oc);
const T=(name, doc)=>{ const t0=Date.now(); const r=K.rebuild(doc); const bad=r.status.filter(s=>!s.ok); console.log(name, (Date.now()-t0)+'ms', 'bodies:', r.bodies.map(b=>b.id+':'+(b.volume||0).toFixed(1)+(b.hole?'(hole)':'')+(b.err?'ERR '+b.err:'')).join(' '), bad.length? 'ERRORS '+JSON.stringify(bad):''); return r;};
const prims=['box','cylinder','sphere','hemisphere','cone','torus','tube','wedge','pyramid','polygon'];
const dims={box:{w:20,d:10,h:5,r:1},cylinder:{dia:10,h:20},sphere:{dia:10},hemisphere:{dia:10},cone:{dia1:10,dia2:0,h:10},torus:{dia:20,tube:4},tube:{od:10,id:6,h:10},wedge:{w:10,d:10,h:10},pyramid:{w:10,d:10,h:10},polygon:{n:6,dia:10,h:5}};
K.resetCache(); const r1=T('prims',{features:prims.map((k,i)=>({id:'p'+i,type:'prim',kind:k,dims:dims[k],pos:[i*30,0,10],rot:[0,0,0]}))});
for (const b of r1.bodies) console.log(' ', b.id, b.bbox.map(p=>p.map(v=>v.toFixed(2)).join(',')).join(' / '));
console.log('cone2', K.rebuild({features:[{id:'c',type:'prim',kind:'cone',dims:{dia1:10,dia2:4,h:10},pos:[0,0,5],rot:[30,0,45]}]}).bodies[0].volume.toFixed(2), (Math.PI*10/3*(25+4+10)).toFixed(2));
K.resetCache();
// sketch + extrude + revolve + fillet + shell
const sketch={id:'s1',type:'sketch',plane:{o:[0,0,0],x:[1,0,0],n:[0,0,1]},ents:[{t:'rect',a:[-20,-10],b:[20,10]},{t:'circle',c:[0,0],r:4},{t:'line',a:[30,0],b:[40,0]},{t:'line',a:[40,0],b:[40,10]},{t:'arc',a:[40,10],m:[35,13],b:[30,10]},{t:'line',a:[30,10],b:[30,0]}]};
let doc={features:[sketch,{id:'e1',type:'extrude',sketch:'s1',dist:10,mode:'one',op:'new'}]};
let r=T('extrude',doc);
doc.features.push({id:'e2',type:'extrude',sketch:'s1',prof:[0],dist:4,mode:'sym',op:'cut'});
r=T('cut sym',doc);
// fillet top edges of e1 body : find edges from mesh info
const b=r.bodies.find(b=>b.id==='e1'); 
const top=b.mesh? b.mesh.edges.filter(e=>Math.abs(e.mid[2]-10)<1e-6 && e.type==='LINE').map(e=>e.mid):[];
console.log('top edges', top.length);
doc.features.push({id:'f1',type:'fillet',body:'e1',edges:top,r:1.5}); r=T('fillet',doc);
const sk2={id:'s2',type:'sketch',plane:{o:[0,30,0],x:[1,0,0],n:[0,-1,0]},ents:[{t:'rect',a:[5,0],b:[10,20]},{t:'line',a:[0,-5],b:[0,25],cons:true}]};
doc.features.push(sk2,{id:'r1',type:'revolve',sketch:'s2',axis:'1',angle:360,op:'new'}); r=T('revolve',doc);
console.log(' revolve vol expect', (Math.PI*(100-25)*20).toFixed(1));
// shell top face of revolve (z=20 plane... revolve plane normal -Y => sketch y -> Z). 
const rb=r.bodies.find(b=>b.id==='r1'); const tf=(rb.mesh||{faces:[]}).faces.filter(f=>f.n[2]>0.99).map(f=>({c:f.c,n:f.n}));
console.log(' revolve top faces', tf.length, JSON.stringify(rb.bbox));
doc.features.push({id:'sh',type:'shell',body:'r1',faces:tf,t:1}); r=T('shell',doc);
doc.features.push({id:'m1',type:'mirror',bodies:['r1'],plane:'XZ',off:0,keep:true}); r=T('mirror',doc);
doc.features.push({id:'pt',type:'pattern',bodies:['r1'],kind:'circ',axis:'Z',center:[0,0,0],count:4,angle:360}); r=T('pattern',doc);
doc.features.push({id:'pl',type:'pattern',bodies:['e1'],kind:'lin',axis:'X',step:50,count:3,axis2:'Y',count2:2,step2:80}); r=T('pattern lin',doc);
doc.features.push({id:'cp',type:'copy',bodies:['e1'],t:[0,0,30]}); r=T('copy',doc);
doc.features.push({id:'cb',type:'combine',target:'e1',tools:['cp.0'],op:'join'}); r=T('combine',doc);
doc.features.push({id:'mv',type:'move',bodies:['e1'],m:[1,0,0,0, 0,1,0,0, 0,0,1,0, 5,5,5,1]}); r=T('move',doc);
doc.features.push({id:'sc',type:'scale',bodies:['r1'],s:2,center:[0,0,0]}); r=T('scale',doc);
// group with holes
doc.features.push({id:'h1',type:'prim',kind:'cylinder',dims:{dia:5,h:50},pos:[0,0,0],rot:[0,0,0],hole:true});
doc.features.push({id:'g1',type:'group',bodies:['e1','h1']}); r=T('group',doc);
// test cache speed: rebuild unchanged
r=T('cached',doc);
doc.features[1]={...doc.features[1], dist:12}; r=T('edit early',doc);
// step export
const st=await K.exportStep(r.bodies.filter(b=>!b.hole).map(b=>b.id),{},{});
const ents={}; for (const m of st.text.matchAll(/=\s*([A-Z_]+)\(/g)) ents[m[1]]=(ents[m[1]]||0)+1;
console.log('STEP', st.text.length, 'warn', st.warnings, Object.entries(ents).filter(([k])=>/SURFACE|BREP|PLANE|SHELL|FACET|TRIANGUL|POLY_LOOP/.test(k)));
// import back
await K.addStep('k1', st.text);
K.resetCache(); r=T('import',{features:[{id:'im',type:'import',key:'k1'}]});
