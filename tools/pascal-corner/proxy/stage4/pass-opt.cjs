'use strict';
const fs=require('fs'),p=require('path'),cp=require('child_process');
const {fold}=require('./light-fold.cjs'),{schedule,body,pressure}=require('./registers.cjs');
// Conservative unsigned upper bounds. Do not elide clamps based on scene assumptions.
function simplify(code){
 const max=new Map(),alias=new Map(),aligned=new Map();
 const lines=code.split('\n');
 for(let i=0;i<lines.length;i++){
  const m=lines[i].match(/^  (%v\d+) = (.*)/);if(!m)continue;
  const [,dst,rhs]=m;
  const a=rhs.match(/^and i32 (%v\d+), (-?\d+)$/);
  const b=rhs.match(/^call i32 @dx\.op\.binary\.i32\(i32 40, i32 (%v\d+), i32 (\d+)\)/);
  const c=rhs.match(/^(shl|lshr) (?:nuw |nsw |exact )*i32 (%v\d+), (\d+)$/);
  if(rhs.includes('!'))continue;
  if(c&&+c[3]<32){
   const bound=max.get(c[2])??4294967295,scale=2**+c[3];
   if(c[1]==='lshr')max.set(dst,Math.floor(bound/scale));
   else {aligned.set(dst,scale); if(bound*scale<=4294967295)max.set(dst,bound*scale);}
  }
  if(a||b){
   const [,src,value]=a||b,limit=Number(value)>>>0;
   const bound=max.get(src)??4294967295;
   max.set(dst,Math.min(bound,limit));
   const align=aligned.get(src)??1;
   if(b&&limit%align===0)aligned.set(dst,align);
   if((b&&bound<=limit)||(a&&limit===4294967296-align)){
    alias.set(dst,alias.get(src)||src);lines[i]='';
   }
  }
 }
 return {code:lines.join('\n').replace(/%v\d+\b/g,x=>alias.get(x)||x),count:alias.size};
}
function optimize(source){
 if(/%v\d+\b/.test(source))return;
 const result=fold(source);if(!result)return;
 const normalized=result.code.replace(/%fold(\d+)\b/g,'%v$1').replace(/^fold(\d+):/gm,'v$1:');
 const simple=simplify(normalized),ir=simple.code;
 const b=body(ir),defs=new Map(),live=new Set(),stack=[];
 const pure=/^(?:add|sub|mul|udiv|sdiv|urem|srem|and|or|xor|shl|lshr|ashr|fadd|fsub|fmul|fdiv|fneg|icmp|fcmp|select|bitcast|zext|sext|trunc|sitofp|uitofp|fptosi|fptoui|fpext|fptrunc|extractvalue|insertvalue|getelementptr) |^call [^@]+@dx\.op\.(?:unary|binary|tertiary|dot[234]|sample|sampleBias|sampleLevel|sampleGrad|textureLoad|bufferLoad|rawBufferLoad|cbufferLoadLegacy|loadInput|annotateHandle|createHandleFromHeap|createHandleFromBinding|getDimensions|checkAccessFullyMapped)(?:\.|\()/;
 for(const [i,l] of b.lines.entries()){
  const m=l.match(/^  (%v\d+) = (.*)/);
  if(m&&pure.test(m[2])&&!/!|volatile/.test(l))defs.set(m[1],[i,m[2]]);
  else stack.push(l);
 }
 while(stack.length){
  for(const id of stack.pop().split(';')[0].match(/%v\d+\b/g)||[]){
   if(!defs.has(id)||live.has(id))continue;
   live.add(id);stack.push(defs.get(id)[1]);
  }
 }
 for(const [id,[i]] of defs)if(!live.has(id))b.lines[i]='';
 let clean=ir.slice(0,b.start)+b.lines.filter(Boolean).join('\n')+ir.slice(b.end);
 const calls=new Set(clean.split('\n').filter(l=>l.includes('call ')).map(l=>l.match(/@dx\.op\.[\w.]+/)?.[0]));
 clean=clean.replace(/^declare .*?(@dx\.op\.[\w.]+)\(.*$/gm,(l,name)=>calls.has(name)?l:'');
 // If the last heap lookup disappeared, remove only the corresponding heap capability bits.
 if(!clean.includes('@dx.op.createHandleFromHeap')&&clean.includes('!"ps"'))
  clean=clean.replace(/(!\{i32 0, i64 )(3221225488|3221225496)(?=[,}])/g,(_,h,f)=>h+(BigInt(f)&~3221225472n));
 const before=pressure(body(clean).lines);
 let opt=schedule(clean,false),after=pressure(body(opt.ir).lines);
 // Group and lane coordinates are immutable for this entire invocation.
 const block=body(opt.ir);

 let moved=0;
 for(let i=block.lines.length-1;i>=0;i--){
  const m=block.lines[i].match(/^  (%v\d+) = call i32 @dx\.op\.(?:threadIdInGroup|groupId|flattenedThreadIdInGroup|threadId)\.i32\(/);
  if(!m)continue;
  const use=new RegExp(m[1]+'\\b');
  let j=i+1;
  while(j<block.lines.length&&!use.test(block.lines[j])&&!/^\S|^  (?:br|switch|ret|unreachable)\b/.test(block.lines[j]))j++;
  if(j-i>8&&j<block.lines.length){
   block.lines.splice(j-1,0,block.lines.splice(i,1)[0]);moved++;
  }
 }
 if(moved){
  const next=pressure(block.lines);
  if(next.peak<=after.peak&&next.span<after.span){
    opt.ir=opt.ir.slice(0,block.start)+block.lines.join('\n')+opt.ir.slice(block.end);
    opt.alu+=moved;after=next;
  }
 }
 return {code:opt.ir,removed:defs.size-live.size+result.count+simple.count,moved:opt.alu+opt.inputs,span:before.span-after.span};
}
module.exports={optimize,simplify};
if(require.main===module){
 const [src,out,names,asm,tmp,mode]=process.argv.slice(2);
 fs.mkdirSync(tmp,{recursive:true});fs.mkdirSync(out,{recursive:true});
 const files=new Map(),report=[];
 if(mode==='alpha'){
  for(const f of fs.readdirSync(src).filter(f=>f.endsWith('.ids.dxil'))){
   const key=fs.readFileSync(p.join(src,f)).subarray(4,20).toString('hex');
   files.set(key+'.dxil',f);
  }
 }else for(const row of fs.readFileSync(names,'utf8').split(/\r?\n/)){
  if(!/^[a-f0-9]{16} CS_.*(Gather|Light|Shadow)/i.test(row)||/cull/i.test(row))continue;
  const file=row.slice(0,16)+'.compute.dxil';
  if(fs.existsSync(p.join(src,file)))files.set(file,file);
 }
 console.log('unique',files.size);
 for(const [dest,file] of files){
  const source=cp.execFileSync('dxc.exe',['-dumpbin',p.join(src,file)],{encoding:'utf8',maxBuffer:24<<20});
  const result=optimize(source);
  if(!result||(!result.moved&&!result.removed)){report.push({file,status:'same'});continue;}
  const {code,...stats}=result,stub=p.join(tmp,dest);
  fs.writeFileSync(stub+'.ll',code);
  try{cp.execFileSync(asm,[stub],{stdio:'pipe'});}
  catch(e){report.push({file,status:'fallback',reason:String(e).slice(0,600)});continue;}
  fs.copyFileSync(stub+'.dxil',p.join(out,dest));report.push({file,status:'ok',...stats});
 }
 fs.writeFileSync(p.join(tmp,'results.json'),JSON.stringify(report,null,2));
 for(const status of ['ok','same','fallback'])console.log(status,report.filter(r=>r.status===status).length);
}
