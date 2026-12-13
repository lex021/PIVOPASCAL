param([string]$ProxySource,[string]$Destination)
$ErrorActionPreference='Stop'
$s=[IO.File]::ReadAllText($ProxySource).Replace("`r","")
function ReplaceOnce([string]$old,[string]$new){
 if([regex]::Matches($script:s,[regex]::Escape($old)).Count -ne 1){throw "Unexpected proxy source $old"}
 $script:s=$script:s.Replace($old,$new)
}
ReplaceOnce '    ID3D12PipelineState* gfx = nullptr;' "    ID3D12PipelineState* coverage = nullptr;`n    ID3D12PipelineState* gfx = nullptr;"
ReplaceOnce '    e->gfx = gfx;' @'
    e->gfx = gfx;
    // The pair whitelist avoids I/O on unrelated shaders.
    static const bool enabled=[](){
        char v[4]={};return GetEnvironmentVariableA("LARP_VISIBILITY_BUFFER",v,sizeof(v))==1 && v[0]=='1';
    }();
    static const char* pairs[]={
        "62c97b842526bd40d335206e5366d44d_eca78b5425087753e5827ccda99bd65a",
        "78b00115d3769362345f9a28fbd0b96e_9acd0137cc7bf263d1b8dc3395be8433",
        "41ef05410ee3dd736960acc90a405e22_e4d672e3afc6f929989c62da9a55d4f5",
        "b280dc1cccd0e3c28deebac9b4e28f8b_eac16658bd2b054b3a6bcad970868157",
        "92ed4e2b7ceea65d4eea8e451758265c_0a49d85b640555128b057957d174cfeb",
        "7695bb55caca3c62e3d04ef2929a4d8a_52a4aaae34be58fb4df6428dd183b87e",
        "0a8e78163f4e4b86a6e41e9e95689002_bcc930ec7f898e6cf7bfbf2074a109cb",
        "ee161b4182fda177436db148ea5502da_48c91a8b55ffb7540b2ff1e1b1587833",
        "78b00115d3769362345f9a28fbd0b96e_024645d31d01754dd782389d7c66136d",
    };
    if(enabled && !precached && g_batch.load() && std::any_of(std::begin(pairs),std::end(pairs),
        [&](const char* pair){return e->ms.size()==32 && e->ms.compare(0,32,pair,32)==0 && e->ps==pair+33;})){
        auto eligible=[&]()->bool{
            StreamBuilder pass;
            pass.raw(e->baseStream.data(),e->baseStream.size());
            if(int bias=PrepassBias(e)) BiasStream(pass.buf,-bias);
            auto desc=pass.desc();
            StreamView view(&desc);
            if(!view.ok)return false;
            auto bl=view.find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_BLEND);
            auto ds=view.find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL);
            auto rt=view.find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RENDER_TARGET_FORMATS);
            auto sm=view.find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_SAMPLE_DESC);
            if(!bl||!rt||!sm){LOG_N(12,"Visibility missing state blend=%d rt=%d sample=%d",!!bl,!!rt,!!sm);return false;}
            D3D12_DEPTH_STENCIL_DESC depth{};
            if(ds)depth=((const SubObj<D3D12_DEPTH_STENCIL_DESC>*)ds->ptr)->inner;
            else{
                auto ds1=view.find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL1);
                if(!ds1)return false;
                const auto& d=((const SubObj<D3D12_DEPTH_STENCIL_DESC1>*)ds1->ptr)->inner;
                if(d.DepthBoundsTestEnable)return false;
                depth.DepthEnable=d.DepthEnable;depth.DepthWriteMask=d.DepthWriteMask;depth.DepthFunc=d.DepthFunc;
                depth.StencilReadMask=d.StencilReadMask;depth.StencilEnable=d.StencilEnable;depth.StencilWriteMask=d.StencilWriteMask;
                depth.FrontFace=d.FrontFace;depth.BackFace=d.BackFace;
            }
            auto front=depth.FrontFace, back=depth.BackFace;
            if(((const SubObj<D3D12_RT_FORMAT_ARRAY>*)rt->ptr)->inner.NumRenderTargets==3)
                LOG_N(32,"Visibility state %s depth=%u write=%u stencil=%u mask=%u read=%u front=%u/%u/%u/%u back=%u/%u/%u/%u",
                    e->ps.c_str(),depth.DepthFunc,depth.DepthWriteMask,depth.StencilEnable,depth.StencilWriteMask,depth.StencilReadMask,
                    front.StencilFunc,front.StencilFailOp,front.StencilDepthFailOp,front.StencilPassOp,
                    back.StencilFunc,back.StencilFailOp,back.StencilDepthFailOp,back.StencilPassOp);
            if(!depth.DepthEnable || depth.DepthWriteMask!=D3D12_DEPTH_WRITE_MASK_ALL ||
               (depth.DepthFunc!=D3D12_COMPARISON_FUNC_GREATER_EQUAL && depth.DepthFunc!=D3D12_COMPARISON_FUNC_LESS_EQUAL))return false;
            // The ID pass alone runs the original stencil tests and updates.
            // Re-testing NOT_EQUAL after REPLACE would reject the winner.
            const UINT targets=((const SubObj<D3D12_RT_FORMAT_ARRAY>*)rt->ptr)->inner.NumRenderTargets;
            if((targets!=3 && targets!=6) ||
               ((const SubObj<DXGI_SAMPLE_DESC>*)sm->ptr)->inner.Count!=1)return false;
            auto& blend=((SubObj<D3D12_BLEND_DESC>*)bl->ptr)->inner;
            if(blend.AlphaToCoverageEnable)return false;
            for(UINT i=0;i<(blend.IndependentBlendEnable?targets:1u);++i){
                auto& t=blend.RenderTarget[i];if(t.BlendEnable||t.LogicOpEnable)return false;
            }
            return true;
        };
        if(eligible()){
            std::vector<char> ids,material;
            auto base=g_dir+L"visibility\\"+Widen(e->ms+"_"+e->ps);
            if(ReadFileBytes(base+L".ids.dxil",ids)&&ReadFileBytes(base+L".resolve.dxil",material)){
                auto create=[&](std::vector<char>& code,bool first,ID3D12PipelineState** dest){
                    StreamBuilder builder;
                    builder.raw(e->baseStream.data(),e->baseStream.size());
                    if(int bias=PrepassBias(e)) BiasStream(builder.buf,-bias);
                    if(!first){
                        auto tmp=builder.desc(); StreamView resolve(&tmp);
                        if(!resolve.ok)return;
                        auto readonlyDepth=[](auto& d){
                            d.StencilEnable=FALSE;
                            d.StencilWriteMask=0;
                            d.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ZERO;
                        };
                        if(auto ds=resolve.find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL))
                            readonlyDepth(((SubObj<D3D12_DEPTH_STENCIL_DESC>*)ds->ptr)->inner);
                        else if(auto ds1=resolve.find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL1))
                            readonlyDepth(((SubObj<D3D12_DEPTH_STENCIL_DESC1>*)ds1->ptr)->inner);
                        else return;
                    }
                    if(first){
                        auto tmp=builder.desc();StreamView view(&tmp);
                        auto rt=view.find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RENDER_TARGET_FORMATS);
                        auto bl=view.find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_BLEND);
                        if(!rt||!bl)return;
                        auto& targets=((SubObj<D3D12_RT_FORMAT_ARRAY>*)rt->ptr)->inner;
                        targets={};targets.NumRenderTargets=1;targets.RTFormats[0]=DXGI_FORMAT_R32_UINT;
                        auto& blend=((SubObj<D3D12_BLEND_DESC>*)bl->ptr)->inner;
                        blend.IndependentBlendEnable=FALSE;blend.RenderTarget[0].RenderTargetWriteMask=15;
                    }
                    builder.add(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PS,D3D12_SHADER_BYTECODE{code.data(),code.size()});
                    builder.add(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_VS,D3D12_SHADER_BYTECODE{vsBytes.data(),vsBytes.size()});
                    builder.add(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PRIMITIVE_TOPOLOGY,D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE);
                    auto stream=builder.desc();
                    HRESULT result=ORIG(t_devCreatePipelineState,dev,HRESULT(STDMETHODCALLTYPE*)(ID3D12Device2*,const D3D12_PIPELINE_STATE_STREAM_DESC*,REFIID,void**))(dev,&stream,IID_PPV_ARGS(dest));
                    if(FAILED(result))*dest=nullptr;
                };
                create(ids,true,&e->idPass);
                if(e->idPass)create(material,false,&e->materialPass);
                if(!e->materialPass&&e->idPass){e->idPass->Release();e->idPass=nullptr;}
                Log("Visibility pair %s %s",e->ps.c_str(),e->materialPass?"ready":"fallback");
            }
        }
        else LOG_N(32,"Visibility state fallback %s",e->ps.c_str());
    }
