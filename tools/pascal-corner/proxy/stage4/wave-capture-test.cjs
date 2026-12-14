'use strict';
const fs=require('fs'),p=require('path'),assert=require('node:assert/strict');
const [world,extra,dir]=process.argv.slice(2);
let count=0;
for(const d of [extra,p.join(world,'material'),p.join(world,'../material-wide')]){
 for(const f of fs.readdirSync(d).filter(x=>x.endsWith('.capture.dxil')||x.includes('.wide.')&&x.endsWith('.dxil'))){
  const key=fs.readFileSync(p.join(d,f)).subarray(4,20).toString('hex');
  const stub=p.join(dir,key),code=fs.readFileSync(stub+'.ll','utf8');
  assert.equal(fs.readFileSync(stub+'.dxil').toString('ascii',0,4),'DXBC');
  assert(code.includes('i32 %waveN)')&&code.includes('%waveFirst, %wavePrefix'));
  assert(code.includes('%fits = icmp ult i32 %index, '+(f.includes('.wide.')?16384:8192)));
  const addresses=new Map(),values=[];
  for(const l of code.split('\n')){
   const a=l.match(/^  (%inptr\d+) = add i32 %ptr, (\d+)/);
   if(a)addresses.set(a[1],+a[2]);
   const m=l.match(/rawBufferStore\.i32.*i32 (%inptr\d+), i32 undef, (.*), i8 (\d+), i32 4\)/);
   if(m)m[2].split(', ').forEach((v,i)=>{
    if(+m[3]&(1<<i)){
     const j=values.length;
     assert.equal(+v.match(/%(?:input|as)(\d+)/)[1],j);
     assert.equal(addresses.get(m[1])+4*i,j<32?j*4:4194304+(j-32)*4);
     values.push(v);
    }
   });
  }
  assert.equal(values.length,addresses.size);count++;
 }
}
for(let active=0;active<256;active++)for(const limit of [8192,16384]){
 for(let base=limit-9;base<=limit+1;base++){
  const out=[];
  for(let i=0;i<8;i++)if(active&(1<<i))out.push(base+out.length);
  assert.equal(out.filter(i=>i<limit).length,Math.max(0,Math.min(limit-base,out.length)));
 }
}
for(let y=0;y<90;y++)for(let x=0;x<160;x++){
 const cell=(y>>1)*80+(x>>1),lane=(x&1)+2*(y&1);
 assert.equal(2*(cell%80)+(lane&1),x);assert.equal(2*Math.floor(cell/80)+(lane>>1),y);
 const leader=((y%8)&~1)*16+((x%16)&~1);
 assert.equal(leader+[0,1,16,17][lane],y%8*16+x%16);
}
console.log({count,depthPoints:14400});
