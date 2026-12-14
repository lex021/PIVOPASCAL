'use strict';
const fs=require('fs'),p=require('path'),cp=require('child_process');
function stores(ir){
 const lines=ir.replaceAll('\r','').split('\n');
 let saved=0,group=[];
 function flush(){
  if(group.length>1){
   const [first]=group;
   const args=group.map(g=>g.value);
   while(args.length<4)args.push('undef');
   for(const g of group)lines[g.index]='';
   lines[group.at(-1).index]='  call void @dx.op.rawBufferStore.i32(i32 140, %dx.types.Handle %q11, i32 '+first.addr+', i32 undef, '+args.map(v=>'i32 '+v).join(', ')+', i8 '+((1<<group.length)-1)+', i32 4)';
   saved+=group.length-1;
  }
  group=[];
 }
 for(let i=0;i<lines.length;i++){
  const m=lines[i].match(/^  (%op(\d+)) = add i32 %q23, (\d+)$/);
  if(!m){flush();continue;}
  const value='%bits'+m[2],off=+m[3];
  if(off>=96||off%4||!lines[i+1]?.startsWith('  '+value+' = bitcast float ')||
   lines[i+2]!=='  call void @dx.op.rawBufferStore.i32(i32 140, %dx.types.Handle %q11, i32 '+m[1]+', i32 undef, i32 '+value+', i32 undef, i32 undef, i32 undef, i8 1, i32 4)'){flush();continue;}
  if(group.length&&(off%16===0||off!==group.at(-1).off+4))flush();
  group.push({addr:m[1],off,value,index:i+2});i+=2;
 }
 flush();
 return {ir:lines.join('\n'),saved};
}
module.exports={stores};
if(require.main===module){
 const [src,dest,asm]=process.argv.slice(2);
 fs.mkdirSync(dest,{recursive:true});
 let saved=0,changed=0;
 const keys=fs.readFileSync(p.join(src,'ready.txt'),'utf8').trim().split(/\s+/);
 for(const key of keys){
  const from=p.join(src,key),to=p.join(dest,key);
  const out=stores(fs.readFileSync(from+'.cs.ll','utf8'));
  for(const kind of ['capture','replay'])fs.copyFileSync(from+'.'+kind+'.dxil',to+'.'+kind+'.dxil');
  if(out.saved){
   fs.writeFileSync(to+'.cs.ll',out.ir);
   cp.execFileSync(asm,[to+'.cs'],{stdio:'pipe'});saved+=out.saved;changed++;
  }else fs.copyFileSync(from+'.cs.dxil',to+'.cs.dxil');
 }
 fs.copyFileSync(p.join(src,'ready.txt'),p.join(dest,'ready.txt'));
 console.log({saved,changed});
}
