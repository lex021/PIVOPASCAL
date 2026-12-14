// Lossless scratch layout for generated six-MRT compute/replay pairs.
// No changes to the application's render targets, formats or channel order.
'use strict';
const fs=require('fs'),path=require('path'),cp=require('child_process');
const {vectorize}=require('./vectorize.cjs');
const {schedule}=require('./registers.cjs');
function early(ps){
 if(/!"SV_(Depth|Coverage|StencilRef)/i.test(ps)||!ps.includes('%visMatch ='))throw Error('unsafe depth');
 const entry=ps.match(/!\{void \(\)\* @main, !"main", !\d+, !0, !(\d+)\}/);
 if(!entry)throw Error('missing entry');
 const flag=new RegExp('^(!'+entry[1]+' = !\\{i32 0, i64 )(\\d+)(?=[,}])','m');
 if(!flag.test(ps))throw Error('missing flags');
 return ps.replace(flag,(_,head,n)=>head+(BigInt(n)|8n));
}
function dense(cs,replay,optimize=true){
 const values=new Map(),outputs=new Map();
 const store=/^  %op(\d+) = add i32 %q23, (\d+)\n  %bits\1 = bitcast float ([^ \n]+) to i32\n  call void @dx\.op\.rawBufferStore\.i32\(i32 140, %dx\.types\.Handle %q11, i32 %op\1, i32 undef, i32 %bits\1, i32 undef, i32 undef, i32 undef, i8 1, i32 4\)$/gm;
 let packed=cs.replace(store,(line,id,offset,v)=>{
  if(outputs.has(id)||+offset>=96||+offset%4)throw Error('layout');
  const zero=v==='0.000000e+00',one=v==='1.000000e+00';
  const alias=values.get(v);
  outputs.set(id,{offset,alias,bits:zero?'0':one?'1065353216':null,pos:4*values.size});
  if(zero||one||alias!==undefined)return '';
  if(!/^%[\w.]+$|^0x[\dA-Fa-f]+$|^-?\d+\.\d+e[+-]\d+$/.test(v))throw Error('unsupported value');
  values.set(v,id);
  return line.replace('%q23, '+offset,'%q23, '+outputs.get(id).pos);
 });
 if(!outputs.size||outputs.size!==(cs.match(/^  %op\d+ =/gm)||[]).length)throw Error('unknown store');
 const seen=new Set();
 const load=/^  %op(\d+) = add i32 %pixel, (\d+)\n  %load\1 = call %dx\.types\.ResRet\.i32 @dx\.op\.rawBufferLoad\.i32\(i32 139, %dx\.types\.Handle %buf, i32 %op\1, i32 undef, i8 1, i32 4\)\n  %val\1 = extractvalue %dx\.types\.ResRet\.i32 %load\1, 0$/gm;
 const ps=replay.replace(load,(line,id,offset)=>{
  const o=outputs.get(id);
  if(!o||offset!==o.offset||seen.has(id))throw Error('mismatched replay');
  seen.add(id);
  if(o.bits!==null)return '  %val'+id+' = add i32 0, '+o.bits;
  if(o.alias!==undefined){
   if(!seen.has(o.alias))throw Error('forward reference');
   return '  %val'+id+' = add i32 0, %val'+o.alias;
  }
  return line.replace('%pixel, '+offset,'%pixel, '+o.pos);
 });
 if(seen.size!==outputs.size)throw Error('missing replay');
 // Move the existing whole-wave rejection before the scratch lookup.
 // Mixed waves keep all helper lanes for texture derivatives.
 const reject=/^  %visActive = call i1 @dx\.op\.waveAnyTrue\(i32 113, i1 %visMatch\).*\n  br i1 %visActive, label %visShade, label %visSkip$/m;
 if(!reject.test(ps)||!ps.includes('visSkip:')||!ps.includes('  %visMiss = xor i1 %visMatch, true\n'))throw Error('unexpected visibility branch');
 const fast=ps.replace(reject,'  br label %visShade').replace('  %visMiss = xor i1 %visMatch, true\n',
  '$&  %visActive = call i1 @dx.op.waveAnyTrue(i32 113, i1 %visMatch)\n  br i1 %visActive, label %denseLookup, label %visSkip\ndenseLookup:\n');
 const pair={cs:vectorize(packed).ir,replay:vectorize(early(fast)).ir,before:outputs.size,after:values.size};
 if(optimize){
  const c=schedule(pair.cs,true),p=schedule(pair.replay,false);
  pair.cs=c.ir;pair.replay=p.ir;
  pair.loads=c.loads;pair.inputs=p.inputs;pair.alu=c.alu+p.alu;
 }
 return pair;
}
module.exports={dense};
if(require.main===module){
 const [src,asm,out]=process.argv.slice(2);
 let total=0,before=0,after=0,skips=0,loads=0,inputs=0,alu=0;
 const read=f=>fs.readFileSync(f,'utf8').replaceAll('\r','');
 const hash=f=>fs.readFileSync(f).subarray(4,20).toString('hex');
 const manifest=path.join(src,"sources.json");
 const keys=fs.existsSync(manifest)?JSON.parse(read(manifest)):null;
 if(asm)fs.mkdirSync(out,{recursive:true});
 for(const key of read(path.join(src,'ready.txt')).trim().split(/\s+/)){
  if(!/^[a-f0-9]{32}_[a-f0-9]{32}$/.test(key))throw Error(key);
  const base=path.join(src,key);
  const cs=read(base+'.cs.ll'),ps=read(base+'.replay.ll');
  let pair;
  try{pair=dense(cs,ps);}catch(err){if(!skips++)console.log('kept original',key,err.message);continue;}
  loads+=pair.loads;inputs+=pair.inputs;alu+=pair.alu;
  total++;before+=pair.before;after+=pair.after;
  if(!asm)continue;
  // Match exactly the two Wave9 containers produced by vectorize.cjs.
  // Never publish one half of a new pair under the original filename.
  const ids=keys?keys[key]:{cs:hash(base+'.cs.vec.dxil'),replay:hash(base+'.replay.vec.dxil')};
  if(!ids||![ids.cs,ids.replay].every(h=>/^[a-f0-9]{32}$/.test(h)))throw Error('invalid pair '+key);
  const dest=path.join(out,key+'.'+ids.cs+'.'+ids.replay);
  for(const kind of ['cs','replay']){
   const stub=dest+'.'+kind;
   fs.writeFileSync(stub+'.ll',pair[kind]);
   cp.execFileSync(asm,[stub],{stdio:'inherit'});
  }
 }
 console.log({total,before,after,skips,loads,inputs,alu,inspectOnly:!asm});
}
