const fs=require('fs'),p=require('path'),assert=require('node:assert/strict');
const [world,out]=process.argv.slice(2);
let ok=0,bad=0;
for(const [,name,slots] of fs.readFileSync(p.join(__dirname,'../world.h'),'utf8').matchAll(/\{"([a-f0-9_]+)","[a-f0-9]+","[a-f0-9]+",([36]),/g)){
 const buf=fs.readFileSync(p.join(world,name+'.resolve.dxil'));
 const stub=p.join(out,buf.subarray(4,20).toString('hex')+'.'+slots);
 if(!fs.existsSync(stub+'.dxil')){bad++;continue;}
 const ir=fs.readFileSync(stub+'.ll','utf8');
 assert.equal(fs.readFileSync(stub+'.dxil').toString('ascii',0,4),'DXBC');
 assert(!ir.includes('%visMiss')&&!ir.includes('%visH ='));
 assert.equal(ir.match(/^  ret void/gm).length,ir.match(/^  call void @dx.op.storeOutput.i32.*%visExpected/gm).length);
 assert(ir.includes('i8 1, i32 '+slots+', i8 0,'));
 ok++;
}
console.log({ok,bad});assert(ok>0&&!bad);
