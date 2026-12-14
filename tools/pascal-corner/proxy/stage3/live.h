// Called after unbinding ID RT. Uses idle index scratch, never overwrites
// the range arguments which are still in INDIRECT_ARGUMENT state.
static bool MaterialTiles(List* self,ClState* s,const D3D12_RECT& r,UINT slots,UINT64 remap,UINT rows){
    const bool filtered=remap!=0;
    static const UINT threshold=[](){
        char v[16]={};auto n=GetEnvironmentVariableA("LARP_MATERIAL_MIN_SLOTS",v,sizeof(v));
        return n&&n<sizeof(v)?UINT(strtoul(v,nullptr,10)):16u;
    }();
    auto& w=bins;
    if(!filtered && (!threshold || slots<threshold || !w.ready || !w.tileSig || !w.tiles || !w.slotReset))return false;
    auto u=D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    auto id=visibilitySurface.ids;
    auto cs=D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    D3D12_RESOURCE_BARRIER before[3]={Transition(id,D3D12_RESOURCE_STATE_RENDER_TARGET,cs),
        Transition(w.indices,D3D12_RESOURCE_STATE_COMMON,u)};
    auto gp=GpBegin(self,s,g_gp.lblBatch,filtered?MeshletTime:BinTime,true);
    if(filtered)before[2]=Transition(meshlet.data,cs,u);
    Barriers(self,filtered?3:2,before);
    CL_ORIG(t_clSetComputeRootSignature,Hk_ClSetComputeRootSignature)(self,w.rs);
    UINT data[]={UINT(r.left),UINT(r.top),UINT(r.right-r.left),UINT(r.bottom-r.top),slots,0};
    const UINT dx=(data[2]+7)/8,dy=(data[3]+7)/8;
    if(filtered){
        data[0]|=data[1]<<16; data[1]=data[2]|(data[3]<<16);
        data[2]=slots;data[3]=UINT(remap);data[4]=UINT(remap>>32);data[5]=rows;
    }
    CL_ORIG(t_clSetRoot[4],Hk_CSetCN)(self,0,6,data,0);
    CL_ORIG(t_clSetRoot[10],Hk_CSetUav)(self,1,w.indices->GetGPUVirtualAddress());
    if(filtered){
        CL_ORIG(t_clSetRoot[10],Hk_CSetUav)(self,2,meshlet.data->GetGPUVirtualAddress());
        SetPso(self,meshlet.reset);self->Dispatch((std::max(slots*16,slots*rows)+255)/256,1,1);
        D3D12_RESOURCE_BARRIER order[]={UavBarrier(meshlet.data)};Barriers(self,1,order);
        SetPso(self,meshlet.mark);self->Dispatch(dx,dy,1);Barriers(self,1,order);
        SetPso(self,meshlet.compact);self->Dispatch(slots,1,1);
        static std::atomic<UINT64> hits{0};auto k=hits.fetch_add(1,std::memory_order_relaxed)+1;
        if(!(k&(k-1)))Log("Meshlet filter packets=%llu slots=%u area=%ux%u",k,slots,UINT(r.right-r.left),UINT(r.bottom-r.top));
    }else{
    SetPso(self,w.slotReset);self->Dispatch(1,1,1);
    auto sync=UavBarrier(w.indices);Barriers(self,1,&sync);
    SetPso(self,w.tiles);self->Dispatch(dx,dy,1);
    }
    D3D12_RESOURCE_BARRIER after[3]={Transition(id,cs,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE),
        Transition(w.indices,u,D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT)};
    if(filtered)after[2]=Transition(meshlet.data,u,cs);
    Barriers(self,filtered?3:2,after);
    if(s->cmp.rs)BindAsCompute(self,s->cmp.rs,s->cmp);
    GpEnd(self,gp);
    static std::atomic<UINT64> calls{0};auto num=calls.fetch_add(1,std::memory_order_relaxed)+1;
    if(!(num&(num-1)))Log("Material tiles 8x8 packets=%llu slots=%u area=%ux%u",num,slots,UINT(r.right-r.left),UINT(r.bottom-r.top));
    return true;
}
