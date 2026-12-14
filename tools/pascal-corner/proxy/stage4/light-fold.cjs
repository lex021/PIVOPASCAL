'use strict';
// Same-block pure expressions only. Never merge texture, UAV, wave or derivative calls.
const fs=require('fs'),p=require('path'),cp=require('child_process');
function fold(ir){
 if((ir.match(/^define /gm)||[]).length!==1||!ir.includes('define void @main() {')||ir.includes('%fold'))return;
 const alias=new Map(),seen=new Map();
 let pos=0;
 const code=ir.replaceAll('\r','').replace(/^; <label>:(\d+).*$/gm,'fold$1:').replace(/%(\d+)\b/g,'%fold$1').replace('define void @main() {','define void @main() {\nfold0:').split('\n').map(line=>{
  if(/^\S+:/.test(line))seen.clear();
  line=line.replace(/%fold\d+\b/g,v=>alias.get(v)||v);
  ++pos;
  const m=line.match(/^  (%fold\d+) = ((?:add|mul|and|or|xor|shl|lshr|ashr|sub|fadd|fsub|fmul|bitcast|extractvalue|icmp|fcmp|zext|trunc|select|uitofp|sitofp|call %dx\.types\.CBufRet\.\w+ @dx\.op\.cbufferLoadLegacy\.\w+).*?)\s*(?:;.*)?$/);
  if(!m||/undef|poison|!/.test(m[2]))return line;
  const prev=seen.get(m[2]);
  if(prev&&pos-prev.pos<49){alias.set(m[1],prev.id);return '';}
  seen.set(m[2],{id:m[1],pos});return line;
 }).join('\n');
 return {code,count:alias.size};
}
module.exports={fold};
if(require.main===module){
 const [src,out,names,asm,tmp]=process.argv.slice(2);
 fs.mkdirSync(tmp,{recursive:true});
 let scanned=0,changed=0,saved=0;
 for(const row of new Set(fs.readFileSync(names,'utf8').split(/\r?\n/))){
  if(!/^[a-f0-9]{16} CS_.*(Gather|Light|Shadow)/i.test(row)||/cull/i.test(row))continue;
  const file=row.slice(0,16)+'.compute.dxil',srcFile=p.join(src,file);
  if(!fs.existsSync(srcFile))continue;
  scanned++;
  const result=fold(cp.execFileSync('dxc.exe',['-dumpbin',srcFile],{encoding:'utf8',maxBuffer:24<<20}));
  if(!result?.count)continue;
  const stub=p.join(tmp,file);
  fs.writeFileSync(stub+'.ll',result.code);
  try{cp.execFileSync(asm,[stub],{stdio:'pipe'});}catch(e){console.log(String(e).slice(0,220));continue;}
  fs.copyFileSync(stub+'.dxil',p.join(out,file));saved+=result.count;changed++;
 }
 console.log({scanned,changed,saved});
}
