'use strict';
const assert=require('node:assert/strict'),fs=require('fs'),p=require('path'),cp=require('child_process');
const {simplify}=require('./pass-opt.cjs'),{early}=require('../scene2/early-replay.cjs');
const check=s=>simplify(s).count;
const min=(i,n)=>'  %v3 = call i32 @dx.op.binary.i32(i32 40, i32 %v'+i+', i32 '+n+')';
assert.equal(check('  %v2 = and i32 %v1, 255\n'+min(2,255)),1);
assert.equal(check('  %v2 = and i32 %v1, 255\n'+min(2,254)),0);
assert.equal(check('  %v2 = shl i32 %v1, 2\n  %v3 = and i32 %v2, -4'),1);
assert.equal(check('  %v2 = shl i32 %v1, 1\n  %v3 = and i32 %v2, -4'),0);
assert.equal(check('  %v2 = lshr i32 %v1, 8\n'+min(2,16777215)),1);
assert.equal(early('call void @dx.op.textureStore.f32'),undefined);
const [repo,dir]=process.argv.slice(2);
const report=JSON.parse(fs.readFileSync(p.join(dir,'lighting/results.json')));
assert.equal(report.length,54);
const key=/^.*call .*@dx\.op\.(?:atomic|bufferUpdateCounter|barrier|textureStore|bufferStore|rawBufferStore|discard|traceRay|rayQuery|wave|quad)[\w.]*/gm;
const ops=ir=>(ir.match(key)||[]).map(l=>l.split('@dx.op.')[1].split('(')[0]);
const dump=file=>cp.execFileSync('dxc.exe',['-dumpbin',file],{encoding:'utf8',maxBuffer:24<<20});
for(const {file,status} of report){
 assert.equal(status,'ok');
 const src=p.join(repo,'spec21prop',file),dest=p.join(repo,'light16-shaders',file);
 assert(!fs.readFileSync(src).equals(fs.readFileSync(dest)));
 const from=dump(src),to=dump(dest);
 assert.deepEqual(ops(from),ops(to),file);
 assert.deepEqual(from.match(/NumThreads=.*/g),to.match(/NumThreads=.*/g));
}
console.log('54 DXIL containers checked, same thread groups and ordered side-effect calls');
