'use strict';
const fs=require('fs'),p=require('path'),cp=require('child_process'),{dense}=require('./dense.cjs');
const [src,out,asm]=process.argv.slice(2);
fs.mkdirSync(out,{recursive:true});
const keys=fs.readFileSync(p.join(src,'ready.txt'),'utf8').trim().split(/\r?\n/);
let saved=0,ok=0;
for(const key of keys){
 if(!/^[a-f0-9]{32}_[a-f0-9]{32}$/.test(key))throw Error(key);
 const from=p.join(src,key),to=p.join(out,key);
 const read=k=>fs.readFileSync(from+'.'+k+'.ll','utf8').replaceAll('\r','');
 try{
  const pair=dense(read('cs'),read('replay'));
  for(const k of ['cs','replay']){
   const stub=to+'.'+k;
   fs.writeFileSync(stub+'.ll',pair[k]);
   cp.execFileSync(asm,[stub],{stdio:'pipe'});
   if(fs.readFileSync(stub+'.dxil').toString('ascii',0,4)!=='DXBC')throw Error('container');
  }
  saved+=pair.before-pair.after;ok++;
 }catch(err){
  if(ok===0)console.log(String(err).slice(0,200));
  for(const k of ['cs','replay'])fs.copyFileSync(from+'.'+k+'.dxil',to+'.'+k+'.dxil');
 }
 fs.copyFileSync(from+'.capture.dxil',to+'.capture.dxil');
}
fs.copyFileSync(p.join(src,'ready.txt'),p.join(out,'ready.txt'));
console.log({ok,saved,total:keys.length});
