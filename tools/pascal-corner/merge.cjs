const fs=require('fs'),p=require('path'),cp=require('child_process');
const [donor,our,out,dxc]=process.argv.slice(2);
if (!donor || !our || !out || !dxc || process.platform !== "win32")
 throw Error("Windows: node merge.cjs donor base new-output dxc.exe");
for (const dir of [donor,our]) {
 const rel=p.relative(p.resolve(dir),p.resolve(out));
 if (!rel || (!rel.startsWith(".."+p.sep) && !p.isAbsolute(rel))) throw Error("Choose a separate output directory");
}
if (fs.existsSync(out)) throw Error("Output must be a new directory");
fs.cpSync(our,out,{recursive:true,errorOnExist:true,force:false});
const all=(d)=>fs.readdirSync(d,{recursive:true}).filter(x=>x.endsWith('.dxil'));
const abi=f=>{
 let s=cp.execFileSync(dxc,['-dumpbin',f],{encoding:'utf8',maxBuffer:32<<20,windowsHide:true}).replaceAll('\r','');
 let r=s.match(/; Resource Bindings:\n;\n; Name.*\n; -.*\n((?:; .*\n)*)/);
 if(!r)throw Error(f);
 return {regs:r[1].trim().split('\n').map(l=>l.trim().replace(/\s+/g,' ')).sort(),threads:s.match(/NumThreads=\([^)]+\)/)?.[0],rt:/dx\.op\.rayQuery|dx\.op\.allocateRayQuery/.test(s),ops:(s.match(/^  %/gm)||[]).length};
};
const meta=f=>fs.existsSync(f)?fs.readFileSync(f,'utf8').replace(/#.*/g,'').replace(/\s+/g,''):'';
const result=[];
for(const name of all(donor)){
 const rel=name.replace(/^no-ray\\heap-2097152\\/,'heap-2097152\\no-rt\\').replace(/^no-ray\\/,'no-rt\\');
 const a=p.join(donor,name),b=p.join(our,rel),dst=p.join(out,rel);
 const x=abi(a),y=fs.existsSync(b)?abi(b):null;
 let reason='new';
 if(y){
 reason=JSON.stringify(x.regs)!=JSON.stringify(y.regs)||x.threads!==y.threads||x.rt!==y.rt?'binding':x.ops>y.ops?'keep-ours':'compatible';
 for(const ext of ['views','interface']) if(meta(p.join(donor,p.basename(a).replace(/dxil$/,ext)))!==meta(p.join(our,p.basename(b).replace(/dxil$/,ext))))reason='metadata';
 }
 if(rel.includes('no-rt')&&x.rt)throw Error('ray ops '+name);
 if(['new','compatible'].includes(reason)){
 fs.mkdirSync(p.dirname(dst),{recursive:true});fs.copyFileSync(a,dst);
 }
 result.push({rel,reason,ops:x.ops,old:y?.ops,rt:x.rt});
}
fs.writeFileSync(p.join(out,'shader-merge.json'),JSON.stringify(result,null,2));
console.log(result.reduce((r,x)=>(r[x.reason]=(r[x.reason]||0)+1,r),{}));console.log(result.filter(x=>x.reason==='new'));