'@
ReplaceOnce '    void reset(ID3D12PipelineState* p) {' "    bool visibilityBlocked=false;`n    void reset(ID3D12PipelineState* p) {`n        visibilityBlocked=false;"
# A BeginQuery or BeginRenderPass disqualifies the remainder of this list.
ReplaceOnce "            FlushBatch(self, s);`n        }`n    }`n    return OrigFor(t_gen[slot], self);" "            FlushBatch(self, s);`n        }`n        if(slot==52||slot==68)s->visibilityBlocked=true;`n    }`n    return OrigFor(t_gen[slot], self);"
ReplaceOnce 'struct ClState {' @'
// One ID surface on the same graphics queue as the proxy's shared scratch.
// Every draw clears its own rectangle and restores PIXEL_SHADER_RESOURCE.
struct VisibilitySurface {
    ID3D12Device* device=nullptr;
    ID3D12Resource* ids=nullptr;
    ID3D12Resource* shadow=nullptr;
    D3D12_CPU_DESCRIPTOR_HANDLE shadowRT{};
    ID3D12DescriptorHeap* rtv=nullptr;
    D3D12_CPU_DESCRIPTOR_HANDLE handle{};
    std::atomic<ID3D12DescriptorHeap*> heap{nullptr};
    UINT step=0;
};
static VisibilitySurface visibilitySurface;
static constexpr UINT visWidth=1920,visHeight=1080;
extern "C" UINT WINAPI MeshemuVisibility(ID3D12DescriptorHeap* heap, UINT index){
    static std::mutex lock;
    std::lock_guard<std::mutex> guard(lock);
    auto& v=visibilitySurface;
    if(!heap || index!=606785 || !g_batch.load())return 0;
    if(v.heap.load())return v.heap.load()==heap;
    auto hd=heap->GetDesc();
    if(hd.NumDescriptors<=index || hd.Type!=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV ||
        !(hd.Flags&D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE))return 0;
    ID3D12Device* dev=nullptr;
    if(FAILED(heap->GetDevice(IID_PPV_ARGS(&dev))))return 0;
    D3D12_RESOURCE_DESC tex{};
    tex.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;tex.Width=visWidth;tex.Height=visHeight;
    tex.DepthOrArraySize=tex.MipLevels=tex.SampleDesc.Count=1;
    tex.Format=DXGI_FORMAT_R32_UINT;tex.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    D3D12_HEAP_PROPERTIES prop{};prop.Type=D3D12_HEAP_TYPE_DEFAULT;prop.CreationNodeMask=prop.VisibleNodeMask=1;
    D3D12_CLEAR_VALUE clear{};clear.Format=tex.Format;
    D3D12_DESCRIPTOR_HEAP_DESC desc{};desc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;desc.NumDescriptors=2;
    if(FAILED(dev->CreateCommittedResource(&prop,D3D12_HEAP_FLAG_NONE,&tex,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
        &clear,IID_PPV_ARGS(&v.ids)))){dev->Release();return 0;}
    if(FAILED(dev->CreateDescriptorHeap(&desc,IID_PPV_ARGS(&v.rtv)))){
        v.ids->Release();v.ids=nullptr;dev->Release();return 0;
    }
    v.handle=v.rtv->GetCPUDescriptorHandleForHeapStart();
    dev->CreateRenderTargetView(v.ids,nullptr,v.handle);
    auto srv=heap->GetCPUDescriptorHandleForHeapStart();
    srv.ptr+=SIZE_T(index)*dev->GetDescriptorHandleIncrementSize(hd.Type);
    dev->CreateShaderResourceView(v.ids,nullptr,srv);
    v.step=dev->GetDescriptorHandleIncrementSize(desc.Type);
    tex.Width=1536;tex.Height=6144;
    if(SUCCEEDED(dev->CreateCommittedResource(&prop,D3D12_HEAP_FLAG_NONE,&tex,D3D12_RESOURCE_STATE_RENDER_TARGET,
        nullptr,IID_PPV_ARGS(&v.shadow)))){
        v.shadowRT.ptr=v.handle.ptr+v.step;
        dev->CreateRenderTargetView(v.shadow,nullptr,v.shadowRT);
        Log("Visibility shadow atlas ready");
    }
    v.device=dev;heap->AddRef();v.heap.store(heap);
    Log("Visibility R32_UINT ready, slot %u",index);
    return 1;
}

