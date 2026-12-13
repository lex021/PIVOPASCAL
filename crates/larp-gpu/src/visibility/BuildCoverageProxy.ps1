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
    // Keep original targets bound, disable writes. Same VS, same alpha test,
    // no primitive replay across state changes. Only allow idempotent depth.
    static const bool enabled=[](){
        char v[4]={};return GetEnvironmentVariableA("LARP_HYBRID_COVERAGE",v,sizeof(v))==1 && v[0]=='1';
    }();
    std::vector<char> coverage;
    if(enabled && !precached && g_batch.load() &&
       ReadFileBytes(g_dir+L"visibility\\"+Widen(e->ms+"_"+e->ps)+L".depth.dxil",coverage)) {
        auto make=[&](){
            StreamBuilder pass;
            pass.raw(e->baseStream.data(),e->baseStream.size());
            if(int bias=PrepassBias(e)) BiasStream(pass.buf,-bias);
            auto desc=pass.desc();
            StreamView view(&desc);
            if(!view.ok)return;
            using T=D3D12_PIPELINE_STATE_SUBOBJECT_TYPE;
            auto bl=view.find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_BLEND);
            auto ds=view.find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL);
            auto rt=view.find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RENDER_TARGET_FORMATS);
            auto sm=view.find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_SAMPLE_DESC);
            if(!bl||!ds||!rt||!sm)return;
            auto& depth=((const SubObj<D3D12_DEPTH_STENCIL_DESC>*)ds->ptr)->inner;
            if(!depth.DepthEnable || depth.DepthWriteMask!=D3D12_DEPTH_WRITE_MASK_ALL ||
               (depth.DepthFunc!=D3D12_COMPARISON_FUNC_GREATER_EQUAL && depth.DepthFunc!=D3D12_COMPARISON_FUNC_LESS_EQUAL))return;
            auto keeps=[](D3D12_DEPTH_STENCILOP_DESC f){
                return f.StencilFailOp==D3D12_STENCIL_OP_KEEP && f.StencilDepthFailOp==D3D12_STENCIL_OP_KEEP && f.StencilPassOp==D3D12_STENCIL_OP_KEEP;
            };
            if(depth.StencilEnable && depth.StencilWriteMask && (!keeps(depth.FrontFace)||!keeps(depth.BackFace)))return;
            if(((const SubObj<D3D12_RT_FORMAT_ARRAY>*)rt->ptr)->inner.NumRenderTargets!=3 ||
               ((const SubObj<DXGI_SAMPLE_DESC>*)sm->ptr)->inner.Count!=1)return;
            auto& blend=((SubObj<D3D12_BLEND_DESC>*)bl->ptr)->inner;
            if(blend.AlphaToCoverageEnable)return;
            for(int i=0;i<(blend.IndependentBlendEnable?3:1);++i){
                auto& t=blend.RenderTarget[i];if(t.BlendEnable||t.LogicOpEnable)return;
                t.RenderTargetWriteMask=0;
            }
            pass.add(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PS,D3D12_SHADER_BYTECODE{coverage.data(),coverage.size()});
            pass.add(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_VS,D3D12_SHADER_BYTECODE{vsBytes.data(),vsBytes.size()});
            pass.add(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PRIMITIVE_TOPOLOGY,D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE);
            auto stream=pass.desc();
            auto result=ORIG(t_devCreatePipelineState,dev,HRESULT(STDMETHODCALLTYPE*)(ID3D12Device2*,const D3D12_PIPELINE_STATE_STREAM_DESC*,REFIID,void**))(dev,&stream,IID_PPV_ARGS(&e->coverage));
            if(FAILED(result))e->coverage=nullptr;
        };
        make();
        LOG_N(100,"Hybrid coverage %s %s",e->ps.c_str(),e->coverage?"ready":"fallback");
    }
'@
ReplaceOnce '    void reset(ID3D12PipelineState* p) {' "    bool visibilityBlocked=false;`n    void reset(ID3D12PipelineState* p) {`n        visibilityBlocked=false;"
# A BeginQuery or BeginRenderPass disqualifies the remainder of this list.
ReplaceOnce "            FlushBatch(self, s);`n        }`n    }`n    return OrigFor(t_gen[slot], self);" "            FlushBatch(self, s);`n        }`n        if(slot==52||slot==68)s->visibilityBlocked=true;`n    }`n    return OrigFor(t_gen[slot], self);"
foreach($call in @('((DrawIdxFn)ClVt(self, kClDrawIndexedInstanced))(self, ng * e->maxPrims * 3, 1, 0, 0, 0);','((DrawIdxFn)ClVt(self, kClDrawIndexedInstanced))(self, draw, 1, 0, 0, 0);','ei(self, g_emu.drawIndexedSig, 1, g_emu.scratch, kDrawArgs, args, off);')){
 ReplaceOnce $call @"
if(e->coverage && !s->visibilityBlocked){
            SetPso(self,e->coverage);
            $call
            SetPso(self,e->gfx);
            LOG_N(8,"Hybrid coverage executed %s",e->ps.c_str());
        }
        $call
"@
}
[IO.File]::WriteAllText($Destination,$s)
