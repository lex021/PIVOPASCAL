// Keep one indirect signature per extended root signature. The command
// overwrites only the first DWORD in the proxy's own constants.
static ID3D12CommandSignature* SceneSignature(ID3D12Device* dev,ID3D12RootSignature* rs,UINT off){
    static std::mutex guard;
    static std::unordered_map<ID3D12RootSignature*,ID3D12CommandSignature*> cache;
    std::lock_guard<std::mutex> lock(guard);
    auto it=cache.find(rs);if(it!=cache.end())return it->second;
    D3D12_INDIRECT_ARGUMENT_DESC a[2]={};
    a[0].Type=D3D12_INDIRECT_ARGUMENT_TYPE_CONSTANT;
    a[0].Constant={off,0,1};
    a[1].Type=D3D12_INDIRECT_ARGUMENT_TYPE_DRAW;
    D3D12_COMMAND_SIGNATURE_DESC desc={20,2,a,0};
    ID3D12CommandSignature* sig=nullptr;
    auto hr=dev->CreateCommandSignature(&desc,rs,IID_PPV_ARGS(&sig));
    if(FAILED(hr)){LOG_N(4,"Scene indirect signature refused %08x",hr);return nullptr;}
    rs->AddRef();cache.emplace(rs,sig);return sig;
}