struct ClState {
    bool visBound=false,visTargetsValid=false;
    UINT visTargetCount=0;
    ID3D12DescriptorHeap* visRT=nullptr;
    ID3D12DescriptorHeap* visDS=nullptr;
'@
ReplaceOnce '    ID3D12PipelineState* coverage = nullptr;' '    std::atomic<UINT64> visibilityCount{0}; ID3D12PipelineState *idPass=nullptr,*materialPass=nullptr,*cornerId=nullptr,*cornerMaterial=nullptr,*shadowPass=nullptr;'
ReplaceOnce '        visibilityBlocked=false;' '        visibilityBlocked=visBound=visTargetsValid=false;'
ReplaceOnce 'static void FlushBatch(List* self, ClState* s) {' @'
static SlotTab visHeaps,visTargets;
using BindRT=void(STDMETHODCALLTYPE*)(List*,UINT,const D3D12_CPU_DESCRIPTOR_HANDLE*,BOOL,const D3D12_CPU_DESCRIPTOR_HANDLE*);
static void STDMETHODCALLTYPE VisibilityHeaps(List* l,UINT count,ID3D12DescriptorHeap* const* heaps){
    FlushIfPending(l,28);
    auto s=Cl(l);
    auto h=visibilitySurface.heap.load();
    s->visBound=false;
    for(UINT i=0;h && i<count;++i)if(heaps[i]==h)s->visBound=true;
    ORIG(visHeaps,l,decltype(&VisibilityHeaps))(l,count,heaps);
}
static void STDMETHODCALLTYPE VisibilityTargets(List* l,UINT count,const D3D12_CPU_DESCRIPTOR_HANDLE* rt,BOOL contiguous,const D3D12_CPU_DESCRIPTOR_HANDLE* ds){
    FlushIfPending(l,46);
    auto s=Cl(l);
    s->visTargetsValid=false;
    auto& v=visibilitySurface;
    if(v.heap.load() && v.shadow && count==0 && ds && ds->ptr && !s->visibilityBlocked){
        D3D12_DESCRIPTOR_HEAP_DESC hd{};
        hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_DSV;hd.NumDescriptors=1;
        if(!s->visDS)v.device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&s->visDS));
        if(s->visDS){
            v.device->CopyDescriptorsSimple(1,s->visDS->GetCPUDescriptorHandleForHeapStart(),*ds,hd.Type);
            s->visTargetCount=0;s->visTargetsValid=true;
        }
    }
    if(v.heap.load() && (count==3||count==6) && ds && ds->ptr && rt && !s->visibilityBlocked){
        D3D12_DESCRIPTOR_HEAP_DESC hd{};
        hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;hd.NumDescriptors=6;
        if(!s->visRT)v.device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&s->visRT));
        hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_DSV;hd.NumDescriptors=1;
        if(!s->visDS)v.device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&s->visDS));
        if(s->visRT && s->visDS){
            auto dst=s->visRT->GetCPUDescriptorHandleForHeapStart();
            if(contiguous)v.device->CopyDescriptorsSimple(count,dst,rt[0],D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
            else for(UINT i=0;i<count;i++){
                v.device->CopyDescriptorsSimple(1,dst,rt[i],D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
                dst.ptr+=v.step;
            }
            v.device->CopyDescriptorsSimple(1,s->visDS->GetCPUDescriptorHandleForHeapStart(),*ds,hd.Type);
            s->visTargetCount=count;s->visTargetsValid=true;
        }
    }
    ORIG(visTargets,l,BindRT)(l,count,rt,contiguous,ds);
}
template<class Draw> static void VisibilityDraw(List* l,ClState* s,EmuPso* e,
    const ClState::Raster& raster,UINT workload,Draw draw,bool corner=false){
    if(s->visTargetsValid && s->visTargetCount==0){
        auto& surface=visibilitySurface;
        if(!corner || !e->shadowPass || !surface.shadow || s->visibilityBlocked ||
            raster.nvp!=1 || raster.vp[0].TopLeftX<0 || raster.vp[0].TopLeftY<0 ||
            raster.vp[0].TopLeftX+raster.vp[0].Width>1536 ||
            raster.vp[0].TopLeftY+raster.vp[0].Height>6144){draw();return;}
        auto depth=s->visDS->GetCPUDescriptorHandleForHeapStart();
        auto bind=ORIG(visTargets,l,BindRT);
        bind(l,1,&surface.shadowRT,TRUE,&depth);
        SetPso(l,e->shadowPass);draw();
        bind(l,0,nullptr,FALSE,&depth);
        SetPso(l,e->corner);
        auto n=1+e->visibilityCount.fetch_add(1,std::memory_order_relaxed);
        if(!(n&(n-1)))Log("Visibility shadow executed %llu, ps=%s",(unsigned long long)n,e->ps.c_str());
        return;
    }
    auto material=corner?e->cornerMaterial:e->materialPass;
    static const UINT threshold=[](){
        char val[16]={};
        auto n=GetEnvironmentVariableA("LARP_VISIBILITY_MIN_INDICES",val,sizeof(val));
        return n && n<sizeof(val)?(UINT)strtoul(val,nullptr,10):65536u;
    }();
    if(!workload||!material||!s->visBound||!s->visTargetsValid||s->visibilityBlocked||
       workload<threshold||raster.nvp!=1||raster.nsc!=1){draw();return;}
    auto& vp=raster.vp[0];auto rect=raster.sc[0];
    if(vp.TopLeftX!=0||vp.TopLeftY!=0||vp.Width>visWidth||vp.Height>visHeight||
       rect.left<0||rect.top<0||rect.right>LONG(visWidth)||rect.bottom>LONG(visHeight)||
       rect.right<=rect.left||rect.bottom<=rect.top){draw();return;}
    auto& v=visibilitySurface;
    auto rt=s->visRT->GetCPUDescriptorHandleForHeapStart();
    auto ds=s->visDS->GetCPUDescriptorHandleForHeapStart();
    auto bind=ORIG(visTargets,l,BindRT);
    auto b=Transition(v.ids,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
    Barriers(l,1,&b);
    const float black[4]={};
    using Clear=void(STDMETHODCALLTYPE*)(List*,D3D12_CPU_DESCRIPTOR_HANDLE,const FLOAT*,UINT,const D3D12_RECT*);
    ((Clear)OrigFor(t_gen[48],l))(l,v.handle,black,1,&rect);
    bind(l,1,&v.handle,TRUE,&ds);
    SetPso(l,corner?e->cornerId:e->idPass);draw();
    bind(l,s->visTargetCount,&rt,TRUE,&ds);
    std::swap(b.Transition.StateBefore,b.Transition.StateAfter);
    Barriers(l,1,&b);
    SetPso(l,material);draw();
    SetPso(l,corner?e->corner:e->gfx);
    auto n=1+e->visibilityCount.fetch_add(1,std::memory_order_relaxed);
    if(!(n&(n-1)))Log("Visibility material executed %llu, ps=%s",(unsigned long long)n,e->ps.c_str());
}

static void FlushBatch(List* self, ClState* s) {
'@
ReplaceOnce '27, 28, 44, 45, 46, 47,' '27, 44, 45, 47,'
ReplaceOnce '        HookSlot(t_clEndQuery, l, kClEndQuery, (void*)&Hk_ClEndQuery);' @'
        HookSlot(visHeaps,l,28,(void*)&VisibilityHeaps);
        HookSlot(visTargets,l,46,(void*)&VisibilityTargets);
        HookSlot(t_clEndQuery, l, kClEndQuery, (void*)&Hk_ClEndQuery);
'@
ReplaceOnce '((DrawIdxFn)ClVt(self, kClDrawIndexedInstanced))(self, ng * e->maxPrims * 3, 1, 0, 0, 0);' 'VisibilityDraw(self,s,e,*applied,ng * e->maxPrims * 3,[&](){((DrawIdxFn)ClVt(self, kClDrawIndexedInstanced))(self, ng * e->maxPrims * 3, 1, 0, 0, 0);});'
ReplaceOnce '((DrawIdxFn)ClVt(self, kClDrawIndexedInstanced))(self, draw, 1, 0, 0, 0);' 'VisibilityDraw(self,s,e,s->ras,draw,[&](){((DrawIdxFn)ClVt(self, kClDrawIndexedInstanced))(self, draw, 1, 0, 0, 0);});'
ReplaceOnce 'ei(self, g_emu.drawIndexedSig, 1, g_emu.scratch, kDrawArgs, args, off);' 'VisibilityDraw(self,s,e,s->ras,0,[&](){ei(self, g_emu.drawIndexedSig, 1, g_emu.scratch, kDrawArgs, args, off);});'
ReplaceOnce '    e->corner = pso;' @'
    // The pair whitelist avoids I/O on unrelated shaders.
    static const bool enabled=[](){
        char v[4]={};return GetEnvironmentVariableA("LARP_VISIBILITY_BUFFER",v,sizeof(v))==1 && v[0]=='1';
    }();
    static const char* pairs[]={
        "9758b90032d9974fd54c5392912edf4a_eca78b5425087753e5827ccda99bd65a",
        "ae397d01ca1c82c49eeb2f628834a115_9acd0137cc7bf263d1b8dc3395be8433",
        "49b7c1c3e84af71e5ea49cf28f25edfb_e4d672e3afc6f929989c62da9a55d4f5",
        "9f032c60b6d2a2f60f58c5b1ef608fee_e4d672e3afc6f929989c62da9a55d4f5",
        "0dd216f3a1a287e0356a40aa30cad343_eac16658bd2b054b3a6bcad970868157",
        "46b8d4c5bd43bb813647d33e52e9f791_0a49d85b640555128b057957d174cfeb",
        "957648872da35fc81f0b99d1b967ad67_52a4aaae34be58fb4df6428dd183b87e",
        "39586338d1ba1f6c91de9501c9f0a5bc_bcc930ec7f898e6cf7bfbf2074a109cb",
        "4cb2a1dfb2b6aeb8ad07113b6f3ecf4c_48c91a8b55ffb7540b2ff1e1b1587833",
        "ae397d01ca1c82c49eeb2f628834a115_024645d31d01754dd782389d7c66136d",
    };
    if(enabled && verts==384 && g_batch.load() && std::any_of(std::begin(pairs),std::end(pairs),
        [&](const char* pair){return e->ms.size()==32 && e->ms.compare(0,32,pair,32)==0 && e->ps==pair+33;})){
        const bool shadow=e->ps=="e4d672e3afc6f929989c62da9a55d4f5";
        auto eligible=[&]()->bool{
            StreamBuilder pass;
            pass.raw(e->baseStream.data(),e->baseStream.size());
            if(int bias=PrepassBias(e)) BiasStream(pass.buf,-bias);
            auto desc=pass.desc();
            StreamView view(&desc);
            if(!view.ok)return false;
            auto bl=view.find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_BLEND);
            auto ds=view.find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL);
            auto rt=view.find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RENDER_TARGET_FORMATS);
            auto sm=view.find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_SAMPLE_DESC);
            if(!bl||!rt||!sm){LOG_N(12,"Visibility missing state blend=%d rt=%d sample=%d",!!bl,!!rt,!!sm);return false;}
            D3D12_DEPTH_STENCIL_DESC depth{};
            if(ds)depth=((const SubObj<D3D12_DEPTH_STENCIL_DESC>*)ds->ptr)->inner;
            else{
                auto ds1=view.find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL1);
                if(!ds1)return false;
                const auto& d=((const SubObj<D3D12_DEPTH_STENCIL_DESC1>*)ds1->ptr)->inner;
                if(d.DepthBoundsTestEnable)return false;
                depth.DepthEnable=d.DepthEnable;depth.DepthWriteMask=d.DepthWriteMask;depth.DepthFunc=d.DepthFunc;
                depth.StencilReadMask=d.StencilReadMask;depth.StencilEnable=d.StencilEnable;depth.StencilWriteMask=d.StencilWriteMask;
                depth.FrontFace=d.FrontFace;depth.BackFace=d.BackFace;
            }
            auto front=depth.FrontFace, back=depth.BackFace;
            if(((const SubObj<D3D12_RT_FORMAT_ARRAY>*)rt->ptr)->inner.NumRenderTargets==3)
                LOG_N(32,"Visibility state %s depth=%u write=%u stencil=%u mask=%u read=%u front=%u/%u/%u/%u back=%u/%u/%u/%u",
                    e->ps.c_str(),depth.DepthFunc,depth.DepthWriteMask,depth.StencilEnable,depth.StencilWriteMask,depth.StencilReadMask,
                    front.StencilFunc,front.StencilFailOp,front.StencilDepthFailOp,front.StencilPassOp,
                    back.StencilFunc,back.StencilFailOp,back.StencilDepthFailOp,back.StencilPassOp);
            if(shadow)return depth.DepthEnable && depth.DepthWriteMask==D3D12_DEPTH_WRITE_MASK_ALL &&
                ((const SubObj<D3D12_RT_FORMAT_ARRAY>*)rt->ptr)->inner.NumRenderTargets==0 &&
                ((const SubObj<DXGI_SAMPLE_DESC>*)sm->ptr)->inner.Count==1;
            if(!depth.DepthEnable || depth.DepthWriteMask!=D3D12_DEPTH_WRITE_MASK_ALL ||
               (depth.DepthFunc!=D3D12_COMPARISON_FUNC_GREATER_EQUAL && depth.DepthFunc!=D3D12_COMPARISON_FUNC_LESS_EQUAL))return false;
            // The ID pass alone runs the original stencil tests and updates.
            // Re-testing NOT_EQUAL after REPLACE would reject the winner.
            const UINT targets=((const SubObj<D3D12_RT_FORMAT_ARRAY>*)rt->ptr)->inner.NumRenderTargets;
            if((targets!=3 && targets!=6) ||
               ((const SubObj<DXGI_SAMPLE_DESC>*)sm->ptr)->inner.Count!=1)return false;
            auto& blend=((SubObj<D3D12_BLEND_DESC>*)bl->ptr)->inner;
            if(blend.AlphaToCoverageEnable)return false;
            for(UINT i=0;i<(blend.IndependentBlendEnable?targets:1u);++i){
                auto& t=blend.RenderTarget[i];if(t.BlendEnable||t.LogicOpEnable)return false;
            }
            return true;
        };
        if(eligible()){
            std::vector<char> ids,material,tagged;
            auto base=g_dir+L"visibility\\"+Widen(e->ms+"_"+e->ps);
            if(ReadFileBytes(base+L".vs.dxil",tagged)&&ReadFileBytes(base+(shadow?L".shadow.dxil":L".ids.dxil"),ids)&&(shadow||ReadFileBytes(base+L".resolve.dxil",material))){
                auto create=[&](std::vector<char>& code,bool first,ID3D12PipelineState** dest){
                    StreamBuilder builder;
                    builder.raw(e->baseStream.data(),e->baseStream.size());
                    if(int bias=PrepassBias(e)) BiasStream(builder.buf,-bias);
                    if(!first){
                        auto tmp=builder.desc(); StreamView resolve(&tmp);
                        if(!resolve.ok)return;
                        auto readonlyDepth=[](auto& d){
                            d.StencilEnable=FALSE;
                            d.StencilWriteMask=0;
                            d.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ZERO;
                        };
                        if(auto ds=resolve.find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL))
                            readonlyDepth(((SubObj<D3D12_DEPTH_STENCIL_DESC>*)ds->ptr)->inner);
                        else if(auto ds1=resolve.find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL1))
                            readonlyDepth(((SubObj<D3D12_DEPTH_STENCIL_DESC1>*)ds1->ptr)->inner);
                        else return;
                    }
                    if(first){
                        auto tmp=builder.desc();StreamView view(&tmp);
                        auto rt=view.find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RENDER_TARGET_FORMATS);
                        auto bl=view.find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_BLEND);
                        if(!rt||!bl)return;
                        auto& targets=((SubObj<D3D12_RT_FORMAT_ARRAY>*)rt->ptr)->inner;
                        targets={};targets.NumRenderTargets=1;targets.RTFormats[0]=DXGI_FORMAT_R32_UINT;
                        auto& blend=((SubObj<D3D12_BLEND_DESC>*)bl->ptr)->inner;
                        blend.IndependentBlendEnable=FALSE;blend.RenderTarget[0].RenderTargetWriteMask=15;
                        blend.RenderTarget[0].BlendEnable=FALSE;blend.RenderTarget[0].LogicOpEnable=FALSE;
                    }
                    builder.add(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PS,D3D12_SHADER_BYTECODE{code.data(),code.size()});
                    builder.add(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_VS,D3D12_SHADER_BYTECODE{tagged.data(),tagged.size()});
                    builder.add(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PRIMITIVE_TOPOLOGY,D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE);
                    auto stream=builder.desc();
                    HRESULT result=ORIG(t_devCreatePipelineState,dev,HRESULT(STDMETHODCALLTYPE*)(ID3D12Device2*,const D3D12_PIPELINE_STATE_STREAM_DESC*,REFIID,void**))(dev,&stream,IID_PPV_ARGS(dest));
                    if(FAILED(result))*dest=nullptr;
                };
                if(shadow){
                    create(ids,true,&e->shadowPass);
                    Log("Visibility shadow PSO %s %s",e->ms.c_str(),e->shadowPass?"ready":"fallback");
                }else{
                create(ids,true,&e->cornerId);
                if(e->cornerId)create(material,false,&e->cornerMaterial);
                if(!e->cornerMaterial&&e->cornerId){e->cornerId->Release();e->cornerId=nullptr;}
                Log("Corner visibility pair %s %s",e->ps.c_str(),e->cornerMaterial?"ready":"fallback");
                }
            }
        }
        else LOG_N(32,"Corner visibility state fallback %s",e->ps.c_str());
    }
    e->corner = pso;
'@
ReplaceOnce '        ((DrawFn)ClVt(self, kClDrawInstanced))(self, e->cornerVerts, x, 0, 0);' @'
        VisibilityDraw(self,s,e,s->ras,x>0xffffff?0:x*e->cornerVerts,[&](){
            ((DrawFn)ClVt(self, kClDrawInstanced))(self, e->cornerVerts, x, 0, 0);
        },true);
'@
ReplaceOnce "                UINT g = GpBegin(self, s, s->label, kGpMesh);`n                orig(self, sig, maxCount, args, argsOff, count, countOff);" @'
                UINT g = GpBegin(self, s, s->label, kGpMesh);
                bool was=t_inEmu;t_inEmu=true;
                VisibilityDraw(self,s,e,s->ras,maxCount==1?~0u:0,[&](){
                    orig(self, sig, maxCount, args, argsOff, count, countOff);
                },true);
                t_inEmu=was;
'@
$keys=[regex]::Matches($s,'"([a-f0-9]{32}_[a-f0-9]{32})"')|ForEach-Object {$_.Groups[1].Value}|Sort-Object -Unique
if(@($keys).Count -ne 19){throw 'Expected 19 unique visibility keys'}
[IO.File]::WriteAllText($Destination,$s)
