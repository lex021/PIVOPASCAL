'use strict';
const fs=require('fs'),p=require('path'),assert=require('node:assert/strict');
const [world,root]=process.argv.slice(2);
const digest=f=>fs.readFileSync(f).subarray(4,20).toString('hex');
let count=0;
for(const [,key] of fs.readFileSync(p.join(__dirname,'../world.h'),'utf8').matchAll(/\{"([a-f0-9_]+)",/g)){
 for(const [kind,pass] of [['alpha','ids'],['early','resolve']]){
  const hash=digest(p.join(world,key+'.'+pass+'.dxil'));
  const dest=p.join(root,kind,hash+'.dxil');
  const data=fs.readFileSync(dest);
  assert.equal(data.toString('ascii',0,4),'DXBC');
  assert.equal(data.readUInt32LE(24),data.length);
  assert.notEqual(hash,digest(dest));
  if(kind==='early'){
   const ir=fs.readFileSync(p.join(root,kind,hash+'.ll'),'utf8');
   const entry=ir.match(/!\{void \(\)\* @main, !"main", !\d+, !\d+, !(\d+)\}/);
   const flags=ir.match(new RegExp('^!'+entry[1]+' = !\\{i32 0, i64 (\\d+)','m'));
   assert(BigInt(flags[1])&8n);
   assert(ir.includes('%visMatch ='));
  }
 }
 count++;
}
assert(count>0);console.log('ID and early replay verified for',count,'pairs');
