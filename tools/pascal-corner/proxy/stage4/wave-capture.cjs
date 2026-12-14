'use strict';
const fs=require('fs'),p=require('path'),cp=require('child_process');
function transform(ir){
 const match=/^  %ix = call i32 @dx.op.atomicBinOp.i32\(i32 78, %dx.types.Handle %buf, i32 0, i32 0, i32 undef, i32 undef, i32 1\).*$/m;
 if(!match.test(ir)||!ir.includes('[ %ix, %alloc ]')||!ir.includes('br i1 %add, label %alloc, label %join'))throw Error('capture ABI');
 ir=ir.replace(match,[
 '  %waveN = call i32 @dx.op.waveAllOp(i32 135, i1 true)',
 '  %wavePrefix = call i32 @dx.op.wavePrefixOp(i32 136, i1 true)',
 '  %waveLeader = call i1 @dx.op.waveIsFirstLane(i32 110)',
 '  br i1 %waveLeader, label %reserve, label %broadcast',
 'reserve:',
 '  %waveBase = call i32 @dx.op.atomicBinOp.i32(i32 78, %dx.types.Handle %buf, i32 0, i32 0, i32 undef, i32 undef, i32 %waveN)',
 '  br label %broadcast',
 'broadcast:',
 '  %waveSeed = phi i32 [ 0, %alloc ], [ %waveBase, %reserve ]',
 '  %waveFirst = call i32 @dx.op.waveReadLaneFirst.i32(i32 118, i32 %waveSeed)',
 '  %ix = add i32 %waveFirst, %wavePrefix'].join('\n')).replace('[ %ix, %alloc ]','[ %ix, %broadcast ]');
 ir=ir.replace('define void @main()',[
 'declare i32 @dx.op.waveAllOp(i32, i1) nounwind',
 'declare i32 @dx.op.wavePrefixOp(i32, i1) nounwind',
 'declare i1 @dx.op.waveIsFirstLane(i32) nounwind',
 'declare i32 @dx.op.waveReadLaneFirst.i32(i32, i32) nounwind',
 'define void @main()'].join('\n'));
 const lines=ir.split('\n');
 let group=[],saved=0;
 function flush(){
  if(group.length>1){
   const args=group.map(g=>g.value);
   while(args.length<4)args.push('undef');
   for(const g of group)lines[g.at]='';
   lines[group.at(-1).at]='  call void @dx.op.rawBufferStore.i32(i32 140, %dx.types.Handle %buf, i32 '+group[0].addr+', i32 undef, '+args.map(v=>'i32 '+v).join(', ')+', i8 '+((1<<group.length)-1)+', i32 4)';
   saved+=group.length-1;
  }
  group=[];
 }
 for(let i=0;i<lines.length;i++){
  const m=lines[i].match(/^  %input(\d+) = call (float|i32) @dx\.op\.loadInput\./);
  if(!m){flush();continue;}
  const index=m[1],fl=m[2]==='float',at=i+(fl?3:2),addr='%inptr'+index,value=(fl?'%as':'%input')+index;
  const ptr=lines[i+1]?.match(/^  (%inptr\d+) = add i32 %ptr, (\d+)$/);
  if(!ptr||ptr[1]!==addr||+ptr[2]%4||!lines[at]?.startsWith('  call void @dx.op.rawBufferStore.i32(i32 140, %dx.types.Handle %buf, i32 '+addr+', i32 undef, i32 '+value+', i32 undef, i32 undef, i32 undef, i8 1, i32 4)')||(fl&&lines[i+2]!=='  '+value+' = bitcast float %input'+index+' to i32')){flush();continue;}
  const off=+ptr[2];
  if(group.length&&(off%16===0||off!==group.at(-1).off+4))flush();
  group.push({value,addr,at,off});i=at;
 }
 flush();
 return {ir:lines.join('\n'),saved};
}
module.exports={transform};
if(require.main===module){
 const [world,extra,out,asm,limit]=process.argv.slice(2);
 fs.mkdirSync(out,{recursive:true});
 let saved=0,ok=0,bad=0;
 const seen=new Set();
 for(const dir of [extra,p.join(world,'material'),p.join(world,'../material-wide')]){
  for(const name of fs.readdirSync(dir).filter(x=>x.endsWith('.capture.dxil')||x.includes('.wide.')&&x.endsWith('.dxil'))){
   const file=p.join(dir,name),key=fs.readFileSync(file).subarray(4,20).toString('hex');
   if(seen.has(key))continue;seen.add(key);
   const stub=p.join(out,key);
   try{
    const source=cp.execFileSync('dxc.exe',['-dumpbin',file],{encoding:'utf8'}).replaceAll('\r','');
    const result=transform(source);
    fs.writeFileSync(stub+'.ll',result.ir);
    cp.execFileSync(asm,[stub],{stdio:'pipe'});saved+=result.saved;ok++;
   }catch(e){if(++bad<=2)console.log(String(e).slice(0,440));}
   if(limit&&seen.size>=+limit)break;
  }
 }
 console.log({ok,bad,saved});
}
