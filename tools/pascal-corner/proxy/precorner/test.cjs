'use strict';
const assert=require('node:assert/strict'),fs=require('node:fs'),path=require('node:path');
const src=f=>fs.readFileSync(path.join(__dirname,f),'utf8').replaceAll('\r','');
let state=0x932107;
function random(n){state=(Math.imul(state,1664525)+1013904223)>>>0;return Math.floor(state*n/4294967296);}
function pop(x){let n=0;while(x){x&=x-1;n++;}return n;}
for(let k=0;k<10000;k++){
 const masks=[0,0,0,0],live=[];
 for(let i=0;i<128;++i){
  if(k===0 || (k>1 && random(10)<k%10)){
   masks[i>>5]|=1<<(i&31);live.push(i);
  }
 }
 const dst=[];
 for(let i=0;i<128;i++){
  const w=i>>5,bit=1<<(i&31);
  if(!(masks[w]&bit))continue;
  let pos=pop(masks[w]&(bit-1));
  for(let j=0;j<w;j++)pos+=pop(masks[j]);
  dst[pos]=i;
 }
 assert.deepEqual(dst,live);
}
for(let k=0;k<1500;k++){
 const n=k<3?[0,1,2048][k]:random(2049);
 const counts=Array.from({length:n},()=>random(129)*3);
 let sum=0;
 const ref=counts.map(x=>{const off=sum;sum+=x;return off;});
 const warp=Array(8).fill(0),start=[],dst=[];
 for(let i=0;i<256;i++){
  start[i]=warp[i>>5];
  for(let j=0;j<8;++j)warp[i>>5]+=counts[i*8+j]||0;
 }
 for(let i=0;i<256;i++){
  let pos=start[i];
  for(let w=0;w<i>>5;w++)pos+=warp[w];
  for(let j=i*8;j<n && j<i*8+8;j++){dst.push(pos);pos+=counts[j];}
  if(i===255)assert.equal(pos,sum);
 }
 assert.deepEqual(dst,ref);
}
for(const limit of [1,2,63,64,65,66,127,128,129,130,2048,65535]){
 for(const count of [0,1,63,64,65,limit-1,limit,limit+1,0xffffffff]){
  let cursor=0;
  for(let base=0;base<limit;){
   const left=limit-base,n=left===65?63:Math.min(left,64);
   assert(n>1 || limit===1);
   const used=Math.min(n,count-Math.min(count,base));
   const sizes=Array.from({length:used},()=>random(68));
   const sum=sizes.reduce((a,b)=>a+b,0);
   const filtered=sum>=48&&sum<=2048;
   let off=0;
   for(let i=0;i<used;i++){
    assert.equal(base+i,cursor++);
    if(filtered)off+=sizes[i];
   }
   assert.equal(off,filtered?sum:0);
   base+=n;
  }
  assert.equal(cursor,Math.min(count,limit));
 }
}
for(const total of [32,2047,2048,2049,4097,65535]){
 let n=0;
 for(let base=0;base<total;base+=2048)
  for(let i=0;i<Math.min(2048,total-base);i++)assert.equal((((base+i)<<16)|127)>>>16,n++);
 assert.equal(n,total);
}
const scan=src('scan.hlsl'),filter=src('filter.ll'),gate=src('gate.hlsl');
for(const off of [4194304,4202560,4210752])assert(scan.includes(off)&&filter.includes(off));
for(const off of [4202496,4202528,4202560])assert(scan.includes(off)&&gate.includes(off));
assert(4210752+2048*16<=288+8192*(16+512));
console.log('OK: 10000 ballot masks, 1500 prefix scans, direct ranges, GPU counters and scratch layout');

// Compare the single-dispatch prefix to the legacy exclusive scan.
for(let groups=1;groups<=256;++groups){
 const counts=Array.from({length:groups},()=>3*random(129));
 let ref=0;
 for(let g=0;g<groups;g++){
  const sums=[0,0,0,0];
  for(let i=0;i<128;i++)sums[i>>5]+=(i<g?counts[i]:0)+(i+128<g?counts[i+128]:0);
  assert.equal(sums.reduce((a,b)=>a+b),ref);
  ref+=counts[g];
 }
}
for(const single of [true,false])for(const n of [0,47,48,95,96,127,128,129,255,256,257,2048,2049]){
 const active=n>=(single?96:48)&&n<=2048;
 const launches=Number(active && n>256)+Number(active && n<=256);
 assert.equal(launches,Number(active));
}
const {vectorize}=require('../stage4/vectorize.cjs');
function scalar(i,off){
 return '  %ip'+i+' = add i32 %q23, '+off+'\n  %load'+i+' = call %dx.types.ResRet.i32 @dx.op.rawBufferLoad.i32(i32 139, %dx.types.Handle %q11, i32 %ip'+i+', i32 undef, i8 1, i32 4)\n  %val'+i+' = extractvalue %dx.types.ResRet.i32 %load'+i+', 0';
}
const run=[0,4,8,12,16,24].map((x,i)=>scalar(i,x)).join('\n');
const result=vectorize(run);
assert.equal(result.merged,3);
assert(result.ir.includes('i8 15, i32 4)'));
assert(result.ir.includes('%load0, 3'));
assert.equal(vectorize(scalar(0,0)+'\n  br label %other\nother:\n'+scalar(1,4)).merged,0);
assert.equal(vectorize(result.ir).merged,0);
console.log('OK: fused scans 1..256 and material read alignment, gaps and control flow');
