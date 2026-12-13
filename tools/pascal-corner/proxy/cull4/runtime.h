struct MeshletFilter {
    ID3D12Resource* data=nullptr;
    ID3D12PipelineState *reset=nullptr,*mark=nullptr,*compact=nullptr;
    UINT threshold=0;
    bool init(ID3D12Device* d){
        char env[16]={};
        auto n=GetEnvironmentVariableA("LARP_MESHLET_FILTER",env,sizeof(env));
        if(!n||n>=sizeof(env)||!bins.ready||!bins.tileSig)return false;
        threshold=UINT(strtoul(env,nullptr,10));if(!threshold||threshold>64)return false;
        D3D12_FEATURE_DATA_D3D12_OPTIONS1 feat={};
        if(FAILED(d->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS1,&feat,sizeof(feat)))||
           !feat.WaveOps||feat.WaveLaneCountMin!=32||feat.WaveLaneCountMax!=32)return false;
        auto create=[&](const wchar_t* name,ID3D12PipelineState** pp){
            std::vector<char> code;
            if(!ReadFileBytes(g_dir+L"world\\cull4\\"+name+L".dxil",code))return false;
            D3D12_COMPUTE_PIPELINE_STATE_DESC c={};c.pRootSignature=bins.rs;c.CS={code.data(),code.size()};
            return SUCCEEDED(d->CreateComputePipelineState(&c,IID_PPV_ARGS(pp)));
        };
        if(!create(L"Reset",&reset)||!create(L"Mark",&mark)||!create(L"Compact",&compact))return false;
        D3D12_HEAP_PROPERTIES heap={};heap.Type=D3D12_HEAP_TYPE_DEFAULT;heap.CreationNodeMask=heap.VisibleNodeMask=1;
        auto desc=bins.args->GetDesc();desc.Width=2113792+64*8192;
        return SUCCEEDED(d->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,nullptr,IID_PPV_ARGS(&data)));
    }
};
