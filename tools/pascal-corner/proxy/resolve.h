static void ResolveBin(List* self,ClState* s,EmuPso* e,D3D12_RECT rect,UINT groups){
    auto& w=bins;
    constexpr auto u=D3D12_RESOURCE_STATE_UNORDERED_ACCESS,c=D3D12_RESOURCE_STATE_COMMON;
    constexpr auto ia=D3D12_RESOURCE_STATE_INDEX_BUFFER,ind=D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT;
    constexpr auto ps=D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,cs=D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    PhaseTimer binsTimer(self,s,BinTime);
    auto ids=visibilitySurface.ids;
    D3D12_RESOURCE_BARRIER before[]={Transition(ids,D3D12_RESOURCE_STATE_RENDER_TARGET,cs),Transition(w.args,c,u),Transition(w.indices,c,u)};
    Barriers(self,3,before);
    CL_ORIG(t_clSetComputeRootSignature,Hk_ClSetComputeRootSignature)(self,w.rs);
    UINT data[]={UINT(rect.left),UINT(rect.top),UINT(rect.right-rect.left),UINT(rect.bottom-rect.top),groups,e->reverseWorld};
    CL_ORIG(t_clSetRoot[4],Hk_CSetCN)(self,0,6,data,0);
    CL_ORIG(t_clSetRoot[10],Hk_CSetUav)(self,1,w.args->GetGPUVirtualAddress());
    CL_ORIG(t_clSetRoot[10],Hk_CSetUav)(self,2,w.indices->GetGPUVirtualAddress());
    auto sync=UavBarrier(w.args);
    SetPso(self,w.reset);self->Dispatch((groups+31)/32,1,1);Barriers(self,1,&sync);
    SetPso(self,w.mark);self->Dispatch((data[2]+15)/16,(data[3]+7)/8,1);
    D3D12_RESOURCE_BARRIER mid[]={sync,Transition(ids,cs,ps)};Barriers(self,2,mid);
    SetPso(self,w.scan);self->Dispatch(1,1,1);Barriers(self,1,&sync);
    SetPso(self,w.emit);self->Dispatch((groups+31)/32,1,1);
    D3D12_RESOURCE_BARRIER after[]={Transition(w.args,u,ind),Transition(w.indices,u,ia)};
    Barriers(self,2,after);
    D3D12_INDEX_BUFFER_VIEW view={w.indices->GetGPUVirtualAddress(),groups*384*4,DXGI_FORMAT_R32_UINT};
    CL_ORIG(t_clIASetIndexBuffer,Hk_ClIASetIndexBuffer)(self,&view);
    binsTimer.next(MaterialTime);
    SetPso(self,e->compactMaterial);
    CL_ORIG(t_clExecuteIndirect,Hk_ClExecuteIndirect)(self,w.sig,1,w.args,0,nullptr,0);
    CL_ORIG(t_clIASetIndexBuffer,Hk_ClIASetIndexBuffer)(self,s->hasIb?&s->ib:nullptr);
    if(s->cmp.rs)BindAsCompute(self,s->cmp.rs,s->cmp);
    D3D12_RESOURCE_BARRIER end[]={Transition(w.args,ind,c),Transition(w.indices,ia,c)};
    Barriers(self,2,end);
    LOG_N(12,"World texture/depth bins executed ms=%s ps=%s groups=%u",e->ms.c_str(),e->ps.c_str(),groups);
}

