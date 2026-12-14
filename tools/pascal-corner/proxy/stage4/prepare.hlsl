// 8 quads per 8x4 compute group. A short material stores all attributes
// in the same 128-byte lane where the computed outputs are written back.
RWByteAddressBuffer scratch:register(u0);
RWByteAddressBuffer commands:register(u1);
[numthreads(1,1,1)]
void PrepareWide(){
    uint quads=min(16384u,scratch.Load(0));
    commands.Store3(0,uint3((quads+7)/8,1,1));
}
