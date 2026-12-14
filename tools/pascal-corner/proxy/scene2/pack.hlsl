// Each packet owns up to 64 slots. Counts follow all 64 packed records.
// Keep all arithmetic on the GPU, including the final partial packet.
cbuffer Pack : register(b0) { uint limit; uint first; uint countBase; }
ByteAddressBuffer args : register(t0);
ByteAddressBuffer counts : register(t1);
RWByteAddressBuffer packed : register(u0);
[numthreads(64,1,1)]
void main(uint i : SV_GroupIndex,uint block : SV_GroupID) {
    if(first==0x80000000u){
        uint base=block*64;
        // A tail of 65 is split into 63+2. No single-record special case.
        if(base+1==limit)base--;
        uint size=limit-base==65?63:min(64u,limit-base);
        uint activeCount=size;
        if(countBase!=0xffffffffu){
            uint total=counts.Load(0);
            activeCount=min(size,total-min(total,base));
            if(!i)packed.Store(1310720+4*block,activeCount);
        }
        if(i<activeCount){
            packed.Store((base+i)*20,i<<17);
            packed.Store4((base+i)*20+4,args.Load4((base+i)*16));
        }
        return;
    }

    // 0x40000000 marks a run of singleton records spaced at a
    // fixed byte stride. Every input was bounds checked at enqueue.
    if(first & 0x40000000u){
        if(i>=limit)return;
        uint slot=(first&63u)+i;
        packed.Store(slot*20,slot<<17);
        packed.Store4(slot*20+4,args.Load4(i*countBase));
        return;
    }
    uint n=limit;
    if(countBase!=0xffffffffu) {
        uint total=counts.Load(0);
        n=min(limit,total-min(total,countBase));
        if(i==0)packed.Store(1280+4*first,n);
    }
    if(i>=n)return;
    uint slot=first+i;
    packed.Store(slot*20,slot<<17);
    packed.Store4(slot*20+4,args.Load4(i*16));
}
