static bool PreIndirect(List*self,ClState*s,EmuPso*e,ID3D12CommandSignature*sig,UINT limit,
 ID3D12Resource*args,UINT64 off,ID3D12Resource*count,UINT64 co,bool probe=false){
    auto&w=bins;
    if(!e->mapCS||!e->preRs||!w.indirect||!limit||limit>64||s->visibilityBlocked||!args)return false;
    static const int mode=[](){char f[8]={};return GetEnvironmentVariableA("LARP_PRECORNER_INDIRECT",f,sizeof(f))==1?f[0]-'0':1;}();
    const bool one=limit==1 && w.singleGate && w.localScatter;
    const bool hot=e->routeClass==1||e->routeClass==2||
        (e->worldPair&&e->ms.compare(0,8,"6ed865a9")==0&&e->ps.compare(0,8,"8812d55b")==0);
    if(mode<=0 || (limit==1 && !count && mode!=2 && !(mode==3 && hot && one)))return false;
    UINT tag=0,z=sizeof(tag);
    if(FAILED(sig->GetPrivateData(preDrawTag,&z,&tag))||tag!=16)return false;
    auto readable=[](ID3D12Resource*r,UINT64 offset,UINT bytes){
        auto d=r->GetDesc();return d.Dimension==D3D12_RESOURCE_DIMENSION_BUFFER&&!(d.Flags&D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE)
          && !(offset&3)&&offset<=d.Width&&bytes<=d.Width-offset&&r->GetGPUVirtualAddress();
    };
    if(!readable(args,off,16*limit)||(count&&!readable(count,co,4)))return false;
    if(probe)return true;
    // Match the preceding Corner UAV ordering, without mixing enhanced global
    // barriers with the legacy scratch transitions on this command list.
    auto order=UavBarrier(nullptr);
    Barriers(self,1,&order);
    constexpr auto u=D3D12_RESOURCE_STATE_UNORDERED_ACCESS,c=D3D12_RESOURCE_STATE_COMMON;
    constexpr auto ia=D3D12_RESOURCE_STATE_INDEX_BUFFER,ind=D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT;
    D3D12_RESOURCE_BARRIER before[]={Transition(w.args,c,u),Transition(w.indices,c,u),Transition(w.ctrl,c,u)};
    Barriers(self,3,before);
    CL_ORIG(t_clSetComputeRootSignature,Hk_ClSetComputeRootSignature)(self,w.gateRS);
    UINT data[]={limit,count?1u:0u,one?96u:48u,0,0,0};
    CL_ORIG(t_clSetRoot[4],Hk_CSetCN)(self,0,3,data,0);
    auto va=args->GetGPUVirtualAddress()+off;
    CL_ORIG(t_clSetRoot[8],Hk_CSetSrv)(self,1,va);
    CL_ORIG(t_clSetRoot[8],Hk_CSetSrv)(self,2,count?count->GetGPUVirtualAddress()+co:va);
    CL_ORIG(t_clSetRoot[10],Hk_CSetUav)(self,3,w.ctrl->GetGPUVirtualAddress());
    CL_ORIG(t_clSetRoot[10],Hk_CSetUav)(self,4,w.args->GetGPUVirtualAddress());
    PhaseTimer t(self,s,GateTime);
    SetPso(self,one?w.singleGate:w.gate);self->Dispatch(1,1,1);
    auto sync=UavBarrier(w.args);
    D3D12_RESOURCE_BARRIER mid[]={sync,Transition(w.ctrl,u,ind)};Barriers(self,2,mid);
    auto ei=CL_ORIG(t_clExecuteIndirect,Hk_ClExecuteIndirect);
    BindAsCompute(self,e->preRs,s->gfx);
    CL_ORIG(t_clSetRoot[10],Hk_CSetUav)(self,e->preUav,w.args->GetGPUVirtualAddress());
    t.next(FilterTime);
    SetPso(self,one?e->preCS:e->mapCS);ei(self,w.dispatch,1,w.ctrl,0,nullptr,0);Barriers(self,1,&sync);
    CL_ORIG(t_clSetComputeRootSignature,Hk_ClSetComputeRootSignature)(self,w.rs);
    CL_ORIG(t_clSetRoot[4],Hk_CSetCN)(self,0,6,data,0);
    CL_ORIG(t_clSetRoot[10],Hk_CSetUav)(self,1,w.args->GetGPUVirtualAddress());
    CL_ORIG(t_clSetRoot[10],Hk_CSetUav)(self,2,w.indices->GetGPUVirtualAddress());
    t.next(PrefixTime);
    SetPso(self,w.dynOffsets);if(one)ei(self,w.dispatch,1,w.ctrl,16,nullptr,0);else self->Dispatch(1,1,1);Barriers(self,1,&sync);
    t.next(ScatterTime);
    SetPso(self,one?w.localScatter:w.dynScatter);ei(self,w.dispatch,1,w.ctrl,0,nullptr,0);
    D3D12_RESOURCE_BARRIER after[]={Transition(w.args,u,ind),Transition(w.indices,u,ia)};
    Barriers(self,2,after);
    D3D12_INDEX_BUFFER_VIEW view={w.indices->GetGPUVirtualAddress(),2048*384*4,DXGI_FORMAT_R32_UINT};
    CL_ORIG(t_clIASetIndexBuffer,Hk_ClIASetIndexBuffer)(self,&view);
    if(e->cutoutBatch)LOG_N(16,"Cutout GPU gate submitted shadow=%d limit=%u counted=%d",int(e->routeClass==4),limit,int(count!=nullptr));
    t.next(IndexedTime);
    SetPso(self,e->preVS);ei(self,w.sig,1,w.args,4202496,nullptr,0);
    CL_ORIG(t_clIASetIndexBuffer,Hk_ClIASetIndexBuffer)(self,s->hasIb?&s->ib:nullptr);
    t.next(FallbackTime);
    SetPso(self,e->corner);ei(self,sig,limit,args,off,w.ctrl,12);
    if(s->cmp.rs)BindAsCompute(self,s->cmp.rs,s->cmp);
    D3D12_RESOURCE_BARRIER end[]={Transition(w.args,ind,c),Transition(w.indices,ia,c),Transition(w.ctrl,ind,c)};
    Barriers(self,3,end);
    if(one)LOG_N(16,"Single Corner submitted %s threshold=96",e->ps.c_str());
    LOG_N(32,"PreCorner indirect gate ps=%s max=%u count=%u",e->ps.c_str(),limit,count?1:0);
    return true;
}
