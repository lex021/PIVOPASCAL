// Extract the original primitive predicate from cached Corner VS programs.
// No assembler argument = inspect IR only. No writes to the live cache.
'use strict';
const fs=require('fs'),path=require('path'),cp=require('child_process');
const [cache,tool,out]=process.argv.slice(2);
const onlyWorld=tool==='--world';
const assembler=onlyWorld?null:tool;
const read=f=>fs.readFileSync(f,'utf8').replaceAll('\r','');
const declarations=read(path.join(__dirname,'filter.ll')).split('\n; ENTRY\n');
const [header,entry,mapping,finish]=declarations;
function ensure(x,msg){if(!x)throw Error(msg);}
function clean(t){
 const main=t.indexOf('define void @main() {');
 const body=t.slice(main,t.indexOf('\n}',main)).replace(/;.*$/gm,'');
 const defs=new Set([...body.matchAll(/^ *(%[\w.]+) =|^([\w.]+):/gm)].map(m=>m[1]||'%'+m[2]));
 for(const x of body.match(/%[\w.]+/g)||[]){
  if(!defs.has(x)&&!/^%(dx\.types|struct|class)\./.test(x))throw Error('external dependency '+x.split('.')[0]);
 }
 if(!body.includes('@code') && (t.match(/@code\b/g)||[]).length===1)t=t.replace(/^@code = internal .*$/m,'');
 return t.replace(/^declare .+?(@dx\.op\.[^(]+)\(.*$/gm,(l,n)=>body.includes(n+'(')?l:'');
}
function generate(t){
 const start=t.indexOf('define void @main() {'),end=t.indexOf('\n}',start);
 const a=t.indexOf('  %emu.pi0 ='),b=t.indexOf('  br i1 %emu.live,'),c=t.indexOf('  %emu.dxb =');
 ensure(start>=0&&start<a&&a<b&&b<c&&c<end&&t.includes('!0 = !{!1, null,')&&
        t.includes('!"vs", i32 6, i32 6')&&t.includes('%emu.dx0 = mul i32 %emu.gx, 128\n'),'shape');
 const head=t.slice(0,start),tail=t.slice(end+2),predicate=t.slice(a,b)
  // Route the out-of-range lane to the original count test, so it
  // contributes zero but still participates in the wave and group barrier.
  .replace('br i1 %emu.within, label %emu.inrange, label %emu.cull',
           'br i1 %emu.within, label %emu.inrange, label %emu.mid');
 ensure(!/@dx\.op\.(wave|quad|atomic|rawBufferStore|bufferStore|textureStore|barrier)|addrspace\(3\)/i.test(t),'subgroup or writes');
 ensure(!/label %emu.cull|@dx\.op\.(loadInput|storeOutput)/.test(predicate),'alternate exit');
 const props=tail.match(/!\{void \(\)\* @main, !"main", !\d+, !0, !(\d+)\}/);
 ensure(props,'entry');
 const flags=tail.split('!'+props[1]+' = !{i32 0, i64 ')[1]?.match(/^(\d+)}/);
 ensure(flags,'properties');
 // Only hoist straight-line, vertex-independent calculations shared by both halves.
 if(predicate.includes('%emu.within ='))ensure(predicate.includes('%emu.in = icmp ult i32 %emu.p, %emu.np')&&
     /emu\.mid:[^\n]*\n  %emu\.i0 = load/.test(predicate),'range guard');
 const vertex=t.slice(c,end);
 const needed=new Set(vertex.match(/%a\.\d+/g)||[]),shared=[];
 for(const line of predicate.slice(predicate.indexOf('a.0:')).split(/\n  (?:br |switch )/)[0].split('\n').reverse()){
  const m=line.match(/^  (%a\.\d+) = /);
  if(!m||!needed.has(m[1]))continue;
  shared.unshift(line);
  for(const name of line.match(/%a\.\d+/g)||[])needed.add(name);
 }
 const preVS=clean(head+[
  'define void @main() {',
  '  %packed = call i32 @dx.op.loadInput.i32(i32 4, i32 0, i32 0, i8 0, i32 undef)',
  '  %emu.gx = lshr i32 %packed, 16',
  '  %emu.dx0 = mul i32 %emu.gx, 128',
  '  %emu.t = and i32 %packed, 65535',
  '  br label %emu.sel','emu.sel:',...shared,vertex,'}'+tail
 ].join('\n'));
 const meta=tail.replace(/^!dx.viewIdState.*$/m,'').replace('!"vs",','!"cs",')
   .replace('!0 = !{!1, null,','!0 = !{!1, !92100,')
   .replace(props[0],'!{void ()* @main, !"main", null, !0, !92102}')+
   '\n!92100 = !{!92101}\n!92101 = !{i32 0, %struct.RWByteAddressBuffer* undef, !"", i32 999, i32 0, i32 1, i32 11, i1 false, i1 false, i1 false, null}\n!92102 = !{i32 0, i64 '+(BigInt(flags[1])|524288n)+', i32 4, !92103}\n!92103 = !{i32 128, i32 1, i32 1}\n';
 const top=head+header.split('\n').filter(l=>!t.includes(l.split('(')[0]+'(')&&
   !(l.startsWith('%')&&head.includes(l.split(' =')[0]+' ='))).join('\n')+'\n'+entry+'\n';
 const make=g=>clean(top+g+'\n'+predicate+finish+meta);
 return {preVS,preCS:make('  %emu.gx = add i32 %globalG, 0'),mapCS:make(mapping)};
}
const world=new Set([...read(path.join(__dirname,'../world.h')).matchAll(/\{"([\da-f_]+)"/g)].map(m=>m[1]));
const unique=new Map(),stats={},ready=[];
function count(k,n){stats[k]=(stats[k]||0)+n;}
const exec=require('node:util').promisify(cp.execFile);
async function main(){
const files=onlyWorld?[...world].map(k=>k+'.cv11.dxil'):fs.readdirSync(cache);
for(const file of files){
 if(!/^[a-f0-9]{32}_([a-f0-9]{32}|none)\.cv11\.dxil$/.test(file))continue;
 const key=file.split('.')[0],name=path.join(cache,file);
 if(onlyWorld){
  if(!fs.existsSync(name)){count('missing',1);continue;}
  const meta=read(path.join(cache,key+'.meta11'));
  if(!/^384\s+128\s+128\b/.test(meta)){count('runtime shape',1);continue;}
 }
 const fd=fs.openSync(name,'r'),buf=Buffer.alloc(20);
 try{if(fs.readSync(fd,buf,0,20,0)!==20||buf.toString('ascii',0,4)!=='DXBC'){count('incomplete',1);continue;}}finally{fs.closeSync(fd);}
 const id=buf.toString('hex',4,20);
 if(!unique.has(id))unique.set(id,{name,n:0,w:0});
 const group=unique.get(id);group.n++;if(world.has(key))group.w++;
}
console.log('Unique Corner VS',unique.size);
const version=require('crypto').createHash('sha256').update(read(__filename)).update(declarations.join('')).digest('hex');
let prior=new Set(),work;
if(assembler){
 fs.mkdirSync(out,{recursive:true});
 work=fs.mkdtempSync(path.join(out,'stage-'));
 const stamp=path.join(out,'generator.sha256'),manifest=path.join(out,'ready.txt');
 if(fs.existsSync(stamp)&&read(stamp)===version&&fs.existsSync(manifest))prior=new Set(read(manifest).trim().split('\n'));
}
const jobs=[...unique].sort((a,b)=>b[1].w-a[1].w).values();
async function worker(slot){
for(const [id,{name,n,w}] of jobs){
 if(prior.has(id)&&['preVS','preCS','mapCS'].every(s=>fs.existsSync(path.join(out,id+'.'+s+'.dxil')))){
  ready.push(id);count('reused',n);count('world',w);continue;
 }
 const text=(await exec(process.env.DXC||'dxc.exe',['-dumpbin',name],{encoding:'utf8',maxBuffer:32<<20,windowsHide:true})).stdout.replaceAll('\r','');
 let variants;
 try{variants=generate(text);}catch(e){count(e.message,n);console.warn(path.basename(name),e.message);continue;}
 if(assembler){
  const files=Object.keys(variants).map(k=>path.resolve(work,slot+'.'+k));
  for(const [i,ll] of Object.values(variants).entries())fs.writeFileSync(files[i]+'.ll',ll);
  let a;
  for(let retry=0;retry<4;++retry){
   try{await exec(path.resolve(assembler),files,{windowsHide:true});a={status:0};break;}
   catch(err){
    if(typeof err.code!=='number')throw err;
    a={status:err.code,stderr:err.stderr};
    // Splitting the VS can remove descriptor heap accesses from one half.
    // Reconcile only the validator's feature flags and validate again.
    const m=err.stderr.match(/Flags declared=([0-9]+), actual=([0-9]+)/);
    if(!m)break;
    const failed=files.find(f=>!fs.existsSync(f+'.dxil'));
    if(!failed)break;
    const ll=read(failed+'.ll'),updated=ll.replace('!{i32 0, i64 '+m[1],'!{i32 0, i64 '+m[2]);
    if(ll===updated)break;
    fs.writeFileSync(failed+'.ll',updated);
   }
  }
  if(a.status===0)for(const stub of files)
   fs.renameSync(stub+'.dxil',path.join(out,id+'.'+path.basename(stub).split('.')[1]+'.dxil'));
  for(const stub of files)for(const ext of ['.ll','.dxil'])if(fs.existsSync(stub+ext))fs.unlinkSync(stub+ext);
  if(a.status!==0){console.warn(id,a.stderr.slice(0,320));count('validation failed',n);continue;}
 }
 if(ready.length%250===0)console.log('Prepared',ready.length);
 ready.push(id);count('eligible',n);count('world',w);
}
}
await Promise.all(Array.from({length:6},(_,i)=>worker(i)));
console.log('Generated IR sets',ready.length,stats);
if(!ready.length)throw Error('No matching Corner shaders');
if(assembler){
 fs.rmdirSync(work);
 fs.writeFileSync(path.join(out,'ready.txt'),ready.join('\n')+'\n');
 fs.writeFileSync(path.join(out,'generator.sha256'),version);
}

}
main().catch(e=>{console.error(e);process.exitCode=1;});
