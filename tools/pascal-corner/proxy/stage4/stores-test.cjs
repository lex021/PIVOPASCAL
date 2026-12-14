const fs=require('fs'),p=require('path'),assert=require('assert/strict');
const [src,dest]=process.argv.slice(2);
function values(ir){
 const addr=new Map(),seq=[];
 for(const l of ir.split(/\r?\n/)){
 const a=l.match(/^  (%op\d+) = add i32 %q23, (\d+)/);
 if(a)addr.set(a[1],+a[2]);
 const st=l.match(/rawBufferStore\.i32.*i32 (%op\d+), i32 undef, (.*), i8 (\d+), i32 4\)/);
 if(st)st[2].split(', ').forEach((v,i)=>{if((+st[3])&(1<<i))seq.push([addr.get(st[1])+4*i,v])});
 }
 return seq;
}
const keys=fs.readFileSync(p.join(src,'ready.txt'),'utf8').trim().split(/\s+/);
for(const k of keys){
 const f=k+'.cs.ll';
 const a=p.join(src,f),b=p.join(dest,f);
 if(fs.existsSync(b))assert.deepEqual(values(fs.readFileSync(a,'utf8')),values(fs.readFileSync(b,'utf8')));
 else assert(fs.readFileSync(p.join(src,k+'.cs.dxil')).equals(fs.readFileSync(p.join(dest,k+'.cs.dxil'))));
}
console.log(keys.length,'materials verified')
