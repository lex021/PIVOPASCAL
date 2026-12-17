
ByteAddressBuffer src0 : register(t0);
ByteAddressBuffer src1 : register(t1);
ByteAddressBuffer src2 : register(t2);
ByteAddressBuffer src3 : register(t3);
StructuredBuffer<uint> jobs : register(t4);
#ifdef COUNTED
StructuredBuffer<uint> counts : register(t5);
#endif
RWStructuredBuffer<uint4> dst : register(u0);
uint3 load_args(uint source, uint at) {
    if (source == 0) return src0.Load3(at);
    if (source == 1) return src1.Load3(at);
    if (source == 2) return src2.Load3(at);
    return src3.Load3(at);
}
[numthreads(64, 1, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    uint count = jobs[0];
    if (id.x >= count) {
        return;
    }
#ifdef COUNTED
    uint base = 4u + id.x * 4u;
    uint4 record = uint4(jobs[base], jobs[base+1], jobs[base+2], jobs[base+3]);
    [branch] if (record.w >= counts[record.z]) return;
#else
    uint2 record = uint2(jobs[4+2*id.x],jobs[5+2*id.x]);
#endif
    uint source = record.x & 3u;
    uint vertices = record.x >> 2u;
    uint word = record.y;
    uint3 dispatch = load_args(source, word * 4u);
    uint groups = dispatch.x <= 65535u && dispatch.y != 0 && dispatch.z != 0 ? dispatch.x : 0;
    dst[id.x] = uint4(groups == 0 ? 0 : vertices, groups, 0, 0);
}
