// Fuse the scene winner ID into the material PS. Accept only the known resolve ABI.
'use strict';
const fs=require('fs'),p=require('path'),cp=require('child_process');
function fuse(ir,target){
 ir=ir.replaceAll('\r','');
 const sig=ir.match(/^!\d+ = !\{void \(\)\* @main, !"main", !(\d+),/m);
 if(!sig)throw Error('entry');
 const out=ir.match(new RegExp('^!'+sig[1]+' = !\\{!\\d+, !(\\d+), null\\}','m'))?.[1];
 const list=ir.match(new RegExp('^!'+out+' = !\\{(![\\d!, ]+)\\}$','m'));
 if(!list)throw Error('signature');
 const ids=list[1].split(', '),n=ids.length;
 if(![3,6].includes(n)||ids.some((v,i)=>!ir.includes(v+' = !{i32 '+i+', !"SV_Target",')))throw Error('MRT');
 const rows=[...ir.matchAll(/!"SV_Target".*?i32 1, i8 \d+, i32 (\d+),/g)].map(m=>+m[1]);
 if(rows.length!==n||Math.max(...rows)>5)throw Error('slots');
 if(target!==3&&target!==6)throw Error('target count');
 // Remove only trailing outputs beyond NumRenderTargets. These have no bound RTV.
 const used=rows.filter(i=>i<target).length;
 if(!used||rows.slice(0,used).some(i=>i>=target))throw Error('non-prefix');
 if(used<n)ir=ir.replace(/^  call void @dx\.op\.storeOutput\.\w+\(i32 5, i32 (\d+),.*$/gm,(l,i)=>+i>=used?'':l);
 const next=Math.max(...Array.from(ir.matchAll(/^!(\d+) =/gm),m=>+m[1]))+1;
 const guard=/^  %visH = .*606785,.*\n  %visT = .*\n  %visR = .*\n  %visId = .*\n(  %visExpected = add i32 %visP, %groupStart\n)  %visMatch = .*\n  %visMiss = .*\n  %visActive = .*\n  br i1 %visActive, label %visShade, label %visSkip\n\nvisSkip:.*\n  call void @dx.op.discard.*\n  ret void\n\nvisShade:/m;
 if(!guard.test(ir)||!ir.includes('i1 %visMiss)')||/!"SV_(Depth|Coverage|StencilRef)/i.test(ir))throw Error('guard');
 ir=ir.replace(guard,'$1  br label %visShade\n\nvisShade:').replace(/^  call void @dx\.op\.discard\(i32 82, i1 %visMiss\).*$/gm,'');
 if((ir.match(/^  ret void/gm)||[]).length<1||ir.includes('606785, i1 false')||ir.includes('%visMiss'))throw Error('exit');
 ir=ir.replaceAll('  ret void','  call void @dx.op.storeOutput.i32(i32 5, i32 '+used+', i32 0, i8 0, i32 %visExpected)\n  ret void');
 if(!ir.includes('declare void @dx.op.storeOutput.i32'))ir=ir.replace('define void @main()', 'declare void @dx.op.storeOutput.i32(i32, i32, i32, i8, i32) nounwind\ndefine void @main()');
 ir=ir.replace(/^declare .*?(@dx\.op\.[\w.]+)\(.*$/gm,(l,name)=>ir.split(name+'(').length===2?'':l);
 if(!/call .*@dx.op.(wave|quad)/i.test(ir))ir=ir.replace(/^(!\d+ = !\{i32 0, i64 )(\d+)/gm,(_,a,b)=>a+(BigInt(b)&~524288n));
 return {target,code:ir.replace(list[0],'!'+out+' = !{'+ids.slice(0,used).join(', ')+', !'+next+'}')+
 '\n!'+next+' = !{i32 '+n+', !"SV_Target", i8 5, i8 16, !'+(next+1)+', i8 0, i32 1, i8 1, i32 '+target+', i8 0, !'+(next+2)+'}\n!'+(next+1)+' = !{i32 '+target+'}\n!'+(next+2)+' = !{i32 3, i32 1}\n'};
}
module.exports={fuse};
if(require.main===module){
 const [dir,out,asm,limit]=process.argv.slice(2);
 fs.mkdirSync(out,{recursive:true});
 let ok=0,bad=0;
 const seen=new Set();
 for(const [,name,slots] of fs.readFileSync(p.join(__dirname,'../world.h'),'utf8').matchAll(/\{"([a-f0-9_]+)","[a-f0-9]+","[a-f0-9]+",([36]),/g)){
  const file=name+'.resolve.dxil';
  const f=p.join(dir,file),key=fs.readFileSync(f).subarray(4,20).toString('hex');
  if(seen.has(key+slots))continue;seen.add(key+slots);
  try{
   const ir=cp.execFileSync('dxc.exe',['-dumpbin',f],{encoding:'utf8',maxBuffer:24<<20});
   const {target,code}=fuse(ir,+slots),stub=p.join(out,key+'.'+target);
   fs.writeFileSync(stub+'.ll',code);
   cp.execFileSync(asm,[stub],{stdio:'pipe'});ok++;
  }catch(e){if(++bad<=2)console.log(String(e).slice(0,630));}
  if(seen.size>=+limit)break;
 }
 console.log({ok,bad});
}
