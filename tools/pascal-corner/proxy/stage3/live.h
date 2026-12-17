// Called after unbinding ID RT. Uses idle index scratch, never overwrites
// the range arguments which are still in INDIRECT_ARGUMENT state.
static bool MaterialTiles(List* self,ClState* s,const D3D12_RECT& r,UINT slots,bool filtered){
    static const UINT threshold=[](){
        char v[16]={};auto n=GetEnvironmentVariableA("LARP_MATERIAL_MIN_SLOTS",v,sizeof(v));
        return n&&n<sizeof(v)?UINT(strtoul(v,nullptr,10)):16u;
    }();
    auto& w=bins;
    if(!filtered && (!threshold || slots<threshold || !w.ready || !w.tileSig || !w.tiles || !w.slotReset))return false;
    auto u=D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    auto id=visibilitySurface.ids;
    auto cs=D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    D3D12_RESOURCE_BARRIER before[]={Transition(id,D3D12_RESOURCE_STATE_RENDER_TARGET,cs),
        Transition(w.indices,D3D12_RESOURCE_STATE_COMMON,u)};
    auto gp=GpBegin(self,s,g_gp.lblBatch,filtered?MeshletTime:BinTime,true);
    Barriers(self,2,before);
    CL_ORIG(t_clSetComputeRootSignature,Hk_ClSetComputeRootSignature)(self,w.rs);
    UINT data[]={UINT(r.left),UINT(r.top),UINT(r.right-r.left),UINT(r.bottom-r.top),slots,0};
    CL_ORIG(t_clSetRoot[4],Hk_CSetCN)(self,0,6,data,0);
    CL_ORIG(t_clSetRoot[10],Hk_CSetUav)(self,1,w.indices->GetGPUVirtualAddress());
    if(filtered){
        auto b=Transition(meshlet.data,cs,u);Barriers(self,1,&b);
        CL_ORIG(t_clSetRoot[10],Hk_CSetUav)(self,2,meshlet.data->GetGPUVirtualAddress());
        SetPso(self,meshlet.reset);self->Dispatch(slots*8,1,1);
        D3D12_RESOURCE_BARRIER order[]={UavBarrier(meshlet.data),UavBarrier(w.indices)};Barriers(self,2,order);
        SetPso(self,meshlet.mark);self->Dispatch((data[2]+7)/8,(data[3]+7)/8,1);Barriers(self,1,order);
        SetPso(self,meshlet.compact);self->Dispatch(slots,1,1);
        b=Transition(meshlet.data,u,cs);Barriers(self,1,&b);
        static std::atomic<UINT64> hits{0};auto k=hits.fetch_add(1,std::memory_order_relaxed)+1;
        if(!(k&(k-1)))Log("Meshlet filter packets=%llu slots=%u area=%ux%u",k,slots,data[2],data[3]);
    }else{
    SetPso(self,w.slotReset);self->Dispatch(1,1,1);
    auto sync=UavBarrier(w.indices);Barriers(self,1,&sync);
    SetPso(self,w.tiles);self->Dispatch((data[2]+7)/8,(data[3]+7)/8,1);
    }
    D3D12_RESOURCE_BARRIER after[]={Transition(id,cs,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE),
        Transition(w.indices,u,D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT)};
    Barriers(self,2,after);
    if(s->cmp.rs)BindAsCompute(self,s->cmp.rs,s->cmp);
    GpEnd(self,gp);
    static std::atomic<UINT64> calls{0};auto num=calls.fetch_add(1,std::memory_order_relaxed)+1;
    if(!(num&(num-1)))Log("Material tiles 8x8 packets=%llu slots=%u area=%ux%u",num,slots,data[2],data[3]);
    return true;
}