static bool PreCorner(List* self,ClState* s,EmuPso* e,UINT groups,bool probe=false){
    auto& w=bins;
    if(!e->preRs || groups<32 || groups>65535 || s->visibilityBlocked || !w.ready || !w.offsets || !w.scatter || (groups>=512 && e->compactMaterial && s->visBound && s->visTargetsValid))return false;
    const bool masked=!e->prePrefix.empty();
    if(masked && !w.maskScatter)return false;
    if(groups>2048 && (!e->mapCS || !w.mapRange || (!masked && !w.dynScatter)))return false;
    // Retain the material-ID path for dense, overlapping colour workloads.
    if(e->cutoutBatch && e->routeClass!=4 && groups*384u>=65536u &&
       s->visBound && s->visTargetsValid && s->visTargetCount==3 && s->ras.nvp==1 && s->ras.nsc==1){
        const auto& r=s->ras.sc[0];
        if(!e->routeClass || (r.right>r.left && r.bottom>r.top &&
           UseMaterialIDs(e->routeClass,groups*384u,UINT64(r.right-r.left)*(r.bottom-r.top))))return false;
    }
    if(probe)return true;
    const UINT totalGroups=groups;
    for(UINT base=0;base<totalGroups;base+=2048){
    groups=std::min(totalGroups-base,2048u);
    UINT data[]={groups,base?1u:0u,base,0,0,0};
    constexpr auto u=D3D12_RESOURCE_STATE_UNORDERED_ACCESS,c=D3D12_RESOURCE_STATE_COMMON;
    constexpr auto ia=D3D12_RESOURCE_STATE_INDEX_BUFFER,ind=D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT;
    D3D12_RESOURCE_BARRIER before[]={Transition(w.args,c,u),Transition(w.indices,c,u)};Barriers(self,2,before);
    auto sync=UavBarrier(w.args);
    if(base){
        CL_ORIG(t_clSetComputeRootSignature,Hk_ClSetComputeRootSignature)(self,w.rs);
        CL_ORIG(t_clSetRoot[4],Hk_CSetCN)(self,0,6,data,0);
        CL_ORIG(t_clSetRoot[10],Hk_CSetUav)(self,1,w.args->GetGPUVirtualAddress());
        SetPso(self,w.mapRange);self->Dispatch((groups+63)/64,1,1);Barriers(self,1,&sync);
    }
    BindAsCompute(self,e->preRs,s->gfx);
    CL_ORIG(t_clSetRoot[10],Hk_CSetUav)(self,e->preUav,w.args->GetGPUVirtualAddress());
    PhaseTimer t(self,s,FilterTime);
    SetPso(self,base?e->mapCS:e->preCS);self->Dispatch(groups,1,1);Barriers(self,1,&sync);
    CL_ORIG(t_clSetComputeRootSignature,Hk_ClSetComputeRootSignature)(self,w.rs);
    CL_ORIG(t_clSetRoot[4],Hk_CSetCN)(self,0,6,data,0);
    CL_ORIG(t_clSetRoot[10],Hk_CSetUav)(self,1,w.args->GetGPUVirtualAddress());
    CL_ORIG(t_clSetRoot[10],Hk_CSetUav)(self,2,w.indices->GetGPUVirtualAddress());
    t.next(PrefixTime);
    const bool fuse=masked && groups<=256 && w.fusedScatter;
    if(!fuse){SetPso(self,w.offsets);self->Dispatch(1,1,1);Barriers(self,1,&sync);}
    t.next(ScatterTime);
    SetPso(self,fuse?w.fusedScatter:masked?w.maskScatter:(base?w.dynScatter:w.scatter));self->Dispatch(groups,1,1);
    D3D12_RESOURCE_BARRIER after[]={Transition(w.args,u,ind),Transition(w.indices,u,ia)};
    Barriers(self,2,after);
    D3D12_INDEX_BUFFER_VIEW view={w.indices->GetGPUVirtualAddress(),groups*384*4,DXGI_FORMAT_R32_UINT};
    CL_ORIG(t_clIASetIndexBuffer,Hk_ClIASetIndexBuffer)(self,&view);
    t.next(IndexedTime);
    SetPso(self,e->preVS);
    CL_ORIG(t_clExecuteIndirect,Hk_ClExecuteIndirect)(self,w.sig,1,w.args,4202496,nullptr,0);
    CL_ORIG(t_clIASetIndexBuffer,Hk_ClIASetIndexBuffer)(self,s->hasIb?&s->ib:nullptr);
    if(s->cmp.rs)BindAsCompute(self,s->cmp.rs,s->cmp);
    D3D12_RESOURCE_BARRIER end[]={Transition(w.args,ind,c),Transition(w.indices,ia,c)};
    Barriers(self,2,end);

    }
    groups=totalGroups;
    SetPso(self,e->corner);
    if(e->cutoutBatch)LOG_N(16,"Cutout indexed draw shadow=%d groups=%u",int(e->routeClass==4),groups);
    LOG_N(48,"PreCorner executed ms=%s ps=%s groups=%u slots=%u",e->ms.c_str(),e->ps.c_str(),groups,groups*128);return true;
}
#include "indirect.h"
