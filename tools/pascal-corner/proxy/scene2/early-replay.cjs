// Read-only depth EQUAL replay only. Never force early depth in a depth-writing ID pass.
'use strict';
const fs=require('fs'),p=require('path'),cp=require('child_process');
function early(ir){
 if(!ir.includes('%visMatch =')||!ir.includes('br i1 %visActive, label %visShade, label %visSkip')||
    /!"SV_(Depth|Coverage|StencilRef)|call .*@dx\.op\.(atomic|bufferStore|rawBufferStore|textureStore|barrier|texture2DMSStore|bufferUpdateCounter)/i.test(ir))return;
 const rec=ir.match(/!\{void \(\)\* @main, !"main", !\d+, !\d+, !(\d+)\}/);
 if(!rec)return;
 const flag=new RegExp('^(!'+rec[1]+' = !\\{i32 0, i64 )(\\d+)(?=[,}])','m');
 if(!flag.test(ir))return;
 return ir.replace(flag,(_,h,n)=>h+(BigInt(n)|8n));
}
module.exports={early};
if(require.main===module){
 const [src,out,asm]=process.argv.slice(2);
 fs.mkdirSync(out,{recursive:true});
 const report={ok:0,skipped:0,failed:0},seen=new Set();
 for(const f of fs.readdirSync(src).filter(f=>f.endsWith('.resolve.dxil'))){
  const path=p.join(src,f),key=fs.readFileSync(path).subarray(4,20).toString('hex');
  if(seen.has(key))continue;seen.add(key);
  const ir=cp.execFileSync('dxc.exe',['-dumpbin',path],{encoding:'utf8',maxBuffer:24<<20});
  const code=early(ir);
  if(!code||code===ir){report.skipped++;continue;}
  const stub=p.join(out,key);
  fs.writeFileSync(stub+'.ll',code);
  try{cp.execFileSync(asm,[stub],{stdio:'pipe'});report.ok++;}
  catch(e){if(++report.failed<=2)console.log(String(e).slice(0,320));}
 }
 console.log(report);
}
