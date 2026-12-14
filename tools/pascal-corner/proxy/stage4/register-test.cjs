// Compare the scheduled and original forms without compiling either one.
'use strict';
const fs=require('fs'),path=require('path'),assert=require('node:assert/strict');
const {schedule,body}=require('./registers.cjs');
const {dense}=require('./dense.cjs');
function analyze(ir){
 const lines=body(ir).lines.filter(Boolean),defs=new Map(),edges=new Map(),fixed=[];
 let block='entry',values=0;
 const ends=new Int32Array(lines.length);
 for(let i=0;i<lines.length;i++){
  const line=lines[i];
  if(/^[\w.]+:/.test(line))block=line.split(':')[0];
  const def=line.match(/^  (%[\w.]+) = /);
  if(def){
   if(defs.has(def[1]))throw Error('redefinition '+def[1]);
   defs.set(def[1],{i,line,block});
  }
  if(!def||/ = (?:phi |call )/.test(line)&&!/^  (?:%load\d+ = |%v\d+ = call (?:float|i32) @dx\.op\.loadInput\.)/.test(line))fixed.push(line);
  const uses=(def?line.slice(def[0].length):line).split(';',1)[0].match(/%[\w.]+/g)||[];
  for(const name of uses){
   const d=defs.get(name);
   if(!d){
    if(/^%(?:v|ip|load|val|q)\d+$/.test(name)&&!line.includes('label ')&&!line.includes(' = phi '))throw Error('use before definition '+line);
    continue;
   }
   if(d.i>=i)throw Error('self reference '+line);
   ends[d.i]=i;
   if(/^%(?:ip|load|val)\d+$/.test(name))edges.set(name,(edges.get(name)||0)+1);
  }
 }
 // Linear SSA lifetime proxy, not a physical register count. Omit handles
 // and aggregate returns. Count their extracted scalar results instead.
 const change=new Int32Array(lines.length+1);
 for(const {i,line} of defs.values()){
  if(!ends[i]||/ = call %| = (?:getelementptr|alloca)/.test(line))continue;
  change[i]++;change[ends[i]]--;values+=ends[i]-i;
 }
 let live=0,peak=0;
 for(const d of change){live+=d;peak=Math.max(live,peak);}
 return {defs,fixed,edges,peak,values};
}
function verify(a,b){
 assert.equal(a.defs.size,b.defs.size);
 assert.deepEqual(a.fixed,b.fixed);
 assert.deepEqual(a.edges,b.edges);
 for(const [name,x] of a.defs){
  const y=b.defs.get(name);
  assert.equal(x.line,y.line);
  if(x.block!==y.block){
   assert.match(name,/^%(?:ip|load|val)\d+$/);
   assert.equal(y.block,'visShade');
  }
 }
}
const dir=process.argv[2],read=f=>fs.readFileSync(path.join(dir,f),'utf8').replaceAll('\r','');
const stats={cs:{},replay:{}};
for(const key of read('ready.txt').trim().split(/\s+/)){
 const ref=dense(read(key+'.cs.ll'),read(key+'.replay.ll'),false);
 for(const kind of ['cs','replay']){
  const stat=stats[kind],raw=ref[kind],r=schedule(raw,kind==='cs');
  const a=analyze(raw),b=analyze(r.ir);
  verify(a,b);
  assert(b.peak<=a.peak && b.values<=a.values,key);
  for(const [k,v] of Object.entries({checked:1,inputs:r.inputs,loads:r.loads,alu:r.alu,changed:Number(r.alu+r.loads+r.inputs>0),
   lowerPeak:Number(b.peak<a.peak),higherPeak:Number(b.peak>a.peak),worse:Number(b.values>a.values),
   original:a.values,scheduled:b.values}))stat[k]=(stat[k]||0)+v;
 }
}
console.log(stats);
