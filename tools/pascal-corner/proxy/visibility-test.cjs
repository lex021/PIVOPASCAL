// Device-free model tests. Does not compile, install or launch anything.
'use strict';
const assert=require('node:assert/strict');
const fs=require('node:fs');
const path=require('node:path');
const src=f=>fs.readFileSync(path.join(__dirname,f),'utf8');
let seed=42;
const rand=()=>((seed=Math.imul(seed,1664525)+1013904223>>>0)>>>8)/16777216;
function visible(z,blocks){
    for(const block of blocks){
        if(!block.length)continue;
        if(z>=block[0])return true;
        if(z>=Math.min(...block))return true;
    }
    return z>=1;
}
assert(visible(.25,[[.8],[.9],[.7],[.1]]));
for(let t=0;t<50000;t++){
    const z=[0,1,.5,rand()][t%4];
    const blocks=Array.from({length:4},()=>Array.from({length:Math.floor(rand()*5)},()=>t%7?rand():z));
    assert.equal(visible(z,blocks),z>=Math.min(1,...blocks.flat()));
}
for(const n of [1,2,63,64,65,66,127,128,129,130,191,192,193,4097,65535]){
    for(const count of [0,1,63,64,65,n-1,n,n+1,0xffffffff]){
        let total=0;
        for(let base=0;base<n;){
            const left=n-base, chunk=left===65?63:Math.min(left,64);
            assert(chunk<=64 && (chunk>=2||n===1));
            const active=Math.min(chunk,count-Math.min(count,base));
            if(active)assert.equal(total,base);
            total+=active;
            base+=chunk;
        }
        assert.equal(total,Math.min(n,count));
    }
}
for(const rows of [1,7,16,31,32,33,64,1024,2048]){
    for(const slot of [0,1,31,32,33,63]){
        const bit=1n<<BigInt(slot),word=Number((bit>>BigInt(slot<32?0:32))&0xffffffffn);
        assert.equal((word>>>(slot&31))&1,1);
        assert(16640+16*(slot*2048+rows)<=2113792);
        assert(2113792+8192*slot+4*rows<=2113792+64*8192);
        for(const compact of [false,true]){
            for(const max of [0,rows-1,rows,65534]){
                const winners=[max,0,max>>1,max];
                const expected=Array.from(new Set(winners)).sort((a,b)=>a-b);
                const masks=new Uint32Array(64);let big=0;
                for(const g of winners){
                    if(!compact||g>=rows)big=Math.max(big,g+1);
                    else masks[g>>>5]|=1<<(g&31);
                }
                if(big)assert.equal(big,max+1);
                else{
                    const actual=[];
                    for(let i=0;i<rows;i++)if(masks[i>>>5]&(1<<(i&31)))actual.push(i);
                    assert.deepEqual(actual,expected);
                }
            }
        }
    }
}
for(const size of [8192,16384]){
    const end=8388608+512*(size-1)+384+124;
    assert.equal(end+4,size===8192?12582912:16777216);
    assert.equal(end&16777088,end-124);
}
const manifest=src('world.h').match(/[a-f0-9]{32}_[a-f0-9]{32}/g);
const pairs=src('stage4/pairs.h').match(/[a-f0-9]{32}_[a-f0-9]{32}/g);
for(const list of [manifest,pairs])assert.deepEqual(list,[...new Set(list)].sort());
assert(pairs.every(k=>manifest.includes(k)));
if(process.argv[2]){
    const variants=require('./hiz/prepare.cjs').prepare(process.argv[2],process.env.DXC||'dxc.exe');
    for(const {ir} of variants){
        assert(!/%hidden\d+|%early\d+Base|%bias\d+/.test(ir));
        assert.equal((ir.match(/%exactHiZ\d+Hit =/g)||[]).length,12);
        assert.equal((ir.match(/@dx.op.textureLoad.f32\(i32 66/g)||[]).length,64);
        const defs=new Set([...ir.matchAll(/^  (%\w+) = /gm)].map(m=>m[1]));
        for(const m of ir.matchAll(/%(?:exactHiZ|early|probe|v\d)\w*/g)){
            assert(defs.has(m[0])||ir.includes('\n'+m[0].slice(1)+':'),m[0]);
        }
    }
}
console.log('OK: 50000 reverse-Z cases, indirect tails, mixed remaps, material bounds, manifests',manifest.length,pairs.length);
const {compact}=require('./stage4/wide.cjs');
function layout(n){
    const attrs=(name,p)=>Array.from({length:n},(_,i)=>'  %'+name+i+' = add i32 %'+p+', '+(4*i)).join('\n');
    return compact('%base0 = shl i32 %index, 9\n%base = add i32 %base0, 8388608\n%fits = icmp ult i32 %index, 8192\n'+attrs('inptr','ptr'),
        '%q17 = add i32 %q16, 8388608\n%q16 = shl i32 %q10, 9\n  %op0 = add i32 %q23, 124\n'+attrs('ip','q23'),
        '%pixel = and i32 %valM, 16777088');
}
assert(layout(32).includes('16384'));
assert.equal(layout(33),null);
assert.equal(layout(0),null);
// Compute and replay can share an arena only when each winning pixel has
// one owner, even for equal depth, repeated instances and clipped fragments.
for(const reverse of [true,false]){
    for(let i=0;i<2000;i++){
        let depth=reverse?0:1,expected=-1,id=0;
        const fragments=[];
        for(let slot=0;slot<64;slot++){
            const z=Math.floor(rand()*5)/4,pass=rand()>.35;
            fragments.push({slot,z,pass});
            if(pass && (reverse?z>=depth:z<=depth)){
                depth=z;expected=slot;
                id=((slot<<25)|(17<<8)|128)>>>0;
            }
        }
        const owners=fragments.filter(f=>id && f.pass && f.z===depth && f.slot===(id>>>25));
        assert.equal(owners.length,expected<0?0:1);
        assert.equal(owners[0]?.slot??-1,expected);
    }
}
console.log('OK: 4000 winner/alpha/depth cases and compact material limits');
