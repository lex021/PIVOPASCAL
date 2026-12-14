// Scheduling of generated Pascal material IR. Never change floating point
// expressions, derivative groups, sample order or the game's resource bindings.
'use strict';
const alu=/^  (%v\d+) = (?:add|sub|mul|and|or|xor|shl|lshr|ashr|fadd|fsub|fmul|fneg|icmp|fcmp|select|bitcast|zext|sext|trunc|sitofp|uitofp|fptosi|fptoui|fpext|fptrunc) /;
const barrier=/^\S|^  (?:br |switch |ret |unreachable|store |fence |call void )|@dx\.op\.(?:atomic|barrier|discard|bufferStore|textureStore|rawBufferStore)| = phi |^; <label>/;
const operands=s=>s.split(';',1)[0].match(/%[\w.]+/g)||[];
function body(ir){
 const start=ir.indexOf('define void @main() {\n');
 const end=ir.indexOf('\n}',start);
 if(start<0||end<=start)return null;
 return {lines:ir.slice(start,end).split('\n'),start,end};
}
// The q23 scratch record belongs to just one invocation. Its old contents
// cease to be inputs when the first output is stored. Sink a whole vector,
// never separate its extracts or move a load into a loop or conditional.
function scheduleInputs(lines){
 const begin=lines.findIndex(x=>x==='  %ip0 = add i32 %q23, 0');
 if(begin<1||!lines[begin-1].startsWith('  %q23 = '))return 0;
 let branch=begin;
 while(branch<lines.length&&lines[branch]!=='  br label %visShade')branch++;
 if(!/^visShade:/.test(lines[branch+3])||lines[branch+1]!=='done:'||lines[branch+2]!=='  ret void')return 0;
 const start=branch+4;
 let stop=start;
 while(stop<lines.length&&!barrier.test(lines[stop])&&!/ = load |@dx\.op\.(?:wave|quad)|%q11\b/.test(lines[stop]))stop++;
 if(stop-start<48||/ = phi /.test(lines[start]))return 0;
 const first=new Map();
 for(let i=start;i<stop;i++){
  for(const name of lines[i].match(/%val\d+\b/g)||[])if(!first.has(name))first.set(name,i);
 }
 const groups=[];
 let group;
 for(let i=begin;i<branch;){
  const ptr=lines[i].match(/^  %ip(\d+) = add i32 %q23, (\d+)$/);
  if(!ptr)return 0;
  const [addr,load,extract]=lines.slice(i,i+3);
  const x=extract?.match(/^  %val(\d+) = extractvalue %dx\.types\.ResRet\.i32 %load(\d+), ([0-3])$/);
  if(!x||x[1]!==ptr[1])return 0;
  if(load){
   const m=load.match(/^  %load(\d+) = call %dx\.types\.ResRet\.i32 @dx\.op\.rawBufferLoad\.i32\(i32 139, %dx\.types\.Handle %q11, i32 %ip(\d+), i32 undef, i8 (1|3|7|15), i32 4\)$/);
   if(!m||m[1]!==ptr[1]||m[2]!==m[1])return 0;
   group={id:m[1],mask:+m[3],base:+ptr[2],at:stop,items:[],n:0};
   groups.push(group);
  }
  if(!group||group.id!==x[2]||+x[3]!==group.n||+ptr[2]!==group.base+4*group.n)return 0;
  group.items.push(i,i+1,i+2);
  group.n++;
  group.at=Math.min(group.at,first.get('%val'+x[1])??stop);
  i+=3;
 }
 if(groups.some(g=>g.mask!==(1<<g.n)-1))return 0;
 // An unexpected use outside the generated input layout invalidates the move.
 for(let i=start;i<lines.length;i++)if(/%(?:ip|load)\d+\b/.test(lines[i]))return 0;
 const targets=new Map();
 let moved=0;
 for(const g of groups){
  if(g.at-start<48)continue;
  const target=g.at-24;
  if(!targets.has(target))targets.set(target,[]);
  for(const j of g.items){targets.get(target).push(lines[j]);lines[j]='';}
  moved++;
 }
 for(const [i,items] of [...targets].sort((a,b)=>b[0]-a[0]))lines.splice(i,0,...items.filter(Boolean));
 return moved;
}
// Reverse, block-local list scheduling. Delay scalar work only if every
// operand is already live at the destination. Leave four instructions
// before its first consumer. Never move a call, label or numbered LLVM ID.
function scheduleAlu(lines){
 const first=new Map(),last=new Map(),pending=new Map();
 let end=lines.length,moved=0,inputs=0;
 for(let i=lines.length-1;i>=0;i--){
  const line=lines[i];
  if(!line)continue;
  if(barrier.test(line)){end=i;first.clear();last.clear();continue;}
  const def=line.match(/^  (%[\w.]+) = /);
  const args=operands(def?line.slice(def[0].length):line);
  let at=i;
  const attr=def&&/^  %v\d+ = call (?:float|i32) @dx\.op\.loadInput\.(?:f32|i32)\(i32 4, i32 \d+, i32 \d+, i8 \d+, i32 undef\)/.test(line);
  if(def&&(attr||alu.test(line))&&!line.includes('!')&&!line.includes('<')&&!line.includes('[')){
   const use=first.get(def[1])??i;
   if(use<end && use-i>=16 && args.every(x=>(last.get(x)??i)>=use-4)){
    if(attr)inputs++;
    at=use-4;
    if(!pending.has(at))pending.set(at,[]);
    pending.get(at).push(line);lines[i]='';moved++;
   }
  }
  for(const arg of args){
   first.set(arg,Math.min(first.get(arg)??at,at));
   last.set(arg,Math.max(last.get(arg)??at,at));
  }
 }
 if(!moved)return {moved,inputs};
 const result=[];
 for(let i=0;i<lines.length;i++){
  const batch=pending.get(i);
  if(batch)result.push(...batch.reverse());
  if(lines[i])result.push(lines[i]);
 }
 lines.length=0;
 for(const line of result)lines.push(line);
 return {moved,inputs};
}
// Compare identical scalar definitions in linear instruction order.
// This is an IR proxy. The driver owns allocation and spilling.
function pressure(lines){
 const defs=new Map(),ends=new Int32Array(lines.length),delta=new Int32Array(lines.length+1);
 let i=0;
 for(const line of lines){
  if(!line)continue;
  const def=line.match(/^  (%[\w.]+) = /);
  if(def&&!/ = call %| = (?:getelementptr|alloca)/.test(line))defs.set(def[1],i);
  for(const name of operands(def?line.slice(def[0].length):line)){
   const index=defs.get(name);
   if(index!==undefined)ends[index]=i;
  }
  i++;
 }
 let span=0,peak=0,live=0;
 for(const j of defs.values()){
  if(ends[j]<=j)continue;
  delta[j]++;delta[ends[j]]--;span+=ends[j]-j;
 }
 for(const d of delta){live+=d;peak=Math.max(peak,live);}
 return {span,peak};
}
function schedule(ir,compute){
 const b=body(ir);
 const original={ir,loads:0,alu:0,inputs:0};
 if(!b)return original;
 const before=pressure(b.lines);
 const loads=compute?scheduleInputs(b.lines):0;
 const partial=loads?b.lines.slice():null;
 const {moved,inputs}=scheduleAlu(b.lines);
 function accept(lines,alu,attrs){
  const after=pressure(lines);
  if(after.peak>before.peak||after.span>before.span||
     (after.peak===before.peak&&after.span===before.span))return null;
  return {ir:ir.slice(0,b.start)+lines.filter(Boolean).join('\n')+ir.slice(b.end),loads,alu,inputs:attrs};
 }
 return ((moved||loads)&&accept(b.lines,moved-inputs,inputs))||
        (partial&&accept(partial,0,0))||original;
}
module.exports={schedule,body,pressure};
