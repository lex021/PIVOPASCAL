'use strict';
// CPU-only model of packet scheduling. No DXIL or C++ build.
const assert=require('node:assert/strict'),fs=require('fs');
const src=f=>fs.readFileSync(f,'utf8').replaceAll('\r','');
const scene=src('scene2/scene.h'),proxy=src('proxy.cpp'),route=src('route.h');
for(const part of ['i+=span[i]-1','nextRun[j]=head[bucket]','if(!SameMaterial(r,next))continue','route::Choice mode{route::Corner,-1}','if(mode.sample>=0 && timing==~0u)mode.path=route::Corner'])assert(scene.includes(part),part);
for(const part of ['slot==68 || slot==69','if(s->blockingQueries)--s->blockingQueries','s->insideRenderPass=slot==68','model.update(path,us,true)'])assert(proxy.includes(part),part);
assert(route.includes('old==Visibility?1.03:1.10'));
let seed=13;
function rand(n){seed=(Math.imul(seed,1664525)+1013904223)>>>0;return seed%n}
function check(runs){
 const next=[],head=[],seen=[],owners=new Map();
 let used=0n;
 for(let j=runs.length-1;j>=0;j--){
  const k=runs[j].key;if(k<0){head.length=0;continue}
  next[j]=head[k%3];head[k%3]=j;
 }
 for(let i=0;i<runs.length;i++){
  if(used&(1n<<BigInt(i)))continue;
  const g=[i];
  for(let j=next[i];j!==undefined;j=next[j]){
   if((used&(1n<<BigInt(j)))||runs[j].key!==runs[i].key)continue;
   used|=1n<<BigInt(j);g.push(j);
  }
  for(const j of g){
   assert.equal(runs[i].segment,runs[j].segment);
   if(runs[i].key>=0){
    const id=runs[j].segment+':'+runs[j].key;
    if(owners.has(id))assert.equal(owners.get(id),i);
    owners.set(id,i);
   }
   for(let p=0;p<runs[j].len;p++)seen.push(runs[j].start+p);
  }
 }
 assert.deepEqual(seen.sort((a,b)=>a-b),Array.from({length:64},(_,i)=>i));
}
for(let t=0;t<4096;t++){
 const runs=[];let segment=0;
 for(let start=0;start<64;){
  const key=t?rand(13)-1:0,len=t?Math.min(1+rand(5),64-start):1;
  if(key<0)segment++;
  runs.push({key,len,start,segment});start+=len;
 }
 check(runs);
}
console.log('OK: 4096 packet models, collisions, legacy boundaries, 64 slots');
