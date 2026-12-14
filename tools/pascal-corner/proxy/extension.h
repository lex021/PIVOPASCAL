    ID3D12PipelineState *singleGate=nullptr,*localScatter=nullptr,*gate=nullptr,*dynOffsets=nullptr,*dynScatter=nullptr;
    ID3D12RootSignature *gateRS=nullptr;
    ID3D12CommandSignature *dispatch=nullptr;
    ID3D12Resource *ctrl=nullptr;
    ID3D12PipelineState* scenePack=nullptr;
    bool indirect=false,rangeGate=false,wave32=false;
    bool kernel(ID3D12Device*d,ID3D12RootSignature*root,const void* bytes,size_t size,ID3D12PipelineState** out){
        if(!wave32)return false;
        D3D12_COMPUTE_PIPELINE_STATE_DESC cd={};cd.pRootSignature=root;cd.CS={bytes,size};
        return SUCCEEDED(d->CreateComputePipelineState(&cd,IID_PPV_ARGS(out)));
    }
    bool initIndirect(ID3D12Device*d){
        D3D12_ROOT_PARAMETER1 p[5]={};
        p[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;p[0].Constants={0,0,3};
        for(UINT i=1;i<=4;i++){
            p[i].ParameterType=i<3?D3D12_ROOT_PARAMETER_TYPE_SRV:D3D12_ROOT_PARAMETER_TYPE_UAV;
            p[i].Descriptor={(i-1)%2,0,D3D12_ROOT_DESCRIPTOR_FLAG_DATA_VOLATILE};
        }
        auto blob=Serialize({5,p,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_NONE});
        if(!blob)return false;
        auto hr=d->CreateRootSignature(0,blob->GetBufferPointer(),blob->GetBufferSize(),IID_PPV_ARGS(&gateRS));blob->Release();
        if(FAILED(hr))return false;
        auto make=[&](const wchar_t* name,ID3D12RootSignature* root,ID3D12PipelineState** out){
            std::vector<char> code;
            if(!ReadFileBytes(g_dir+L"world\\live\\"+name+L".dxil",code))return false;
            D3D12_COMPUTE_PIPELINE_STATE_DESC cd={};cd.pRootSignature=root;cd.CS={code.data(),code.size()};
            return SUCCEEDED(d->CreateComputePipelineState(&cd,IID_PPV_ARGS(out)));
        };
        rangeGate=kernel(d,gateRS,kWaveGate,sizeof(kWaveGate),&gate);
        if(!rangeGate && !make(L"Gate",gateRS,&gate))return false;
        if(!kernel(d,rs,kWaveDynamicOffsets,sizeof(kWaveDynamicOffsets),&dynOffsets) &&
           !make(L"DynamicOffsets",rs,&dynOffsets))return false;
        if(!kernel(d,rs,kWaveDynamicScatter,sizeof(kWaveDynamicScatter),&dynScatter) &&
           !make(L"DynamicScatter",rs,&dynScatter))return false;
        if(SceneEnabled()){
            D3D12_COMPUTE_PIPELINE_STATE_DESC cd={};
            cd.pRootSignature=gateRS;cd.CS={kScenePack,sizeof(kScenePack)};
            if(FAILED(d->CreateComputePipelineState(&cd,IID_PPV_ARGS(&scenePack))))scenePack=nullptr;
        }
        if(make(L"Single",gateRS,&singleGate) && !kernel(d,rs,kWaveLocalScatter,sizeof(kWaveLocalScatter),&localScatter))make(L"LocalScatter",rs,&localScatter);
        D3D12_INDIRECT_ARGUMENT_DESC arg={};arg.Type=D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH;
        D3D12_COMMAND_SIGNATURE_DESC sd={12,1,&arg,0};
        if(FAILED(d->CreateCommandSignature(&sd,nullptr,IID_PPV_ARGS(&dispatch))))return false;
        D3D12_HEAP_PROPERTIES heap={};heap.Type=D3D12_HEAP_TYPE_DEFAULT;heap.CreationNodeMask=heap.VisibleNodeMask=1;
        auto b=args->GetDesc();b.Width=64;
        return SUCCEEDED(d->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&b,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&ctrl)));
    }
