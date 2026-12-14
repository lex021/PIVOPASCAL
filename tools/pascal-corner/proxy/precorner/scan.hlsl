// Scratch ABI shared by the direct, single and multi-command Corner paths.
// Only selected on fixed wave32 hardware. Output follows input primitive order.
cbuffer Params : register(b0) { uint directCount, useMap, firstGroup; }
RWByteAddressBuffer temp : register(u0);
RWByteAddressBuffer indices : register(u1);
static const uint totals = 4194304, command = 4202496, dynamicCount = 4202528, mapping = 4202560;
groupshared uint waveTotals[8];

void offsets(uint lane, uint groups) {
    uint base = lane * 8, count = 0, local[8];
    [unroll] for (uint j=0; j<8; ++j) {
        local[j] = count;
        if (base+j < groups) count += temp.Load(totals+4*(base+j));
    }
    uint warp = lane >> 5;
    uint start = WavePrefixSum(count);
    uint sum = WaveActiveSum(count);
    if (WaveIsFirstLane()) waveTotals[warp] = sum;
    GroupMemoryBarrierWithGroupSync();
    [unroll] for (uint k=0; k<7; ++k)
        if (warp>k) start += waveTotals[k];
    [unroll] for (uint i=0; i<8; ++i)
        if (base+i < groups) temp.Store(totals+4*(base+i),start+local[i]);
    if (lane==255) {
        temp.Store4(command,uint4(start+count,1,0,0));
        temp.Store(command+16,0);
    }
}
void scatter(uint g, uint i, uint groups, bool mapped) {
    uint start = temp.Load(totals+4*g);
    uint end = temp.Load(g+1==groups ? command : totals+4*g+4);
    if (start==end) return;
    uint4 rec = temp.Load4(16*(128*g+i));
    uint warp = i >> 5;
    uint pos = WavePrefixCountBits(rec.w!=0);
    uint n = WaveActiveCountBits(rec.w!=0);
    if (WaveIsFirstLane()) waveTotals[warp] = n;
    GroupMemoryBarrierWithGroupSync();
    if (!rec.w) return;
    [unroll] for (uint k=0; k<3; ++k)
        if (warp>k) pos += waveTotals[k];
    uint groupID = mapped ? temp.Load(mapping+4*g) : g;
    indices.Store3((start+3*pos)*4,rec.xyz|(groupID<<16));
}
[numthreads(256,1,1)]
void DirectOffsets(uint i:SV_GroupIndex) { offsets(i,directCount); }
[numthreads(256,1,1)]
void DynamicOffsets(uint i:SV_GroupIndex) { offsets(i,temp.Load(dynamicCount)); }
[numthreads(128,1,1)]
void DirectScatter(uint g:SV_GroupID,uint i:SV_GroupIndex) { scatter(g,i,directCount,false); }
[numthreads(128,1,1)]
void LocalScatter(uint g:SV_GroupID,uint i:SV_GroupIndex) { scatter(g,i,temp.Load(dynamicCount),false); }
[numthreads(128,1,1)]
void DynamicScatter(uint g:SV_GroupID,uint i:SV_GroupIndex) { scatter(g,i,temp.Load(dynamicCount),true); }

// Generated filters publish a ballot for each of the four warps.
// No record is written or read for a rejected triangle.
void scatterMask(uint g,uint i,uint base) {
    uint4 bits = temp.Load4(4210752+16*g);
    uint warp = i>>5, bit = 1u<<(i&31);
    if ((bits[warp]&bit)==0) return;
    uint pos = countbits(bits[warp]&(bit-1));
    [unroll] for (uint k=0;k<3;++k)
        if (warp>k) pos+=countbits(bits[k]);
    uint groupID = useMap ? temp.Load(mapping+4*g) : g;
    uint3 tri = temp.Load3(16*(128*g+i));
    indices.Store3((base+3*pos)*4,tri|(groupID<<16));
}
[numthreads(128,1,1)]
void MaskScatter(uint g:SV_GroupID,uint i:SV_GroupIndex) {
    scatterMask(g,i,temp.Load(totals+4*g));
}
// Small batches keep their totals immutable. One group emits the command,
// all groups independently calculate their exclusive base without a CPU readback.
[numthreads(128,1,1)]
void FusedScatter(uint g:SV_GroupID,uint i:SV_GroupIndex) {
    uint groups = directCount ? directCount : temp.Load(dynamicCount);
    [branch] if (groups>256) {
        scatterMask(g,i,temp.Load(totals+4*g));
        return;
    }
    uint n = i<g ? temp.Load(totals+4*i) : 0;
    if(i+128<g)n+=temp.Load(totals+4*(i+128));
    uint sum = WaveActiveSum(n);
    if (WaveIsFirstLane()) waveTotals[i>>5] = sum;
    GroupMemoryBarrierWithGroupSync();
    uint base = (waveTotals[0]+waveTotals[1])+(waveTotals[2]+waveTotals[3]);
    if (g+1==groups && i==0) {
        temp.Store4(command,uint4(base+temp.Load(totals+4*g),1,0,0));
        temp.Store(command+16,0);
    }
    scatterMask(g,i,base);
}
[numthreads(64,1,1)]
void MapRange(uint i:SV_DispatchThreadID) {
    if (i<directCount) temp.Store(mapping+4*i,firstGroup+i);
    if (!i) temp.Store(dynamicCount,directCount);
}
