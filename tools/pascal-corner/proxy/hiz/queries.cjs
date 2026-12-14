// Specialize the title's own reverse-Z queries. Keep its transforms, LOD,
// visibility outputs and material bindings. Never assume a shared camera.
'use strict';
const fs=require('node:fs'),path=require('node:path'),cp=require('node:child_process');
const read=f=>fs.readFileSync(f,'utf8').replaceAll('\r','');
function optimize(t){
 const main=t.indexOf('define void @main() {');
 if(main<0)return null;
 const lines=t.slice(main).replace('define void @main() {','define void @main() {\nhz0:').replace(/^; <label>:(\d+).*$/gm,'hz$1:')
  .replace(/%(\d+)\b/g,'%hz$1').split('\n');
 const load=/^  (%hz\d+) = call %dx\.types\.ResRet\.f32 @dx\.op\.textureLoad\.f32\(i32 66, %dx\.types\.Handle (%hz\d+), i32 (%hz\d+|\d+), i32 (%hz\d+), i32 (%hz\d+), i32 undef, i32 undef, i32 undef, i32 undef\)/;
 // Normalize the coordinate conversion between the two sample rows.
 for(let i=1;i+9<lines.length;i++){
  if(!load.test(lines[i])||!load.test(lines[i+2])||!load.test(lines[i+5])||!load.test(lines[i+7]))continue;
  const conv=lines[i+4].match(/^  %hz[0-9]+ = fptoui float (%hz[0-9]+) to i32$/);
  if(conv&&!lines.slice(i,i+4).some(l=>l.startsWith('  '+conv[1]+' = ')))
   lines.splice(i,0,...lines.splice(i+4,1));
 }
 // Host-float variants retain the bit pattern for signed-zero handling.
 // Sink only bitcasts past their own four reads, before the first consumer.
 for(let i=1;i+12<lines.length;i++){
  if(!load.test(lines[i]))continue;
  const reads=[],casts=[];
  let j=i;
  for(let k=0;k<4;k++){
   const m=load.exec(lines[j]);if(!m)break;
   const val=lines[j+1].trim().split(' = ');
   if(val[1]!=='extractvalue %dx.types.ResRet.f32 '+m[1]+', 0')break;
   reads.push(lines[j++],lines[j++]);
   if(lines[j].includes(' = bitcast float '+val[0]+' to i32'))casts.push(lines[j++]);
  }
  if(reads.length===8 && casts.length &&
     !casts.some(c=>reads.some(r=>r.includes(c.trim().split(' ')[0])))){
   lines.splice(i,j-i,...reads,...casts);i=j-1;
  }
 }
 let probes=0,masked=0,collapsed=0;
 for(let i=lines.length-21;i>=1;--i){
  if(!load.test(lines[i]))continue;
  const q=[0,2,4,6].map(k=>load.exec(lines[i+k]));
  if(q.some(m=>!m||m[2]!==q[0][2]||m[3]!==q[0][3]))continue;
  const get=q.map((m,k)=>lines[i+2*k+1].trim().split(' = '));
  if(get.some((a,k)=>a[1]!== 'extractvalue %dx.types.ResRet.f32 '+q[k][1]+', 0'))continue;
  const vals=get.map(a=>a[0]);
  const look=lines.slice(i+8,i+22);
  const uses=new Map(vals.map(v=>[v,1]));
  const keys=new Set(vals);
  let z;
  for(const l of look.slice(0,4)){
   const f=l.match(/^  (%hz\d+) = call float @dx.op.binary.f32\(i32 36, float (%hz\d+), float (%hz\d+)\)/);
   if(f&&keys.delete(f[2])&&keys.delete(f[3])){keys.add(f[1]);uses.set(f[1],1);continue;}
   const cmp=l.match(/^  %hz\d+ = fcmp oge float (%hz\d+), (%hz\d+)$/);
   if(cmp&&keys.size===1&&keys.has(cmp[2]))z=cmp[1];
   break;
  }
  const selects=vals.slice(0,3).map(v=>look.map(l=>l.match(/^  %hz\d+ = select i1 (%hz\d+), float (%hz\d+), float 1\.000000e\+00$/)).find(m=>m&&m[2]===v));
  const xs=[...new Set(q.map(m=>m[4]))],ys=[...new Set(q.map(m=>m[5]))];
  const duplicate=xs.length===2&&ys.length===2;
  const canMask=selects.every(Boolean)&&look.slice(0,2).every(l=>/^  %hz[0-9]+ = (icmp |and i1 )/.test(l)) &&
    look.slice(0,2).some(l=>l.startsWith('  '+selects[0][1]+' = ')||l.startsWith('  '+selects[1][1]+' = '));
  if(!z && !canMask && !duplicate)continue;
  const body=lines.join('\n');
  // The skipped values may only feed the matched test or masked selects.
  if((z||canMask)&&[...uses.keys()].some(v=>(body.match(new RegExp(v+'\\b','g'))||[]).length!==2))continue;
  if(q.some(m=>(body.match(new RegExp(m[1]+'\\b','g'))||[]).length!==2))continue;
  let j=i;
  while(j>0&&!/^hz\d+:/.test(lines[j]))--j;
  if(!j)continue;
  const pred=lines[j].split(':')[0],id='query'+i;
  const replacement=lines.slice(i+6,i+8);
  if(z){
   replacement.push('  %'+id+'skip = fcmp oge float '+z+', '+vals[3]);++probes;
  }else if(!canMask){
   // The exact same mip and texel can be read once even if subsequent
   // code consumes the raw minimum, not only a yes/no visibility test.
   replacement.push('  %'+id+'x = icmp eq i32 '+xs.join(', '),
    '  %'+id+'y = icmp eq i32 '+ys.join(', '),
    '  %'+id+'skip = and i1 %'+id+'x, %'+id+'y');++collapsed;
  }else{
   // Only lift pure boolean operations needed to test sample validity.
   const bools=look.slice(0,2);
   if(!bools.every(l=>/^  %hz\d+ = (icmp |and i1 )/.test(l)))continue;
   if(bools.some(l=>vals.some(v=>l.includes(v))))continue;
   if(!bools.some(l=>l.startsWith('  '+selects[0][1]+' = ')||l.startsWith('  '+selects[1][1]+' = ')))continue;
   replacement.push(...bools);
   lines[i+8]=lines[i+9]='';
   replacement.push('  %'+id+'a = or i1 '+selects[0][1]+', '+selects[1][1],
    '  %'+id+'b = or i1 %'+id+'a, '+selects[2][1],
    '  %'+id+'skip = xor i1 %'+id+'b, true');++masked;
  }
  replacement.push('  br i1 %'+id+'skip, label %'+id+'end, label %'+id+'reads',id+'reads:');
  for(let k=0;k<3;++k)replacement.push(lines[i+2*k],lines[i+2*k+1].replace(vals[k]+' =',vals[k]+'read ='));
  replacement.push('  br label %'+id+'end',id+'end:');
  for(const v of vals.slice(0,3))replacement.push('  '+v+' = phi float [ '+vals[3]+', %'+pred+' ], [ '+v+'read, %'+id+'reads ]');
  for(let k=i+8;k<lines.length;k++)
   if(lines[k].includes(' = phi '))lines[k]=lines[k].replaceAll(', %'+pred+' ]',', %'+id+'end ]');
  lines.splice(i,8,...replacement);
 }
 if(!probes&&!masked&&!collapsed)return null;
 return {ir:t.slice(0,main)+lines.join('\n'),probes,masked,collapsed};
}
if(require.main===module){
 const [roles,dump,asm,pack]=process.argv.slice(2);
 const files=fs.readdirSync(dump),report=[];
 const work=fs.mkdtempSync(path.resolve(pack)+'-queries-');
 for(const line of read(roles).trim().split('\n')){
  const [key,name]=line.split(' ');
  if(!/^[a-f0-9]{16}$/.test(key)||!/^CS_(?:.*BatchCull|HorizonVehicleLightOcclusionCulling|DistanceWindowEmissivesCulling|CullWaterPatches)/.test(name))continue;
  const target=path.join(pack,key+'.compute.dxil');
  if(fs.existsSync(target))continue;
  const matches=files.filter(f=>f.includes('__'+key+'__')&&f.endsWith('_Cs.dxil'));
  if(matches.length!==1)continue;
  const t=cp.execFileSync(process.env.DXC||'dxc.exe',['-dumpbin',path.join(dump,matches[0])],{encoding:'utf8',maxBuffer:32<<20,windowsHide:true}).replaceAll('\r','');
  if(/^; WaveSize=(?!32(?:\s|$))/m.test(t))throw Error('Unsupported wave size for Pascal: '+key);
  const result=optimize(t);if(!result)continue;
  const base=path.join(work,key);
  fs.writeFileSync(base+'.ll',result.ir);
  cp.execFileSync(asm,[base],{windowsHide:true,stdio:'inherit'});
  report.push({key,name,probes:result.probes,masked:result.masked,collapsed:result.collapsed});
 }
 if(!report.length)throw Error('No matching native reverse-Z tests');
 for(const {key} of report)fs.copyFileSync(path.join(work,key+'.dxil'),path.join(pack,key+'.compute.dxil'));
 fs.writeFileSync(pack+'.queries.json',JSON.stringify(report,null,2));
 console.log('Validated',report.length,'programs',report.reduce((a,x)=>a+x.probes+x.masked+x.collapsed,0),'queries');
}
module.exports={optimize};
