// One dispatch may consume distinct geometry only if every parameter
// visible to the original pixel shader is identical. Descriptors and
// resource writes are packet boundaries. Only replay can group slots.
static bool SameMaterial(const ClState::SceneRecord& a,const ClState::SceneRecord& b){
    if(a.roots.size()>64 || b.roots.size()>64)return false;
    // Distinct mesh programs can supply the same material kernel. Only
    // share the compute phase. Raster phases retain each original PSO.
    if(a.e!=b.e && (!a.e->matRoot || a.e->matRoot!=b.e->matRoot ||
       a.e->rs!=b.e->rs || a.e->pixelMask!=b.e->pixelMask ||
       a.e->matWide!=b.e->matWide || a.e->matDense!=b.e->matDense ||
       a.e->materialCode.size()!=32 || a.e->materialCode!=b.e->materialCode))return false;
    const auto mask=a.e->pixelMask;
    // Ignore trailing graphics-only bindings. Never reuse missing compute inputs.
    for(size_t i=0;i<64 && (mask>>i);++i){
        if(!(mask&(1ull<<i)))continue;
        if(i>=a.roots.size() || i>=b.roots.size() || !RootArgEq(a.roots[i],b.roots[i]))return false;
    }
    return true;
}
// Hash is only a shortlist. SameMaterial still checks every live root and shader.
static UINT MaterialBucket(const ClState::SceneRecord& r){
    UINT64 h=uintptr_t(r.e->matRoot);
    auto mask=r.e->pixelMask;
    for(size_t i=0;i<r.roots.size() && i<64 && (mask>>i);++i){
        if(!(mask&(1ull<<i)))continue;
        const auto& a=r.roots[i];
        h=route::mix(h,a.value);
        if(!a.consts.empty())h=route::mix(h,a.consts[0]);
    }
    return UINT((h^(h>>32))&63u);
}
// Execute inside the material half of one packet, with the original vertex
// shader, draw range, raster state and pixel-stage bindings still current.
template<class Issue> static void RunMaterial(List* self,ClState* s,const ClState::SceneRecord& r,Issue issue){
    UINT timer=GpBegin(self,s,r.label,MatCapture,true);
    auto e=r.e;auto& m=realMaterials;
    auto u=D3D12_RESOURCE_STATE_UNORDERED_ACCESS,c=D3D12_RESOURCE_STATE_COMMON;
    auto ps=D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,ind=D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT;
    auto addr=m.data->GetGPUVirtualAddress();
    auto bind=ORIG(visTargets,self,BindRT);
    auto rt=s->visRT->GetCPUDescriptorHandleForHeapStart(),ds=s->visDS->GetCPUDescriptorHandleForHeapStart();
    auto sync=UavBarrier(m.data);
    D3D12_RESOURCE_BARRIER start[]={Transition(m.data,c,u),Transition(m.commands,c,u)};
    Barriers(self,2,start);
    CL_ORIG(t_clSetComputeRootSignature,Hk_ClSetComputeRootSignature)(self,bins.rs);
    CL_ORIG(t_clSetRoot[10],Hk_CSetUav)(self,1,addr);
    CL_ORIG(t_clSetRoot[10],Hk_CSetUav)(self,2,m.commands->GetGPUVirtualAddress());
    SetPso(self,m.clear);self->Dispatch(1,1,1);Barriers(self,1,&sync);
    bind(self,0,nullptr,FALSE,&ds);
    CL_ORIG(t_clSetRoot[11],Hk_GSetUav)(self,e->matUav,addr);
    issue(true);
    Barriers(self,1,&sync);
    GpEnd(self,timer);timer=GpBegin(self,s,r.label,MatCompute,true);
    SetPso(self,e->matWide?m.prepareWide:m.prepare);self->Dispatch(1,1,1);
    auto cmd=Transition(m.commands,u,ind);Barriers(self,1,&cmd);
    // Rebind the actual material's root constants, tables, static samplers
    // and GPU addresses. VS-only root slots are placeholders in matRoot.
    CL_ORIG(t_clSetComputeRootSignature,Hk_ClSetComputeRootSignature)(self,e->matRoot);
    for(UINT i=0;i<r.roots.size() && i<64;++i){
        if(!(e->pixelMask&(1ull<<i)))continue;
        const auto& a=r.roots[i];
        switch(a.kind){
        case RootArg::Consts:if(!a.consts.empty())CL_ORIG(t_clSetRoot[4],Hk_CSetCN)(self,i,UINT(a.consts.size()),a.consts.data(),0);break;
        case RootArg::Table:CL_ORIG(t_clSetRoot[0],Hk_CSetTable)(self,i,D3D12_GPU_DESCRIPTOR_HANDLE{a.value});break;
        case RootArg::Srv:CL_ORIG(t_clSetRoot[8],Hk_CSetSrv)(self,i,a.value);break;
        case RootArg::Cbv:CL_ORIG(t_clSetRoot[6],Hk_CSetCbv)(self,i,a.value);break;
        case RootArg::Uav:CL_ORIG(t_clSetRoot[10],Hk_CSetUav)(self,i,a.value);break;
        default:break;
        }
    }
    CL_ORIG(t_clSetRoot[10],Hk_CSetUav)(self,e->matUav,addr);
    SetPso(self,e->shadeQuad);
    CL_ORIG(t_clExecuteIndirect,Hk_ClExecuteIndirect)(self,bins.dispatch,1,m.commands,0,nullptr,0);
    D3D12_RESOURCE_BARRIER back[]={Transition(m.data,u,ps),Transition(m.commands,ind,c)};
    Barriers(self,2,back);
    GpEnd(self,timer);timer=GpBegin(self,s,r.label,MatReplay,true);
    if(s->cmp.rs)BindAsCompute(self,s->cmp.rs,s->cmp);
    bind(self,s->visTargetCount,&rt,TRUE,&ds);
    CL_ORIG(t_clSetRoot[9],Hk_GSetSrv)(self,e->matSrv,addr);
    issue(false);
    auto end=Transition(m.data,ps,c);Barriers(self,1,&end);
    GpEnd(self,timer);
    static std::atomic<UINT64> calls{0};auto n=calls.fetch_add(1,std::memory_order_relaxed)+1;
    if(!(n&(n-1)))Log("Compute material submitted batches=%llu ms=%s ps=%s indirect=%d",n,e->ms.c_str(),e->ps.c_str(),int(r.sig!=nullptr));
}
