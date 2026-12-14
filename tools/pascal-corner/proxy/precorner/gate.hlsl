// Per-range dispatch and fallback counts. Always read the current GPU counter.
ByteAddressBuffer args : register(t0);
ByteAddressBuffer counter : register(t1);
RWByteAddressBuffer control : register(u0);
RWByteAddressBuffer scratch : register(u1);
cbuffer GateParams : register(b0) { uint limit; uint counted; uint countBase; }
groupshared uint totals[2];
[numthreads(64,1,1)]
void Gate(uint lane:SV_GroupIndex) {
    uint used = limit;
    if (counted&1) {
        uint count = counter.Load(0);
        used = min(limit,count-min(count,countBase));
    }
    // A pure LESS depth-only pass over prefixes [0,y) is idempotent.
    // The union is [0,max(y)). Check all live records before dropping any.
    bool depthUnion=(counted&8)!=0;
    uint n=0;
    for(uint k=lane;k<used;k+=64){
        uint4 draw=args.Load4(k*16);
        if(draw.x && draw.y)
            n=max(n,draw.x==384 && !draw.z && !draw.w ? min(draw.y,2049u) : 2049u);
    }
    uint offset=WavePrefixSum(n);
    uint sum=WaveActiveSum(n);
    if(depthUnion)sum=WaveActiveMax(n);
    if(WaveIsFirstLane())totals[lane>>5]=sum;
    GroupMemoryBarrierWithGroupSync();
    uint groups=depthUnion?max(totals[0],totals[1]):totals[0]+totals[1];
    bool singleDraw=(counted&4)!=0;
    bool ok=groups>=(depthUnion?1u:(singleDraw?96u:48u)) && groups<=2048;
    if (!lane) {
        control.Store4(0,uint4(ok?groups:0,1,1,ok?0:used));
        control.Store3(16,uint3(ok && (!(counted&2) || groups>256)?1:0,1,1));
        scratch.Store(4202528,ok?groups:0);
        if (!ok) scratch.Store4(4202496,uint4(0,1,0,0));
        if (!ok) scratch.Store(4202512,0);
    }
    if (!ok || singleDraw || depthUnion) return;
    if (used==1) {
        for (uint j=lane;j<groups;j+=64) scratch.Store(4202560+4*j,j);
    } else {
        if (lane>=32) offset+=totals[0];
        for (uint k=0;k<n;++k) scratch.Store(4202560+4*(offset+k),k);
    }
}
