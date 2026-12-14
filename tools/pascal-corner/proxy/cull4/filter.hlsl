// Current raster winners, 64 slots x 2048 meshlets x 128 triangles.
// The original rasterizer handles the actual projection, clipping, winding,
// sample positions, alpha, depth bias and stencil. Never inherit a prior view.
cbuffer Params:register(b0){uint baseXY; uint sizeXY; uint slots; uint maskLo; uint maskHi; uint rows;}
RWByteAddressBuffer commands:register(u0);
RWByteAddressBuffer masks:register(u1);
static const uint active=256, tris=16640, remap=2113792;
static const uint vertexEnd=remap+64*8192;
bool usesRemap(uint slot){
 return (((slot<32?maskLo:maskHi)>>(slot&31))&1u)!=0;
}
[numthreads(256,1,1)]
void Reset(uint i:SV_DispatchThreadID){
 if(i<slots){
    masks.Store(4*i,0);
    masks.Store(vertexEnd+4*i,0);
 }
 // Compact ignores words beyond the current packet. Plain slots use only big.
 if(i<slots*16 && (i%16)*128<rows && usesRemap(i/16))masks.Store4(active+i*16,0);
 // Never touch triangle storage for a plain VS. Direct draws give an
 // exact upper bound. Indirect records always reserve all 2048 entries.
 if(i<slots*rows){
    uint slot=i/rows;
    if(usesRemap(slot))masks.Store4(tris+(slot*2048+i%rows)*16,0);
 }
}
[numthreads(8,8,1)]
void Mark(uint2 p:SV_DispatchThreadID){
 uint2 origin=uint2(baseXY&65535,baseXY>>16);
 uint2 extent=uint2(sizeXY&65535,sizeXY>>16);
 if(any(p>=extent))return;
 Texture2D<uint> ids=ResourceDescriptorHeap[606785];
 uint id=ids.Load(int3(p+origin,0));
 uint slot=id>>25,g=(id>>8)&131071,tri=(id&255)-1;
 if(id==0||slot>=slots||tri>=128)return;
 if(!usesRemap(slot)||g>=rows){
    // For ordinary VS or overflow, draw [0,highest winner]. If any
    // group exceeds rows, it is necessarily the largest group in that slot.
    if(WaveActiveAllEqual(slot)){
       g=WaveActiveMax(g);if(!WaveIsFirstLane())return;
    }
    masks.InterlockedMax(slot*4,g+1);return;
 }
 uint k=slot*2048+g;
 uint addr=tris+k*16+(tri>>5)*4, bit=1u<<(tri&31);
 // Deduplicate repeated hits inside one warp before the global atomic.
 if(WaveActiveAllEqual(addr)){
    bit=WaveActiveBitOr(bit);if(!WaveIsFirstLane())return;
 }
 uint prev;
 masks.InterlockedOr(addr,bit,prev);
 if(prev==0)masks.InterlockedOr(active+(k>>5)*4,1u<<(g&31));
 // A wave may have merged several triangles in bit. Use the highest bit
 // of that union; the elected lane's own triangle need not be the last.
 if(bit>prev && firstbithigh(bit)!=firstbithigh(prev)){
    uint last=(tri&~31u)+uint(firstbithigh(bit))+1;
    if(WaveActiveAllEqual(slot)){
       last=WaveActiveMax(last);
       if(!WaveIsFirstLane())return;
    }
    masks.InterlockedMax(vertexEnd+4*slot,3u*last);
 }
}
void EmitDraw(uint slot,uint count,uint vertices){
 commands.Store(slot*20,slot<<17);
 commands.Store4(slot*20+4,uint4(vertices,count,0,0));
}
groupshared uint halfCount[2];
[numthreads(64,1,1)]
void Compact(uint slot:SV_GroupID,uint i:SV_GroupIndex){
 if(slot>=slots)return;
 uint big=masks.Load(slot*4);
 if(big){
    if(i==0)EmitDraw(slot,big,384);
    return;
 }
 if(!usesRemap(slot)){
    if(!i)EmitDraw(slot,0,384);
    return;
 }
 uint bits=0;
 if(i*32<rows)bits=masks.Load(active+slot*256+i*4);
 // For short direct ranges all winners fit in a single warp.
 if(rows<=1024){
    if(i>=32)return;
    uint start=WavePrefixSum(countbits(bits));
    uint total=WaveActiveSum(countbits(bits));
    if(!i)EmitDraw(slot,total,masks.Load(vertexEnd+slot*4));
    while(bits){
       masks.Store(remap+slot*8192+4*start++,i*32+firstbitlow(bits));
       bits&=bits-1;
    }
    return;
 }
 uint n=countbits(bits);
 uint j=WavePrefixSum(n);
 uint sum=WaveActiveSum(n);
 // The launcher selects this path only for 32-lane devices.
 if(WaveIsFirstLane())halfCount[i>>5]=sum;
 GroupMemoryBarrierWithGroupSync();
 if(i>=32)j+=halfCount[0];
 if(!i)EmitDraw(slot,halfCount[0]+halfCount[1],masks.Load(vertexEnd+slot*4));
 while(bits){
    uint src=i*32+firstbitlow(bits);
    masks.Store(remap+slot*8192+4*j++,src);
    bits&=bits-1;
 }
}
