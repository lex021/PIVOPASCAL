#include "prepareWide.h"
struct RealMaterials {
    ID3D12Resource *data=nullptr,*commands=nullptr;
    ID3D12PipelineState *clear=nullptr,*prepare=nullptr,*prepareWide=nullptr;
    bool ready=false;
    bool init(ID3D12Device* d){
        if(!bins.indirect||!bins.dispatch||!MaterialSetting())return false;
        auto create=[&](const wchar_t* name,ID3D12PipelineState** pp){
            std::vector<char> code;
            if(!ReadFileBytes(g_dir+L"world\\material\\"+name+L".dxil",code))return false;
            D3D12_COMPUTE_PIPELINE_STATE_DESC c={};c.pRootSignature=bins.rs;c.CS={code.data(),code.size()};
            return SUCCEEDED(d->CreateComputePipelineState(&c,IID_PPV_ARGS(pp)));
        };
        if(!create(L"Clear",&clear)||!create(L"Prepare",&prepare))return false;
        D3D12_COMPUTE_PIPELINE_STATE_DESC wide={};
        wide.pRootSignature=bins.rs;wide.CS={kPrepareWide,sizeof(kPrepareWide)};
        if(FAILED(d->CreateComputePipelineState(&wide,IID_PPV_ARGS(&prepareWide))))prepareWide=nullptr;
        D3D12_HEAP_PROPERTIES heap={};heap.Type=D3D12_HEAP_TYPE_DEFAULT;heap.CreationNodeMask=heap.VisibleNodeMask=1;
        auto alloc=[&](UINT bytes,ID3D12Resource** res){
            auto desc=bins.args->GetDesc();desc.Width=bytes;
            return SUCCEEDED(d->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(res)));
        };
        return alloc(16777216,&data)&&alloc(16,&commands);
    }
};
static RealMaterials realMaterials;
