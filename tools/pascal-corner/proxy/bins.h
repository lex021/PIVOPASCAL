struct WorldBins {
#include "extension.h"
    static constexpr UINT capacity=8192;
    ID3D12RootSignature* rs=nullptr;
    ID3D12PipelineState* reset=nullptr,*scan=nullptr,*mark=nullptr,*emit=nullptr;
    ID3D12CommandSignature* sig=nullptr;
    ID3D12Resource* args=nullptr,*indices=nullptr;
    ID3D12PipelineState *fusedScatter=nullptr,*maskScatter=nullptr,*mapRange=nullptr;
    static_assert(4210752+2048*16<=288+capacity*(16+512),"Corner mask overflow");
    bool ready=false; ID3D12PipelineState *offsets=nullptr,*scatter=nullptr;
    ID3D12PipelineState *tiles=nullptr,*slotReset=nullptr;
    ID3D12CommandSignature* tileSig=nullptr;
    bool init(ID3D12Device* d){
        D3D12_ROOT_PARAMETER1 p[3]={};
        p[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;p[0].Constants={0,0,6};
        for(UINT i=1;i<=2;++i){p[i].ParameterType=D3D12_ROOT_PARAMETER_TYPE_UAV;
            p[i].Descriptor={i-1,0,D3D12_ROOT_DESCRIPTOR_FLAG_DATA_VOLATILE};}
        auto blob=Serialize({3,p,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED});
        if(!blob)return false;
        auto hr=d->CreateRootSignature(0,blob->GetBufferPointer(),blob->GetBufferSize(),IID_PPV_ARGS(&rs));
        blob->Release();if(FAILED(hr))return false;
        auto cs=[&](const wchar_t* name,ID3D12PipelineState** out){
            std::vector<char> code;
            if(!ReadFileBytes(g_dir+L"world\\live\\"+name+L".dxil",code))return false;
            D3D12_COMPUTE_PIPELINE_STATE_DESC desc={};desc.pRootSignature=rs;
            desc.CS={code.data(),code.size()};
            return SUCCEEDED(d->CreateComputePipelineState(&desc,IID_PPV_ARGS(out)));
        };
        if(!cs(L"Reset",&reset)||!cs(L"Mark",&mark)||!cs(L"Scan",&scan)||!cs(L"Emit",&emit))return false;
        D3D12_INDIRECT_ARGUMENT_DESC arg={};arg.Type=D3D12_INDIRECT_ARGUMENT_TYPE_DRAW_INDEXED;
        D3D12_COMMAND_SIGNATURE_DESC sd={sizeof(D3D12_DRAW_INDEXED_ARGUMENTS),1,&arg,0};
        if(FAILED(d->CreateCommandSignature(&sd,nullptr,IID_PPV_ARGS(&sig))))return false;
        if(SceneEnabled() && cs(L"ResetSlots",&slotReset) && cs(L"Classify",&tiles)){
            D3D12_INDIRECT_ARGUMENT_DESC draw={};draw.Type=D3D12_INDIRECT_ARGUMENT_TYPE_DRAW;
            D3D12_COMMAND_SIGNATURE_DESC drawDesc={16,1,&draw,0};
            if(FAILED(d->CreateCommandSignature(&drawDesc,nullptr,IID_PPV_ARGS(&tileSig))))tileSig=nullptr;
        }
        char setting[8]={};
        wave32=FixedWave32(d) && !(GetEnvironmentVariableA("LARP_PRECORNER_WIDE",setting,sizeof(setting))==1 && setting[0]=='0');
        kernel(d,rs,kWaveFusedScatter,sizeof(kWaveFusedScatter),&fusedScatter);
        kernel(d,rs,kWaveMaskScatter,sizeof(kWaveMaskScatter),&maskScatter);
        kernel(d,rs,kWaveMapRange,sizeof(kWaveMapRange),&mapRange);
        if(!kernel(d,rs,kWaveDirectOffsets,sizeof(kWaveDirectOffsets),&offsets))cs(L"Offsets",&offsets);
        if(!kernel(d,rs,kWaveDirectScatter,sizeof(kWaveDirectScatter),&scatter))cs(L"Scatter",&scatter);
        auto buffer=[&](UINT bytes,ID3D12Resource** out){
            D3D12_HEAP_PROPERTIES heap={};heap.Type=D3D12_HEAP_TYPE_DEFAULT;heap.CreationNodeMask=heap.VisibleNodeMask=1;
            D3D12_RESOURCE_DESC b={};b.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
            b.Width=bytes;b.Height=b.DepthOrArraySize=b.MipLevels=b.SampleDesc.Count=1;
            b.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;b.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
            return SUCCEEDED(d->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&b,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(out)));
        };
        return buffer(288+capacity*(16+512),&args)&&buffer(384*4*capacity,&indices);
    }
};
static WorldBins bins;
