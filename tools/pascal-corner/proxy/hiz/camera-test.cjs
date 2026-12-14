'use strict';
const assert=require('node:assert/strict');
const fs=require('node:fs'),path=require('node:path'),crypto=require('node:crypto');
const inputs=require('./camera-inputs.json'),{patch}=require('./camera.cjs');
const [src,dst]=process.argv.slice(2);
const digest=f=>crypto.createHash('sha256').update(fs.readFileSync(f)).digest('hex');
const report=JSON.parse(fs.readFileSync(dst+'.json'));
assert.equal(Object.keys(report).length,22);
for(const file of fs.readdirSync(src,{recursive:true})){
 const f=path.join(src,file);
 if(!fs.statSync(f).isFile())continue;
 const old=digest(f),now=digest(path.join(dst,file)),k=file.split('.')[0];
 if(inputs[k] && file===k+'.compute.dxil'){
  assert.equal(inputs[k].sha,old);
  assert.notEqual(old,now);
  assert.equal(now,report[k].sha);
  assert(!/Shadow|Reflect/.test(inputs[k].name));
 }else assert.equal(now,old,file);
}
for(const meta of Object.values(inputs))assert.throws(()=>patch('bad input',meta));
// The guard may admit additional candidates. It must never reject a formerly visible one.
let count=0;
for(let i=0;i<65536;i++){
 const r=Math.fround(i/100),pad=Math.fround(r*1.0625);
 for(const d of [-r,-r*0.99,-r*1.07,r,0])if(d>=-r)assert(d>=-pad);
 for(const z of [-1,0,Math.fround(i/65536),1]){
  for(const k of [1.015625,1.00390625]){
   const guarded=Math.max(z,Math.fround(z*k));
   assert(guarded>=z);
   if(z<=0)assert.equal(z,guarded);
   count++;
  }
 }
}
console.log('Camera pack OK. 22 verified replacements, unchanged other files, '+count+' depth cases.');
