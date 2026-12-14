// Generated filters use four fixed warps and share one cache entry across PS variants.
static bool FixedWave32(ID3D12Device* d){
    D3D12_FEATURE_DATA_D3D12_OPTIONS1 f{};
    return SUCCEEDED(d->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS1,&f,sizeof(f))) &&
           f.WaveOps && f.WaveLaneCountMin==32 && f.WaveLaneCountMax==32;
}
static bool CanReindexPS(const std::vector<char>& bytes){
    if(bytes.empty())return true; // depth-only
    auto word=[&](size_t i){UINT v;memcpy(&v,bytes.data()+i,4);return v;};
    if(bytes.size()<32 || memcmp(bytes.data(),"DXBC",4) || word(24)!=bytes.size() ||
       word(28)>(bytes.size()-32)/4)return false;
    bool inputs=false,features=false;
    for(UINT i=0;i<word(28);++i){
        size_t p=word(32+4*i);
        if(p>bytes.size()-8)return false;
        size_t len=word(p+4);
        if(len>bytes.size()-p-8)return false;
        const char* tag=bytes.data()+p;p+=8;
        if(!memcmp(tag,"SFI0",4)){
            if(len<8 || (word(p)&(0x4000u|0x20000u)))return false; // wave ops or barycentrics
            features=true;
        }
        bool extended=!memcmp(tag,"ISG1",4);
        if(!extended && memcmp(tag,"ISGN",4))continue;
        size_t stride=extended?32:24;
        if(len<8 || word(p+4)!=8 || word(p)>(len-8)/stride)return false;
        for(UINT j=0;j<word(p);++j){
            UINT system=word(p+8+j*stride+(extended?12:8));
            if(system==D3D_NAME_PRIMITIVE_ID)return false;
        }
        inputs=true;
    }
    return inputs && features;
}
static std::wstring GeneratedPre(ID3D12Device* dev,const std::vector<char>& vs,const std::vector<char>& ps){
    static const auto ids=[dev]{
        std::unordered_set<std::string> entries;
        std::vector<char> data;
        char flag[8]={};
        if((GetEnvironmentVariableA("LARP_PRECORNER_WIDE",flag,sizeof(flag))==1 && flag[0]=='0') ||
           !FixedWave32(dev) || !ReadFileBytes(g_dir+L"precorner-v1\\ready.txt",data))return entries;
        for(size_t p=0;p+33<=data.size() && data[p+32]=='\n';p+=33)
            entries.emplace(data.data()+p,32);
        Log("PreCorner: %zu generated VS keys",entries.size());
        return entries;
    }();
    if(ids.empty())return {};
    const auto id=ShaderId({vs.data(),vs.size()});
    if(!ids.count(id)||!CanReindexPS(ps))return {};
    return g_dir+L"precorner-v1\\"+Widen(id);
}
