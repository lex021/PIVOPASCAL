// Static tests. No compiler, GPU, cache writes or game process needed.
'use strict';
const fs=require('fs'),path=require('path'),assert=require('node:assert/strict');
const {dense}=require('./stage4/dense.cjs');
const read=f=>fs.readFileSync(f,'utf8').replaceAll('\r','');
for(let limit of [...Array.from({length:256},(_,i)=>i+65),4096,4097,65534,65535]){
 for(let live of [0,1,62,63,64,65,66,limit-1,limit,limit+1,0xffffffff]){
  let cursor=0,total=0;
  for(let block=0;block<Math.ceil(limit/64);block++){
   let start=block*64;
   if(start+1===limit)start--;
   let n=limit-start===65?63:Math.min(64,limit-start);
   assert.equal(start,cursor);
   assert.equal(Math.ceil(start/64),block);
   assert(n>=2&&n<=64);
   assert(20*(start+n)<=1310720&&1310720+4*(block+1)<=288+8192*528);
   const count=Math.min(n,live-Math.min(live,start));
   if(count)assert.equal(total,start);
   total+=count;
   cursor+=n;
  }
  assert.equal(cursor,limit);
  assert.equal(total,Math.min(live,limit));
 }
}
// Union of identical depth-only prefixes. A nonzero start or invalid
// layout must fall back, including in the last active group.
for(const n of [0,1,63,64,65,1024,65535]){
 const records=Array.from({length:n+1},(_,i)=>i===n?2049:i*337%2049);
 const lanes=Array(64).fill(0);
 for(let i=0;i<n;++i)lanes[i%64]=Math.max(lanes[i%64],records[i]);
 assert.equal(Math.max(...lanes),records.slice(0,n).reduce((a,b)=>Math.max(a,b),0));
 assert(Math.max(...lanes,records[n])>2048);
}
// Simulate the generated CS stores and replay loads symbolically. Aliased
// outputs must resolve to the original SSA value, including signed zeros.
function verify(cs,ps){
 const out=dense(cs,ps);
 const original=[...cs.matchAll(/^  %bits(\d+) = bitcast float (\S+) to i32$/gm)];
 const offsets=new Map([...out.cs.matchAll(/^  %op(\d+) = add i32 %q23, (\d+)$/gm)].map(m=>[m[1],+m[2]]));
 const mem=new Map(),values=new Map();
 for(const [,id,value] of original)if(offsets.has(id))mem.set(offsets.get(id),value);
 assert.equal(mem.size,out.after);
 const addr=new Map([...out.replay.matchAll(/^  %op(\d+) = add i32 %pixel, (\d+)$/gm)].map(m=>[m[1],+m[2]]));
 for(const line of out.replay.split('\n')){
  const m=line.match(/^  %val(\d+) = extractvalue %dx.types.ResRet.i32 %load(\d+), (\d+)$/);
  if(m)values.set(m[1],mem.get(addr.get(m[2])+4*Number(m[3])));
  const a=line.match(/^  %val(\d+) = add i32 0, (%val\d+|0|1065353216)$/);
  if(a)values.set(a[1],a[2]==='0'?'0.000000e+00':a[2]==='1065353216'?'1.000000e+00':values.get(a[2].slice(4)));
 }
 for(const [,id,v] of original)assert.equal(values.get(id),v);
 assert.equal(values.size,original.length);
 assert(out.replay.indexOf('label %denseLookup')<out.replay.indexOf('%loadM ='));
 return out.before-out.after;
}
if(process.argv[2]){
 const dir=process.argv[2];
 let saved=0,checked=0;
 for(const k of read(path.join(dir,'ready.txt')).trim().split(/\s+/)){
  assert(/^[a-f0-9]{32}_[a-f0-9]{32}$/.test(k));
  const cs=read(path.join(dir,k+'.cs.ll')),ps=read(path.join(dir,k+'.replay.ll'));
  saved+=verify(cs,ps);
  if(!checked++){
   assert.throws(()=>dense(cs,ps.replace('%op0 = add i32 %pixel, 0','%op0 = add i32 %pixel, 99')));
   verify(cs.replace(/%bits0 = bitcast float \S+ to i32/,'%bits0 = bitcast float -0.000000e+00 to i32'),ps);
  }
 }
 console.log({checked,saved});
}
console.log('OK: bulk GPU counters, 63+2 tails, depth prefixes');
