// Coalesce only our generated per-pixel scratch reads. The replay uses
// the same color component offsets as the original MRT stores.
'use strict';
const fs=require('fs'),cp=require('child_process'),path=require('path');
function vectorize(s){
 const lines=s.split('\n');
 let first=null,merged=0;
 for(let j=0;j<lines.length;j++){
  const m=lines[j].match(/^  %(ip|op)(\d+) = add i32 %(q23|pixel), (\d+)$/);
  if(!m){
   if(!/^  (?:%rgba\d+ = bitcast i32 %val\d+ to float|call void @dx\.op\.storeOutput\.f32\()/.test(lines[j]))first=null;
   continue;
  }
  const [,tag,i,base,offset]=m;
  const h=base==='pixel'?'buf':'q11';
  const load='  %load'+i+' = call %dx.types.ResRet.i32 @dx.op.rawBufferLoad.i32(i32 139, %dx.types.Handle %'+h+', i32 %'+tag+i+', i32 undef, i8 1, i32 4)';
  const extract='  %val'+i+' = extractvalue %dx.types.ResRet.i32 %load'+i+', 0';
  if(lines[j+1]!==load||lines[j+2]!==extract){first=null;continue;}
  if(first && first.base===base && first.offset+4*first.n===+offset && first.n<4){
   lines[j+1]='';
   lines[j+2]=extract.replace('%load'+i+', 0','%load'+first.i+', '+first.n);
   first.n++;
   lines[first.line]=first.load.replace('i8 1,','i8 '+((1<<first.n)-1)+',');
   merged++;
  }else first=(+offset%16===0)?{line:j+1,load,base,i,n:1,offset:+offset}:null;
  j+=2;
 }
 return {ir:lines.join('\n'),merged};
}
if(require.main===module){
 const [src,asm,world,wide]=process.argv.slice(2);
 const id=f=>fs.readFileSync(f).subarray(4,20).toString('hex');
 let merged=0,compiled=0;
 for(const k of fs.readFileSync(path.join(src,'ready.txt'),'utf8').trim().split(/\s+/)){
  if(!/^[a-f0-9]{32}_[a-f0-9]{32}$/.test(k))throw Error(k);
  const target=path.join(world,k),cap=target+'.capture.dxil';
  for(const kind of ['cs','replay']){
   const base=path.join(src,k+'.'+kind);
   const {ir,merged:n}=vectorize(fs.readFileSync(base+'.ll','utf8').replaceAll('\r',''));
   if(!n)continue;
   fs.writeFileSync(base+'.vec.ll',ir);
   cp.execFileSync(asm,[base+'.vec'],{stdio:'inherit'});
   const dest=target+'.'+kind+'.dxil',tmp=base+'.vec.dxil';
   if(kind==='cs'){
    const prefix=path.join(wide,k+'.wide.'+id(cap)+'.');
    const old=prefix+id(dest)+'.dxil',next=prefix+id(tmp)+'.dxil';
    if(old!==next && fs.existsSync(old))fs.copyFileSync(old,next);
   }
   fs.copyFileSync(tmp,dest);merged+=n;compiled++;
  }
 }
 console.log({compiled,merged});
}
module.exports={vectorize};
