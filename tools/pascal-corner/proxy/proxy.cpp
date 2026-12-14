// meshemu d3d12.dll proxy: emulates mesh shader pipelines on GPUs without mesh shader support.
// ABI v7: the mesh shader runs as the vertex shader, the compute pass writes only indices (see docs/DESIGN.md).
#include <windows.h>
#include <d3d12.h>
#ifdef __MINGW32__
#include <dxguids/dxguids.h>  // __uuidof for MinGW (DirectX-Headers)
#endif
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstring>
#include <cstdarg>
#include <cstdio>
#include <condition_variable>
#include <chrono>
#include <deque>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <thread>
#include <vector>

#include <share.h>  // _SH_DENYWR (MinGW)
#include "nullvs.h"

// ---------------------------------------------------------------------------------------------
// Export forwarding
// ---------------------------------------------------------------------------------------------

extern "C" void* p_tbl[18];
extern "C" unsigned char X_DRED[256] = {};  // D3D12DeviceRemovedExtendedData is a data export

static const char* const kExports[18] = {
    MAKEINTRESOURCEA(99),
    "SetAppCompatStringPointer",
    "D3D12GetDebugInterface",
    "D3D12CoreCreateLayeredDevice",
    "D3D12CoreGetLayeredDeviceSize",
    "D3D12CoreRegisterLayers",
    "D3D12CreateRootSignatureDeserializer",
    "D3D12CreateVersionedRootSignatureDeserializer",
    "D3D12DeviceRemovedExtendedData",
    "D3D12EnableExperimentalFeatures",
    "D3D12GetInterface",
    "D3D12PIXEventsReplaceBlock",
    "D3D12PIXGetThreadInfo",
    "D3D12PIXNotifyWakeFromFenceSignal",
    "D3D12PIXReportCounter",
    "D3D12SerializeRootSignature",
    "D3D12SerializeVersionedRootSignature",
    "GetBehaviorValue",
};

static HMODULE g_real;
static PFN_D3D12_CREATE_DEVICE g_realCreateDevice;
static PFN_D3D12_CREATE_VERSIONED_ROOT_SIGNATURE_DESERIALIZER g_realCreateRsDeserializer;
static PFN_D3D12_SERIALIZE_VERSIONED_ROOT_SIGNATURE g_realSerializeRs;

// ---------------------------------------------------------------------------------------------
// Logging / paths
// ---------------------------------------------------------------------------------------------

static std::wstring g_dir;  // <dll dir>\meshemu\  .
#ifdef LARP_QUIET_PROXY
static constexpr bool quietProxy=true;
#else
static constexpr bool quietProxy=false;
#endif
static FILE* g_log;
static std::mutex g_logMu;

static void Log(const char* fmt, ...) {
    if (quietProxy || !g_log) return;
    std::lock_guard<std::mutex> lk(g_logMu);
    SYSTEMTIME t;
    GetLocalTime(&t);
    fprintf(g_log, "%02d:%02d:%02d.%03d [%5lu] ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, GetCurrentThreadId());
    va_list ap;
    va_start(ap, fmt);
    vfprintf(g_log, fmt, ap);
    va_end(ap);
    fputc('\n', g_log);
    fflush(g_log);
}

// Log the first `limit` occurrences of a message keyed by a static counter.
#define LOG_N(limit, ...)                                  \
    do {                                                   \
        static std::atomic<int> _n{0};                     \
        if (!quietProxy && _n.fetch_add(1) < (limit)) Log(__VA_ARGS__);   \
    } while (0)

static bool ReadFileBytes(const std::wstring& path, std::vector<char>& out) {
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    out.resize(n);
    size_t got = fread(out.data(), 1, n, f);
    fclose(f);
    return got == (size_t)n;
}

// Writes the file unless it already exists; returns true if it was created.
static bool WriteFileBytes(const std::wstring& path, const void* data, size_t n) {
    if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) return false;
    FILE* f = _wfopen(path.c_str(), L"wb");
    if (!f) return false;
    fwrite(data, 1, n, f);
    fclose(f);
    return true;
}

static std::wstring Widen(const std::string& s) { return std::wstring(s.begin(), s.end()); }

// DXIL containers carry a 16-byte digest at offset 4; use it as the shader's identity.
static std::string ShaderId(const D3D12_SHADER_BYTECODE& bc) {
    static const char* hex = "0123456789abcdef";
    std::string s;
    const unsigned char* p = (const unsigned char*)bc.pShaderBytecode;
    if (!p || bc.BytecodeLength < 20) return "none";
    for (int i = 4; i < 20; i++) {
        s += hex[p[i] >> 4];
        s += hex[p[i] & 15];
    }
    return s;
}

// ---------------------------------------------------------------------------------------------
// Vtable hooking. A slot can be hooked on several distinct vtables (e.g. debug-layer wrappers),
// so originals are looked up by the object's vtable.
// Agility SDK 1.620 gives each command list a vtable of its own on the heap (the runtime fills it for the
// device: some slots go straight to the driver, DispatchMesh to an "unsupported" stub that fails the list's
// Close on a card without mesh shaders). Lists are made by the hundred, so vtables are not kept one by one:
// a vtable is noted by its kind (QueryInterface and GetType, slots 0 and 8, never hooked) and the slot's
// original, and one whose kind and original are already noted is hooked without a new entry. A vtable not
// found by address takes the original of its kind.
// ---------------------------------------------------------------------------------------------

constexpr int kVtMax = 64;

struct SlotTab {
    void** vt[kVtMax] = {};   // the first vtable seen of each kind
    void* qi[kVtMax] = {};    // its slot 0 (QueryInterface)
    void* type[kVtMax] = {};  // its slot 8 (GetType for command lists; another method for other objects)
    void* fn[kVtMax] = {};    // the slot's original
    std::atomic<int> n{0};
};

static std::mutex g_hookMu;

static void* OrigFor(SlotTab& t, void* self) {
    void** vt = *(void***)self;
    int n = t.n.load(std::memory_order_acquire);
    for (int i = 0; i < n; i++)
        if (t.vt[i] == vt) return t.fn[i];
    for (int i = 0; i < n; i++)
        if (t.qi[i] == vt[0] && t.type[i] == vt[8]) return t.fn[i];
    return t.fn[0];
}

static void HookSlot(SlotTab& t, void* obj, int slot, void* hook) {
    void** vt = *(void***)obj;
    std::lock_guard<std::mutex> lk(g_hookMu);
    if (vt[slot] == hook) return;
    int n = t.n.load();
    bool noted = false;
    for (int i = 0; i < n && !noted; i++)
        noted = t.vt[i] == vt || (t.qi[i] == vt[0] && t.type[i] == vt[8] && t.fn[i] == vt[slot]);
    if (!noted) {
        if (n == kVtMax) {
            static std::atomic<bool> said{false};
            if (!said.exchange(true)) Log("vtable hooks: %d kinds noted, vtable %p slot %d left unhooked", kVtMax, vt, slot);
            return;
        }
        t.vt[n] = vt;
        t.qi[n] = vt[0];
        t.type[n] = vt[8];
        t.fn[n] = vt[slot];
    }
    DWORD old;
    VirtualProtect(&vt[slot], sizeof(void*), PAGE_EXECUTE_READWRITE, &old);
    vt[slot] = hook;
    VirtualProtect(&vt[slot], sizeof(void*), old, &old);
    if (!noted) t.n.store(n + 1, std::memory_order_release);
}

#define ORIG(tab, self, Type) ((Type)OrigFor(tab, self))

// Slot indices (from the SDK headers, see vtidx.c).
enum DevSlot {
    kDevCreateCommandAllocator = 9,
    kDevCreateGraphicsPipelineState = 10,
    kDevCreateComputePipelineState = 11,
    kDevCreateCommandList = 12,
    kDevCheckFeatureSupport = 13,
    kDevCreateRootSignature = 16,
    kDevCreateCommandSignature = 41,
    kDevCreatePipelineLibrary = 44,
    kDevCreatePipelineState = 47,
    kDevCreateCommandList1 = 51,
};
enum ClSlot {
    kClClose = 9,
    kClReset = 10,
    kClClearState = 11,
    kClDrawInstanced = 12,
    kClDispatch = 14,
    kClCopyBufferRegion = 15,
    kClEndQuery = 53,
    kClResolveQueryData = 54,
    kClDrawIndexedInstanced = 13,
    kClIASetPrimitiveTopology = 20,
    kClIASetIndexBuffer = 43,
    kClResourceBarrier = 26,
    kClSetPipelineState = 25,
    kClSetComputeRootSignature = 29,
    kClSetGraphicsRootSignature = 30,
    kClSetComputeRootDescriptorTable = 31,
    kClSetGraphicsRootDescriptorTable = 32,
    kClSetComputeRoot32BitConstant = 33,
    kClSetGraphicsRoot32BitConstant = 34,
    kClSetComputeRoot32BitConstants = 35,
    kClSetGraphicsRoot32BitConstants = 36,
    kClSetComputeRootCbv = 37,
    kClSetGraphicsRootCbv = 38,
    kClSetComputeRootSrv = 39,
    kClSetGraphicsRootSrv = 40,
    kClSetComputeRootUav = 41,
    kClSetGraphicsRootUav = 42,
    kClExecuteIndirect = 59,
    kClDispatchMesh = 79,
};
enum { kAllocReset = 8 };
enum { kLibStorePipeline = 8, kLibLoadPipeline = 13 };

static SlotTab t_devCreateGraphicsPipelineState, t_devCreateComputePipelineState;
static SlotTab t_devCreateCommandAllocator, t_devCreateCommandList, t_devCheckFeatureSupport,
    t_devCreateRootSignature, t_devCreateCommandSignature, t_devCreatePipelineLibrary, t_devCreatePipelineState,
    t_devCreateCommandList1;
static SlotTab t_clClose, t_clReset, t_clClearState, t_clSetPipelineState, t_clSetComputeRootSignature,
    t_clSetGraphicsRootSignature, t_clSetRoot[12], t_clExecuteIndirect, t_clDispatchMesh, t_clIASetPrimitiveTopology,
    t_clIASetIndexBuffer;
static SlotTab t_allocReset, t_libStorePipeline, t_libLoadPipeline;
// Whole-frame GPU profiler (meshemu\gpuprof.txt) and skip list (meshemu\skip.txt).
static SlotTab t_clBeginQuery, t_clEndQuery, t_gen[96];  // mesh batching: EndQuery and the generic flush hooks (genhooks.S)
static SlotTab t_clDrawInstanced, t_clDrawIndexedInstanced, t_clDispatch, t_clCopyBufferRegion, t_clCopyTextureRegion,
    t_clCopyResource, t_clRSSetViewports, t_libLoadGraphicsPipeline, t_libLoadComputePipeline;
enum { kLibLoadGraphicsPipeline = 9, kLibLoadComputePipeline = 10, kClCopyTextureRegion = 16, kClCopyResource = 17,
       kClRSSetViewports = 21, kClRSSetScissorRects = 22, kClOMSetBlendFactor = 23, kClOMSetStencilRef = 24,
       kFlushMeshIndirect = 90 };

// ---------------------------------------------------------------------------------------------
// Root signatures
// ---------------------------------------------------------------------------------------------

constexpr UINT kEmuSpace = 999;
constexpr UINT kEmuOffDwords = 3;

// Minimum static texture operations. Zero disables the complete experimental path.
static std::atomic<bool> wideMaterialReady{false};
static UINT MaterialSetting(){
    static const UINT mode=[](){char text[16]={};
        UINT n=GetEnvironmentVariableA("LARP_COMPUTE_MATERIAL",text,sizeof(text));
        return n && n<sizeof(text)?UINT(strtoul(text,nullptr,10)):0u;
    }();return mode;
}
static bool MaterialCost(){
    static const bool active=[](){
        char f[4]={};
        const auto n=GetEnvironmentVariableA("LARP_MATERIAL_COST",f,4);
        return MaterialSetting()!=0 && (!n || (n==1 && f[0]=='1'));
    }();
    return active;
}
static bool StaticMaterials(){
    static const bool enabled=[](){char f[4]={};
        return MaterialSetting() && GetEnvironmentVariableA("LARP_MATERIAL_STATIC",f,4)==1 && f[0]=='1';
    }();
    return enabled;
}
struct RsInfo {
    unsigned char cbReg[64]={}; // space zero, encoded register + 1
    ID3D12RootSignature* pixelCompute=nullptr;UINT64 pixelMask=0;
    UINT numParams = 0;   // as seen by the app
    int emuUav = -1;      // index of appended root UAV (u0, space 999)
    int emuArgs = -1;     // index of appended root SRV (t1, space 999): dispatch size {x, y, z} for the CS
    int emuSrv = -1;      // index of appended root SRV (t0, space 999): scratch as read by the VS
    int emuOff = -1;      // index of appended root constants (b0, space 999): group offset {ox, oy, oz} (ABI v10)
    // Same parameter layout with mesh/ALL params visible to compute and other stage-only params turned into
    // placeholders, so graphics root arguments can be replayed by index for the mesh-as-compute dispatch.
    ID3D12RootSignature* compute = nullptr;
};

static std::unordered_map<ID3D12RootSignature*,std::vector<unsigned char>> meshLayouts;
static std::shared_mutex g_rsMu;
static std::unordered_map<ID3D12RootSignature*, RsInfo> g_rs;

static RsInfo* FindRs(ID3D12RootSignature* rs) {
    std::shared_lock<std::shared_mutex> lk(g_rsMu);
    auto it = g_rs.find(rs);
    return it == g_rs.end() ? nullptr : &it->second;
}

static UINT RootCost(const D3D12_ROOT_PARAMETER1& p) {
    switch (p.ParameterType) {
    case D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE: return 1;
    case D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS: return p.Constants.Num32BitValues;
    default: return 2;
    }
}

static D3D12_SHADER_VISIBILITY RemapVis(D3D12_SHADER_VISIBILITY v, bool& changed) {
    if (v == D3D12_SHADER_VISIBILITY_MESH) { changed = true; return D3D12_SHADER_VISIBILITY_VERTEX; }
    if (v == D3D12_SHADER_VISIBILITY_AMPLIFICATION) { changed = true; return D3D12_SHADER_VISIBILITY_HULL; }
    return v;
}

constexpr UINT kPlaceholderSpace = 10000;

static ID3DBlob* Serialize(const D3D12_ROOT_SIGNATURE_DESC1& d) {
    D3D12_VERSIONED_ROOT_SIGNATURE_DESC nd = {};
    nd.Version = D3D_ROOT_SIGNATURE_VERSION_1_1;
    nd.Desc_1_1 = d;
    ID3DBlob* out = nullptr;
    ID3DBlob* err = nullptr;
    HRESULT hr = g_realSerializeRs(&nd, &out, &err);
    if (FAILED(hr)) {
        Log("root signature serialize failed %08x: %s", hr, err ? (const char*)err->GetBufferPointer() : "");
        if (err) err->Release();
        return nullptr;
    }
    return out;
}

// Returns rewritten serialized graphics and compute root signatures, or nullptr to use the original.
static ID3DBlob* RewriteRootSignature(const void* blob, SIZE_T len, RsInfo& info, ID3DBlob** computeBlob,bool pixel=false) {
    *computeBlob = nullptr;
    ID3D12VersionedRootSignatureDeserializer* des = nullptr;
    if (FAILED(g_realCreateRsDeserializer(blob, len, IID_PPV_ARGS(&des)))) return nullptr;
    const D3D12_VERSIONED_ROOT_SIGNATURE_DESC* vd = nullptr;
    if (FAILED(des->GetRootSignatureDescAtVersion(D3D_ROOT_SIGNATURE_VERSION_1_1, &vd))) {
        des->Release();
        return nullptr;
    }
    const D3D12_ROOT_SIGNATURE_DESC1& d = vd->Desc_1_1;
    info.numParams = d.NumParameters;
    if (d.Flags & D3D12_ROOT_SIGNATURE_FLAG_LOCAL_ROOT_SIGNATURE) {
        des->Release();
        return nullptr;
    }

    bool mesh = false;
    std::vector<D3D12_ROOT_PARAMETER1> params(d.pParameters, d.pParameters + d.NumParameters);
    std::vector<D3D12_STATIC_SAMPLER_DESC> samplers(d.pStaticSamplers, d.pStaticSamplers + d.NumStaticSamplers);

    // Compute variant (built from the original visibilities).
    std::vector<D3D12_ROOT_PARAMETER1> cparams(params);
    std::vector<D3D12_DESCRIPTOR_RANGE1> placeholderRanges(params.size());
    std::vector<D3D12_STATIC_SAMPLER_DESC> csamplers;
    for (UINT i = 0; i < cparams.size(); i++) {
        auto& p = cparams[i];
        if (p.ShaderVisibility == D3D12_SHADER_VISIBILITY_ALL || p.ShaderVisibility == (pixel?D3D12_SHADER_VISIBILITY_PIXEL:D3D12_SHADER_VISIBILITY_MESH)) {
            if(pixel && i<64){
                info.pixelMask|=1ull<<i;
                if(p.ParameterType==D3D12_ROOT_PARAMETER_TYPE_CBV && !p.Descriptor.RegisterSpace && p.Descriptor.ShaderRegister<64)
                    info.cbReg[i]=static_cast<unsigned char>(1+p.Descriptor.ShaderRegister);
                if(p.ParameterType==D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS && !p.Constants.RegisterSpace && p.Constants.ShaderRegister<64)
                    info.cbReg[i]=static_cast<unsigned char>(1+p.Constants.ShaderRegister);
            }
            p.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
            continue;
        }
        p.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
        switch (p.ParameterType) {
        case D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE: {
            auto& r = placeholderRanges[i];
            r = p.DescriptorTable.NumDescriptorRanges ? p.DescriptorTable.pDescriptorRanges[0] : D3D12_DESCRIPTOR_RANGE1{};
            r.NumDescriptors = 1;
            r.BaseShaderRegister = 0;
            r.RegisterSpace = kPlaceholderSpace + i;
            r.OffsetInDescriptorsFromTableStart = 0;
            p.DescriptorTable = {1, &r};
            break;
        }
        case D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS:
            p.Constants.ShaderRegister = 0;
            p.Constants.RegisterSpace = kPlaceholderSpace + i;
            break;
        default:
            p.Descriptor.ShaderRegister = 0;
            p.Descriptor.RegisterSpace = kPlaceholderSpace + i;
        }
    }
    for (auto& s : samplers)
        if (s.ShaderVisibility == D3D12_SHADER_VISIBILITY_ALL || s.ShaderVisibility == (pixel?D3D12_SHADER_VISIBILITY_PIXEL:D3D12_SHADER_VISIBILITY_MESH)) {
            csamplers.push_back(s);
            csamplers.back().ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
        }

    UINT cost = 0;
    for (auto& p : params) {
        p.ShaderVisibility = RemapVis(p.ShaderVisibility, mesh);
        cost += RootCost(p);
    }
    for (auto& s : samplers) s.ShaderVisibility = RemapVis(s.ShaderVisibility, mesh);
    if (!mesh) {
        des->Release();
        return nullptr;
    }

    D3D12_ROOT_SIGNATURE_FLAGS flags = d.Flags & ~(D3D12_ROOT_SIGNATURE_FLAG_DENY_VERTEX_SHADER_ROOT_ACCESS |
                                                   D3D12_ROOT_SIGNATURE_FLAG_DENY_HULL_SHADER_ROOT_ACCESS);
    if (cost + 3 * 2 + kEmuOffDwords <= 64) {
        D3D12_ROOT_PARAMETER1 uav = {};
        uav.ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
        uav.Descriptor = {0, kEmuSpace, D3D12_ROOT_DESCRIPTOR_FLAG_DATA_VOLATILE};
        uav.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
        info.emuUav = (int)params.size();
        params.push_back(uav);
        cparams.push_back(uav);
        D3D12_ROOT_PARAMETER1 srv = uav;
        srv.ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
        info.emuSrv = (int)params.size();
        params.push_back(srv);
        cparams.push_back(srv);
        D3D12_ROOT_PARAMETER1 argsSrv = srv;
        argsSrv.Descriptor.ShaderRegister = 1;
        info.emuArgs = (int)params.size();
        params.push_back(argsSrv);
        cparams.push_back(argsSrv);
        D3D12_ROOT_PARAMETER1 off = {};
        off.ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        off.Constants = {0, kEmuSpace, kEmuOffDwords};
        off.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
        info.emuOff = (int)params.size();
        params.push_back(off);
        cparams.push_back(off);
        D3D12_ROOT_SIGNATURE_FLAGS cflags = d.Flags & (D3D12_ROOT_SIGNATURE_FLAG_CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED |
                                                        D3D12_ROOT_SIGNATURE_FLAG_SAMPLER_HEAP_DIRECTLY_INDEXED);
        *computeBlob = Serialize({(UINT)cparams.size(), cparams.data(), (UINT)csamplers.size(), csamplers.data(), cflags});
    } else {
        Log("root signature too large for emulation params (%u dwords)", cost);
    }

    ID3DBlob* out = Serialize({(UINT)params.size(), params.data(), (UINT)samplers.size(), samplers.data(), flags});
    des->Release();
    return out;
}

static HRESULT STDMETHODCALLTYPE Hk_CreateRootSignature(ID3D12Device* self, UINT nodeMask, const void* blob,
                                                        SIZE_T len, REFIID riid, void** out) {
    auto orig = ORIG(t_devCreateRootSignature, self, decltype(&Hk_CreateRootSignature));
    RsInfo info;
    ID3DBlob* cb = nullptr;
    ID3DBlob* nb = RewriteRootSignature(blob, len, info, &cb);
    HRESULT hr = nb ? orig(self, nodeMask, nb->GetBufferPointer(), nb->GetBufferSize(), riid, out)
                    : orig(self, nodeMask, blob, len, riid, out);
    if (cb) {
        HRESULT chr = orig(self, nodeMask, cb->GetBufferPointer(), cb->GetBufferSize(), IID_PPV_ARGS(&info.compute));
        if (FAILED(chr)) {
            Log("compute variant root signature failed %08x", chr);
            info.compute = nullptr;
        }
        cb->Release();
    }
    if(nb && SUCCEEDED(hr) && info.emuOff>=0 && MaterialSetting()){
        ID3DBlob* pixel=nullptr;RsInfo pi;
        auto unused=RewriteRootSignature(blob,len,pi,&pixel,true);if(unused)unused->Release();
        if(pixel){
            if(SUCCEEDED(orig(self,nodeMask,pixel->GetBufferPointer(),pixel->GetBufferSize(),IID_PPV_ARGS(&info.pixelCompute))))info.pixelMask=pi.pixelMask;std::copy_n(pi.cbReg,64,info.cbReg);
            pixel->Release();
        }
    }
    std::vector<unsigned char> layout;
    if(nb && SUCCEEDED(hr)){
        auto start=static_cast<const unsigned char*>(nb->GetBufferPointer());
        layout.assign(start,start+nb->GetBufferSize());
    }
    if (nb) {
        LOG_N(50, "rewrote mesh root signature (%u params, emu uav %d srv %d args %d off %d, compute %p) -> %08x",
              info.numParams, info.emuUav, info.emuSrv, info.emuArgs, info.emuOff, info.compute, hr);
        nb->Release();
    }
    if (SUCCEEDED(hr) && out && *out) {
        ID3D12RootSignature* rs = nullptr;
        if (SUCCEEDED(((IUnknown*)*out)->QueryInterface(IID_PPV_ARGS(&rs)))) {
            std::unique_lock<std::shared_mutex> lk(g_rsMu);
            if(!layout.empty())meshLayouts[rs]=std::move(layout);
            else meshLayouts.erase(rs);
            g_rs[rs] = info;
            rs->Release();
        }
    }
    return hr;
}

// ---------------------------------------------------------------------------------------------
// Pipeline state streams
// ---------------------------------------------------------------------------------------------

template <typename T>
struct alignas(void*) SubObj {
    D3D12_PIPELINE_STATE_SUBOBJECT_TYPE type;
    T inner;
};

static size_t SubObjSize(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE t) {
    switch (t) {
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_ROOT_SIGNATURE: return sizeof(SubObj<ID3D12RootSignature*>);
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_VS:
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PS:
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DS:
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_HS:
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_GS:
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_CS:
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_AS:
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_MS: return sizeof(SubObj<D3D12_SHADER_BYTECODE>);
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_STREAM_OUTPUT: return sizeof(SubObj<D3D12_STREAM_OUTPUT_DESC>);
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_BLEND: return sizeof(SubObj<D3D12_BLEND_DESC>);
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_SAMPLE_MASK: return sizeof(SubObj<UINT>);
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RASTERIZER: return sizeof(SubObj<D3D12_RASTERIZER_DESC>);
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL: return sizeof(SubObj<D3D12_DEPTH_STENCIL_DESC>);
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_INPUT_LAYOUT: return sizeof(SubObj<D3D12_INPUT_LAYOUT_DESC>);
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_IB_STRIP_CUT_VALUE: return sizeof(SubObj<D3D12_INDEX_BUFFER_STRIP_CUT_VALUE>);
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PRIMITIVE_TOPOLOGY: return sizeof(SubObj<D3D12_PRIMITIVE_TOPOLOGY_TYPE>);
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RENDER_TARGET_FORMATS: return sizeof(SubObj<D3D12_RT_FORMAT_ARRAY>);
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL_FORMAT: return sizeof(SubObj<DXGI_FORMAT>);
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_SAMPLE_DESC: return sizeof(SubObj<DXGI_SAMPLE_DESC>);
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_NODE_MASK: return sizeof(SubObj<UINT>);
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_CACHED_PSO: return sizeof(SubObj<D3D12_CACHED_PIPELINE_STATE>);
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_FLAGS: return sizeof(SubObj<D3D12_PIPELINE_STATE_FLAGS>);
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL1: return sizeof(SubObj<D3D12_DEPTH_STENCIL_DESC1>);
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_VIEW_INSTANCING: return sizeof(SubObj<D3D12_VIEW_INSTANCING_DESC>);
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL2: return sizeof(SubObj<D3D12_DEPTH_STENCIL_DESC2>);
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RASTERIZER1: return sizeof(SubObj<D3D12_RASTERIZER_DESC1>);
    case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RASTERIZER2: return sizeof(SubObj<D3D12_RASTERIZER_DESC2>);
    default: return 0;
    }
}

struct StreamView {
    struct Item {
        D3D12_PIPELINE_STATE_SUBOBJECT_TYPE type;
        const char* ptr;
        size_t size;
    };
    std::vector<Item> items;
    bool ok = true;

    explicit StreamView(const D3D12_PIPELINE_STATE_STREAM_DESC* d) {
        const char* p = (const char*)d->pPipelineStateSubobjectStream;
        size_t off = 0;
        while (off < d->SizeInBytes) {
            auto t = *(const D3D12_PIPELINE_STATE_SUBOBJECT_TYPE*)(p + off);
            size_t sz = SubObjSize(t);
            if (!sz) {
                ok = false;
                return;
            }
            items.push_back({t, p + off, sz});
            off += sz;
        }
    }
    const Item* find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE t) const {
        for (auto& i : items)
            if (i.type == t) return &i;
        return nullptr;
    }
    const D3D12_SHADER_BYTECODE* shader(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE t) const {
        auto i = find(t);
        if (!i) return nullptr;
        auto bc = &((const SubObj<D3D12_SHADER_BYTECODE>*)i->ptr)->inner;
        return bc->pShaderBytecode && bc->BytecodeLength ? bc : nullptr;
    }
};

struct StreamBuilder {
    std::vector<char> buf;
    void raw(const char* p, size_t n) { buf.insert(buf.end(), p, p + n); }
    template <typename T>
    void add(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE t, const T& v) {
        SubObj<T> s = {};
        s.type = t;
        s.inner = v;
        raw((const char*)&s, sizeof(s));
    }
    D3D12_PIPELINE_STATE_STREAM_DESC desc() { return {buf.size(), buf.data()}; }
};

// ---------------------------------------------------------------------------------------------
// Emulated mesh pipelines
// ---------------------------------------------------------------------------------------------

static ID3D12Device* g_emu_dev();

// The app always gets a null pipeline (placeholder VS, no PS) for a mesh PSO; the emulation uses its own
// cs/gfx pipelines, built as soon as converted shaders exist in the cache (possibly long after creation).
#include "adaptive.h"
#include "route.h"
static unsigned FusedMode(){
    static const unsigned mode=[](){char f[4]={};
        if(GetEnvironmentVariableA("LARP_VISIBILITY_FUSED",f,4)!=1)return 0u;
        return f[0]=='1'?1u:f[0]=='2'?2u:0u;
    }();
    return mode;
}
static bool FusedVisibility(){
    return FusedMode()!=0;
}
static bool SceneEnabled(){
    static const bool enabled=[](){char flag[8]={};
        bool on=GetEnvironmentVariableA("LARP_SCENE_VISIBILITY",flag,sizeof(flag))==1 && flag[0]=='1';
        Log("Scene visibility v2 %s",on?"on":"off"); return on;
    }();return enabled;
}
struct EmuPso {
    bool cutoutBatch=false; unsigned routeClass=0; std::atomic<unsigned> directRoutes{0};
    std::atomic<bool> ready{false};     // cs + gfx built
    std::atomic<bool> building{false};
    std::atomic<ULONGLONG> nextTry{0};
    std::atomic<bool> noPrecache{false};  // the precached conversion failed here: wait for the per-pair one
    bool amplification = false;
    ID3D12PipelineState* cs = nullptr;  // converted mesh shader
    ID3D12PipelineState *mapCS=nullptr,*preCS=nullptr,*preVS=nullptr; std::atomic<ID3D12RootSignature*> preRs{nullptr};
    std::atomic<bool> preQueued{false};
    std::wstring prePrefix;
    std::vector<char> prePixel;
    int preUav=-1; UINT reverseWorld=0; ID3D12PipelineState *binnedID=nullptr,*compactMaterial=nullptr; UINT worldSamples=0; bool worldPair=false;
    ID3D12PipelineState *sceneId=nullptr,*sceneMat=nullptr,*sceneFused=nullptr;
    std::string materialCode;bool matWide=false,matDense=false;ID3D12RootSignature* matRoot=nullptr;UINT64 pixelMask=0;int matUav=-1,matSrv=-1;
    ID3D12PipelineState *captureQuad=nullptr,*shadeQuad=nullptr,*replayQuad=nullptr;
    ID3D12CommandSignature* sceneSig=nullptr;
    int cullSrv=-1;
    int sceneOff=-1; UINT sceneTargets=0,sceneMask=0; bool sceneReverse=false,scenePrepass=false;
    std::atomic<UINT64> visibilityCount{0}; ID3D12PipelineState *idPass=nullptr,*materialPass=nullptr,*cornerId=nullptr,*cornerMaterial=nullptr,*shadowPass=nullptr;
    ID3D12PipelineState* gfx = nullptr; // generated VS + original PS
    ID3D12RootSignature* rs = nullptr;
    ID3D12RootSignature* computeRs = nullptr;  // compute variant of rs (see RsInfo)
    UINT maxPrims = 0;
    UINT maxGroups = 0;                 // groups that fit in scratch (see converter, ABI v2)
    UINT idxRegion = 0;                 // bytes of the index region at the start of scratch
    UINT idxBytes = 0, vtxBytes = 0;    // scratch bytes per group: indices (maxPrims*12), vertices (maxVerts*rowBytes)
    int emuUav = -1, emuSrv = -1, emuArgs = -1, emuOff = -1;  // root parameter indices in rs
    std::string ms, ps;
    std::vector<char> baseStream;       // app subobjects minus MS/AS/PS/VS/CACHED_PSO/topology
    std::vector<char> psBytes;
    // ABI v11 "corner" (meshemu\corner.txt): the mesh shader as a vertex shader per primitive corner, drawn
    // with DrawInstanced(cornerVerts, groups): no compute pass, no scratch, no barrier (see CornerReady).
    std::atomic<bool> cornerReady{false}, cornerBuilding{false}, cornerNo{false};
    std::atomic<ULONGLONG> cornerNextTry{0};
    ID3D12PipelineState* corner = nullptr;
    UINT cornerVerts = 0;
    // What kind of pipeline it is, for the corner statistics and filter (PsoClassOf): bit 0 a pixel shader,
    // 1-4 the depth function, 5 depth test on, 6 depth written, 7-10 render targets, 11-12 cull mode, 13 blending
    // on target 0, 14 stencil on.
    UINT cls = 0;
};

constexpr UINT kClsCount = 1u << 15;
static std::atomic<uint64_t> g_clsDraws[kClsCount][4];      // corner direct, corner indirect, v10 direct, v10 indirect
static std::atomic<UINT> g_cornerFilter{0};                 // meshemu\corner-filter.txt (CornerFiltered)
static std::atomic<ULONGLONG> g_clsNextLog{0};
// The title draws its main view's depth first with mesh shaders of their own (no pixel shader) and then colour
// with "greater or equal" against it (reversed depth). Two different shaders give positions that differ in their
// last bits once the driver compiles them (which multiply-adds it fuses depends on what else the shader holds:
// the corner vertex shader runs the mesh shader twice), and in world coordinates of kilometres a last bit is a
// millimetre: whole walls failed the test and stayed black (runs 2026-11-29). So the depth-only pipelines of the
// main view are pushed back by this many depth units, a few millimetres at arm's length; the colour pass then
// writes its own depth. meshemu\prepass-bias.txt: another count, 0 for none.
static std::atomic<int> g_cornerPrepassBias{131072};

static void ClsCount(const EmuPso* e, int which) {
    if (e) g_clsDraws[e->cls & (kClsCount - 1)][which].fetch_add(1, std::memory_order_relaxed);
}

// corner-filter.txt, a number of bits: 1 no corner draws for pipelines with a pixel shader, 2 none for those
// without one, 4 none where the depth test is "equal", 8 none where depth is not written, 16 the bits before
// hold for indirect draws only, 32 none where depth is written.
static bool CornerFiltered(const EmuPso* e, bool indirect) {
    UINT f = g_cornerFilter.load(std::memory_order_relaxed);
    if (!f) return false;
    if ((f & 16) && !indirect) return false;
    bool ps = e->cls & 1, write = e->cls & 0x40;
    UINT func = (e->cls >> 1) & 15;
    return ((f & 1) && ps) || ((f & 2) && !ps) || ((f & 4) && func == D3D12_COMPARISON_FUNC_EQUAL) ||
           ((f & 8) && !write) || ((f & 32) && write);
}

// D3D12 can recycle COM addresses. Associate mesh metadata with the live
// object; never infer its kind from an address left by a released PSO.
static constexpr GUID meshPsoTag={0xcab1a862,0x83a1,0x4ea2,{0xae,0x4e,0x35,0x87,0x59,0x58,0x54,0x38}};
static constexpr GUID meshSigTag={0xecf1eb16,0x6fff,0x4583,{0xb7,0x09,0x5f,0x60,0xac,0x31,0xcd,0x83}};
static std::atomic<uint64_t> stalePso{0}, staleSig{0}, rootMismatch{0}, notReady{0}, exactRoot{0};
template<class T,class V> static bool LiveTag(T* obj,const GUID& tag,V expected){
    UINT size=sizeof(V);V actual{};
    return obj && SUCCEEDED(obj->GetPrivateData(tag,&size,&actual)) && size==sizeof(V) && actual==expected;
}
static std::shared_mutex g_psoMu;
static std::unordered_map<ID3D12PipelineState*, EmuPso*> g_emuPso;

static EmuPso* FindEmu(ID3D12PipelineState* pso) {
    if (!pso) return nullptr;
    std::shared_lock<std::shared_mutex> lk(g_psoMu);
    auto it = g_emuPso.find(pso);
    if(it==g_emuPso.end())return nullptr;
    auto e=it->second;
    lk.unlock();
    if(LiveTag(pso,meshPsoTag,e))return e;
    ++stalePso;
    std::unique_lock<std::shared_mutex> write(g_psoMu);
    auto old=g_emuPso.find(pso);
    if(old!=g_emuPso.end() && old->second==e)g_emuPso.erase(old);
    return nullptr;
}

// ---------------------------------------------------------------------------------------------
// Background shader conversion: meshemu\tools\meshemu-conv.exe (or convert.py) dump -> cache whenever a new
// pipeline is dumped, after a once-per-session precache of the game's pak (precache\).
// ---------------------------------------------------------------------------------------------

static std::mutex g_convMu;
static bool g_convRunning = false, g_convPending = false;

static bool HaveConvExe() {
    return GetFileAttributesW((g_dir + L"tools\\meshemu-conv.exe").c_str()) != INVALID_FILE_ATTRIBUTES;
}

// Runs the converter with output appended to convert.log: tools\meshemu-conv.exe <args>, or without it
// `python -I tools\convert.py <args>` (same arguments). Returns the exit code (~0u if it could not run).
static DWORD RunConvertTool(const std::wstring& args, DWORD priority) {
    std::wstring tools = g_dir + L"tools\\";
    std::wstring cmd;
    if (HaveConvExe()) {
        cmd = L"\"" + tools + L"meshemu-conv.exe\" " + args;
    } else {
        std::wstring script = tools + L"convert.py";
        if (GetFileAttributesW(script.c_str()) == INVALID_FILE_ATTRIBUTES) {
            LOG_N(1, "no tools\\meshemu-conv.exe or tools\\convert.py next to the proxy; automatic conversion disabled");
            return ~0u;
        }
        cmd = L"python -I \"" + script + L"\" " + args;
    }
    SECURITY_ATTRIBUTES sa = {sizeof(sa), nullptr, TRUE};
    HANDLE logf = quietProxy ? CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr) : CreateFileW((g_dir + L"convert.log").c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                              OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    STARTUPINFOW si = {sizeof(si)};
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = si.hStdError = logf;
    PROCESS_INFORMATION pi = {};
    DWORD code = ~0u;
    if (CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | priority, nullptr, tools.c_str(),
                       &si, &pi)) {
        WaitForSingleObject(pi.hProcess, INFINITE);
        GetExitCodeProcess(pi.hProcess, &code);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    } else {
        Log("could not start the converter (%lu): %ls", GetLastError(), cmd.c_str());
    }
    if (logf != INVALID_HANDLE_VALUE) CloseHandle(logf);
    return code;
}

static void RunConverter() {
    ULONGLONG t0 = GetTickCount64();
    DWORD code = RunConvertTool(L"\"" + g_dir + L"dump\" \"" + g_dir + L"cache\"", BELOW_NORMAL_PRIORITY_CLASS);
    if (code != ~0u)
        Log("converter finished (exit %lu, %llu ms)", code, (unsigned long long)(GetTickCount64() - t0));
}

// --- Pipeline labels and the skip list ------------------------------------------------------------
// meshemu\gpuprof.txt turns on the whole-frame GPU profiler, which reports GPU time per pipeline, labelled by
// its shaders' ids. meshemu\skip.txt lists shader ids (or id prefixes, 8+ hex digits; '#' starts a comment):
// draws and dispatches with a pipeline using one of them are dropped, to measure or remove a pass.

static std::shared_mutex g_lblMu;
static std::unordered_map<ID3D12PipelineState*, int> g_psoLabel;  // pipeline -> label index
static std::unordered_map<std::string, int> g_labelIdx;
static std::vector<std::string> g_labelStr;
static std::unordered_set<ID3D12PipelineState*> g_skipPso;
static std::unordered_set<ID3D12PipelineState*> g_depthPso;  // graphics/mesh pipelines without a pixel shader
// meshemu\skip-shadows.txt: drop depth-only draws into square viewports (shadow maps).
static std::atomic<bool> g_skipShadows{false};
static std::atomic<uint64_t> g_shadowSkipped{0};
static std::vector<std::string> g_skipIds;
static std::once_flag g_skipOnce;
static std::atomic<bool> g_skipOn{false};
static std::atomic<bool> g_gpWanted{false};  // gpuprof.txt present (checked at device creation)
// meshemu\dumpids.txt: shader ids (or prefixes) whose DXIL is written to dump\gp\<id>.<stage>.dxil.
static std::vector<std::string> g_dumpIds;
static std::atomic<bool> g_dumpOn{false};
static std::atomic<bool> g_skipNN{false}, g_fastNN{false};  // meshemu\skip-nn.txt / fast-nn.txt (see UsesDot4)
static std::atomic<bool> g_batch{false};                    // meshemu\batch.txt (see FlushBatch)
static std::atomic<bool> g_corner{false};                   // meshemu\corner.txt (see CornerReady)
static std::atomic<bool> g_syncBuild{false};                // meshemu\sync-build.txt (see CornerReady)
static std::atomic<bool> g_cornerNoDirect{false};           // meshemu\corner-nodirect.txt: direct dispatches the v10 way
static std::atomic<int> g_cornerSync{0};                    // meshemu\corner-sync.txt: a wait before corner draws (test)
// meshemu\skip-slow.txt: draws of pipelines whose mesh shader only converts to the slow path (the whole
// group in a compute pass, vertices through scratch) are dropped; VS-mode conversions still draw.
static std::atomic<bool> g_skipSlow{false};
// batch.txt may hold "<arena MB> <draws per batch>": a batch's draws sit at scratch offsets up to the arena
// (GTA's groups write ~17 KB of vertices each), and a batch holds at most that many draws.
static UINT64 g_batchArena = 64ull << 20;
static UINT g_batchMax = 64;

static void ReadIdFile(const wchar_t* name, std::vector<std::string>& out) {
    FILE* f = _wfopen((g_dir + name).c_str(), L"r");
    if (!f) return;
    char line[512];
    while (fgets(line, sizeof line, f)) {
        if (char* c = strchr(line, '#')) *c = 0;
        for (char* tok = strtok(line, " \t\r\n,;"); tok; tok = strtok(nullptr, " \t\r\n,;")) {
            std::string s;
            bool hex = true;
            for (char* p = tok; *p; p++) {
                if (!isxdigit((unsigned char)*p)) { hex = false; break; }
                s += (char)tolower((unsigned char)*p);
            }
            if (hex && s.size() >= 8) out.push_back(s);
        }
    }
    fclose(f);
}

static void LoadSkipList() {
    ReadIdFile(L"skip.txt", g_skipIds);
    g_skipOn = !g_skipIds.empty();
    if (g_skipOn) Log("skip list: %zu shader ids from skip.txt", g_skipIds.size());
    ReadIdFile(L"dumpids.txt", g_dumpIds);
    g_dumpOn = !g_dumpIds.empty();
    if (g_dumpOn) Log("dump list: %zu shader ids from dumpids.txt", g_dumpIds.size());
    g_batch = GetFileAttributesW((g_dir + L"batch.txt").c_str()) != INVALID_FILE_ATTRIBUTES;
    if (g_batch) {
        if (FILE* f = _wfopen((g_dir + L"batch.txt").c_str(), L"rb")) {
            unsigned mb = 0, n = 0;
            int got = fscanf(f, "%u %u", &mb, &n);
            fclose(f);
            if (got >= 1 && mb >= 4 && mb <= 512) g_batchArena = (UINT64)mb << 20;
            if (got >= 2 && n >= 1 && n <= 1024) g_batchMax = n;
        }
        Log("mesh batching: ON (batch.txt): emulated mesh draws share one barrier per batch (%llu MB arena, "
            "up to %u draws)", (unsigned long long)(g_batchArena >> 20), g_batchMax);
    }
    g_corner = GetFileAttributesW((g_dir + L"corner.txt").c_str()) != INVALID_FILE_ATTRIBUTES;
    g_cornerNoDirect = GetFileAttributesW((g_dir + L"corner-nodirect.txt").c_str()) != INVALID_FILE_ATTRIBUTES;
    g_syncBuild = GetFileAttributesW((g_dir + L"sync-build.txt").c_str()) != INVALID_FILE_ATTRIBUTES;
    if (g_syncBuild) Log("late pipeline builds on the drawing thread (sync-build.txt)");
    if (g_corner && g_cornerNoDirect) Log("corner draws: not for direct dispatches (corner-nodirect.txt)");
    if (FILE* f = _wfopen((g_dir + L"corner-filter.txt").c_str(), L"rb")) {
        int v = 0;
        if (fscanf(f, "%d", &v) != 1) v = 0;
        fclose(f);
        g_cornerFilter = (UINT)v;
        Log("corner draws: filter %d (corner-filter.txt): 1 not for pipelines with a pixel shader, 2 not for those "
            "without, 4 not where the depth test is equal, 8 not where depth is not written, 32 not where it is, "
            "16 the filter for indirect draws only", v);
    }
    if (FILE* f = _wfopen((g_dir + L"prepass-bias.txt").c_str(), L"rb")) {
        int v = 0;
        if (fscanf(f, "%d", &v) != 1) v = 0;
        fclose(f);
        g_cornerPrepassBias = v < 0 ? 0 : v;
    }
    Log("the main view's depth-only mesh pipelines are pushed back by %d depth units (prepass-bias.txt)",
        g_cornerPrepassBias.load());
    if (FILE* f = _wfopen((g_dir + L"corner-sync.txt").c_str(), L"rb")) {
        int v = 1;
        if (fscanf(f, "%d", &v) != 1) v = 1;
        fclose(f);
        g_cornerSync = v;
        Log("corner draws: sync test %d (corner-sync.txt): 1 a wait for all unordered-access writes before each "
            "indirect corner draw, 2 before direct ones too", v);
    }
    if (g_corner)
        Log("corner draws: ON (corner.txt): a mesh shader with a corner conversion (cache\\*.cv11.dxil) is drawn "
            "in one step, DrawInstanced with no compute pass before it");
    g_skipSlow = GetFileAttributesW((g_dir + L"skip-slow.txt").c_str()) != INVALID_FILE_ATTRIBUTES;
    if (g_skipSlow) Log("slow-path mesh shaders: SKIPPED (skip-slow.txt): only VS-mode conversions draw");
    g_skipShadows = GetFileAttributesW((g_dir + L"skip-shadows.txt").c_str()) != INVALID_FILE_ATTRIBUTES;
    if (g_skipShadows) {
        g_skipOn = true;
        Log("shadow maps: SKIPPED (skip-shadows.txt): depth-only draws into square viewports are dropped");
    }
    g_skipNN = GetFileAttributesW((g_dir + L"skip-nn.txt").c_str()) != INVALID_FILE_ATTRIBUTES;
    g_fastNN = !g_skipNN.load() && GetFileAttributesW((g_dir + L"fast-nn.txt").c_str()) != INVALID_FILE_ATTRIBUTES;
    if (g_skipNN) {
        g_skipOn = true;  // the draw hooks drop the network's dispatches
        Log("neural-network layers: SKIPPED (skip-nn.txt)");
    } else if (g_fastNN) {
        Log("neural-network layers: rewritten as integer math (fast-nn.txt)");
    }
    // Pipelines are always labelled, so that the emulator's menu can turn the skips on and off in play
    // (Meshemu_Skips).
    g_skipOn = true;
}

// The skip list's draws dropped (skip.txt); the emulator's menu turns it off and on in play.
static std::atomic<bool> g_listLive{true};

// The emulator's F5 menu (VIctory, victory-gpu overlay.rs) turns these while the game runs. Bits: 0 shadow
// maps skipped, 1 the skip list's draws dropped, 2 a skip list was read. set < 0 only asks; otherwise bits 0
// and 1 of set are the new state (the skip list's from the next pipeline set on a list). Returns the state.
extern "C" int Meshemu_Skips(int set) {
    std::call_once(g_skipOnce, LoadSkipList);
    if (set >= 0) {
        bool shadows = (set & 1) != 0, list = (set & 2) != 0;
        if (shadows != g_skipShadows.load())
            Log("shadow maps: %s (the emulator's F5 menu)", shadows ? "SKIPPED" : "drawn");
        if (list != g_listLive.load())
            Log("skip list: %s (the emulator's F5 menu)", list ? "on" : "off, every mesh shader drawn");
        g_skipShadows = shadows;
        g_listLive = list;
    }
    return (g_skipShadows.load() ? 1 : 0) | (g_listLive.load() ? 2 : 0) | (g_skipIds.empty() ? 0 : 4);
}

static bool IdMatch(const std::vector<std::string>& ids, const std::string& id) {
    for (auto& s : ids)
        if (id.compare(0, s.size(), s) == 0) return true;
    return false;
}
static bool SkipMatch(const std::string& id) { return IdMatch(g_skipIds, id); }

static void MaybeDump(const std::string& id, const D3D12_SHADER_BYTECODE* bc, const char* stage) {
    if (!g_dumpOn.load() || id.empty() || !bc || !IdMatch(g_dumpIds, id)) return;
    CreateDirectoryW((g_dir + L"dump").c_str(), nullptr);
    CreateDirectoryW((g_dir + L"dump\\gp").c_str(), nullptr);
    if (WriteFileBytes(g_dir + L"dump\\gp\\" + Widen(id) + L"." + Widen(stage) + L".dxil", bc->pShaderBytecode,
                       bc->BytecodeLength))
        Log("dump list: wrote %s.%s.dxil (%zu bytes)", id.c_str(), stage, (size_t)bc->BytecodeLength);
}

// --- Neural-network layers (packed 8-bit dot products) ---------------------------------------------
// The console runs neural-network passes as compute shaders full of dx.op.dot4AddPacked, which a GTX 1070
// runs ~200x below its integer rate. meshemu\skip-nn.txt drops every dispatch of such a shader;
// meshemu\fast-nn.txt instead runs them with the dot products written out as integer math (meshemu-conv
// --opt, bit-exact, cached in cache\opt\). skip-nn wins if both are there.
static std::mutex g_nnMu;
static std::unordered_map<std::string, bool> g_nnOf;  // shader id -> uses dot4

static void PushBits(std::vector<uint8_t>& bits, uint32_t v, int w) {
    for (int i = 0; i < w; i++) bits.push_back((v >> i) & 1);
}

// The name as LLVM bitstream bits (LSB first): one VBR6 operand per character, as VIctory's writer spells
// names in unabbreviated records, or a char6 array, as LLVM's own writer does.
static std::vector<uint8_t> NameBits(const char* s, bool char6) {
    static const char* c6 = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._";
    std::vector<uint8_t> bits;
    for (const char* c = s; *c; c++) {
        if (char6) {
            PushBits(bits, (uint32_t)(strchr(c6, *c) - c6), 6);
            continue;
        }
        uint32_t v = (unsigned char)*c;
        for (;;) {
            uint32_t chunk = v & 31;
            v >>= 5;
            PushBits(bits, chunk | (v ? 32u : 0u), 6);
            if (!v) break;
        }
    }
    return bits;
}

static inline uint64_t BitsAt(const unsigned char* p, size_t n, size_t off) {
    size_t byte = off >> 3;
    unsigned sh = off & 7;
    unsigned char t[16] = {};
    if (byte < n) memcpy(t, p + byte, (std::min)((size_t)9, n - byte));
    uint64_t lo;
    memcpy(&lo, t, 8);
    return sh ? (lo >> sh) | ((uint64_t)t[8] << (64 - sh)) : lo;
}

static bool FindBits(const unsigned char* p, size_t n, const std::vector<uint8_t>& pat) {
    size_t L = pat.size();
    if (!L || n * 8 < L) return false;
    std::vector<uint64_t> want, mask;
    for (size_t i = 0; i < L; i += 64) {
        size_t len = (std::min)((size_t)64, L - i);
        uint64_t w = 0;
        for (size_t j = 0; j < len; j++) w |= (uint64_t)pat[i + j] << j;
        want.push_back(w);
        mask.push_back(len == 64 ? ~0ull : ((1ull << len) - 1));
    }
    for (size_t off = 0; off + L <= n * 8; off++) {
        if ((BitsAt(p, n, off) & mask[0]) != want[0]) continue;
        size_t k = 1;
        while (k < want.size() && (BitsAt(p, n, off + 64 * k) & mask[k]) == want[k]) k++;
        if (k == want.size()) return true;
    }
    return false;
}

static bool DxilBitcode(const D3D12_SHADER_BYTECODE& bc, const unsigned char** bits, size_t* size) {
    const unsigned char* p = (const unsigned char*)bc.pShaderBytecode;
    size_t n = bc.BytecodeLength;
    if (!p || n < 32 || memcmp(p, "DXBC", 4)) return false;
    uint32_t parts;
    memcpy(&parts, p + 28, 4);
    if (parts > 64 || 32 + (size_t)parts * 4 > n) return false;
    for (uint32_t i = 0; i < parts; i++) {
        uint32_t off, psz;
        memcpy(&off, p + 32 + i * 4, 4);
        if ((size_t)off + 8 > n || memcmp(p + off, "DXIL", 4)) continue;
        memcpy(&psz, p + off + 4, 4);
        size_t prog = (size_t)off + 8;  // program header: version, size; then the bitcode header
        if (prog + 24 > n || memcmp(p + prog + 8, "DXIL", 4)) return false;
        uint32_t bcOff, bcSize;
        memcpy(&bcOff, p + prog + 16, 4);
        memcpy(&bcSize, p + prog + 20, 4);
        size_t start = prog + 8 + bcOff;
        if (start + bcSize > n) return false;
        *bits = p + start;
        *size = bcSize;
        return true;
    }
    return false;
}

static bool UsesDot4(const D3D12_SHADER_BYTECODE& bc, const std::string& id) {
    {
        std::lock_guard<std::mutex> lk(g_nnMu);
        auto it = g_nnOf.find(id);
        if (it != g_nnOf.end()) return it->second;
    }
    static const std::vector<uint8_t> vbr = NameBits("dot4AddPacked", false), c6 = NameBits("dot4AddPacked", true);
    const unsigned char* bits = nullptr;
    size_t n = 0;
    bool r = DxilBitcode(bc, &bits, &n) && (FindBits(bits, n, vbr) || FindBits(bits, n, c6));
    std::lock_guard<std::mutex> lk(g_nnMu);
    g_nnOf[id] = r;
    return r;
}

static bool OptShader(const D3D12_SHADER_BYTECODE& bc, std::vector<char>& out);  // below, beside Lower16

static int LabelIndex(const std::string& label) {  // g_lblMu held exclusively
    auto it = g_labelIdx.find(label);
    if (it != g_labelIdx.end()) return it->second;
    int i = (int)g_labelStr.size();
    g_labelStr.push_back(label);
    g_labelIdx[label] = i;
    return i;
}

// "<size>KB", plus the thread group size for compute shaders when the container's PSV0 part has it
// (PSVRuntimeInfo2: NumThreadsX/Y/Z at offset 36 of the runtime info).
static std::string ShaderNote(const D3D12_SHADER_BYTECODE& bc, bool threads) {
    char buf[64];
    snprintf(buf, sizeof buf, "%zuKB", (size_t)((bc.BytecodeLength + 1023) / 1024));
    std::string out = buf;
    const unsigned char* p = (const unsigned char*)bc.pShaderBytecode;
    size_t n = bc.BytecodeLength;
    if (!threads || n < 32 || memcmp(p, "DXBC", 4)) return out;
    uint32_t parts;
    memcpy(&parts, p + 28, 4);
    if (parts > 64 || 32 + (size_t)parts * 4 > n) return out;
    for (uint32_t i = 0; i < parts; i++) {
        uint32_t off, psz, ri;
        memcpy(&off, p + 32 + i * 4, 4);
        if ((size_t)off + 12 > n || memcmp(p + off, "PSV0", 4)) continue;
        memcpy(&psz, p + off + 4, 4);
        memcpy(&ri, p + off + 8, 4);
        if (ri >= 48 && psz >= 52 && (size_t)off + 8 + 52 <= n) {
            uint32_t t[3];
            memcpy(t, p + off + 12 + 36, 12);
            snprintf(buf, sizeof buf, " %ux%ux%u", t[0], t[1], t[2]);
            out += buf;
        }
        break;
    }
    return out;
}

static void RegisterPso(void* obj, const char* kind, const D3D12_SHADER_BYTECODE* a, const D3D12_SHADER_BYTECODE* b) {
    if (!obj) return;
    std::call_once(g_skipOnce, LoadSkipList);
    if (!g_gpWanted.load() && !g_skipOn.load() && !g_dumpOn.load()) return;
    std::string ia = a && a->pShaderBytecode && a->BytecodeLength ? ShaderId(*a) : "";
    std::string ib = b && b->pShaderBytecode && b->BytecodeLength ? ShaderId(*b) : "";
    bool cs0 = !strcmp(kind, "cs"), mesh0 = !strcmp(kind, "mesh");
    MaybeDump(ia, a, cs0 ? "cs" : mesh0 ? "ms" : "vs");
    MaybeDump(ib, b, "ps");
    bool nn = cs0 && (g_skipNN.load() || g_fastNN.load()) && !ia.empty() && UsesDot4(*a, ia);
    if (nn) LOG_N(500, "neural-network layer %s (%s)", ia.c_str(), g_skipNN.load() ? "skipped" : "integer math");
    if (!g_gpWanted.load() && !g_skipOn.load()) return;
    ID3D12PipelineState* pso = nullptr;
    if (FAILED(((IUnknown*)obj)->QueryInterface(IID_PPV_ARGS(&pso)))) return;
    std::string label = kind;
    if (!ia.empty()) label += " " + ia.substr(0, 16);
    if (!ib.empty()) label += " " + ib.substr(0, 16);
    bool cs = !strcmp(kind, "cs");
    if (!ia.empty() && !ib.empty()) label += " (" + ShaderNote(*a, false) + ", " + ShaderNote(*b, false) + ")";
    else if (!ia.empty()) label += " (" + ShaderNote(*a, cs) + ")";
    else if (!ib.empty()) label += " (ps " + ShaderNote(*b, false) + ")";
    if (nn) label += g_skipNN.load() ? " NN skipped" : " NN int-math";
    bool depth = !cs0 && ib.empty();
    if (depth) label += " depth-only";
    bool skip = (nn && g_skipNN.load()) ||
                (g_skipOn.load() && ((!ia.empty() && SkipMatch(ia)) || (!ib.empty() && SkipMatch(ib))));
    {
        std::unique_lock<std::shared_mutex> lk(g_lblMu);
        g_psoLabel[pso] = LabelIndex(label);
        if (skip) g_skipPso.insert(pso);
        else g_skipPso.erase(pso);
        if (depth) g_depthPso.insert(pso);
        else g_depthPso.erase(pso);
    }
    if (skip) LOG_N(300, "skip list: pipeline %s is skipped", label.c_str());
    pso->Release();
}

static void RegisterStream(void* obj, const StreamView& sv) {
    if (auto cs = sv.shader(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_CS)) RegisterPso(obj, "cs", cs, nullptr);
    else if (auto ms = sv.shader(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_MS))
        RegisterPso(obj, "mesh", ms, sv.shader(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PS));
    else RegisterPso(obj, "gfx", sv.shader(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_VS), sv.shader(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PS));
}

static void PsoInfo(ID3D12PipelineState* pso, int* label, bool* skip, bool* depth) {
    *label = -1;
    *skip = false;
    *depth = false;
    if (!pso || (!g_gpWanted.load() && !g_skipOn.load())) return;
    std::shared_lock<std::shared_mutex> lk(g_lblMu);
    auto it = g_psoLabel.find(pso);
    if (it != g_psoLabel.end()) *label = it->second;
    *skip = g_skipOn.load() && g_listLive.load(std::memory_order_relaxed) && g_skipPso.count(pso);
    *depth = g_depthPso.count(pso) != 0;
}

// --- Native 16-bit lowering for the game's own shaders -------------------------------------------
// GPUs without Native16BitShaderOps (e.g. Pascal) reject pipelines whose shaders use 16-bit types. The game's
// use is limited to 16-bit-float typed loads, which convert.py --lower16 rewrites as 32-bit loads. Lowered
// shaders are cached in cache\lower16\<id>.dxil.

static UINT64 ShaderFeatureFlags(const D3D12_SHADER_BYTECODE& bc);

constexpr UINT64 kNeedsNative16 = 0x40000;  // D3D_SHADER_REQUIRES_NATIVE_16BIT_OPS
constexpr UINT64 kNeedsBarycentrics = 0x20000;  // D3D_SHADER_REQUIRES_BARYCENTRICS
static std::atomic<int> g_native16{-1};       // device support (-1 unknown)
static std::atomic<int> g_bary{-1};           // device support for SV_Barycentrics (-1 unknown)
static std::mutex g_lower16Mu;

// Shaders that meshemu-conv --lower16 rewrites: native 16-bit ops (always lowered when a pipeline fails), and
// barycentrics on GPUs without them (the converter interpolates the per-corner inputs in hardware instead).
static bool Needs16(const D3D12_SHADER_BYTECODE* bc) {
    if (!bc || !bc->pShaderBytecode || !bc->BytecodeLength) return false;
    UINT64 f = ShaderFeatureFlags(*bc);
    return (f & kNeedsNative16) || ((f & kNeedsBarycentrics) && g_bary.load() == 0);
}

// Up front, for the pixel shader of an emulated mesh pipeline: only what this GPU actually lacks.
static bool LacksFeatureFor(const D3D12_SHADER_BYTECODE* bc) {
    if (!bc || !bc->pShaderBytecode || !bc->BytecodeLength) return false;
    UINT64 f = ShaderFeatureFlags(*bc);
    return ((f & kNeedsNative16) && g_native16.load() == 0) || ((f & kNeedsBarycentrics) && g_bary.load() == 0);
}

static bool Lower16(const D3D12_SHADER_BYTECODE& bc, std::vector<char>& out) {
    std::lock_guard<std::mutex> lk(g_lower16Mu);
    std::string id = ShaderId(bc);
    if (ReadFileBytes(g_dir + L"precache\\lower16\\" + Widen(id) + L".dxil", out)) return true;
    std::wstring dst = g_dir + L"cache\\lower16\\" + Widen(id) + L".dxil";
    if (ReadFileBytes(dst, out)) return true;
    CreateDirectoryW((g_dir + L"cache\\lower16").c_str(), nullptr);
    CreateDirectoryW((g_dir + L"dump\\lower16").c_str(), nullptr);
    std::wstring src = g_dir + L"dump\\lower16\\" + Widen(id) + L".dxil";
    WriteFileBytes(src, bc.pShaderBytecode, bc.BytecodeLength);
    ULONGLONG t0 = GetTickCount64();
    bool ok = RunConvertTool(L"--lower16 \"" + src + L"\" \"" + dst + L"\"", NORMAL_PRIORITY_CLASS) == 0 &&
              ReadFileBytes(dst, out);
    Log("lowered shader %s (16-bit/barycentrics, flags %llx): %s (%llu ms)", id.c_str(),
        (unsigned long long)ShaderFeatureFlags(bc), ok ? "ok" : "FAILED, see convert.log",
        (unsigned long long)(GetTickCount64() - t0));
    return ok;
}

// meshemu-conv --opt: the network layer with its dot products written out; cached in cache\opt\<id>.dxil.
static std::mutex g_optMu;
static bool OptShader(const D3D12_SHADER_BYTECODE& bc, std::vector<char>& out) {
    std::string id = ShaderId(bc);
    std::wstring dst = g_dir + L"cache\\opt\\" + Widen(id) + L".dxil";
    if (ReadFileBytes(dst, out)) return true;
    std::lock_guard<std::mutex> lk(g_optMu);
    if (ReadFileBytes(dst, out)) return true;
    static std::atomic<int> failures{0};
    if (failures.load() > 20 || !HaveConvExe()) return false;
    CreateDirectoryW((g_dir + L"cache").c_str(), nullptr);
    CreateDirectoryW((g_dir + L"cache\\opt").c_str(), nullptr);
    CreateDirectoryW((g_dir + L"dump").c_str(), nullptr);
    CreateDirectoryW((g_dir + L"dump\\opt").c_str(), nullptr);
    std::wstring src = g_dir + L"dump\\opt\\" + Widen(id) + L".dxil";
    WriteFileBytes(src, bc.pShaderBytecode, bc.BytecodeLength);
    ULONGLONG t0 = GetTickCount64();
    bool ok = RunConvertTool(L"--opt \"" + src + L"\" \"" + dst + L"\"", NORMAL_PRIORITY_CLASS) == 0 &&
              ReadFileBytes(dst, out);
    if (!ok) failures++;
    Log("network layer %s rewritten with integer-math dot products: %s (%llu ms)", id.c_str(),
        ok ? "ok" : "FAILED, see convert.log", (unsigned long long)(GetTickCount64() - t0));
    return ok;
}

// Precache (meshemu-conv.exe only): every mesh shader in the game's pak that runs in VS mode is converted
// ahead of time into precache\<ms>.cs10.dxil/.vs10.dxil/.meta10, which do not depend on the pixel shader, so
// BuildEmu finds pipelines the game has never created before. --lower16 on GPUs without native 16-bit ops
// also fills precache\lower16\. The exe skips the scan when the pak and the exe are unchanged (stamp.txt).
static void RunPrecache() {
    if (!HaveConvExe()) return;
    ULONGLONG t0 = GetTickCount64();
    std::wstring meshemu = g_dir.substr(0, g_dir.size() - 1);  // no trailing '\' before the quote; the exe walks up
    DWORD code = RunConvertTool(L"precache \"" + meshemu + L"\" \"" + g_dir + L"precache\"" +
                                    (g_native16.load() == 0 ? L" --lower16" : L""),
                                BELOW_NORMAL_PRIORITY_CLASS);
    if (code != ~0u)
        Log("precache finished (exit %lu, %llu ms)", code, (unsigned long long)(GetTickCount64() - t0));
}

static void RequestConvert() {
    std::lock_guard<std::mutex> lk(g_convMu);
    if (g_convRunning) {
        g_convPending = true;
        return;
    }
    g_convRunning = true;
    std::thread([] {
        static std::once_flag precache;
        std::call_once(precache, RunPrecache);
        for (;;) {
            RunConverter();
            std::lock_guard<std::mutex> lk(g_convMu);
            if (!g_convPending) {
                g_convRunning = false;
                return;
            }
            g_convPending = false;
        }
    }).detach();
}

static void DumpMeshPipeline(const StreamView& sv, const std::string& ms, const std::string& ps, const std::string& as) {
    std::wstring dump = g_dir + L"dump\\";
    auto save = [&](D3D12_PIPELINE_STATE_SUBOBJECT_TYPE t, const std::string& id, const wchar_t* ext) {
        if (auto bc = sv.shader(t)) WriteFileBytes(dump + Widen(id) + ext, bc->pShaderBytecode, bc->BytecodeLength);
    };
    save(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_MS, ms, L".ms.dxil");
    save(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PS, ps, L".ps.dxil");
    save(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_AS, as, L".as.dxil");
    // A precached mesh shader needs no per-pair conversion; BuildEmu writes the .pair if its pipeline fails.
    if (as == "none" && GetFileAttributesW((g_dir + L"precache\\" + Widen(ms) + L".vs10.dxil").c_str()) != INVALID_FILE_ATTRIBUTES)
        return;
    std::string pair = ms + "_" + ps + (as != "none" ? "_" + as : "") + ".pair";
    if (WriteFileBytes(dump + Widen(pair), "", 0)) RequestConvert();
}

// Build the emulation pipelines for e from the cache. Returns false (with reason) if not possible yet.
static int PrepassBias(const EmuPso* e);
static void BiasStream(std::vector<char>& buf, int bias);
static bool BuildEmu(EmuPso* e, ID3D12Device2* dev, const char** why) {
    std::vector<char> csBytes, vsBytes, metaBytes;
    std::wstring cache = g_dir + L"cache\\";
    if (e->amplification) { *why = "amplification shader"; return false; }
    std::wstring pair = cache + Widen(e->ms + "_" + e->ps), pre = g_dir + L"precache\\" + Widen(e->ms);
    bool precached = false;
    if (!ReadFileBytes(pair + L".cs10.dxil", csBytes) || !ReadFileBytes(pair + L".vs10.dxil", vsBytes) ||
        !ReadFileBytes(pair + L".meta10", metaBytes)) {
        // No per-pair conversion (yet): the precached one for the mesh shader (.vs10 is written last).
        if (e->noPrecache || !ReadFileBytes(pre + L".vs10.dxil", vsBytes) || !ReadFileBytes(pre + L".cs10.dxil", csBytes) ||
            !ReadFileBytes(pre + L".meta10", metaBytes)) {
            *why = "not converted";
            return false;
        }
        precached = true;
    }
    // A precached conversion skips convert.py's VS/PS linkage check; if its pipeline fails, convert the pair.
    auto precacheFailed = [&] {
        if (!precached) return;
        e->noPrecache = true;
        if (WriteFileBytes(g_dir + L"dump\\" + Widen(e->ms + "_" + e->ps) + L".pair", "", 0)) RequestConvert();
    };
    RsInfo* ri = e->rs ? FindRs(e->rs) : nullptr;
    if (!ri || ri->emuUav < 0 || !ri->compute) { *why = "root signature has no emulation params"; return false; }
    unsigned mv = 0, mp = 0, rowBytes = 0, maxGroups = 0, idxRegion = 0;
    metaBytes.push_back(0);
    if (sscanf(metaBytes.data(), "%u %u %u %u %u", &mv, &mp, &rowBytes, &maxGroups, &idxRegion) != 5 || !maxGroups) {
        *why = "bad meta";
        return false;
    }
    // Vertices through scratch (rowBytes > 0): the slow path. skip-slow.txt drops it for good (no retries).
    if (rowBytes && g_skipSlow.load()) {
        e->nextTry = ~0ull;
        LOG_N(200, "ms=%s ps=%s: slow path, its draws dropped (skip-slow.txt)", e->ms.c_str(), e->ps.c_str());
        *why = "slow path (skip-slow.txt)";
        return false;
    }

    D3D12_COMPUTE_PIPELINE_STATE_DESC cd = {};
    cd.pRootSignature = ri->compute;
    cd.CS = {csBytes.data(), csBytes.size()};
    ID3D12PipelineState *cs = nullptr, *gfx = nullptr;
    HRESULT hr = dev->CreateComputePipelineState(&cd, IID_PPV_ARGS(&cs));
    if (FAILED(hr)) {
        Log("CreateComputePipelineState for ms=%s%s failed %08x", e->ms.c_str(), precached ? " (precached)" : "", hr);
        precacheFailed();
        *why = "compute PSO failed";
        return false;
    }
    StreamBuilder b;
    b.raw(e->baseStream.data(), e->baseStream.size());
    // As the corner pipeline: a colour pass drawn as corners tests against this one's depth too.
    if (int bias = PrepassBias(e)) BiasStream(b.buf, -bias);
    if (!e->psBytes.empty())
        b.add(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PS, D3D12_SHADER_BYTECODE{e->psBytes.data(), e->psBytes.size()});
    b.add(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_VS, D3D12_SHADER_BYTECODE{vsBytes.data(), vsBytes.size()});
    b.add(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PRIMITIVE_TOPOLOGY, D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE);
    auto nd = b.desc();
    hr = ORIG(t_devCreatePipelineState, dev, HRESULT(STDMETHODCALLTYPE*)(ID3D12Device2*, const D3D12_PIPELINE_STATE_STREAM_DESC*,
                                                                       REFIID, void**))(dev, &nd, IID_PPV_ARGS(&gfx));
    if (FAILED(hr)) {
        Log("emulated graphics PSO for ms=%s ps=%s%s failed %08x", e->ms.c_str(), e->ps.c_str(),
            precached ? " (precached)" : "", hr);
        cs->Release();
        precacheFailed();
        *why = "graphics PSO failed";
        return false;
    }
    if (precached) LOG_N(50, "ms=%s ps=%s: precached conversion", e->ms.c_str(), e->ps.c_str());
    e->maxPrims = mp;
    e->maxGroups = maxGroups;
    e->idxRegion = idxRegion;
    e->idxBytes = mp * 12;
    e->vtxBytes = mv * rowBytes;
    e->emuSrv = ri->emuSrv;
    e->emuUav = ri->emuUav;
    e->emuArgs = ri->emuArgs;
    e->emuOff = ri->emuOff;
    e->computeRs = ri->compute;
    e->cs = cs;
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
    if(enabled && e->routeClass!=4 && !precached && g_batch.load() && std::any_of(std::begin(pairs),std::end(pairs),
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
            LOG_N(6,"World compatible ms=%s ps=%s MRT=%u",e->ms.c_str(),e->ps.c_str(),e->sceneTargets);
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
    e->ready.store(true, std::memory_order_release);
    return true;
}

// ABI v11 "corner": the pipeline of e's corner conversion (cache\<ms>_<ps>.cv11.dxil + .meta11, written by
// meshemu-conv's corner pass). It needs nothing of the v10 emulation: no compute pipeline, no scratch buffer,
// no emulation root parameters. False (quietly) while the files are not there; cornerNo once they never
// will be (.cv11.no) or the driver refuses the pipeline.
// The units e's pipeline is pushed back by (g_cornerPrepassBias): a depth-only pipeline that writes depth under
// a "greater" test, which is the main view's depth pass (shadow maps test "less": left as they are).
static int PrepassBias(const EmuPso* e) {
    int bias = g_cornerPrepassBias.load(std::memory_order_relaxed);
    UINT func = (e->cls >> 1) & 15;
    bool greater = func == D3D12_COMPARISON_FUNC_GREATER || func == D3D12_COMPARISON_FUNC_GREATER_EQUAL;
    return bias > 0 && !(e->cls & 1) && (e->cls & 0x40) && greater ? bias : 0;
}

// The depth bias of a pipeline stream set to `bias` units (a rasterizer state is added if it has none).
static void BiasStream(std::vector<char>& buf, int bias) {
    size_t off = 0;
    while (off + sizeof(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE) <= buf.size()) {
        auto t = *(const D3D12_PIPELINE_STATE_SUBOBJECT_TYPE*)(buf.data() + off);
        size_t sz = SubObjSize(t);
        if (!sz || off + sz > buf.size()) return;
        if (t == D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RASTERIZER) {
            ((SubObj<D3D12_RASTERIZER_DESC>*)(buf.data() + off))->inner.DepthBias = bias;
            return;
        }
        if (t == D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RASTERIZER1) {
            ((SubObj<D3D12_RASTERIZER_DESC1>*)(buf.data() + off))->inner.DepthBias = (FLOAT)bias;
            return;
        }
        if (t == D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RASTERIZER2) {
            ((SubObj<D3D12_RASTERIZER_DESC2>*)(buf.data() + off))->inner.DepthBias = (FLOAT)bias;
            return;
        }
        off += sz;
    }
    SubObj<D3D12_RASTERIZER_DESC> r = {};
    r.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RASTERIZER;
    r.inner.FillMode = D3D12_FILL_MODE_SOLID;
    r.inner.CullMode = D3D12_CULL_MODE_BACK;
    r.inner.DepthClipEnable = TRUE;
    r.inner.DepthBias = bias;
    buf.insert(buf.end(), (const char*)&r, (const char*)&r + sizeof(r));
}

static std::atomic<uint64_t> g_cornerBuilt{0}, g_cornerRefused{0};
static std::atomic<ID3D12Device2*> g_cornerDev{nullptr};  // the device mesh pipelines are made on (kept)
#include "scene2/pack.h"
static std::atomic<bool> meshletReady{false};
#include "precorner/runtime.h"
static void CreatePre(EmuPso* e,ID3D12Device2* dev,RsInfo* ri,const std::wstring& prefix,
                      std::vector<char>& csCode,const std::vector<char>& vsCode,const std::vector<char>& alpha){
        D3D12_COMPUTE_PIPELINE_STATE_DESC cd={}; cd.pRootSignature=ri->compute;cd.CS={csCode.data(),csCode.size()};
        HRESULT ch=dev->CreateComputePipelineState(&cd,IID_PPV_ARGS(&e->preCS));
    StreamBuilder b;
    b.raw(e->baseStream.data(), e->baseStream.size());
    // The main view's depth-only pipelines are pushed back (g_cornerPrepassBias).
    if (int bias = PrepassBias(e)) BiasStream(b.buf, -bias);
    const auto& pixel=alpha.empty()?e->psBytes:alpha;
    std::vector<char> optimized;
    if(!alpha.empty()){
        auto file=g_dir+L"../cutout/"+Widen(ShaderId({alpha.data(),alpha.size()}))+L".dxil";
        if(!ReadFileBytes(file,optimized))optimized.clear();
    }
    const auto& selected=optimized.empty()?pixel:optimized;
    const auto pixelOffset=b.buf.size();
    if (!pixel.empty())
        b.add(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PS, D3D12_SHADER_BYTECODE{selected.data(), selected.size()});
    b.add(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_VS, D3D12_SHADER_BYTECODE{vsCode.data(), vsCode.size()});
    b.add(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PRIMITIVE_TOPOLOGY, D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE);
    auto nd = b.desc();
    ID3D12PipelineState* pso = nullptr;
    HRESULT hr = ORIG(t_devCreatePipelineState, dev, HRESULT(STDMETHODCALLTYPE*)(ID3D12Device2*, const D3D12_PIPELINE_STATE_STREAM_DESC*,
                                                                       REFIID, void**))(dev, &nd, IID_PPV_ARGS(&pso));
    if(FAILED(hr) && !optimized.empty()){
        b.buf.resize(pixelOffset);
        b.add(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PS,D3D12_SHADER_BYTECODE{pixel.data(),pixel.size()});
        b.add(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_VS,D3D12_SHADER_BYTECODE{vsCode.data(),vsCode.size()});
        b.add(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PRIMITIVE_TOPOLOGY,D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE);
        nd=b.desc();
        pso=nullptr;
        hr=ORIG(t_devCreatePipelineState,dev,HRESULT(STDMETHODCALLTYPE*)(ID3D12Device2*,const D3D12_PIPELINE_STATE_STREAM_DESC*,REFIID,void**))(dev,&nd,IID_PPV_ARGS(&pso));
    }
        if(SUCCEEDED(hr)&&SUCCEEDED(ch)){e->preVS=pso;e->preUav=ri->emuUav;}else{if(pso)pso->Release();if(e->preCS){e->preCS->Release();e->preCS=nullptr;}}
        if(e->preVS&&ReadFileBytes(prefix+L".mapCS.dxil",csCode)){cd.CS={csCode.data(),csCode.size()};dev->CreateComputePipelineState(&cd,IID_PPV_ARGS(&e->mapCS));}
    LOG_N(48,"PreCorner ps=%s CS=%08x VS=%08x",e->ps.c_str(),ch,hr);
    if(e->preVS){
        e->preRs.store(ri->compute,std::memory_order_release);
        if(!e->prePrefix.empty())LOG_N(16,"PreCorner generated ready ms=%s ps=%s mapped=%d",e->ms.c_str(),e->ps.c_str(),int(e->mapCS!=nullptr));
    }
}
static void LatePre(EmuPso* e){
    auto d=g_cornerDev.load(std::memory_order_acquire);
    auto ri=FindRs(e->rs);
    std::vector<char> cs,vs;
    if(d && ri && ri->compute && ri->emuUav>=0 &&
       ReadFileBytes(e->prePrefix+L".preCS.dxil",cs) && ReadFileBytes(e->prePrefix+L".preVS.dxil",vs))
        CreatePre(e,d,ri,e->prePrefix,cs,vs,e->prePixel);
}
static bool BuildCorner(EmuPso* e, ID3D12Device2* dev) {
    if (!g_cornerDev.load(std::memory_order_relaxed)) {
        ID3D12Device2* none = nullptr;
        dev->AddRef();
        if (!g_cornerDev.compare_exchange_strong(none, dev)) dev->Release();
    }
    if (e->amplification) {
        e->cornerNo = true;
        return false;
    }
    std::wstring pair = g_dir + L"cache\\" + Widen(e->ms + "_" + e->ps);
    std::vector<char> vsBytes, metaBytes;
    if (!ReadFileBytes(pair + L".meta11", metaBytes) || !ReadFileBytes(pair + L".cv11.dxil", vsBytes)) {
        if (GetFileAttributesW((pair + L".cv11.no").c_str()) != INVALID_FILE_ATTRIBUTES) e->cornerNo = true;
        return false;
    }
    metaBytes.push_back(0);
    unsigned verts = 0, threads = 0, prims = 0;
    if (sscanf(metaBytes.data(), "%u %u %u", &verts, &threads, &prims) != 3 || !verts || verts % 3) {
        e->cornerNo = true;
        return false;
    }
    // Never change the identity used to route the original mesh/pixel pair.
    std::vector<char> sourcePS,leanPS;
    const auto tag=e->ps.substr(0,8);
    if((tag=="9acd0137"||tag=="eca78b54"||tag=="8812d55b"||tag=="52a4aaae")&&
       ReadFileBytes(g_dir+L"world\\pre\\"+Widen(tag)+L".source.dxil",sourcePS)&&sourcePS==e->psBytes){
        if(!ReadFileBytes(g_dir+L"world\\pre\\"+Widen(tag)+L".lean.dxil",leanPS))leanPS.clear();
    }
    ID3D12PipelineState* pso=nullptr;
    auto buildColor=[&](const std::vector<char>& pixel)->HRESULT {
    StreamBuilder b;
    b.raw(e->baseStream.data(), e->baseStream.size());
    // The main view's depth-only pipelines are pushed back (g_cornerPrepassBias).
    if (int bias = PrepassBias(e)) BiasStream(b.buf, -bias);
    if (!pixel.empty())
        b.add(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PS, D3D12_SHADER_BYTECODE{pixel.data(), pixel.size()});
    b.add(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_VS, D3D12_SHADER_BYTECODE{vsBytes.data(), vsBytes.size()});
    b.add(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PRIMITIVE_TOPOLOGY, D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE);
    auto nd = b.desc();

    return ORIG(t_devCreatePipelineState, dev, HRESULT(STDMETHODCALLTYPE*)(ID3D12Device2*, const D3D12_PIPELINE_STATE_STREAM_DESC*,
                                                                       REFIID, void**))(dev, &nd, IID_PPV_ARGS(&pso));

    };
    HRESULT hr=leanPS.empty()?E_FAIL:buildColor(leanPS);
    if(!leanPS.empty())LOG_N(24,"Corner lean material %s hr=%08x",tag.c_str(),hr);
    if(FAILED(hr)){leanPS.clear();hr=buildColor(e->psBytes);}
    if (FAILED(hr)) {
        e->cornerNo = true;
        g_cornerRefused.fetch_add(1);
        LOG_N(100, "corner pipeline for ms=%s ps=%s failed %08x: its draws stay on the compute path", e->ms.c_str(),
              e->ps.c_str(), hr);
        return false;
    }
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
    const bool legacy=std::any_of(std::begin(pairs),std::end(pairs),
        [&](const char* pair){return e->ms.size()==32 && e->ms.compare(0,32,pair,32)==0 && e->ps==pair+33;});
    struct WorldPair { const char *key,*vs,*ps; UINT targets,samples; };
    static const WorldPair manifest[]={
#include "world.h"
    };
    static const bool world=[](){char flag[8]={};bool on=GetEnvironmentVariableA("LARP_VISIBILITY_WORLD",flag,sizeof(flag))!=1||flag[0]!='0';
        Log("World visibility: %s, %u additional pairs in manifest",on?"on":"off",(unsigned)std::size(manifest));return on;}();
    const WorldPair* candidate=nullptr;
    if(enabled && world && !legacy && verts==384 && prims==128 && g_batch.load() && e->ps.size()==32){
        const auto key=e->ms+"_"+e->ps;
        auto it=std::lower_bound(std::begin(manifest),std::end(manifest),key,
            [](const WorldPair& p,const std::string& k){return k.compare(p.key)>0;});
        if(it!=std::end(manifest)&&key==it->key&&
            ShaderId({vsBytes.data(),vsBytes.size()})==it->vs &&
            ShaderId({e->psBytes.data(),e->psBytes.size()})==it->ps)candidate=it;
    }
    if(enabled && e->routeClass!=4 && verts==384 && g_batch.load() && (legacy||candidate)){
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
                if(d.DepthBoundsTestEnable && !candidate)return false;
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
            // The ID pass executes the actual game test. A winning fragment
            // either wrote its own depth, or already matched the game prepass.
            // A read-only LESS/GREATER test does not provide this guarantee.
            const bool equal=depth.DepthFunc==D3D12_COMPARISON_FUNC_EQUAL;
            const bool writes=depth.DepthWriteMask==D3D12_DEPTH_WRITE_MASK_ALL;
            const bool ordered=depth.DepthFunc==D3D12_COMPARISON_FUNC_GREATER_EQUAL ||
                depth.DepthFunc==D3D12_COMPARISON_FUNC_LESS_EQUAL;
            const bool strict=depth.DepthFunc==D3D12_COMPARISON_FUNC_GREATER ||
                depth.DepthFunc==D3D12_COMPARISON_FUNC_LESS;
            if(!depth.DepthEnable || !((ordered && writes) || (candidate && (equal || (strict && writes)))))return false;
            e->scenePrepass=candidate && equal && !writes;
            // The ID pass alone runs the original stencil tests and updates.
            // Re-testing NOT_EQUAL after REPLACE would reject the winner.
            const UINT targets=((const SubObj<D3D12_RT_FORMAT_ARRAY>*)rt->ptr)->inner.NumRenderTargets;
            if(candidate){
                // Three-target cutouts use the generated ID PS with the original
                // discard instructions. Only use them with a tagged scene VS.
                if(targets!=candidate->targets)return false;
                e->reverseWorld=depth.DepthFunc==D3D12_COMPARISON_FUNC_GREATER_EQUAL;
                // Replay uses the original winning ID with depth EQUAL and stencil disabled.
                // The original ID pass owns all stencil reads and writes.
                auto safe=[](const D3D12_DEPTH_STENCILOP_DESC& f){
                    return f.StencilFailOp==D3D12_STENCIL_OP_KEEP && f.StencilDepthFailOp==D3D12_STENCIL_OP_KEEP &&
                      (f.StencilPassOp==D3D12_STENCIL_OP_KEEP||f.StencilPassOp==D3D12_STENCIL_OP_REPLACE);
                };
                if(depth.StencilEnable&&(!safe(front)||!safe(back)))return false;
            }
            if((targets!=3 && targets!=6) ||
               ((const SubObj<DXGI_SAMPLE_DESC>*)sm->ptr)->inner.Count!=1)return false;
            auto& blend=((SubObj<D3D12_BLEND_DESC>*)bl->ptr)->inner;
            if(blend.AlphaToCoverageEnable)return false;
            for(UINT i=0;i<(blend.IndependentBlendEnable?targets:1u);++i){
                auto& t=blend.RenderTarget[i];if(t.BlendEnable||t.LogicOpEnable)return false;
            }
            e->sceneTargets=targets;
            e->sceneReverse=depth.DepthFunc==D3D12_COMPARISON_FUNC_GREATER_EQUAL;
            e->sceneMask=0;
            for(UINT i=0;i<targets;i++)e->sceneMask|=UINT(blend.RenderTarget[blend.IndependentBlendEnable?i:0].RenderTargetWriteMask&15)<<(4*i);
            return true;
        };
        if(eligible()){
            std::vector<char> ids,material,tagged;
            bool captureOnly=false;
            auto base=g_dir+(candidate?L"world\\":L"visibility\\")+Widen(e->ms+"_"+e->ps);
            if(ReadFileBytes(base+L".vs.dxil",tagged)&&ReadFileBytes(base+(shadow?L".shadow.dxil":L".ids.dxil"),ids)&&(shadow||ReadFileBytes(base+L".resolve.dxil",material))){
                auto create=[&](std::vector<char>& code,bool first,ID3D12PipelineState** dest,bool fused=false){
                    StreamBuilder builder;
                    builder.raw(e->baseStream.data(),e->baseStream.size());
                    if(int bias=PrepassBias(e)) BiasStream(builder.buf,-bias);
                    if(!first){
                        auto tmp=builder.desc(); StreamView resolve(&tmp);
                        if(!resolve.ok)return;
                        auto readonlyDepth=[&](auto& d){if(candidate)d.DepthFunc=D3D12_COMPARISON_FUNC_EQUAL;
                            d.StencilEnable=FALSE;
                            d.StencilWriteMask=0;
                            d.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ZERO;
                        };
                        if(auto ds=resolve.find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL))
                            readonlyDepth(((SubObj<D3D12_DEPTH_STENCIL_DESC>*)ds->ptr)->inner);
                        else if(auto ds1=resolve.find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL1)){
                            auto& replayDepth=((SubObj<D3D12_DEPTH_STENCIL_DESC1>*)ds1->ptr)->inner;
                            readonlyDepth(replayDepth);
                            replayDepth.DepthBoundsTestEnable=FALSE;
                        }
                        else return;
                    }
                    if(fused){
                        // Original depth, stencil and material write masks. Append a single ID RTV.
                        auto tmp=builder.desc();StreamView view(&tmp);
                        if(!view.ok)return;
                        auto rt=view.find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RENDER_TARGET_FORMATS);
                        auto bl=view.find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_BLEND);
                        if(!rt||!bl)return;
                        auto& targets=((SubObj<D3D12_RT_FORMAT_ARRAY>*)rt->ptr)->inner;
                        if(targets.NumRenderTargets!=e->sceneTargets || e->sceneTargets>6)return;
                        targets.RTFormats[targets.NumRenderTargets++]=DXGI_FORMAT_R32_UINT;
                        auto& blend=((SubObj<D3D12_BLEND_DESC>*)bl->ptr)->inner;
                        if(!blend.IndependentBlendEnable){
                            for(UINT i=1;i<e->sceneTargets;i++)blend.RenderTarget[i]=blend.RenderTarget[0];
                            blend.IndependentBlendEnable=TRUE;
                        }
                        auto& id=blend.RenderTarget[e->sceneTargets];
                        id=blend.RenderTarget[0];id.RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_RED;
                    }else if(first || captureOnly){
                        auto tmp=builder.desc();StreamView view(&tmp);
                        auto rt=view.find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RENDER_TARGET_FORMATS);
                        auto bl=view.find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_BLEND);
                        if(!rt||!bl)return;
                        auto& targets=((SubObj<D3D12_RT_FORMAT_ARRAY>*)rt->ptr)->inner;
                        targets={};if(!captureOnly){targets.NumRenderTargets=1;targets.RTFormats[0]=DXGI_FORMAT_R32_UINT;}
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
                if(SceneEnabled() && prims==128 && e->sceneMask){
                    auto ri=FindRs(e->rs);std::vector<char> sceneVS;
                    auto key=ShaderId({tagged.data(),tagged.size()});
                    if(ri && ri->emuOff>=0 && ReadFileBytes(g_dir+L"world\\scene\\"+Widen(key)+L".dxil",sceneVS)){
                        e->sceneOff=ri->emuOff;
                        tagged.swap(sceneVS);
                        // Match each optional binary to the exact original DXBC container.
                        static const bool foliage=[](){char f[4]={};return GetEnvironmentVariableA("LARP_ALPHA_REPLAY",f,4)==1 && f[0]=='1';}();
                        auto variant=[&](const wchar_t* folder,const std::vector<char>& source,std::vector<char>& dest){
                            return foliage && candidate && source.size()>=20 &&
                                ReadFileBytes(g_dir+L"../"+folder+L"/"+Widen(ShaderId({source.data(),source.size()}))+L".dxil",dest);
                        };
                        std::vector<char> leanId,earlyReplay;
                        if(variant(L"alpha",ids,leanId))create(leanId,true,&e->sceneId);
                        if(!e->sceneId)create(ids,true,&e->sceneId);
                        auto resolveMaterial=[&](){
                            // The resolve PSO disables stencil/depth writes. The ID writer retains discard.
                            if(!earlyReplay.empty())create(earlyReplay,false,&e->sceneMat);
                            if(!e->sceneMat)create(material,false,&e->sceneMat);
                        };
                        if(e->sceneId)variant(L"early",material,earlyReplay);
                        if(candidate && e->sceneId && FusedVisibility()){
                            std::vector<char> ps;
                            auto file=g_dir+L"..\\fused\\"+Widen(ShaderId({material.data(),material.size()}))+
                                      L"."+std::to_wstring(e->sceneTargets)+L".dxil";
                            if(ReadFileBytes(file,ps)){
                                create(ps,true,&e->sceneFused,true);
                                if(e->sceneFused)LOG_N(4,"Fused visibility ready %s",key.c_str());
                            }
                        }
                        if(e->sceneId){
                            std::vector<char> filtered;
                            if(ri->emuArgs>=0 && meshletReady.load() && ReadFileBytes(g_dir+L"world\\cull4\\"+Widen(key)+L".dxil",filtered)){
                                tagged.swap(filtered);resolveMaterial();
                                if(e->sceneMat){e->cullSrv=ri->emuArgs;LOG_N(6,"Meshlet filter pair ready %s",key.c_str());}
                                else{tagged.swap(filtered);LOG_N(8,"Meshlet filter PSO fallback %s",key.c_str());}
                            }
                            if(!e->sceneMat)resolveMaterial();
                        }
                        if(candidate && e->sceneMat && ri->pixelCompute && candidate->samples>=MaterialSetting() && MaterialSetting()){
                            static const char* pairsCS[]={
#include "stage4/pairs.h"
                            };
                            auto name=e->ms+"_"+e->ps;
                            static const char* extra[]={
#include "stage4/extra.h"
                            };
                            auto has=[&](auto& list){return std::binary_search(std::begin(list),std::end(list),name,[](const std::string& a,const std::string& b){return a<b;});};
                            const bool extended=has(extra);
                            if(extended || has(pairsCS)){
                                auto file=g_dir+(extended?L"..\\mat-extra\\":L"world\\material\\")+Widen(name);
                                std::vector<char> cap,cs,replay;
                                if(ReadFileBytes(file+L".cs.dxil",cs)&&ReadFileBytes(file+L".capture.dxil",cap)&&ReadFileBytes(file+L".replay.dxil",replay)){
                                    D3D12_COMPUTE_PIPELINE_STATE_DESC d={};d.pRootSignature=ri->pixelCompute;d.CS={cs.data(),cs.size()};
                                    const auto csKey=ShaderId({cs.data(),cs.size()});
                                    const auto packed=g_dir+L"material-dense\\"+Widen(name+"."+csKey+"."+ShaderId({replay.data(),replay.size()}));
                                    std::vector<char> packedCS,packedPS;
                                    if(ReadFileBytes(packed+L".cs.dxil",packedCS) && ReadFileBytes(packed+L".replay.dxil",packedPS)){
                                        d.CS={packedCS.data(),packedCS.size()};
                                        if(SUCCEEDED(dev->CreateComputePipelineState(&d,IID_PPV_ARGS(&e->shadeQuad)))){
                                            create(packedPS,false,&e->replayQuad);
                                            if(!e->replayQuad){e->shadeQuad->Release();e->shadeQuad=nullptr;}
                                            else{e->matDense=true;LOG_N(6,"Dense material ready %s",name.c_str());}
                                        }
                                    }
                                    d.CS={cs.data(),cs.size()};
                                    if(e->shadeQuad || SUCCEEDED(dev->CreateComputePipelineState(&d,IID_PPV_ARGS(&e->shadeQuad)))){
                                        captureOnly=true;
                                        std::vector<char> wide;
                                        // Preserve both the base and wide bounds by matching the actual capture.
                                        auto createCapture=[&](std::vector<char>& original){
                                            static const bool wave=[](){char f[4]={};return GetEnvironmentVariableA("LARP_WAVE_CAPTURE",f,4)==1 && f[0]=='1';}();
                                            if(wave){
                                                std::vector<char> batched;
                                                auto file=g_dir+L"../capture/"+Widen(ShaderId({original.data(),original.size()}))+L".dxil";
                                                if(ReadFileBytes(file,batched))create(batched,false,&e->captureQuad);
                                            }
                                            if(!e->captureQuad)create(original,false,&e->captureQuad);
                                        };
                                        // Only accept the sibling of this exact capture/compute
                                        // pair. An unpatched capture must retain the 8192 limit.
                                        if(wideMaterialReady.load() && ReadFileBytes(g_dir+L"material-wide\\"+Widen(name)+L".wide."+Widen(
                                           ShaderId({cap.data(),cap.size()})+"."+ShaderId({cs.data(),cs.size()}))+L".dxil",wide)){
                                            createCapture(wide);
                                            e->matWide=e->captureQuad!=nullptr;
                                        }
                                        if(!e->captureQuad)createCapture(cap);
                                        captureOnly=false;
                                        if(e->captureQuad && !e->replayQuad)create(replay,false,&e->replayQuad);
                                        if(!e->captureQuad && e->replayQuad){e->replayQuad->Release();e->replayQuad=nullptr;}
                                    }
                                    if(e->replayQuad){e->materialCode=e->matDense?ShaderId({packedCS.data(),packedCS.size()}):csKey;e->matRoot=ri->pixelCompute;e->pixelMask=ri->pixelMask;
                                        // Only ignore root CBVs proven unused by this exact compiled CS.
                                        struct Usage{const char* id;UINT64 used;};
                                        static const Usage usage[]={
#include "stage4/cbv.h"
                                        };
                                        auto it=std::lower_bound(std::begin(usage),std::end(usage),e->materialCode,
                                            [](const Usage& a,const std::string& b){return a.id<b;});
                                        if(it!=std::end(usage) && e->materialCode==it->id)
                                            for(UINT k=0;k<64;++k)if(ri->cbReg[k] && !(it->used&(1ull<<(ri->cbReg[k]-1))))
                                                e->pixelMask&=~(1ull<<k);
                                        e->matUav=ri->emuUav;e->matSrv=ri->emuSrv;}
                                    else{if(e->captureQuad)e->captureQuad->Release();if(e->shadeQuad)e->shadeQuad->Release();e->captureQuad=e->shadeQuad=nullptr;}
                                    Log("Compute material %s pair=%s samples=%u",e->matRoot?"ready":"fallback",name.c_str(),candidate->samples);
                                }
                            }
                        }
                        tagged.swap(sceneVS);
                        if(!e->sceneMat && e->sceneFused){e->sceneFused->Release();e->sceneFused=nullptr;}
                        if(!e->sceneMat && e->sceneId){e->sceneId->Release();e->sceneId=nullptr;}
                    }
                    if(e->sceneMat){
                        e->sceneSig=SceneSignature(dev,e->rs,e->sceneOff);
                        if(candidate)e->worldSamples=candidate->samples;
                    }
                    if(!e->sceneMat)LOG_N(12,"Scene pair fallback vs=%s slot=%d",key.c_str(),e->sceneOff);
                    else LOG_N(8,"Scene pair ready ms=%s ps=%s MRT=%u",e->ms.c_str(),e->ps.c_str(),e->sceneTargets);
                }
                // A zero object offset is the original single-draw layout.
                // Avoid keeping a second copy of both driver pipelines alive.
                // Three-target world pairs require packet-specific bindings.
                if(e->sceneMat && (!candidate || candidate->targets==6)){
                    e->cornerId=e->sceneId;e->cornerMaterial=e->sceneMat;
                }else if(!candidate || candidate->targets==6){
                    create(ids,true,&e->cornerId);
                    if(e->cornerId)create(material,false,&e->cornerMaterial);
                    if(!e->cornerMaterial&&e->cornerId){e->cornerId->Release();e->cornerId=nullptr;}
                }
                if(candidate && !e->sceneMat && !e->cornerMaterial)LOG_N(32,"World visibility fallback PSO ms=%s ps=%s",e->ms.c_str(),e->ps.c_str());
                if(candidate && e->cornerMaterial && candidate->targets==6){
                    std::vector<char> pixel,vertex,packed;
                    auto cached=g_dir+L"world\\live\\"+Widen(e->ms+"_"+e->ps);
                    if(ReadFileBytes(cached+L".compactVS.dxil",vertex)&&ReadFileBytes(cached+L".binPS.dxil",pixel)&&ReadFileBytes(cached+L".binID.dxil",packed)){
                        create(packed,true,&e->binnedID);
                        tagged.swap(vertex);
                        if(e->binnedID)create(pixel,false,&e->compactMaterial);
                        LOG_N(24,"World compact pair %s %s",e->ps.c_str(),e->compactMaterial?"ready":"fallback");
                    }
                    e->worldSamples=candidate->samples;e->worldPair=true;
                    LOG_N(24,"World visibility ready %s %s samples=%u",e->ms.c_str(),e->ps.c_str(),e->worldSamples);
                }
                Log("Corner visibility pair %s %s ms=%s MRT=%u scene=%d standalone=%d indirect=%d",e->ps.c_str(),
                    (e->sceneMat || e->cornerMaterial)?"ready":"fallback",e->ms.c_str(),e->sceneTargets,
                    !!e->sceneMat,!!e->cornerMaterial,!!e->sceneSig);
                }
            }
        }
        else LOG_N(32,"Corner visibility state fallback %s cls=%04x targets=%u depth=%u writes=%u stencil=%u",e->ps.c_str(),e->cls,(e->cls>>7)&15,(e->cls>>1)&15,(e->cls>>6)&1,(e->cls>>14)&1);
    }
    static const bool preEnabled=[](){char f[8]={};return GetEnvironmentVariableA("LARP_PRECORNER",f,sizeof(f))!=1||f[0]!=48;}();
    static const bool cutouts=[](){char f[8]={};return GetEnvironmentVariableA("LARP_CUTOUT_BATCH",f,sizeof(f))!=1||f[0]!='0';}();
    std::vector<char> reference,alpha;
    bool cut=preEnabled && enabled && cutouts && legacy && AdaptiveVisibility() && g_batch.load() &&
        verts==384 && prims==128 && (e->routeClass==4 || e->cornerMaterial);
    if(cut){
        const auto root=g_dir+L"world\\pre\\";
        cut=ReadFileBytes(root+Widen(e->ms+"_"+e->ps)+L".sourceVS.dxil",reference)&&reference==vsBytes &&
            ReadFileBytes(root+Widen(e->ps)+L".source.dxil",reference)&&reference==e->psBytes;
        if(cut && e->routeClass!=4 && !ReadFileBytes(root+Widen(e->ps)+L".alpha.dxil",alpha))alpha.clear();
        if(!cut)LOG_N(12,"Cutout batch source mismatch %s",e->ps.c_str());
    }
    if(preEnabled && g_batch.load() && verts==384 && prims==128 && threads==128){
        auto ri=FindRs(e->rs); std::vector<char> csCode,vsCode;
        std::wstring prefix;
        auto loadPair=[&](){
            return !prefix.empty() && ReadFileBytes(prefix+L".preCS.dxil",csCode) &&
                   ReadFileBytes(prefix+L".preVS.dxil",vsCode);
        };
        bool loaded=false;
        if(ri && ri->compute && ri->emuUav>=0){
            if((candidate && e->worldPair)||cut){
                prefix=g_dir+L"world\\pre\\"+Widen(e->ms+"_"+e->ps);
                loaded=loadPair();
            }
            if(!loaded){
                e->prePrefix=GeneratedPre(dev,vsBytes,leanPS.empty()?e->psBytes:leanPS);
                if(!e->prePrefix.empty())e->prePixel=std::move(leanPS);
            }
        }
        if(loaded){
            CreatePre(e,dev,ri,prefix,csCode,vsCode,alpha);
            e->cutoutBatch=cut && e->preRs.load();
            if(cut)LOG_N(32,"Cutout batch ps=%s shadow=%d direct=%d indirect=%d alpha=%d",e->ps.c_str(),int(e->routeClass==4),int(e->cutoutBatch),int(e->mapCS!=nullptr),int(!alpha.empty()));
        }
    }
    e->corner = pso;
    e->cornerVerts = verts;
    e->cornerReady.store(true, std::memory_order_release);
    uint64_t n = g_cornerBuilt.fetch_add(1) + 1;
    if (n <= 5 || (n & 0x3ff) == 0)
        Log("corner pipelines: %llu built (last ms=%s ps=%s, %u vertices a group), %llu refused by the driver",
            (unsigned long long)n, e->ms.c_str(), e->ps.c_str(), verts, (unsigned long long)g_cornerRefused.load());
    return true;
}

// Late builds: a pipeline whose conversion was not there when it was created is built once the background
// converter has written it. Not on the thread that records draws: one build is a driver compile of tens to
// hundreds of milliseconds, and when the converter finishes many pipelines become ready in the same frame (the
// game froze for 3.5 s turning the camera and 8 s after loading, GTX 1080, 2026-12-08). One builder thread
// takes them in turn; the draws of a pipeline not built yet are dropped meanwhile, as before its conversion
// came. meshemu\sync-build.txt: built on the recording thread as before (to compare).
static bool BuildEmu(EmuPso* e, ID3D12Device2* dev, const char** why);
static std::atomic<uint64_t> g_lateCorner{0}, g_lateEmu{0};
static std::mutex g_buildMu;
static std::condition_variable g_buildCv;
static std::deque<std::pair<EmuPso*, bool>> g_buildQueue;  // (pipeline, corner)

// Only a tagged DRAW with preconverted arguments needs the actual Corner PSO.
// Never send this argument format through the mesh fallback. Bound stalls even
// when the background converter is missing files or the driver is blocked.
static std::mutex g_cornerDoneMu;
static std::condition_variable g_cornerDone;
static bool LateCorner(EmuPso* e) {
    bool ok = false;
    if (ID3D12Device2* d2 = g_cornerDev.load(std::memory_order_relaxed)) ok = BuildCorner(e, d2);
    if (ok) g_lateCorner.fetch_add(1, std::memory_order_relaxed);
    { std::lock_guard<std::mutex> lk(g_cornerDoneMu); e->cornerBuilding = false; }
    g_cornerDone.notify_all();
    return ok;
}

static bool LateEmu(EmuPso* e) {
    bool ok = false;
    ID3D12Device2* d2 = nullptr;
    if (g_emu_dev() && SUCCEEDED(g_emu_dev()->QueryInterface(IID_PPV_ARGS(&d2)))) {
        const char* why = "";
        ok = BuildEmu(e, d2, &why);
        if (ok) {
            g_lateEmu.fetch_add(1, std::memory_order_relaxed);
            LOG_N(200, "late-built emulation for ms=%s ps=%s", e->ms.c_str(), e->ps.c_str());
        }
        d2->Release();
    }
    e->building = false;
    return ok;
}

static std::deque<EmuPso*> g_preQueue;
static void BuildLater(EmuPso* e, bool corner, bool pre=false) {
    static std::once_flag started;
    std::call_once(started, [] {
        std::thread([] {
            for (;;) {
                std::pair<EmuPso*, bool> job{};
                EmuPso* preJob=nullptr;
                {
                    std::unique_lock<std::mutex> lk(g_buildMu);
                    g_buildCv.wait(lk, [] { return !g_buildQueue.empty() || !g_preQueue.empty(); });
                    if(g_buildQueue.empty()){
                        preJob=g_preQueue.front();g_preQueue.pop_front();
                    }else{
                        job = g_buildQueue.front();
                        g_buildQueue.pop_front();
                    }
                }
                if(preJob){LatePre(preJob);continue;}
                ULONGLONG t0 = GetTickCount64();
                bool ok = job.second ? LateCorner(job.first) : LateEmu(job.first);
                ULONGLONG ms = GetTickCount64() - t0;
                if (ok && ms >= 50)
                    LOG_N(100, "late %s build for ms=%s ps=%s took %llu ms (off the drawing thread)",
                          job.second ? "corner" : "emulation", job.first->ms.c_str(), job.first->ps.c_str(),
                          (unsigned long long)ms);
            }
        }).detach();
    });
    {
        std::lock_guard<std::mutex> lk(g_buildMu);
        if(pre)g_preQueue.push_back(e);
        else g_buildQueue.emplace_back(e, corner);
    }
    g_buildCv.notify_one();
}

// Whether e draws as corners now. Not yet: a build is asked of the builder thread, again every 2 s while the
// conversion is not there.
// Never block a draw waiting for an optional optimization.
static void RequestPre(EmuPso* e){
    if(!e->prePrefix.empty() && !e->preQueued.load(std::memory_order_relaxed) &&
       !e->preQueued.exchange(true,std::memory_order_relaxed))BuildLater(e,false,true);
}
static bool CornerReady(EmuPso* e) {
    if (e->cornerReady.load(std::memory_order_acquire)) return true;
    if (!g_corner.load(std::memory_order_relaxed) || e->cornerNo.load(std::memory_order_relaxed)) return false;
    ULONGLONG now = GetTickCount64();
    if (now < e->cornerNextTry.load(std::memory_order_relaxed)) return false;
    bool expected = false;
    if (!e->cornerBuilding.compare_exchange_strong(expected, true)) return false;
    e->cornerNextTry = now + 2000;
    if (g_syncBuild.load(std::memory_order_relaxed)) return LateCorner(e);
    BuildLater(e, true);
    return false;
}

// The emulator asks before it records a mesh draw (VIctory, victory-gpu): the vertices a group of pso's
// corner draw, 0 if pso has none (yet). With a count in hand it records the draw itself, as
// ExecuteIndirect of a DRAW signature whose record is {vertices, groups, 0, 0}, with the mesh pipeline bound:
// Hk_ClExecuteIndirect puts the corner pipeline in its place.
extern "C" UINT Meshemu_Corner(ID3D12PipelineState* pso) {
    if (!g_corner.load(std::memory_order_relaxed)) return 0;
    EmuPso* e = FindEmu(pso);
    return e && !CornerFiltered(e, true) && CornerReady(e) ? e->cornerVerts : 0;
}

// Called at draw time for pipelines that are not ready: a build is asked of the builder thread, again every
// 2 s (the background converter may have produced the shaders since).
static bool TryLateBuild(EmuPso* e) {
    ULONGLONG now = GetTickCount64();
    if (now < e->nextTry.load()) return false;
    bool expected = false;
    if (!e->building.compare_exchange_strong(expected, true)) return false;
    e->nextTry = now + 2000;
    if (g_syncBuild.load(std::memory_order_relaxed)) return LateEmu(e);
    BuildLater(e, false);
    return false;
}

// ---------------------------------------------------------------------------------------------
// Diagnostics: pipelines the game creates that the driver rejects (e.g. shaders needing a GPU feature the
// card lacks). Logged with each shader's required-feature flags; the shaders are saved to dump\failed\.
// ---------------------------------------------------------------------------------------------

// D3D_SHADER_REQUIRES_* flags from the container's SFI0 part (0 if absent).
static UINT64 ShaderFeatureFlags(const D3D12_SHADER_BYTECODE& bc) {
    const unsigned char* p = (const unsigned char*)bc.pShaderBytecode;
    if (!p || bc.BytecodeLength < 32 || memcmp(p, "DXBC", 4) != 0) return 0;
    UINT32 parts = *(const UINT32*)(p + 28);
    for (UINT32 i = 0; i < parts && 32 + 4 * (i + 1) <= bc.BytecodeLength; i++) {
        UINT32 off = *(const UINT32*)(p + 32 + 4 * i);
        if (off + 16 > bc.BytecodeLength) continue;
        if (memcmp(p + off, "SFI0", 4) == 0) return *(const UINT64*)(p + off + 8);
    }
    return 0;
}

static void ReportFailedShader(std::string& line, const char* stage, const D3D12_SHADER_BYTECODE* bc) {
    if (!bc || !bc->pShaderBytecode || !bc->BytecodeLength) return;
    std::string id = ShaderId(*bc);
    char buf[160];
    snprintf(buf, sizeof(buf), " %s=%s(flags %llx)", stage, id.c_str(), (unsigned long long)ShaderFeatureFlags(*bc));
    line += buf;
    std::wstring dir = g_dir + L"dump\\failed\\";
    CreateDirectoryW(dir.c_str(), nullptr);
    WriteFileBytes(dir + Widen(id) + L"." + Widen(stage) + L".dxil", bc->pShaderBytecode, bc->BytecodeLength);
}

static void ReportFailedStream(const StreamView& sv, HRESULT hr) {
    static const struct { D3D12_PIPELINE_STATE_SUBOBJECT_TYPE t; const char* name; } stages[] = {
        {D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_VS, "vs"}, {D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_HS, "hs"},
        {D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DS, "ds"}, {D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_GS, "gs"},
        {D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PS, "ps"}, {D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_CS, "cs"}};
    std::string line;
    for (auto& s : stages) ReportFailedShader(line, s.name, sv.shader(s.t));
    LOG_N(300, "game pipeline creation failed %08x (stream):%s", hr, line.c_str());
}

// Copies the stream with every shader that needs native 16-bit ops replaced by its lowered version (kept alive
// in `keep`). Returns false if there was nothing to lower.
static bool LowerStream16(const StreamView& sv, StreamBuilder& b, std::vector<std::vector<char>>& keep) {
    bool any = false;
    keep.reserve(16);
    for (auto& it : sv.items) {
        switch (it.type) {
        case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_VS: case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_HS:
        case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DS: case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_GS:
        case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PS: case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_CS: {
            auto bc = &((const SubObj<D3D12_SHADER_BYTECODE>*)it.ptr)->inner;
            if (Needs16(bc)) {
                keep.emplace_back();
                if (Lower16(*bc, keep.back())) {
                    b.add(it.type, D3D12_SHADER_BYTECODE{keep.back().data(), keep.back().size()});
                    any = true;
                    continue;
                }
            }
            break;
        }
        default: break;
        }
        b.raw(it.ptr, it.size);
    }
    return any;
}

static HRESULT STDMETHODCALLTYPE Hk_CreateGraphicsPipelineState(ID3D12Device* self, const D3D12_GRAPHICS_PIPELINE_STATE_DESC* d,
                                                                REFIID riid, void** out) {
    auto orig = ORIG(t_devCreateGraphicsPipelineState, self, decltype(&Hk_CreateGraphicsPipelineState));
    HRESULT hr = orig(self, d, riid, out);
    if (SUCCEEDED(hr) && d && out) RegisterPso(*out, "gfx", &d->VS, &d->PS);
    if (FAILED(hr) && d) {
        D3D12_GRAPHICS_PIPELINE_STATE_DESC nd = *d;
        std::vector<char> low[5];
        D3D12_SHADER_BYTECODE* bcs[5] = {&nd.VS, &nd.HS, &nd.DS, &nd.GS, &nd.PS};
        bool any = false;
        for (int i = 0; i < 5; i++)
            if (Needs16(bcs[i]) && Lower16(*bcs[i], low[i])) {
                *bcs[i] = {low[i].data(), low[i].size()};
                any = true;
            }
        if (any) {
            hr = orig(self, &nd, riid, out);
            LOG_N(300, "game graphics pipeline retried with 16-bit-lowered shaders -> %08x", hr);
            if (SUCCEEDED(hr)) {
                if (out) RegisterPso(*out, "gfx", &d->VS, &d->PS);
                return hr;
            }
        }
        std::string line;
        ReportFailedShader(line, "vs", &d->VS);
        ReportFailedShader(line, "hs", &d->HS);
        ReportFailedShader(line, "ds", &d->DS);
        ReportFailedShader(line, "gs", &d->GS);
        ReportFailedShader(line, "ps", &d->PS);
        LOG_N(300, "game pipeline creation failed %08x (graphics):%s", hr, line.c_str());
    }
    return hr;
}

static HRESULT STDMETHODCALLTYPE Hk_CreateComputePipelineState(ID3D12Device* self, const D3D12_COMPUTE_PIPELINE_STATE_DESC* d,
                                                               REFIID riid, void** out) {
    auto orig = ORIG(t_devCreateComputePipelineState, self, decltype(&Hk_CreateComputePipelineState));
    if (d && g_fastNN.load() && d->CS.pShaderBytecode && UsesDot4(d->CS, ShaderId(d->CS))) {
        std::vector<char> fast;
        if (OptShader(d->CS, fast)) {
            D3D12_COMPUTE_PIPELINE_STATE_DESC nd = *d;
            nd.CS = {fast.data(), fast.size()};
            HRESULT hr = orig(self, &nd, riid, out);
            LOG_N(300, "network layer %s created with integer-math dot products -> %08x", ShaderId(d->CS).c_str(), hr);
            if (SUCCEEDED(hr)) {
                if (out) RegisterPso(*out, "cs", &d->CS, nullptr);
                return hr;
            }
        }
    }
    HRESULT hr = orig(self, d, riid, out);
    if (SUCCEEDED(hr) && d && out) RegisterPso(*out, "cs", &d->CS, nullptr);
    if (FAILED(hr) && d) {
        std::vector<char> low;
        if (Needs16(&d->CS) && Lower16(d->CS, low)) {
            D3D12_COMPUTE_PIPELINE_STATE_DESC nd = *d;
            nd.CS = {low.data(), low.size()};
            hr = orig(self, &nd, riid, out);
            LOG_N(300, "compute pipeline retried with a 16-bit-lowered shader -> %08x", hr);
            if (SUCCEEDED(hr)) {
                if (out) RegisterPso(*out, "cs", &d->CS, nullptr);
                return hr;
            }
        }
        std::string line;
        ReportFailedShader(line, "cs", &d->CS);
        LOG_N(300, "compute pipeline creation failed %08x:%s", hr, line.c_str());
    }
    return hr;
}

static UINT PsoClassOf(const StreamView& sv, bool ps) {
    UINT c = ps ? 1 : 0;
    // The three depth-stencil descriptions begin alike: enable, write mask, function, stencil enable.
    const StreamView::Item* ds = sv.find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL);
    if (!ds) ds = sv.find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL1);
    if (!ds) ds = sv.find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL2);
    if (ds) {
        const D3D12_DEPTH_STENCIL_DESC& d = ((const SubObj<D3D12_DEPTH_STENCIL_DESC>*)ds->ptr)->inner;
        c |= ((UINT)d.DepthFunc & 15) << 1;
        if (d.DepthEnable) c |= 0x20;
        if (d.DepthEnable && d.DepthWriteMask == D3D12_DEPTH_WRITE_MASK_ALL) c |= 0x40;
        if (d.StencilEnable) c |= 0x4000;
    } else {
        c |= (D3D12_COMPARISON_FUNC_LESS << 1) | 0x20 | 0x40;  // the default state
    }
    if (auto rt = sv.find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RENDER_TARGET_FORMATS))
        c |= (((const SubObj<D3D12_RT_FORMAT_ARRAY>*)rt->ptr)->inner.NumRenderTargets & 15) << 7;
    if (auto rs = sv.find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RASTERIZER))
        c |= ((UINT)((const SubObj<D3D12_RASTERIZER_DESC>*)rs->ptr)->inner.CullMode & 3) << 11;
    else
        c |= (UINT)D3D12_CULL_MODE_BACK << 11;
    if (auto bl = sv.find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_BLEND))
        if (((const SubObj<D3D12_BLEND_DESC>*)bl->ptr)->inner.RenderTarget[0].BlendEnable) c |= 0x2000;
    return c;
}

static void SceneReport();
static void ClsLog() {
    SceneReport();
    static const char* kFunc[16] = {"?", "never", "less", "equal", "less-equal", "greater", "not-equal", "greater-equal",
                                    "always", "?", "?", "?", "?", "?", "?", "?"};
    static const char* kCull[4] = {"?", "none", "front", "back"};
    Log("mesh draws by kind of pipeline since the start (corner direct / corner indirect / two-step direct / two-step indirect):");
    for (UINT c = 0; c < kClsCount; c++) {
        uint64_t n[4];
        uint64_t all = 0;
        for (int i = 0; i < 4; i++) all += n[i] = g_clsDraws[c][i].load(std::memory_order_relaxed);
        if (!all) continue;
        Log("  kind %04x: %s, depth %s%s%s, %u targets, cull %s%s%s: %llu / %llu / %llu / %llu", c,
            (c & 1) ? "pixel shader" : "no pixel shader", (c & 0x20) ? kFunc[(c >> 1) & 15] : "off",
            (c & 0x40) ? " written" : " not written", (c & 0x4000) ? ", stencil" : "", (c >> 7) & 15, kCull[(c >> 11) & 3],
            (c & 0x2000) ? ", blended" : "", "", (unsigned long long)n[0],
            (unsigned long long)n[1], (unsigned long long)n[2], (unsigned long long)n[3]);
    }
}

static HRESULT STDMETHODCALLTYPE Hk_CreatePipelineState(ID3D12Device2* self, const D3D12_PIPELINE_STATE_STREAM_DESC* desc,
                                                        REFIID riid, void** out) {
    auto orig = ORIG(t_devCreatePipelineState, self, decltype(&Hk_CreatePipelineState));
    StreamView sv(desc);
    if (!sv.ok) {
        LOG_N(20, "CreatePipelineState: unknown subobject type, passing through");
        return orig(self, desc, riid, out);
    }
    auto msBc = sv.shader(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_MS);
    if (!msBc) {
        auto csBc = sv.shader(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_CS);
        if (csBc && g_fastNN.load() && UsesDot4(*csBc, ShaderId(*csBc))) {
            std::vector<char> fast;
            if (OptShader(*csBc, fast)) {
                StreamBuilder b;
                for (auto& it : sv.items) {
                    if (it.type == D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_CS)
                        b.add(it.type, D3D12_SHADER_BYTECODE{fast.data(), fast.size()});
                    else
                        b.raw(it.ptr, it.size);
                }
                auto nd = b.desc();
                HRESULT hr = orig(self, &nd, riid, out);
                LOG_N(300, "network layer %s created with integer-math dot products -> %08x", ShaderId(*csBc).c_str(), hr);
                if (SUCCEEDED(hr)) {
                    if (out) RegisterStream(*out, sv);
                    return hr;
                }
            }
        }
        HRESULT hr = orig(self, desc, riid, out);
        if (SUCCEEDED(hr) && out) RegisterStream(*out, sv);
        if (FAILED(hr)) {
            StreamBuilder b;
            std::vector<std::vector<char>> keep;
            if (LowerStream16(sv, b, keep)) {
                auto nd = b.desc();
                HRESULT hr2 = orig(self, &nd, riid, out);
                LOG_N(300, "game pipeline retried with 16-bit-lowered shaders -> %08x", hr2);
                if (SUCCEEDED(hr2)) {
                    if (out) RegisterStream(*out, sv);
                    return hr2;
                }
            }
            ReportFailedStream(sv, hr);
        }
        return hr;
    }

    auto psBc = sv.shader(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PS);
    auto asBc = sv.shader(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_AS);
    auto e = new EmuPso;
    e->ms = ShaderId(*msBc);
    e->ps = psBc ? ShaderId(*psBc) : "none";
    if(AdaptiveVisibility())e->routeClass=GeometryClass(e->ms,e->ps);
    e->amplification = asBc != nullptr;
    std::string as = asBc ? ShaderId(*asBc) : "none";
    DumpMeshPipeline(sv, e->ms, e->ps, as);
    if (auto rsItem = sv.find(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_ROOT_SIGNATURE)) {
        e->rs = ((const SubObj<ID3D12RootSignature*>*)rsItem->ptr)->inner;
        if (e->rs) e->rs->AddRef();  // kept for late builds
    }
    if (psBc) e->psBytes.assign((const char*)psBc->pShaderBytecode, (const char*)psBc->pShaderBytecode + psBc->BytecodeLength);
    e->cls = PsoClassOf(sv, psBc != nullptr);
    if (psBc && LacksFeatureFor(psBc)) {
        std::vector<char> low;
        if (Lower16(*psBc, low)) e->psBytes = low;  // the emulated pipeline pairs it with our VS
    }

    // Null pipeline for the app; base stream kept for building the emulated one.
    StreamBuilder base;
    for (auto& it : sv.items) {
        switch (it.type) {
        case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_MS:
        case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_AS:
        case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PS:
        case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_VS:
        case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_CACHED_PSO:
        case D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PRIMITIVE_TOPOLOGY:
            break;
        default:
            base.raw(it.ptr, it.size);
        }
    }
    e->baseStream = base.buf;
    StreamBuilder b;
    b.raw(base.buf.data(), base.buf.size());
    b.add(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_VS, D3D12_SHADER_BYTECODE{kNullVs, sizeof(kNullVs)});
    b.add(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PRIMITIVE_TOPOLOGY, D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE);
    auto nd = b.desc();
    HRESULT hr = orig(self, &nd, riid, out);

    const char* why = "";
    // With a corner pipeline the compute + indexed pair is not built here: half the driver's work and memory.
    // A draw that still needs the pair (EmuReady) builds it then.
    bool corner = SUCCEEDED(hr) && g_corner.load() && BuildCorner(e, self);
    bool have = corner || (SUCCEEDED(hr) && BuildEmu(e, self, &why));
    LOG_N(400, "mesh PSO ms=%s ps=%s as=%s -> %s%s %08x", e->ms.c_str(), e->ps.c_str(), as.c_str(),
          corner ? "corner" : have ? "emulated" : "null: ", why, hr);
    if (SUCCEEDED(hr) && out && *out) {
        RegisterPso(*out, "mesh", msBc, psBc);
        ID3D12PipelineState* pso = nullptr;
        if (SUCCEEDED(((IUnknown*)*out)->QueryInterface(IID_PPV_ARGS(&pso)))) {
            HRESULT tagHr=pso->SetPrivateData(meshPsoTag,sizeof(e),&e);
            if(FAILED(tagHr)){
                Log("cannot register mesh PSO %08x",tagHr);
                pso->Release();((IUnknown*)*out)->Release();*out=nullptr;return tagHr;
            }
            { std::unique_lock<std::shared_mutex> lk(g_psoMu);g_emuPso[pso] = e; }
            pso->Release();
        }
    } else {
        delete e;
    }
    return hr;
}

// ---------------------------------------------------------------------------------------------
// Pipeline libraries: never serve or store emulated mesh pipelines.
// ---------------------------------------------------------------------------------------------

static HRESULT STDMETHODCALLTYPE Hk_LibLoadPipeline(ID3D12PipelineLibrary1* self, LPCWSTR name,
                                                    const D3D12_PIPELINE_STATE_STREAM_DESC* desc, REFIID riid, void** out) {
    StreamView sv(desc);
    if (sv.ok && sv.shader(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_MS)) return E_INVALIDARG;  // forced cache miss
    if (sv.ok && g_fastNN.load()) {
        auto cs = sv.shader(D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_CS);
        if (cs && UsesDot4(*cs, ShaderId(*cs))) return E_INVALIDARG;  // made again with the fast layer
    }
    HRESULT hr = ORIG(t_libLoadPipeline, self, decltype(&Hk_LibLoadPipeline))(self, name, desc, riid, out);
    if (SUCCEEDED(hr) && sv.ok && out) RegisterStream(*out, sv);
    return hr;
}

static HRESULT STDMETHODCALLTYPE Hk_LibLoadGraphicsPipeline(ID3D12PipelineLibrary* self, LPCWSTR name,
                                                            const D3D12_GRAPHICS_PIPELINE_STATE_DESC* d, REFIID riid,
                                                            void** out) {
    HRESULT hr = ORIG(t_libLoadGraphicsPipeline, self, decltype(&Hk_LibLoadGraphicsPipeline))(self, name, d, riid, out);
    if (SUCCEEDED(hr) && d && out) RegisterPso(*out, "gfx", &d->VS, &d->PS);
    return hr;
}

static HRESULT STDMETHODCALLTYPE Hk_LibLoadComputePipeline(ID3D12PipelineLibrary* self, LPCWSTR name,
                                                           const D3D12_COMPUTE_PIPELINE_STATE_DESC* d, REFIID riid,
                                                           void** out) {
    if (d && g_fastNN.load() && d->CS.pShaderBytecode && UsesDot4(d->CS, ShaderId(d->CS))) return E_INVALIDARG;
    HRESULT hr = ORIG(t_libLoadComputePipeline, self, decltype(&Hk_LibLoadComputePipeline))(self, name, d, riid, out);
    if (SUCCEEDED(hr) && d && out) RegisterPso(*out, "cs", &d->CS, nullptr);
    return hr;
}

static HRESULT STDMETHODCALLTYPE Hk_LibStorePipeline(ID3D12PipelineLibrary* self, LPCWSTR name, ID3D12PipelineState* pso) {
    if (FindEmu(pso)) return S_OK;
    return ORIG(t_libStorePipeline, self, decltype(&Hk_LibStorePipeline))(self, name, pso);
}

static HRESULT STDMETHODCALLTYPE Hk_CreatePipelineLibrary(ID3D12Device1* self, const void* blob, SIZE_T len, REFIID riid,
                                                          void** out) {
    HRESULT hr = ORIG(t_devCreatePipelineLibrary, self, decltype(&Hk_CreatePipelineLibrary))(self, blob, len, riid, out);
    if (SUCCEEDED(hr) && out && *out) {
        ID3D12PipelineLibrary1* lib = nullptr;
        if (SUCCEEDED(((IUnknown*)*out)->QueryInterface(IID_PPV_ARGS(&lib)))) {
            HookSlot(t_libLoadPipeline, lib, kLibLoadPipeline, (void*)&Hk_LibLoadPipeline);
            HookSlot(t_libStorePipeline, lib, kLibStorePipeline, (void*)&Hk_LibStorePipeline);
            if (g_gpWanted.load() || g_skipOn.load() || g_dumpOn.load() || g_fastNN.load()) {
                HookSlot(t_libLoadGraphicsPipeline, lib, kLibLoadGraphicsPipeline, (void*)&Hk_LibLoadGraphicsPipeline);
                HookSlot(t_libLoadComputePipeline, lib, kLibLoadComputePipeline, (void*)&Hk_LibLoadComputePipeline);
            }
            lib->Release();
        }
    }
    return hr;
}

// ---------------------------------------------------------------------------------------------
// Command signatures
// ---------------------------------------------------------------------------------------------

static std::shared_mutex g_sigMu;
// Mesh command signatures -> argument stride; 0 = layout we cannot emulate (skip).
static std::unordered_map<ID3D12CommandSignature*, UINT> g_meshSigs;

static constexpr GUID preDrawTag={0xd3736fb1,0xc111,0x481f,{0x84,0x26,0x01,0x39,0x44,0x92,0xb0,0xba}};
static bool AwaitIndirectCorner(EmuPso* e, ID3D12CommandSignature* sig) {
    if (e->cornerReady.load(std::memory_order_acquire)) return true;
    if (!sig || !e->cornerBuilding.load(std::memory_order_acquire)) return false;
    static const bool enabled=[](){
        char flag[8]={};
        DWORD n=GetEnvironmentVariableA("LARP_CULL_FIRST",flag,sizeof(flag));
        return n==0 || (n<sizeof(flag) && strcmp(flag,"0") && _stricmp(flag,"off"));
    }();
    if (!enabled) return false;
    UINT stride=0, size=sizeof(stride);
    if (FAILED(sig->GetPrivateData(preDrawTag,&size,&stride)) || size!=sizeof(stride) || stride!=16) return false;
    static std::atomic<ULONGLONG> nextWait{0};
    auto next=nextWait.load(std::memory_order_relaxed);
    const auto now=GetTickCount64();
    if (now<next || !nextWait.compare_exchange_strong(next,now+64)) return e->cornerReady.load(std::memory_order_acquire);
    std::unique_lock<std::mutex> lock(g_cornerDoneMu);
    g_cornerDone.wait_for(lock,std::chrono::milliseconds(8),[&]{
        return e->cornerReady.load(std::memory_order_acquire) || !e->cornerBuilding.load(std::memory_order_acquire);
    });
    lock.unlock();
    const bool ready=e->cornerReady.load(std::memory_order_acquire);
    LOG_N(16,"Cull First: indirect Corner retry ms=%s ps=%s ready=%d",e->ms.c_str(),e->ps.c_str(),int(ready));
    return ready;
}
static HRESULT STDMETHODCALLTYPE Hk_CreateCommandSignature(ID3D12Device* self, const D3D12_COMMAND_SIGNATURE_DESC* desc,
                                                           ID3D12RootSignature* rs, REFIID riid, void** out) {
    auto orig = ORIG(t_devCreateCommandSignature, self, decltype(&Hk_CreateCommandSignature));
    HRESULT hr = orig(self, desc, rs, riid, out);
    bool mesh = false;
    for (UINT i = 0; i < desc->NumArgumentDescs; i++)
        mesh |= desc->pArgumentDescs[i].Type == D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH_MESH;
    if(SUCCEEDED(hr)&&out&&*out&&desc->ByteStride==16&&desc->NumArgumentDescs==1&&desc->pArgumentDescs[0].Type==D3D12_INDIRECT_ARGUMENT_TYPE_DRAW){ID3D12CommandSignature* draw=nullptr;if(SUCCEEDED(((IUnknown*)*out)->QueryInterface(IID_PPV_ARGS(&draw)))){draw->SetPrivateData(preDrawTag,sizeof(UINT),&desc->ByteStride);draw->Release();}}
    if (mesh && FAILED(hr)) {
        // Runtimes or drivers without mesh shader support may reject DISPATCH_MESH. The signature is only a
        // key for Hk_ClExecuteIndirect and never executed, so stand in a DISPATCH one with the same layout.
        std::vector<D3D12_INDIRECT_ARGUMENT_DESC> args(desc->pArgumentDescs, desc->pArgumentDescs + desc->NumArgumentDescs);
        for (auto& a : args)
            if (a.Type == D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH_MESH) a.Type = D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH;
        D3D12_COMMAND_SIGNATURE_DESC d2 = *desc;
        d2.pArgumentDescs = args.data();
        HRESULT hr2 = orig(self, &d2, rs, riid, out);
        LOG_N(5, "mesh command signature rejected (%08x); DISPATCH stand-in -> %08x", hr, hr2);
        hr = hr2;
    }
    if (mesh) {
        LOG_N(50, "mesh command signature: %u args, stride %u -> %08x", desc->NumArgumentDescs, desc->ByteStride, hr);
        if (SUCCEEDED(hr) && out && *out) {
            ID3D12CommandSignature* sig = nullptr;
            if (SUCCEEDED(((IUnknown*)*out)->QueryInterface(IID_PPV_ARGS(&sig)))) {
                bool simple = desc->NumArgumentDescs == 1;
                UINT stride=simple ? desc->ByteStride : 0;
                HRESULT tagHr=sig->SetPrivateData(meshSigTag,sizeof(stride),&stride);
                if(FAILED(tagHr)){
                    sig->Release();((IUnknown*)*out)->Release();*out=nullptr;return tagHr;
                }
                { std::unique_lock<std::shared_mutex> lk(g_sigMu);g_meshSigs[sig]=stride; }
                sig->Release();
            }
        }
    }
    return hr;
}

// ---------------------------------------------------------------------------------------------
// Command lists
// ---------------------------------------------------------------------------------------------

struct RootArg {
    enum Kind : uint8_t { None, Table, Consts, Cbv, Srv, Uav } kind = None;
    UINT64 value = 0;            // GPU handle / GPU VA
    std::vector<UINT> consts;    // root constants
};

struct BindState {
    ID3D12RootSignature* rs = nullptr;
    std::vector<RootArg> args;
    void reset(ID3D12RootSignature* r) {
        rs = r;
        args.clear();
    }
    RootArg& at(UINT i) {
        if (args.size() <= i) args.resize(i + 1);
        return args[i];
    }
};

// One ID surface on the same graphics queue as the proxy's shared scratch.
// Each visibility segment clears its rectangle once and restores PIXEL_SHADER_RESOURCE.
#include "scenePack.h"
#include "waveGate.h"
#include "waveMapRange.h"
#include "waveMaskScatter.h"
#include "waveFusedScatter.h"
#include "waveDirectOffsets.h"
#include "waveDirectScatter.h"
#include "waveLocalScatter.h"
#include "waveDynamicOffsets.h"
#include "waveDynamicScatter.h"
#include "bins.h"
#include "cull4/runtime.h"
static MeshletFilter meshlet;
#include "stage4/runtime.h"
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
    Log("Adaptive visibility %s; depth-only shadow output %s",AdaptiveVisibility()?"on":"off",AdaptiveVisibility()?"on":"off");
    tex.Width=1536;tex.Height=6144;
    if(!AdaptiveVisibility() && SUCCEEDED(dev->CreateCommittedResource(&prop,D3D12_HEAP_FLAG_NONE,&tex,D3D12_RESOURCE_STATE_RENDER_TARGET,
        nullptr,IID_PPV_ARGS(&v.shadow)))){
        v.shadowRT.ptr=v.handle.ptr+v.step;
        dev->CreateRenderTargetView(v.shadow,nullptr,v.shadowRT);
        Log("Visibility shadow atlas ready");
    }
    char flag[4]={};
    if(GetEnvironmentVariableA("LARP_WORLD_COMPACT",flag,sizeof(flag))!=1||flag[0]!='0'){
        bins.ready=bins.init(dev);bins.indirect=bins.ready&&bins.initIndirect(dev);
        meshletReady=meshlet.init(dev);
        Log("Meshlet filter %s threshold=%u",meshletReady.load()?"ready":"off/fallback",meshlet.threshold);
        realMaterials.ready=realMaterials.init(dev);
        wideMaterialReady.store(realMaterials.ready && realMaterials.prepareWide);
        Log("Compute materials %s threshold=%u",realMaterials.ready?"ready":"off/fallback",MaterialSetting());
        Log("PreCorner indirect: %s",bins.indirect?"ready":"fallback");
        Log("World texture/depth bins: %s",bins.ready?"ready":"fallback");
        if(SceneEnabled())Log("Scene GPU range pack: %s",bins.indirect&&bins.scenePack?"ready":"fallback");
    }
    v.device=dev;heap->AddRef();v.heap.store(heap);
    Log("Visibility R32_UINT ready, slot %u",index);
    return 1;
}

struct ClState {
    bool visBound=false,visTargetsValid=false,shadowBound=false;
    UINT visTargetCount=0;
    ID3D12DescriptorHeap* visRT=nullptr;
    ID3D12DescriptorHeap* visDS=nullptr;
    ID3D12PipelineState* pso = nullptr;
    D3D12_PRIMITIVE_TOPOLOGY topo = D3D_PRIMITIVE_TOPOLOGY_UNDEFINED;
    bool hasIb = false;
    D3D12_INDEX_BUFFER_VIEW ib = {};
    BindState gfx, cmp;
    // Command-list-local table: material PSO, geometry/index SRVs and root constants,
    // plus the original GPU argument/count range. Retain capacity across resets.
    struct SceneRecord {
        EmuPso* e; ID3D12CommandSignature* sig; ID3D12Resource *args,*count;
        UINT64 off,co; UINT groups,slot,limit,countBase; int label; std::vector<RootArg> roots;
    };
    std::vector<SceneRecord> scene; UINT nscene=0,sceneSlots=0; bool sceneCutout=false;
    // The corner pipeline bound in place of pso (null: pso itself is). Nothing but a mesh draw reads the
    // pipeline while pso is a mesh pipeline, so it stays until the next pipeline call.
    ID3D12PipelineState* cornerBound = nullptr;
    // The list's topology is a triangle list for corner draws while topo, the game's, is another.
    bool cornerTopo = false;
    // pso's emulation, looked up at its first use (emuKnown).
    struct EmuPso* emu = nullptr;
    bool emuKnown = false;
    // States of the emulation buffers in this command list (buffers decay to COMMON between submissions).
    D3D12_RESOURCE_STATES scratchState = D3D12_RESOURCE_STATE_COMMON;
    // gpuprof / skip list: the current pipeline's label and skip flag, the current viewport, and the
    // timestamp blocks taken by this recording (all resolved at Close, never inside a render pass).
    int label = -1;
    bool skip = false;
    bool depthOnly = false;
    bool gpHave = false;
    UINT gpStart = 0, gpUsed = 0;
    UINT vpW = 0, vpH = 0;
    std::vector<std::pair<UINT, UINT>> gpPend;
    // Mesh batching (meshemu\batch.txt): emulated draws whose compute passes already ran, waiting to be drawn
    // after one barrier (see FlushBatch). pend keeps its storage; npend entries are live.
    struct PendingDraw {
        struct EmuPso* e;
        UINT64 base;
        UINT n[3], o[3];
        D3D12_GPU_VIRTUAL_ADDRESS dimsVA;
        ID3D12RootSignature* rs;
        std::vector<RootArg> args;
        int ras;  // its snapshot in rasHist
    };
    std::vector<PendingDraw> pend;
    // Rasterizer/output-merger state that is not a root argument (viewports, scissors, stencil reference, blend
    // factor): the game's calls go through at once, each pending draw notes the snapshot it was recorded with,
    // and FlushBatch sets each draw's own before drawing it. A first setting (unknown before) flushes instead.
    struct Raster {
        UINT nvp = 0, nsc = 0;
        D3D12_VIEWPORT vp[D3D12_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE];
        D3D12_RECT sc[D3D12_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE];
        UINT stencil = 0;
        float blend[4] = {1, 1, 1, 1};
        bool stencilSet = false, blendSet = false;
    };
    Raster ras;
    std::vector<Raster> rasHist;
    int rasCur = -1;  // ras's snapshot in rasHist, -1 after a change
    UINT npend = 0;
    UINT64 bCursor = 0;
    // Scratch ranges the batch's compute passes write: live (indices, vertices the draws read) or junk (the
    // DrawIndexed arguments the direct path ignores, and the TRASH slot of idle threads). Junk may meet junk.
    struct Span { UINT64 lo, hi; bool live; };
    std::vector<Span> spans;
    void gpClear() {
        gpHave = false;
        gpUsed = 0;
        gpPend.clear();
        vpW = vpH = 0;
    }
    bool visibilityBlocked=false,insideRenderPass=false;
    UINT blockingQueries=0;
    void updateVisibilityBlock(){visibilityBlocked=insideRenderPass || blockingQueries!=0;}
    void reset(ID3D12PipelineState* p) {
        nscene=sceneSlots=0;
        blockingQueries=0;insideRenderPass=false;visTargetCount=0;
        visibilityBlocked=visBound=visTargetsValid=shadowBound=false;
        pso = p;
        cornerBound = nullptr;
        cornerTopo = false;
        emuKnown = false;
        topo = D3D_PRIMITIVE_TOPOLOGY_UNDEFINED;
        hasIb = false;
        gfx.reset(nullptr);
        cmp.reset(nullptr);
        scratchState = D3D12_RESOURCE_STATE_COMMON;
        ras = Raster();
        rasHist.clear();
        rasCur = -1;
    }
};

static std::shared_mutex g_clMu;
static std::unordered_map<void*, ClState*> g_cl;

static ClState* Cl(void* list) {
    thread_local void* lastList = nullptr;
    thread_local ClState* lastState = nullptr;
    if (list == lastList) return lastState;
    ClState* s;
    {
        std::shared_lock<std::shared_mutex> lk(g_clMu);
        auto it = g_cl.find(list);
        s = it == g_cl.end() ? nullptr : it->second;
    }
    if (!s) {
        std::unique_lock<std::shared_mutex> lk(g_clMu);
        auto& slot = g_cl[list];
        if (!slot) slot = new ClState;
        s = slot;
    }
    lastList = list;
    lastState = s;
    return s;
}

using List = ID3D12GraphicsCommandList6;

static thread_local bool t_inEmu = false;  // inside an emulated mesh command: its own calls are not counted

// Mesh batching: why batches were flushed (a command-list vtable slot, or kFlushFull / kFlushRoom).
constexpr int kFlushFull = 96, kFlushRoom = 97, kFlushReasons = 98;
static std::atomic<uint64_t> g_flushBy[kFlushReasons];
static void FlushBatch(List* self, ClState* s);
static void FlushScene(List*,ClState*);
static inline void FlushIfPending(List* self, int why) {
    if (t_inEmu) return;
    ClState* s = Cl(self);
    if(s->nscene)FlushScene(self,s);
    if (s->npend) {
        g_flushBy[why].fetch_add(1, std::memory_order_relaxed);
        FlushBatch(self, s);
    }
}

static HRESULT STDMETHODCALLTYPE Hk_ClReset(List* self, ID3D12CommandAllocator* alloc, ID3D12PipelineState* pso) {
    ClState* s = Cl(self);
    s->reset(pso);
    s->gpClear();
    s->npend = 0;  // flushed at Close
    s->spans.clear();
    s->bCursor = 0;
    PsoInfo(pso, &s->label, &s->skip, &s->depthOnly);
    return ORIG(t_clReset, self, decltype(&Hk_ClReset))(self, alloc, pso);
}

static void STDMETHODCALLTYPE Hk_ClClearState(List* self, ID3D12PipelineState* pso) {
    FlushIfPending(self, 11);
    ClState* s = Cl(self);
    s->reset(pso);
    PsoInfo(pso, &s->label, &s->skip, &s->depthOnly);
    ORIG(t_clClearState, self, decltype(&Hk_ClClearState))(self, pso);
}

static void STDMETHODCALLTYPE Hk_ClSetPipelineState(List* self, ID3D12PipelineState* pso) {
    ClState* s = Cl(self);
    s->pso = pso;
    s->cornerBound = nullptr;
    s->emuKnown = false;
    if (s->cornerTopo && s->topo != D3D_PRIMITIVE_TOPOLOGY_UNDEFINED) {
        // The game's topology again before anything of another pipeline draws.
        s->cornerTopo = false;
        ORIG(t_clIASetPrimitiveTopology, self, void(STDMETHODCALLTYPE*)(List*, D3D12_PRIMITIVE_TOPOLOGY))(self, s->topo);
    }
    PsoInfo(pso, &s->label, &s->skip, &s->depthOnly);
    ORIG(t_clSetPipelineState, self, decltype(&Hk_ClSetPipelineState))(self, pso);
}

static void STDMETHODCALLTYPE Hk_ClSetComputeRootSignature(List* self, ID3D12RootSignature* rs) {
    auto& cmp=Cl(self)->cmp;
    if(cmp.rs!=rs)cmp.reset(rs);
    ORIG(t_clSetComputeRootSignature, self, decltype(&Hk_ClSetComputeRootSignature))(self, rs);
}

static void STDMETHODCALLTYPE Hk_ClSetGraphicsRootSignature(List* self, ID3D12RootSignature* rs) {
    auto s=Cl(self);
    if(s->gfx.rs!=rs){
        if(!t_inEmu && s->nscene)FlushScene(self,s);
        s->gfx.reset(rs);
    }
    ORIG(t_clSetGraphicsRootSignature, self, decltype(&Hk_ClSetGraphicsRootSignature))(self, rs);
}

// Root argument setters: slot 31..42 alternate compute/graphics.
#define ROOT_SETTER(Name, slot, isGfx, Params, Record, Call)                                       \
    static void STDMETHODCALLTYPE Name Params {                                                    \
        BindState& bs = isGfx ? Cl(self)->gfx : Cl(self)->cmp;                                     \
        Record;                                                                                    \
        ((decltype(&Name))OrigFor(t_clSetRoot[slot - 31], self))Call;                              \
    }

#define TABLE_REC { auto& a = bs.at(i); a.kind = RootArg::Table; a.value = h.ptr; }
#define C1_REC { auto& a = bs.at(i); a.kind = RootArg::Consts; if (a.consts.size() <= off) a.consts.resize(off + 1); a.consts[off] = v; }
#define CN_REC { auto& a = bs.at(i); a.kind = RootArg::Consts; if (a.consts.size() < off + n) a.consts.resize(off + n); memcpy(a.consts.data() + off, p, n * 4); }
#define VA_REC(K) { auto& a = bs.at(i); a.kind = RootArg::K; a.value = va; }

ROOT_SETTER(Hk_CSetTable, 31, false, (List* self, UINT i, D3D12_GPU_DESCRIPTOR_HANDLE h), TABLE_REC, (self, i, h))
ROOT_SETTER(Hk_GSetTable, 32, true, (List* self, UINT i, D3D12_GPU_DESCRIPTOR_HANDLE h), TABLE_REC, (self, i, h))
ROOT_SETTER(Hk_CSetC1, 33, false, (List* self, UINT i, UINT v, UINT off), C1_REC, (self, i, v, off))
ROOT_SETTER(Hk_GSetC1, 34, true, (List* self, UINT i, UINT v, UINT off), C1_REC, (self, i, v, off))
ROOT_SETTER(Hk_CSetCN, 35, false, (List* self, UINT i, UINT n, const void* p, UINT off), CN_REC, (self, i, n, p, off))
ROOT_SETTER(Hk_GSetCN, 36, true, (List* self, UINT i, UINT n, const void* p, UINT off), CN_REC, (self, i, n, p, off))
ROOT_SETTER(Hk_CSetCbv, 37, false, (List* self, UINT i, D3D12_GPU_VIRTUAL_ADDRESS va), VA_REC(Cbv), (self, i, va))
ROOT_SETTER(Hk_GSetCbv, 38, true, (List* self, UINT i, D3D12_GPU_VIRTUAL_ADDRESS va), VA_REC(Cbv), (self, i, va))
ROOT_SETTER(Hk_CSetSrv, 39, false, (List* self, UINT i, D3D12_GPU_VIRTUAL_ADDRESS va), VA_REC(Srv), (self, i, va))
ROOT_SETTER(Hk_GSetSrv, 40, true, (List* self, UINT i, D3D12_GPU_VIRTUAL_ADDRESS va), VA_REC(Srv), (self, i, va))
ROOT_SETTER(Hk_CSetUav, 41, false, (List* self, UINT i, D3D12_GPU_VIRTUAL_ADDRESS va), VA_REC(Uav), (self, i, va))
ROOT_SETTER(Hk_GSetUav, 42, true, (List* self, UINT i, D3D12_GPU_VIRTUAL_ADDRESS va), VA_REC(Uav), (self, i, va))

static void STDMETHODCALLTYPE Hk_ClIASetPrimitiveTopology(List* self, D3D12_PRIMITIVE_TOPOLOGY t) {
    Cl(self)->topo = t;
    Cl(self)->cornerTopo = false;
    ORIG(t_clIASetPrimitiveTopology, self, decltype(&Hk_ClIASetPrimitiveTopology))(self, t);
}

static void STDMETHODCALLTYPE Hk_ClIASetIndexBuffer(List* self, const D3D12_INDEX_BUFFER_VIEW* v) {
    ClState* s = Cl(self);
    s->hasIb = v != nullptr;
    if (v) s->ib = *v;
    ORIG(t_clIASetIndexBuffer, self, decltype(&Hk_ClIASetIndexBuffer))(self, v);
}

static void STDMETHODCALLTYPE Hk_ClExecuteIndirect(List* self, ID3D12CommandSignature* sig, UINT maxCount,
                                                   ID3D12Resource* args, UINT64 argsOff, ID3D12Resource* count,
                                                   UINT64 countOff);

// ---------------------------------------------------------------------------------------------
// Emulation resources (one set per process; the game has a single device)
// ---------------------------------------------------------------------------------------------

constexpr UINT64 kScratchCap = 256ull << 20;  // usable scratch (must match convert.py); groups beyond it are dropped
constexpr UINT64 kScratchTrash = 1ull << 20;  // writes of dropped groups land here
constexpr UINT64 kDrawArgs = kScratchCap;    // DrawIndexed arguments written by the converted CS (ABI v3)
constexpr UINT kUploadSlots = 1u << 16;         // dispatch sizes for direct DispatchMesh calls (16 bytes each); a
                                               // frame has ~4000 mesh draws, so 65536 slots outlive several frames in flight
constexpr UINT kStatSlots = 1 << 15;           // draw-size samples (DrawIndexed args copied back)
constexpr UINT kProfQueries = 1 << 16;         // timestamp ring: 4 slots per emulated draw (3 used)
constexpr UINT kProfWindow = 8192;             // draws per profile report

struct EmuDev {
    std::mutex mu;
    bool tried = false, ok = false;
    ID3D12Device* dev = nullptr;
    ID3D12Resource* scratch = nullptr;
    D3D12_GPU_VIRTUAL_ADDRESS scratchVA = 0;
    ID3D12CommandSignature* dispatchSig = nullptr;     // {DISPATCH}, stride 12: the game's own arguments
    ID3D12CommandSignature* drawIndexedSig = nullptr;  // {DRAW_INDEXED}
    ID3D12Resource* upload = nullptr;                  // upload heap, persistently mapped
    UINT* uploadPtr = nullptr;
    std::atomic<UINT> uploadHead{0};
    ID3D12Resource* stats = nullptr;                   // readback heap
    const D3D12_DRAW_INDEXED_ARGUMENTS* statsPtr = nullptr;
    std::atomic<UINT> statsHead{0};
    UINT statsMaxPrims[kStatSlots] = {};
    UINT statsMaxGroups[kStatSlots] = {};
    // Profiling (meshemu\profile.txt): 3 timestamps per emulated draw: start, after cs, after draw.
    bool profile = false;
    ID3D12QueryHeap* qheap = nullptr;
    ID3D12Resource* qrb = nullptr;      // readback, 8 bytes per query
    const UINT64* qptr = nullptr;
    double ticksPerUs = 1000.0;
    std::atomic<UINT64> profDraws{0};
};
static EmuDev g_emu;
static ID3D12Device* g_emu_dev() { return g_emu.dev; }

static ID3D12Resource* MakeHeapBuffer(ID3D12Device* d, D3D12_HEAP_TYPE heap, UINT64 size, D3D12_RESOURCE_STATES state) {
    D3D12_HEAP_PROPERTIES hp = {heap};
    D3D12_RESOURCE_DESC rd = {D3D12_RESOURCE_DIMENSION_BUFFER, 0, size, 1, 1, 1, DXGI_FORMAT_UNKNOWN, {1, 0},
                              D3D12_TEXTURE_LAYOUT_ROW_MAJOR, D3D12_RESOURCE_FLAG_NONE};
    ID3D12Resource* r = nullptr;
    HRESULT hr = d->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd, state, nullptr, IID_PPV_ARGS(&r));
    if (FAILED(hr)) Log("CreateCommittedResource(heap %d, %llu bytes) failed %08x", heap, (unsigned long long)size, hr);
    return r;
}

static ID3D12Resource* MakeBuffer(ID3D12Device* d, UINT64 size) {
    D3D12_HEAP_PROPERTIES hp = {D3D12_HEAP_TYPE_DEFAULT};
    D3D12_RESOURCE_DESC rd = {D3D12_RESOURCE_DIMENSION_BUFFER, 0, size, 1, 1, 1, DXGI_FORMAT_UNKNOWN, {1, 0},
                              D3D12_TEXTURE_LAYOUT_ROW_MAJOR, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS};
    ID3D12Resource* r = nullptr;
    HRESULT hr = d->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_COMMON, nullptr,
                                            IID_PPV_ARGS(&r));
    if (FAILED(hr)) Log("CreateCommittedResource(%llu MB) failed %08x", (unsigned long long)(size >> 20), hr);
    return r;
}

static bool EmuInit(List* list) {
    std::lock_guard<std::mutex> lk(g_emu.mu);
    if (g_emu.tried) return g_emu.ok;
    g_emu.tried = true;
    ID3D12Device* d = nullptr;
    if (FAILED(list->GetDevice(IID_PPV_ARGS(&d)))) return false;
    g_emu.dev = d;
    g_emu.scratch = MakeBuffer(d, kScratchCap + (g_batch.load() ? g_batchArena : 0) + kScratchTrash);
    g_emu.upload = MakeHeapBuffer(d, D3D12_HEAP_TYPE_UPLOAD, kUploadSlots * 16, D3D12_RESOURCE_STATE_GENERIC_READ);
    g_emu.stats = MakeHeapBuffer(d, D3D12_HEAP_TYPE_READBACK, kStatSlots * sizeof(D3D12_DRAW_INDEXED_ARGUMENTS),
                                 D3D12_RESOURCE_STATE_COPY_DEST);
    if (!g_emu.scratch || !g_emu.upload || !g_emu.stats) return false;
    g_emu.scratch->SetName(L"meshemu scratch");
    g_emu.scratchVA = g_emu.scratch->GetGPUVirtualAddress();
    D3D12_RANGE none = {0, 0};
    g_emu.upload->Map(0, &none, (void**)&g_emu.uploadPtr);
    g_emu.stats->Map(0, nullptr, (void**)&g_emu.statsPtr);

    g_emu.profile = GetFileAttributesW((g_dir + L"profile.txt").c_str()) != INVALID_FILE_ATTRIBUTES;
    if (g_emu.profile) {
        D3D12_QUERY_HEAP_DESC qd = {D3D12_QUERY_HEAP_TYPE_TIMESTAMP, kProfQueries, 0};
        ID3D12CommandQueue* q = nullptr;
        D3D12_COMMAND_QUEUE_DESC cqd = {D3D12_COMMAND_LIST_TYPE_DIRECT};
        UINT64 freq = 0;
        if (SUCCEEDED(d->CreateCommandQueue(&cqd, IID_PPV_ARGS(&q)))) {
            q->GetTimestampFrequency(&freq);
            q->Release();
        }
        g_emu.qrb = MakeHeapBuffer(d, D3D12_HEAP_TYPE_READBACK, kProfQueries * 8ull, D3D12_RESOURCE_STATE_COPY_DEST);
        if (freq && g_emu.qrb && SUCCEEDED(d->CreateQueryHeap(&qd, IID_PPV_ARGS(&g_emu.qheap)))) {
            g_emu.qrb->Map(0, nullptr, (void**)&g_emu.qptr);
            g_emu.ticksPerUs = freq / 1e6;
            Log("profiling enabled (timestamp frequency %llu Hz)", (unsigned long long)freq);
        } else {
            g_emu.profile = false;
            Log("profiling requested but timestamp queries unavailable");
        }
    }

    HRESULT hr;
    D3D12_INDIRECT_ARGUMENT_DESC xa = {D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH};
    D3D12_COMMAND_SIGNATURE_DESC xsd = {12, 1, &xa, 0};
    if (FAILED(hr = d->CreateCommandSignature(&xsd, nullptr, IID_PPV_ARGS(&g_emu.dispatchSig)))) {
        Log("dispatch command signature failed %08x", hr);
        return false;
    }
    D3D12_INDIRECT_ARGUMENT_DESC da = {D3D12_INDIRECT_ARGUMENT_TYPE_DRAW_INDEXED};
    D3D12_COMMAND_SIGNATURE_DESC dsd = {sizeof(D3D12_DRAW_INDEXED_ARGUMENTS), 1, &da, 0};
    if (FAILED(hr = d->CreateCommandSignature(&dsd, nullptr, IID_PPV_ARGS(&g_emu.drawIndexedSig)))) {
        Log("draw-indexed command signature failed %08x", hr);
        return false;
    }
    g_emu.ok = true;
    Log("emulation resources ready: scratch %llu MB", (unsigned long long)(kScratchCap >> 20));
    return true;
}

// Original (unhooked) command list calls.
#define CL_ORIG(tab, fn) ((decltype(&fn))OrigFor(tab, self))
static inline void* ClVt(List* self, int slot) { return (*(void***)self)[slot]; }

static void Barriers(List* self, UINT n, const D3D12_RESOURCE_BARRIER* b) {
    // ResourceBarrier is not hooked, so the vtable entry is the runtime's.
    using Fn = void(STDMETHODCALLTYPE*)(List*, UINT, const D3D12_RESOURCE_BARRIER*);
    ((Fn)ClVt(self, kClResourceBarrier))(self, n, b);
}

static D3D12_RESOURCE_BARRIER Transition(ID3D12Resource* r, D3D12_RESOURCE_STATES a, D3D12_RESOURCE_STATES b) {
    D3D12_RESOURCE_BARRIER x = {};
    x.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    x.Transition = {r, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, a, b};
    return x;
}

static D3D12_RESOURCE_BARRIER UavBarrier(ID3D12Resource* r) {
    D3D12_RESOURCE_BARRIER x = {};
    x.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
    x.UAV.pResource = r;
    return x;
}

static void SetPso(List* self, ID3D12PipelineState* p) { CL_ORIG(t_clSetPipelineState, Hk_ClSetPipelineState)(self, p); }

static const D3D12_RESOURCE_STATES kScratchRead = D3D12_RESOURCE_STATE_INDEX_BUFFER |
    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT |
    D3D12_RESOURCE_STATE_COPY_SOURCE;

// Move scratch to the given state (tracked per command list); a UAV barrier when it stays UAV.
static void ToStates(List* self, ClState* s, D3D12_RESOURCE_STATES scratch) {
    D3D12_RESOURCE_BARRIER b;
    if (s->scratchState != scratch) {
        b = Transition(g_emu.scratch, s->scratchState, scratch);
        s->scratchState = scratch;
    } else if (scratch == D3D12_RESOURCE_STATE_UNORDERED_ACCESS) {
        b = UavBarrier(g_emu.scratch);
    } else {
        return;
    }
    Barriers(self, 1, &b);
}

// Bind graphics root arguments as compute root arguments (same root signature).
static void BindAsCompute(List* self, ID3D12RootSignature* rs, const BindState& b) {
    CL_ORIG(t_clSetComputeRootSignature, Hk_ClSetComputeRootSignature)(self, rs);
    for (UINT i = 0; i < b.args.size(); i++) {
        const RootArg& a = b.args[i];
        switch (a.kind) {
        case RootArg::Table:
            ((decltype(&Hk_CSetTable))OrigFor(t_clSetRoot[0], self))(self, i, D3D12_GPU_DESCRIPTOR_HANDLE{a.value});
            break;
        case RootArg::Consts:
            ((decltype(&Hk_CSetCN))OrigFor(t_clSetRoot[4], self))(self, i, (UINT)a.consts.size(), a.consts.data(), 0);
            break;
        case RootArg::Cbv: ((decltype(&Hk_CSetCbv))OrigFor(t_clSetRoot[6], self))(self, i, a.value); break;
        case RootArg::Srv: ((decltype(&Hk_CSetSrv))OrigFor(t_clSetRoot[8], self))(self, i, a.value); break;
        case RootArg::Uav: ((decltype(&Hk_CSetUav))OrigFor(t_clSetRoot[10], self))(self, i, a.value); break;
        default: break;
        }
    }
}

static void RestoreAfterEmu(List* self, ClState* s) {
    SetPso(self, s->pso);
    s->cornerBound = nullptr;
    if (s->hasIb) CL_ORIG(t_clIASetIndexBuffer, Hk_ClIASetIndexBuffer)(self, &s->ib);
    if (s->cmp.rs) BindAsCompute(self, s->cmp.rs, s->cmp);
    if (s->topo != D3D_PRIMITIVE_TOPOLOGY_UNDEFINED) {
        CL_ORIG(t_clIASetPrimitiveTopology, Hk_ClIASetPrimitiveTopology)(self, s->topo);
        s->cornerTopo = false;
    }
}

// --- Corner draws (ABI v11, meshemu\corner.txt) -----------------------------------------------------

static std::atomic<uint64_t> g_cornerDirect{0}, g_cornerIndirect{0}, g_cornerSkipped{0};

static EmuPso* CurEmu(ClState* s) {
    if (!s->emuKnown) {
        s->emu = FindEmu(s->pso);
        s->emuKnown = true;
    }
    return s->emu;
}

// Before a corner draw of e: its pipeline in place of the null one, and a triangle list. False if the list's
// root signature is not the pipeline's (the draw is dropped, as the compute path drops it).
static bool SameMeshLayout(ID3D12RootSignature* a,ID3D12RootSignature* b){
    if(a==b)return a!=nullptr;
    if(!a || !b)return false;
    std::shared_lock<std::shared_mutex> lk(g_rsMu);
    auto aa=meshLayouts.find(a),bb=meshLayouts.find(b);
    return aa!=meshLayouts.end() && bb!=meshLayouts.end() && !aa->second.empty() && aa->second==bb->second;
}
static bool CornerBind(List* self, ClState* s, EmuPso* e) {
    if (!SameMeshLayout(s->gfx.rs,e->rs)) {
        ++rootMismatch;
        LOG_N(20, "corner incompatible root %p expected %p; ms=%s ps=%s; skipping", s->gfx.rs, e->rs,e->ms.c_str(),e->ps.c_str());
        return false;
    }
    if(s->gfx.rs!=e->rs)++exactRoot;
    if (s->cornerBound != e->corner) {
        SetPso(self, e->corner);
        s->cornerBound = e->corner;
    }
    if (s->topo != D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST && !s->cornerTopo) {
        CL_ORIG(t_clIASetPrimitiveTopology, Hk_ClIASetPrimitiveTopology)(self, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        s->cornerTopo = true;
    }
    return true;
}

static void CornerCount(std::atomic<uint64_t>& which) {
    uint64_t n = which.fetch_add(1, std::memory_order_relaxed) + 1;
    if ((n & 0xffff) == 0) {
        Log("corner bindings: stalePSO=%llu staleSig=%llu identicalLayout=%llu incompatible=%llu notReady=%llu",
            stalePso.load(),staleSig.load(),exactRoot.load(),rootMismatch.load(),notReady.load());
        Log("corner draws: %llu direct, %llu indirect, %llu dropped; late builds: %llu corner, %llu emulation",
            (unsigned long long)g_cornerDirect.load(), (unsigned long long)g_cornerIndirect.load(),
            (unsigned long long)g_cornerSkipped.load(), (unsigned long long)g_lateCorner.load(),
            (unsigned long long)g_lateEmu.load());
        ULONGLONG now = GetTickCount64(), next = g_clsNextLog.load(std::memory_order_relaxed);
        if (now >= next && g_clsNextLog.compare_exchange_strong(next, now + 30000)) ClsLog();
    }
}

static std::atomic<uint64_t> g_skippedDispatchMesh{0}, g_skippedIndirect{0}, g_emulatedIndirect{0}, g_emulatedDirect{0};

static bool EmuReady(List* self, ClState* s, EmuPso* e) {
    if (!e || !EmuInit(self)) return false;
    if (!e->ready.load(std::memory_order_acquire) && !TryLateBuild(e)) return false;
    if (s->gfx.rs != e->rs) {
        LOG_N(20, "mesh draw with root signature %p but PSO expects %p; skipping", s->gfx.rs, e->rs);
        return false;
    }
    return true;
}

// --- GPU timestamp profiling ------------------------------------------------------------------------

static void ProfReport(UINT64 firstDraw) {
    // Draws [firstDraw, firstDraw + kProfWindow) were recorded at least kProfWindow draws ago: long done on the GPU.
    double cs = 0, draw = 0;
    UINT64 lo = ~0ull, hi = 0;
    UINT n = 0;
    for (UINT64 i = firstDraw; i < firstDraw + kProfWindow; i++) {
        const UINT64* q = g_emu.qptr + (i * 4) % kProfQueries;
        if (!q[0] || q[1] < q[0] || q[2] < q[1]) continue;
        cs += double(q[1] - q[0]);
        draw += double(q[2] - q[1]);
        if (q[0] < lo) lo = q[0];
        if (q[2] > hi) hi = q[2];
        n++;
    }
    if (!n || hi <= lo) return;
    double span = double(hi - lo) / g_emu.ticksPerUs / 1000.0, csMs = cs / g_emu.ticksPerUs / 1000.0,
           drawMs = draw / g_emu.ticksPerUs / 1000.0;
    Log("profile: %u draws over %.1f ms of GPU time: emulation %.1f ms (%.0f%%) = cs %.1f ms + draw %.1f ms; "
        "per draw cs %.1f us, draw %.1f us",
        n, span, csMs + drawMs, 100.0 * (csMs + drawMs) / span, csMs, drawMs, 1000.0 * csMs / n, 1000.0 * drawMs / n);
}

static UINT64 ProfBegin(List* self) {
    if (!g_emu.profile) return ~0ull;
    UINT64 d = g_emu.profDraws.fetch_add(1);
    UINT slot = (UINT)((d * 4) % kProfQueries);
    UINT64* q = (UINT64*)g_emu.qptr + slot;
    q[0] = q[1] = q[2] = 0;  // invalid until the GPU resolves them
    using EndQueryFn = void(STDMETHODCALLTYPE*)(List*, ID3D12QueryHeap*, D3D12_QUERY_TYPE, UINT);
    ((EndQueryFn)ClVt(self, kClEndQuery))(self, g_emu.qheap, D3D12_QUERY_TYPE_TIMESTAMP, slot);
    if (d % kProfWindow == 0 && d >= 2 * kProfWindow) ProfReport(d - 2 * kProfWindow);
    return slot;
}

static void ProfMark(List* self, UINT64 slot, UINT i) {
    if (slot == ~0ull) return;
    using EndQueryFn = void(STDMETHODCALLTYPE*)(List*, ID3D12QueryHeap*, D3D12_QUERY_TYPE, UINT);
    ((EndQueryFn)ClVt(self, kClEndQuery))(self, g_emu.qheap, D3D12_QUERY_TYPE_TIMESTAMP, (UINT)slot + i);
    if (i == 2) {
        using ResolveFn = void(STDMETHODCALLTYPE*)(List*, ID3D12QueryHeap*, D3D12_QUERY_TYPE, UINT, UINT, ID3D12Resource*, UINT64);
        ((ResolveFn)ClVt(self, kClResolveQueryData))(self, g_emu.qheap, D3D12_QUERY_TYPE_TIMESTAMP, (UINT)slot, 3,
                                                     g_emu.qrb, slot * 8);
    }
}

// Copy this draw's DrawIndexed arguments (scratch must be readable) to the stats ring; logged periodically.
static void SampleDrawSize(List* self, EmuPso* e) {
    if (!g_emu.profile) return;
    UINT slot = g_emu.statsHead.fetch_add(1) % kStatSlots;
    g_emu.statsMaxPrims[slot] = e->maxPrims;
    g_emu.statsMaxGroups[slot] = e->maxGroups;
    using CopyFn = void(STDMETHODCALLTYPE*)(List*, ID3D12Resource*, UINT64, ID3D12Resource*, UINT64, UINT64);
    ((CopyFn)ClVt(self, kClCopyBufferRegion))(self, g_emu.stats, slot * sizeof(D3D12_DRAW_INDEXED_ARGUMENTS),
                                              g_emu.scratch, kDrawArgs, sizeof(D3D12_DRAW_INDEXED_ARGUMENTS));
    if (slot != kStatSlots - 1) return;
    // Whole ring written once: summarize (entries are a frame or two stale at most).
    UINT n = 0, maxG = 0, full = 0;
    double sumG = 0, sumFrac = 0;
    for (UINT i = 0; i < kStatSlots; i++) {
        UINT mp = g_emu.statsMaxPrims[i];
        if (!mp) continue;
        UINT groups = g_emu.statsPtr[i].IndexCountPerInstance / (mp * 3);
        n++;
        sumG += groups;
        sumFrac += (double)groups / g_emu.statsMaxGroups[i];
        if (groups > maxG) maxG = groups;
        if (groups >= g_emu.statsMaxGroups[i]) full++;
    }
    if (n)
        Log("draw sizes over last %u emulated draws: avg %.0f groups, max %u, avg %.2f%% of capacity, %u hit the cap",
            n, sumG / n, maxG, 100.0 * sumFrac / n, full);
}

// --- Whole-frame GPU profiler (meshemu\gpuprof.txt) --------------------------------------------------
// Two timestamps around every draw, dispatch, indirect call, copy and emulated mesh command on direct and
// compute lists. A list takes kGpBlock timestamps of a ring at a time and resolves all it took at Close. A
// thread adds up GPU time per pipeline every few seconds, one interval behind (so the GPU has finished that
// work), and logs the most expensive pipelines, what they ran at, and the viewport sizes the game sets.
// Each timed call waits for the work before it, so the numbers are serialized costs: good for ranking.

static bool CostRouting(){
    static const bool enabled=[](){
        char flag[8]={};
        return AdaptiveVisibility() && (GetEnvironmentVariableA("LARP_ROUTE_COST",flag,8)!=1 || flag[0]!='0');
    }();
    return enabled;
}
static constexpr uint8_t kRouteSample=254,kMaterialSample=253;
static const UINT kGpN = 1u << 21;         // timestamps in the ring (a multiple of kGpBlock)
static UINT kGpBlock = 256;          // timestamps a command list takes at a time
constexpr UINT kGpMaxLabels = 1u << 17; // labels with per-label details
enum GpKind : uint8_t { kGpDraw, kGpDispatch, kGpIndirect, kGpCopy, kGpMesh, kGpKinds };
enum Phase : uint8_t { GateTime=kGpKinds, FilterTime, PrefixTime, ScatterTime, IndexedTime, FallbackTime, IdTime, BinTime, MaterialTime, ShadowTime, SingleTime, MatCapture, MatCompute, MatReplay, MeshletTime, PhaseEnd };
static const char* const phases[]={"gate","triangle-filter","prefix","scatter","indexed","fallback-slot","visibility-ID","visible-bins","material","shadow-single","corner-single","mat-capture","mat-compute","mat-replay","meshlet-compact"};
static_assert(std::size(phases)==PhaseEnd-kGpKinds);

    struct GpRec {
    int label;
    uint8_t kind;
    uint16_t w, h;  // viewport when recorded (draws)
};
struct GpState {
    std::once_flag once;
    std::atomic<bool> on{false};
    ID3D12QueryHeap* heap = nullptr;
    ID3D12Resource* rb = nullptr;
    volatile UINT64* ptr = nullptr;
    GpRec* rec = nullptr;
    std::atomic<uint64_t>* vpOf = nullptr;   // label -> last viewport w | h << 16 (draws)
    std::atomic<uint64_t>* dimOf = nullptr;  // label -> last groups x | y << 16 | z << 32 (dispatches)
    double ticksPerUs = 1000.0;
    std::atomic<UINT64> head{0};
    UINT64 done = 0;
    std::mutex vpMu;
    std::unordered_map<UINT64, UINT64> vp;
    std::atomic<UINT64> skipped{0};
    int lblCopyBuf = -1, lblCopyTex = -1, lblCopyRes = -1, lblBatch = -1;
};
static GpState g_gp;


using EndQueryFn = void(STDMETHODCALLTYPE*)(List*, ID3D12QueryHeap*, D3D12_QUERY_TYPE, UINT);
using ResolveFn = void(STDMETHODCALLTYPE*)(List*, ID3D12QueryHeap*, D3D12_QUERY_TYPE, UINT, UINT, ID3D12Resource*, UINT64);

// Report the timestamps in [done, upto) (taken during the `wall` seconds before the last tick); `cur` is the
// ring head now, to leave out entries that were already reused.
static void GpReport(UINT64 upto, UINT64 cur, double wall) {
    UINT64 lo = g_gp.done;
    g_gp.done = upto;
    bool lost = false;
    if (cur > lo + kGpN - kGpN / 8) {
        lo = cur - (kGpN - kGpN / 8);
        lost = true;
    }
    if (upto <= lo || wall <= 0) return;
    size_t nl;
    {
        std::shared_lock<std::shared_mutex> lk(g_lblMu);
        nl = g_labelStr.size();
    }
    std::vector<double> acc(nl + 1, 0.0);
    std::vector<UINT64> cnt(nl + 1, 0);
    std::unordered_map<int,std::pair<double,UINT64>> stagePairs[PhaseEnd];
    double sub[PhaseEnd]={},peak[PhaseEnd]={}; UINT64 calls[PhaseEnd]={};
    double kind[kGpKinds] = {};
    UINT64 kcnt[kGpKinds] = {};
    std::unordered_map<uint32_t, std::pair<double, UINT64>> byVp;  // w << 16 | h -> time, calls (draws)
    for (UINT64 i = lo & ~1ull; i < upto; i += 2) {
        UINT sl = (UINT)(i % kGpN);
        UINT64 t0 = g_gp.ptr[sl], t1 = g_gp.ptr[sl + 1];
        if (!t0 || !t1 || t1 < t0) continue;
        double us = (double)(t1 - t0) / g_gp.ticksPerUs;
        if (us > 2e6) continue;
        GpRec r = g_gp.rec[sl / 2];
        if(r.kind==kMaterialSample){
            if(r.label>=0 && unsigned(r.label)<route::capacity*4){
                auto& model=route::materials[r.label/4];
                unsigned path=r.label%4;
                if((path==route::Corner || path==route::Visibility) && model.update(path,us,true))
                    LOG_N(128,"Material cost slot=%d winner=%s raster=%.2fus compute=%.2fus",
                        r.label/4,model.winner.load()==route::Visibility?"compute":"raster",model.us[0],model.us[2]);
            }
            continue;
        }
        if(r.kind==kRouteSample) {
            if(r.label>=0 && unsigned(r.label)<route::capacity*4){
                auto& model=route::table[r.label/4];
                static UINT64 samples[3]={};
                const unsigned path=r.label%4;
                if(path>=3)continue;
                auto seen=++samples[path];
                if(!(seen&(seen-1)))Log("GPU route samples Corner=%llu Hybrid=%llu Visibility=%llu",samples[0],samples[1],samples[2]);
                if(model.update(path,us)){
                    LOG_N(128,"cost route slot=%d winner=%u Corner=%.2fus Hybrid=%.2fus Visibility=%.2fus",
                        r.label/4,model.winner.load(),model.us[0],model.us[1],model.us[2]);
                }
            }
            continue;
        }
        if(r.kind>=kGpKinds){
            if(r.kind<PhaseEnd){auto& pair=stagePairs[r.kind][r.label]; pair.first+=us;pair.second++;sub[r.kind]+=us;calls[r.kind]++;peak[r.kind]=std::max(peak[r.kind],us);}
            continue; // Children overlap the outer mesh timestamps.
        }

    size_t li = r.label >= 0 && (size_t)r.label < nl ? (size_t)r.label : nl;
        acc[li] += us;
        cnt[li]++;
        if (r.kind < kGpKinds) {
            kind[r.kind] += us;
            kcnt[r.kind]++;
        }
        if (r.kind != kGpDispatch && r.kind != kGpCopy) {
            auto& v = byVp[(uint32_t)r.w << 16 | r.h];
            v.first += us;
            v.second++;
        }
    }
    double total = 0;
    for (double v : kind) total += v;
    if (total <= 0) return;
    auto ms = [&](double us) { return us / 1000.0 / wall; };
    Log("gpuprof: ---- %.1f s, GPU time per second %.0f ms = draws %.0f (%.0f calls), dispatches %.0f (%.0f), "
        "indirect %.0f (%.0f), copies %.0f (%.0f), mesh emulation %.0f (%.0f)%s",
        wall, ms(total), ms(kind[kGpDraw]), kcnt[kGpDraw] / wall, ms(kind[kGpDispatch]), kcnt[kGpDispatch] / wall,
        ms(kind[kGpIndirect]), kcnt[kGpIndirect] / wall, ms(kind[kGpCopy]), kcnt[kGpCopy] / wall, ms(kind[kGpMesh]),
        kcnt[kGpMesh] / wall, lost ? " (part of this interval was lost to ring reuse)" : "");
    for(unsigned i=kGpKinds;i<PhaseEnd;i++)if(calls[i])
        Log("gpu-stage %s samples=%llu gpu_ms=%.4f mean_us=%.3f peak_us=%.3f interval_s=%.3f ring_lost=%d",
            phases[i-kGpKinds],calls[i],sub[i]/1000.,sub[i]/calls[i],peak[i],wall,int(lost));
    for(unsigned i=kGpKinds;i<PhaseEnd;i++){
        auto& m=stagePairs[i];if(m.empty())continue;
        auto hot=std::max_element(m.begin(),m.end(),[](auto& a,auto& b){return a.second.first<b.second.first;});
        std::string name="unlabelled";
        {std::shared_lock<std::shared_mutex> lk(g_lblMu);
         if(hot->first>=0 && size_t(hot->first)<g_labelStr.size())name=g_labelStr[hot->first];}
        Log("gpu-hot %s gpu_ms=%.4f samples=%llu label=%s",phases[i-kGpKinds],hot->second.first/1000.,hot->second.second,name.c_str());
    }
    std::vector<size_t> order(acc.size());
    for (size_t i = 0; i < order.size(); i++) order[i] = i;
    size_t top = (std::min)(order.size(), (size_t)40);
    std::partial_sort(order.begin(), order.begin() + top, order.end(), [&](size_t a, size_t b) { return acc[a] > acc[b]; });
    {
        std::shared_lock<std::shared_mutex> lk(g_lblMu);
        for (size_t k = 0; k < top && acc[order[k]] > 0; k++) {
            size_t i = order[k];
            char extra[96] = "";
            if (i < nl && i < kGpMaxLabels) {
                uint64_t v = g_gp.vpOf[i].load(std::memory_order_relaxed), d = g_gp.dimOf[i].load(std::memory_order_relaxed);
                if (d)
                    snprintf(extra, sizeof extra, "  [groups %llux%llux%llu]", (unsigned long long)(d & 0xffff),
                             (unsigned long long)((d >> 16) & 0xffff), (unsigned long long)((d >> 32) & 0xffff));
                else if (v)
                    snprintf(extra, sizeof extra, "  [viewport %llux%llu]", (unsigned long long)(v & 0xffff),
                             (unsigned long long)((v >> 16) & 0xffff));
            }
            Log("gpuprof: %2zu. %7.1f ms/s %5.1f%% %8.0f calls/s %9.1f us/call  %s%s", k + 1, ms(acc[i]),
                100.0 * acc[i] / total, cnt[i] / wall, acc[i] / cnt[i], i < nl ? g_labelStr[i].c_str() : "(unlabelled)",
                extra);
        }
    }
    {
        std::vector<std::pair<uint32_t, std::pair<double, UINT64>>> v(byVp.begin(), byVp.end());
        std::sort(v.begin(), v.end(), [](auto& a, auto& b) { return a.second.first > b.second.first; });
        for (size_t k = 0; k < v.size() && k < 12; k++)
            Log("gpuprof: draws at viewport %ux%u: %.1f ms/s in %.0f calls/s", v[k].first >> 16, v[k].first & 0xffff,
                ms(v[k].second.first), v[k].second.second / wall);
    }
    if (g_shadowSkipped.load())
        Log("gpuprof: %llu shadow-map draws dropped by skip-shadows.txt so far", (unsigned long long)g_shadowSkipped.load());
    std::vector<std::pair<UINT64, UINT64>> vps;
    {
        std::lock_guard<std::mutex> lk(g_gp.vpMu);
        vps.assign(g_gp.vp.begin(), g_gp.vp.end());
        g_gp.vp.clear();
    }
    std::sort(vps.begin(), vps.end(), [](auto& a, auto& b) { return a.second > b.second; });
    for (size_t k = 0; k < vps.size() && k < 10; k++)
        Log("gpuprof: viewport %llux%llu set %.0f times/s", (unsigned long long)(vps[k].first >> 32),
            (unsigned long long)(vps[k].first & 0xffffffff), vps[k].second / wall);
    if (g_gp.skipped.load()) Log("gpuprof: %llu calls dropped by skip.txt so far", (unsigned long long)g_gp.skipped.load());
}

static void GpThread() {
    ULONGLONG tPrev = GetTickCount64();
    UINT64 hPrev = g_gp.head.load();
    g_gp.done = hPrev;
    double wallPrev = 0;
    for (;;) {
        Sleep(1000);
        ULONGLONG now = GetTickCount64();
        UINT64 h = g_gp.head.load();
        GpReport(hPrev, h, wallPrev);
        wallPrev = (now - tPrev) / 1000.0;
        tPrev = now;
        hPrev = h;
    }
}

static void GpInit(List* list) {
    std::call_once(g_gp.once, [list] {
        if (quietProxy || (!g_gpWanted.load() && !CostRouting() && !MaterialCost())) return;
        if(!g_gpWanted.load()) kGpBlock=16;
        ID3D12Device* d = nullptr;
        if (FAILED(list->GetDevice(IID_PPV_ARGS(&d)))) return;
        UINT64 freq = 0;
        ID3D12CommandQueue* q = nullptr;
        D3D12_COMMAND_QUEUE_DESC cqd = {D3D12_COMMAND_LIST_TYPE_DIRECT};
        if (SUCCEEDED(d->CreateCommandQueue(&cqd, IID_PPV_ARGS(&q)))) {
            q->GetTimestampFrequency(&freq);
            q->Release();
        }
        D3D12_QUERY_HEAP_DESC qd = {D3D12_QUERY_HEAP_TYPE_TIMESTAMP, kGpN, 0};
        g_gp.rb = MakeHeapBuffer(d, D3D12_HEAP_TYPE_READBACK, kGpN * 8ull, D3D12_RESOURCE_STATE_COPY_DEST);
        void* p = nullptr;
        if (freq && g_gp.rb && SUCCEEDED(d->CreateQueryHeap(&qd, IID_PPV_ARGS(&g_gp.heap))) &&
            SUCCEEDED(g_gp.rb->Map(0, nullptr, &p))) {
            g_gp.ptr = (volatile UINT64*)p;
            for (UINT i = 0; i < kGpN; i++) g_gp.ptr[i] = 0;
            g_gp.rec = new GpRec[kGpN / 2]();
            g_gp.vpOf = new std::atomic<uint64_t>[kGpMaxLabels]();
            g_gp.dimOf = new std::atomic<uint64_t>[kGpMaxLabels]();
            g_gp.ticksPerUs = freq / 1e6;
            {
                std::unique_lock<std::shared_mutex> lk(g_lblMu);
                g_gp.lblCopyBuf = LabelIndex("copy buffer");
                g_gp.lblCopyTex = LabelIndex("copy texture");
                g_gp.lblCopyRes = LabelIndex("copy resource");
                g_gp.lblBatch = LabelIndex("mesh batch draws");
            }
            Log("GPU route cost sampling=%d material sampling=%d full profiling=%d",int(CostRouting()),int(MaterialCost()),int(g_gpWanted.load()));
            g_gp.on = true;
            std::thread(GpThread).detach();
            Log("gpuprof: enabled (timestamp frequency %llu Hz, %u timestamps)", (unsigned long long)freq, kGpN);
        } else {
            Log("gpuprof: timestamp queries unavailable");
        }
        d->Release();
    });
}

// Resolve every timestamp block this recording took. Only at Close: ResolveQueryData is not allowed inside a
// render pass, and a list can be closed only outside one.
static void GpFlush(List* self, ClState* s) {
    if (s->gpHave && s->gpUsed) s->gpPend.push_back({s->gpStart, s->gpUsed});
    for (auto& r : s->gpPend)
        ((ResolveFn)ClVt(self, kClResolveQueryData))(self, g_gp.heap, D3D12_QUERY_TYPE_TIMESTAMP, r.first, r.second,
                                                     g_gp.rb, r.first * 8ull);
    s->gpClear();
}

static UINT GpBegin(List* self, ClState* s, int label, uint8_t kind, bool force = false) {
    if (!g_gp.on.load(std::memory_order_relaxed) || (t_inEmu && !force) ||
        (kind!=kRouteSample && kind!=kMaterialSample && !g_gpWanted.load(std::memory_order_relaxed))) return ~0u;
    D3D12_COMMAND_LIST_TYPE t = self->GetType();
    if (t != D3D12_COMMAND_LIST_TYPE_DIRECT && t != D3D12_COMMAND_LIST_TYPE_COMPUTE) return ~0u;
    if (!s->gpHave || s->gpUsed + 2 > kGpBlock) {
        if (s->gpHave && s->gpUsed) s->gpPend.push_back({s->gpStart, s->gpUsed});
        s->gpStart = (UINT)(g_gp.head.fetch_add(kGpBlock) % kGpN);
        for (UINT i = 0; i < kGpBlock; i++) g_gp.ptr[s->gpStart + i] = 0;
        s->gpHave = true;
        s->gpUsed = 0;
    }
    UINT slot = s->gpStart + s->gpUsed;
    s->gpUsed += 2;
    g_gp.rec[slot / 2] = {label, kind, (uint16_t)(kind == kGpDispatch ? 0 : s->vpW), (uint16_t)(kind == kGpDispatch ? 0 : s->vpH)};
    ((EndQueryFn)ClVt(self, kClEndQuery))(self, g_gp.heap, D3D12_QUERY_TYPE_TIMESTAMP, slot);
    return slot;
}

static void GpEnd(List* self, UINT slot) {
    if (slot != ~0u) ((EndQueryFn)ClVt(self, kClEndQuery))(self, g_gp.heap, D3D12_QUERY_TYPE_TIMESTAMP, slot + 1);
}

struct PhaseTimer{
    List* l;ClState* s;UINT slot;
    PhaseTimer(List* list,ClState* state,Phase p):l(list),s(state),slot(GpBegin(l,s,s->label,p,true)){}
    void next(Phase p){GpEnd(l,slot);slot=GpBegin(l,s,s->label,p,true);}
    ~PhaseTimer(){GpEnd(l,slot);}
};

    static inline void GpNoteDraw(ClState* s) {
    if (g_gpWanted.load(std::memory_order_relaxed) && g_gp.on.load(std::memory_order_relaxed) && s->label >= 0 && (UINT)s->label < kGpMaxLabels && s->vpW)
        g_gp.vpOf[s->label].store(s->vpW | (uint64_t)s->vpH << 16, std::memory_order_relaxed);
}

static inline void GpNoteDispatch(ClState* s, UINT x, UINT y, UINT z) {
    if (g_gpWanted.load(std::memory_order_relaxed) && g_gp.on.load(std::memory_order_relaxed) && s->label >= 0 && (UINT)s->label < kGpMaxLabels)
        g_gp.dimOf[s->label].store((x & 0xffff) | (uint64_t)(y & 0xffff) << 16 | (uint64_t)(z & 0xffff) << 32,
                                   std::memory_order_relaxed);
}

// A depth-only draw into a square viewport: a shadow map (the game's views are 16:9).
static inline bool ShadowSkip(ClState* s) {
    if (!s->depthOnly || !g_skipShadows.load(std::memory_order_relaxed) || !s->vpW || s->vpW != s->vpH || s->vpW < 64)
        return false;
    g_shadowSkipped.fetch_add(1, std::memory_order_relaxed);
    return true;
}

static HRESULT STDMETHODCALLTYPE Hk_ClClose(List* self) {
    FlushIfPending(self, 9);
    if (g_gp.on.load(std::memory_order_relaxed)) GpFlush(self, Cl(self));
    return ORIG(t_clClose, self, decltype(&Hk_ClClose))(self);
}

static void STDMETHODCALLTYPE Hk_ClDrawInstanced(List* self, UINT a, UINT b, UINT c, UINT d) {
    auto orig = ORIG(t_clDrawInstanced, self, decltype(&Hk_ClDrawInstanced));
    if (t_inEmu) return orig(self, a, b, c, d);
    FlushIfPending(self, 12);
    ClState* s = Cl(self);
    if (s->skip) { g_gp.skipped++; return; }
    if (ShadowSkip(s)) return;
    GpNoteDraw(s);
    UINT g = GpBegin(self, s, s->label, kGpDraw);
    orig(self, a, b, c, d);
    GpEnd(self, g);
}

static void STDMETHODCALLTYPE Hk_ClDrawIndexedInstanced(List* self, UINT a, UINT b, UINT c, INT d, UINT e) {
    auto orig = ORIG(t_clDrawIndexedInstanced, self, decltype(&Hk_ClDrawIndexedInstanced));
    if (t_inEmu) return orig(self, a, b, c, d, e);
    FlushIfPending(self, 13);
    ClState* s = Cl(self);
    if (s->skip) { g_gp.skipped++; return; }
    if (ShadowSkip(s)) return;
    GpNoteDraw(s);
    UINT g = GpBegin(self, s, s->label, kGpDraw);
    orig(self, a, b, c, d, e);
    GpEnd(self, g);
}

static void STDMETHODCALLTYPE Hk_ClDispatch(List* self, UINT x, UINT y, UINT z) {
    auto orig = ORIG(t_clDispatch, self, decltype(&Hk_ClDispatch));
    if (t_inEmu) return orig(self, x, y, z);
    FlushIfPending(self, 14);
    ClState* s = Cl(self);
    if (s->skip) { g_gp.skipped++; return; }
    GpNoteDispatch(s, x, y, z);
    UINT g = GpBegin(self, s, s->label, kGpDispatch);
    orig(self, x, y, z);
    GpEnd(self, g);
}

static void STDMETHODCALLTYPE Hk_ClCopyBufferRegion(List* self, ID3D12Resource* dst, UINT64 dOff, ID3D12Resource* src,
                                                    UINT64 sOff, UINT64 n) {
    auto orig = ORIG(t_clCopyBufferRegion, self, decltype(&Hk_ClCopyBufferRegion));
    if (t_inEmu) return orig(self, dst, dOff, src, sOff, n);
    FlushIfPending(self, 15);
    UINT g = GpBegin(self, Cl(self), g_gp.lblCopyBuf, kGpCopy);
    orig(self, dst, dOff, src, sOff, n);
    GpEnd(self, g);
}

static void STDMETHODCALLTYPE Hk_ClCopyTextureRegion(List* self, const D3D12_TEXTURE_COPY_LOCATION* dst, UINT x, UINT y,
                                                     UINT z, const D3D12_TEXTURE_COPY_LOCATION* src, const D3D12_BOX* box) {
    auto orig = ORIG(t_clCopyTextureRegion, self, decltype(&Hk_ClCopyTextureRegion));
    if (t_inEmu) return orig(self, dst, x, y, z, src, box);
    FlushIfPending(self, 16);
    UINT g = GpBegin(self, Cl(self), g_gp.lblCopyTex, kGpCopy);
    orig(self, dst, x, y, z, src, box);
    GpEnd(self, g);
}

static void STDMETHODCALLTYPE Hk_ClCopyResource(List* self, ID3D12Resource* dst, ID3D12Resource* src) {
    auto orig = ORIG(t_clCopyResource, self, decltype(&Hk_ClCopyResource));
    if (t_inEmu) return orig(self, dst, src);
    FlushIfPending(self, 17);
    UINT g = GpBegin(self, Cl(self), g_gp.lblCopyRes, kGpCopy);
    orig(self, dst, src);
    GpEnd(self, g);
}

static SlotTab t_clRSSetScissorRects, t_clOMSetBlendFactor, t_clOMSetStencilRef, t_clResourceBarrier;

static void STDMETHODCALLTYPE Hk_ClRSSetScissorRects(List* self, UINT n, const D3D12_RECT* r) {
    if (!t_inEmu) {
        ClState* s = Cl(self);
        if(s->nscene && (n!=1 || !r || memcmp(s->ras.sc,r,sizeof(*r))))FlushScene(self,s);
        if (!s->ras.nsc) FlushIfPending(self, kClRSSetScissorRects);
        s->ras.nsc = r ? (std::min)(n, (UINT)D3D12_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE) : 0;
        if (s->ras.nsc) memcpy(s->ras.sc, r, s->ras.nsc * sizeof *r);
        s->rasCur = -1;
    }
    ORIG(t_clRSSetScissorRects, self, decltype(&Hk_ClRSSetScissorRects))(self, n, r);
}

static void STDMETHODCALLTYPE Hk_ClOMSetBlendFactor(List* self, const FLOAT f[4]) {
    if (!t_inEmu) {
        ClState* s = Cl(self);
        if(s->nscene && (!f || memcmp(s->ras.blend,f,sizeof(s->ras.blend))))FlushScene(self,s);
        if (!s->ras.blendSet) FlushIfPending(self, kClOMSetBlendFactor);
        static const float kOnes[4] = {1, 1, 1, 1};
        memcpy(s->ras.blend, f ? f : kOnes, sizeof s->ras.blend);  // NULL means {1,1,1,1}
        s->ras.blendSet = true;
        s->rasCur = -1;
    }
    ORIG(t_clOMSetBlendFactor, self, decltype(&Hk_ClOMSetBlendFactor))(self, f);
}

static void STDMETHODCALLTYPE Hk_ClOMSetStencilRef(List* self, UINT ref) {
    if (!t_inEmu) {
        ClState* s = Cl(self);
        if(s->nscene && (s->ras.stencil!=ref))FlushScene(self,s);
        if (!s->ras.stencilSet) FlushIfPending(self, kClOMSetStencilRef);
        s->ras.stencil = ref;
        s->ras.stencilSet = true;
        s->rasCur = -1;
    }
    ORIG(t_clOMSetStencilRef, self, decltype(&Hk_ClOMSetStencilRef))(self, ref);
}

// Sets want where it differs from have (the list's state now). Unknown parts (never set) are left alone; a
// first setting flushed the batch, so an unknown part never follows a known one.
static void ApplyRaster(List* self, const ClState::Raster& want, const ClState::Raster& have) {
    if (want.nvp && (want.nvp != have.nvp || memcmp(want.vp, have.vp, want.nvp * sizeof want.vp[0])))
        ORIG(t_clRSSetViewports, self, void(STDMETHODCALLTYPE*)(List*, UINT, const D3D12_VIEWPORT*))(self, want.nvp, want.vp);
    if (want.nsc && (want.nsc != have.nsc || memcmp(want.sc, have.sc, want.nsc * sizeof want.sc[0])))
        ORIG(t_clRSSetScissorRects, self, decltype(&Hk_ClRSSetScissorRects))(self, want.nsc, want.sc);
    if (want.stencilSet && (!have.stencilSet || want.stencil != have.stencil))
        ORIG(t_clOMSetStencilRef, self, decltype(&Hk_ClOMSetStencilRef))(self, want.stencil);
    if (want.blendSet && (!have.blendSet || memcmp(want.blend, have.blend, sizeof want.blend)))
        ORIG(t_clOMSetBlendFactor, self, decltype(&Hk_ClOMSetBlendFactor))(self, want.blend);
}

// A transition out of a state no draw can use the resource in (copy, resolve, indirect-argument/predication)
// cannot concern the pending draws: they were recorded while the resource was in that state. Such barriers
// go through without flushing. COMMON does flush: a draw may have promoted the resource from it implicitly.
static bool BarrierLeavesBatch(const D3D12_RESOURCE_BARRIER& b) {
    if (b.Type != D3D12_RESOURCE_BARRIER_TYPE_TRANSITION) return false;
    constexpr UINT kDrawStates = (UINT)D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER | (UINT)D3D12_RESOURCE_STATE_INDEX_BUFFER |
        (UINT)D3D12_RESOURCE_STATE_RENDER_TARGET | (UINT)D3D12_RESOURCE_STATE_UNORDERED_ACCESS |
        (UINT)D3D12_RESOURCE_STATE_DEPTH_WRITE | (UINT)D3D12_RESOURCE_STATE_DEPTH_READ |
        (UINT)D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | (UINT)D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE |
        (UINT)D3D12_RESOURCE_STATE_STREAM_OUT | (UINT)D3D12_RESOURCE_STATE_SHADING_RATE_SOURCE;
    UINT before = (UINT)b.Transition.StateBefore;
    return before != D3D12_RESOURCE_STATE_COMMON && !(before & kDrawStates);
}

static std::atomic<uint64_t> g_barrierPassed{0};
static std::mutex g_barMu;
static std::unordered_map<uint64_t, uint64_t> g_barFlush;  // (type or before<<32|after) -> batches it flushed

static void STDMETHODCALLTYPE Hk_ClResourceBarrier(List* self, UINT n, const D3D12_RESOURCE_BARRIER* b) {
    if (!t_inEmu && b) {
        ClState* s = Cl(self);
        if(s->nscene)FlushScene(self,s);
        if (s->npend) {
            UINT i = 0;
            while (i < n && BarrierLeavesBatch(b[i])) i++;
            if (i == n) {
                g_barrierPassed.fetch_add(1, std::memory_order_relaxed);
            } else {
                uint64_t key = b[i].Type == D3D12_RESOURCE_BARRIER_TYPE_TRANSITION
                    ? ((uint64_t)b[i].Transition.StateBefore << 32) | (uint32_t)b[i].Transition.StateAfter
                    : (0xffffffffull << 32) | (uint32_t)b[i].Type;
                {
                    std::lock_guard<std::mutex> lk(g_barMu);
                    g_barFlush[key]++;
                }
                g_flushBy[kClResourceBarrier].fetch_add(1, std::memory_order_relaxed);
                FlushBatch(self, s);
            }
        }
    }
    ORIG(t_clResourceBarrier, self, decltype(&Hk_ClResourceBarrier))(self, n, b);
}

static void STDMETHODCALLTYPE Hk_ClRSSetViewports(List* self, UINT n, const D3D12_VIEWPORT* v) {
    if (!t_inEmu && g_batch.load(std::memory_order_relaxed)) {
        ClState* s = Cl(self);
        if(s->nscene && (n!=1 || !v || memcmp(s->ras.vp,v,sizeof(*v))))FlushScene(self,s);
        if (!s->ras.nvp) FlushIfPending(self, kClRSSetViewports);
        s->ras.nvp = v ? (std::min)(n, (UINT)D3D12_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE) : 0;
        if (s->ras.nvp) memcpy(s->ras.vp, v, s->ras.nvp * sizeof *v);
        s->rasCur = -1;
    }
    if (n && v && !t_inEmu) {
        ClState* s = Cl(self);
        s->vpW = (UINT)v[0].Width;
        s->vpH = (UINT)v[0].Height;
        if (g_gpWanted.load(std::memory_order_relaxed) && g_gp.on.load(std::memory_order_relaxed) && g_gp.vpMu.try_lock()) {
            g_gp.vp[((UINT64)s->vpW << 32) | s->vpH]++;
            g_gp.vpMu.unlock();
        }
    }
    ORIG(t_clRSSetViewports, self, decltype(&Hk_ClRSSetViewports))(self, n, v);
}

// --- Mesh batching (meshemu\batch.txt) ------------------------------------------------------------
// Emulating a mesh draw is compute pass -> barrier -> draw, and on Pascal every barrier drains the GPU: ~4000
// drains a frame, each around tiny work. Batched, a list's emulated draws run their compute passes as they
// come, each into its own slice of scratch (no barrier between them), and their draws wait in the list's
// pending batch. Before any command that could observe them (a draw, dispatch, copy, barrier, state change
// other than root arguments / pipeline / IA, Close...) the batch is flushed: one barrier, then every pending
// draw with the root arguments it had, then the game's state again.
// A draw's scratch slice at offset X: indices [X, X + n*idxBytes), vertices [X + idxRegion, ... + n*vtxBytes),
// and the converted CS's DrawIndexed arguments at X + kDrawArgs; slices of one batch must not overlap.

static std::atomic<uint64_t> g_batches{0}, g_batchedDraws{0};

constexpr UINT64 kTrashOff = kScratchCap + 256;  // TRASH in conv/src/ir.rs

static UINT64 BatchAlloc(ClState* s, EmuPso* e, UINT ng) {
    using Span = ClState::Span;
    UINT64 ib = (UINT64)ng * e->idxBytes, vb = (UINT64)ng * e->vtxBytes;
    UINT64 X = (s->bCursor + 255) & ~255ull;
    if (X > g_batchArena) return ~0ull;
    // Idle threads store 12 bytes at TRASH; a group past maxGroups (never, chunks fit) would put its whole
    // output there.
    UINT64 tb = (std::max)((UINT64)(std::max)(e->idxBytes, e->vtxBytes), (UINT64)16);
    Span I = {X, X + ib, true}, V = {X + e->idxRegion, X + e->idxRegion + vb, true},
         A = {X + kDrawArgs, X + kDrawArgs + 32, false}, T = {X + kTrashOff, X + kTrashOff + tb, false};
    if (V.hi > kScratchCap + g_batchArena || T.hi > kScratchCap + g_batchArena + kScratchTrash) return ~0ull;
    auto hit = [](const Span& a, const Span& b) { return a.lo < b.hi && b.lo < a.hi; };
    for (const Span& sp : s->spans) {
        if (hit(I, sp) || hit(V, sp)) return ~0ull;               // live data meets nothing
        if (sp.live && (hit(A, sp) || hit(T, sp))) return ~0ull;  // junk never lands on live data
    }
    s->spans.push_back(I);
    s->spans.push_back(V);
    s->spans.push_back(A);
    s->spans.push_back(T);
    s->bCursor = X + (std::max)((std::max)(ib, vb), (UINT64)256);
    return X;
}

static bool RootArgEq(const RootArg& a, const RootArg& b) {
    return a.kind == b.kind && a.value == b.value && a.consts == b.consts;
}

// Graphics root arguments; only those that differ from prev when it is given.
static void ApplyGfxArgs(List* self, const std::vector<RootArg>& args, const std::vector<RootArg>* prev) {
    for (UINT i = 0; i < args.size(); i++) {
        const RootArg& a = args[i];
        if (prev && i < prev->size() && RootArgEq(a, (*prev)[i])) continue;
        switch (a.kind) {
        case RootArg::Table:
            ((decltype(&Hk_GSetTable))OrigFor(t_clSetRoot[1], self))(self, i, D3D12_GPU_DESCRIPTOR_HANDLE{a.value});
            break;
        case RootArg::Consts:
            if (!a.consts.empty())
                ((decltype(&Hk_GSetCN))OrigFor(t_clSetRoot[5], self))(self, i, (UINT)a.consts.size(), a.consts.data(), 0);
            break;
        case RootArg::Cbv: ((decltype(&Hk_GSetCbv))OrigFor(t_clSetRoot[7], self))(self, i, a.value); break;
        case RootArg::Srv: ((decltype(&Hk_GSetSrv))OrigFor(t_clSetRoot[9], self))(self, i, a.value); break;
        case RootArg::Uav: ((decltype(&Hk_GSetUav))OrigFor(t_clSetRoot[11], self))(self, i, a.value); break;
        default: break;
        }
    }
}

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
    s->shadowBound=!count && ds && ds->ptr;
    auto& v=visibilitySurface;
    if(v.heap.load() && v.shadow && count==0 && ds && ds->ptr && !s->insideRenderPass){
        D3D12_DESCRIPTOR_HEAP_DESC hd{};
        hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_DSV;hd.NumDescriptors=1;
        if(!s->visDS)v.device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&s->visDS));
        if(s->visDS){
            v.device->CopyDescriptorsSimple(1,s->visDS->GetCPUDescriptorHandleForHeapStart(),*ds,hd.Type);
            s->visTargetCount=0;s->visTargetsValid=true;
        }
    }
    if(v.heap.load() && (count==3||count==6) && ds && ds->ptr && rt && !s->insideRenderPass){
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
#include "resolve.h"
template<class Draw> static void VisibilityDraw(List* l,ClState* s,EmuPso* e,
    const ClState::Raster& raster,UINT workload,Draw draw,bool corner=false){
    const auto kind=e->routeClass;

    auto single=[&](){
        PhaseTimer t(l,s,kind==4?ShadowTime:SingleTime);
        if(kind){
            unsigned n=e->directRoutes.fetch_add(1,std::memory_order_relaxed)+1;
            if(n && !(n&(n-1)))Log("Adaptive single class=%u ps=%s calls=%u capacity=%u corner=%u",kind,e->ps.c_str(),n,workload,unsigned(corner));
        }
        draw();
    };
    if(kind==4 || (AdaptiveVisibility() && corner && workload==~0u && !e->worldPair)){single();return;}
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
       workload<threshold||raster.nvp!=1||raster.nsc!=1){single();return;}
    // An indirect count says nothing about geometry size. Keep it on Corner
    // unless explicitly profiling the old route. Never reuse IDs across records.
    bool compact=false;
    if(corner && e->worldPair && workload==~0u){
        static const UINT minSamples=[](){char val[16]={};
            auto n=GetEnvironmentVariableA("LARP_VISIBILITY_WORLD_INDIRECT_SAMPLES",val,sizeof(val));
            return n && n<sizeof(val)?(UINT)strtoul(val,nullptr,10):~0u;}();
        if(e->worldSamples<minSamples){draw();return;}
    }
    auto& vp=raster.vp[0];auto rect=raster.sc[0];
    if(vp.TopLeftX!=0||vp.TopLeftY!=0||vp.Width>visWidth||vp.Height>visHeight||
       rect.left<0||rect.top<0||rect.right>LONG(visWidth)||rect.bottom>LONG(visHeight)||
       rect.right<=rect.left||rect.bottom<=rect.top){draw();return;}
    // Restrict the clear to the rasterized rectangle. Pixel centres outside
    // this viewport cannot write an ID or issue a material store.
    if(!(vp.Width>0 && vp.Height>0)) {draw();return;}
    LONG width=LONG(vp.Width),height=LONG(vp.Height);
    rect.right=std::min(rect.right,width+LONG(vp.Width>width));
    rect.bottom=std::min(rect.bottom,height+LONG(vp.Height>height));
    if(rect.left>=rect.right || rect.top>=rect.bottom){draw();return;}
    if(kind && (s->visTargetCount!=3 || !UseMaterialIDs(kind,workload,UINT64(rect.right-rect.left)*(rect.bottom-rect.top)))){single();return;}
    if(corner && e->worldPair && workload!=~0u){
        const UINT64 area=UINT64(rect.right-rect.left)*(rect.bottom-rect.top);
        const UINT groups=workload/384;
        // Conservative estimate, not a readback. Avoid full-screen scratch
        // traffic for tiny draws, alpha edge cases and lightweight materials.
        if(e->worldSamples<16 || UINT64(workload)*std::min(e->worldSamples,64u)<area*4 ||
            s->visTargetCount!=6 || vp.MinDepth==vp.MaxDepth){draw();return;}
        compact=vp.MinDepth>=0 && vp.MaxDepth<=1 && vp.MinDepth<vp.MaxDepth && bins.ready && e->binnedID && e->compactMaterial && workload%384==0 &&
            groups<=WorldBins::capacity && groups>=512 && UINT64(workload)*2>=area;
    }
    auto& v=visibilitySurface;
    auto rt=s->visRT->GetCPUDescriptorHandleForHeapStart();
    auto ds=s->visDS->GetCPUDescriptorHandleForHeapStart();
    auto bind=ORIG(visTargets,l,BindRT);
    if(corner && !compact && e->sceneMat){
        if(e->cullSrv>=0)((decltype(&Hk_GSetSrv))OrigFor(t_clSetRoot[9],l))(l,e->cullSrv,meshlet.data->GetGPUVirtualAddress());
        UINT zero[3]={};((decltype(&Hk_GSetCN))OrigFor(t_clSetRoot[5],l))(l,e->sceneOff,3,zero,0);
    }
    PhaseTimer idTimer(l,s,IdTime);
    auto b=Transition(v.ids,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
    Barriers(l,1,&b);
    const float black[4]={};
    using Clear=void(STDMETHODCALLTYPE*)(List*,D3D12_CPU_DESCRIPTOR_HANDLE,const FLOAT*,UINT,const D3D12_RECT*);
    ((Clear)OrigFor(t_gen[48],l))(l,v.handle,black,1,&rect);
    bind(l,1,&v.handle,TRUE,&ds);
    SetPso(l,compact?e->binnedID:(corner?e->cornerId:e->idPass));draw();
    bind(l,s->visTargetCount,&rt,TRUE,&ds);
    if(compact){GpEnd(l,idTimer.slot);idTimer.slot=~0u;ResolveBin(l,s,e,rect,workload/384);}
    else {
        idTimer.next(MaterialTime);
    std::swap(b.Transition.StateBefore,b.Transition.StateAfter);
        Barriers(l,1,&b);
        SetPso(l,material);draw();
    }
    SetPso(l,corner?e->corner:e->gfx);
    auto n=1+e->visibilityCount.fetch_add(1,std::memory_order_relaxed);
    if(corner && e->worldPair && !(n&(n-1)))Log("World visibility executed %llu ms=%s ps=%s",(unsigned long long)n,e->ms.c_str(),e->ps.c_str());
    if(!(n&(n-1)))Log("Visibility material executed %llu, ps=%s",(unsigned long long)n,e->ps.c_str());
}

#include "scene2/scene.h"
// Draws outside a scene packet (including vegetation shadows) can still
// choose the indexed compute+VS path. The probe never records commands.
template<class Pre,class Draw>
static void RouteStandalone(List* l,ClState* s,EmuPso* e,UINT workload,UINT bucket,Pre pre,Draw draw){
    if(!CostRouting() || !g_gp.on.load(std::memory_order_acquire) || !e->preRs || s->visibilityBlocked){
        if(!pre(false))VisibilityDraw(l,s,e,s->ras,workload,draw,true);
        return;
    }
    const bool indexed=pre(true);
    const bool ids=e->cornerId && e->cornerMaterial && e->routeClass!=4 && workload!=~0u &&
        workload>=65536 && s->visBound && s->visTargetsValid && !s->visibilityBlocked &&
        s->visTargetCount!=0 && s->ras.nvp==1 && s->ras.nsc==1;
    if(!indexed && !ids){VisibilityDraw(l,s,e,s->ras,workload,draw,true);return;}
    uint64_t key=route::mix(uintptr_t(e),bucket);
    key=route::mix(key,(uint64_t(s->vpW)<<32)|s->vpH);
    unsigned mask=1u|(indexed?2u:0u)|(ids?4u:0u);
    auto pick=route::choose(key,mask,indexed?route::Hybrid:route::Visibility);
    const UINT stamp=pick.sample<0?~0u:GpBegin(l,s,pick.sample,kRouteSample,true);
    if(pick.path==route::Visibility)VisibilityDraw(l,s,e,s->ras,workload,draw,true);
    else if(pick.path==route::Corner || !pre(false))draw();
    GpEnd(l,stamp);
}
static void FlushBatch(List* self, ClState* s) {
    if (!s->npend) return;
    bool prev = t_inEmu;
    t_inEmu = true;
    using DrawIdxFn = void(STDMETHODCALLTYPE*)(List*, UINT, UINT, UINT, INT, UINT);
    if (s->scratchState != kScratchRead) {
        D3D12_RESOURCE_BARRIER b = Transition(g_emu.scratch, s->scratchState, kScratchRead);
        s->scratchState = kScratchRead;
        Barriers(self, 1, &b);
    }
    UINT gp = GpBegin(self, s, g_gp.lblBatch, kGpMesh, true);
    ID3D12RootSignature* curRs = nullptr;
    ID3D12PipelineState* curPso = nullptr;
    const std::vector<RootArg>* cur = nullptr;
    const ClState::Raster* applied = &s->ras;  // the game's latest calls went through
    CL_ORIG(t_clIASetPrimitiveTopology, Hk_ClIASetPrimitiveTopology)(self, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    for (UINT k = 0; k < s->npend; k++) {
        ClState::PendingDraw& d = s->pend[k];
        EmuPso* e = d.e;
        if (d.ras >= 0 && d.ras < (int)s->rasHist.size()) {
            ApplyRaster(self, s->rasHist[d.ras], *applied);
            applied = &s->rasHist[d.ras];
        }
        if (e->gfx != curPso) {
            SetPso(self, e->gfx);
            curPso = e->gfx;
        }
        if (d.rs != curRs) {
            CL_ORIG(t_clSetGraphicsRootSignature, Hk_ClSetGraphicsRootSignature)(self, d.rs);
            curRs = d.rs;
            cur = nullptr;
        }
        ApplyGfxArgs(self, d.args, cur);
        cur = &d.args;
        UINT ng = d.n[0] * d.n[1] * d.n[2];
        D3D12_INDEX_BUFFER_VIEW ibv = {g_emu.scratchVA + d.base, ng * e->idxBytes, DXGI_FORMAT_R32_UINT};
        CL_ORIG(t_clIASetIndexBuffer, Hk_ClIASetIndexBuffer)(self, &ibv);
        ((decltype(&Hk_GSetSrv))OrigFor(t_clSetRoot[9], self))(self, e->emuSrv, g_emu.scratchVA + d.base);
        ((decltype(&Hk_GSetSrv))OrigFor(t_clSetRoot[9], self))(self, e->emuArgs, d.dimsVA);
        ((decltype(&Hk_GSetCN))OrigFor(t_clSetRoot[5], self))(self, e->emuOff, kEmuOffDwords, d.o, 0);
        VisibilityDraw(self,s,e,*applied,ng * e->maxPrims * 3,[&](){((DrawIdxFn)ClVt(self, kClDrawIndexedInstanced))(self, ng * e->maxPrims * 3, 1, 0, 0, 0);});
    }
    GpEnd(self, gp);
    // The game's own state again.
    ApplyRaster(self, s->ras, *applied);
    s->rasHist.clear();
    s->rasCur = -1;
    SetPso(self, s->pso);
    s->cornerBound = nullptr;
    if (s->gfx.rs) {
        CL_ORIG(t_clSetGraphicsRootSignature, Hk_ClSetGraphicsRootSignature)(self, s->gfx.rs);
        ApplyGfxArgs(self, s->gfx.args, nullptr);
    }
    CL_ORIG(t_clIASetIndexBuffer, Hk_ClIASetIndexBuffer)(self, s->hasIb ? &s->ib : nullptr);
    if (s->topo != D3D_PRIMITIVE_TOPOLOGY_UNDEFINED) {
        CL_ORIG(t_clIASetPrimitiveTopology, Hk_ClIASetPrimitiveTopology)(self, s->topo);
        s->cornerTopo = false;
    } else {
        s->cornerTopo = true;  // FlushBatch left a triangle list
    }
    uint64_t nb = g_batches.fetch_add(1) + 1;
    uint64_t nd = g_batchedDraws.fetch_add(s->npend) + s->npend;
    s->npend = 0;
    s->spans.clear();
    s->bCursor = 0;
    t_inEmu = prev;
    if ((nb & 0x3fff) == 0) {
        std::pair<uint64_t, int> top[kFlushReasons];
        for (int i = 0; i < kFlushReasons; i++) top[i] = {g_flushBy[i].load(), i};
        std::sort(top, top + kFlushReasons, [](auto& a, auto& b) { return a.first > b.first; });
        Log("mesh batching: %llu batches, %.1f draws each; flushed most by slot %d (%llu), %d (%llu), %d (%llu), %d (%llu)",
            (unsigned long long)nb, (double)nd / nb, top[0].second, (unsigned long long)top[0].first, top[1].second,
            (unsigned long long)top[1].first, top[2].second, (unsigned long long)top[2].first, top[3].second,
            (unsigned long long)top[3].first);
        std::vector<std::pair<uint64_t, uint64_t>> bars;
        {
            std::lock_guard<std::mutex> lk(g_barMu);
            bars.assign(g_barFlush.begin(), g_barFlush.end());
        }
        std::sort(bars.begin(), bars.end(), [](auto& a, auto& b) { return a.second > b.second; });
        std::string txt;
        for (size_t i = 0; i < bars.size() && i < 6; i++) {
            char buf[80];
            if ((bars[i].first >> 32) == 0xffffffffull)
                snprintf(buf, sizeof buf, "%s type %u: %llu", i ? "," : "", (unsigned)bars[i].first,
                         (unsigned long long)bars[i].second);
            else
                snprintf(buf, sizeof buf, "%s 0x%x->0x%x: %llu", i ? "," : "", (unsigned)(bars[i].first >> 32),
                         (unsigned)bars[i].first, (unsigned long long)bars[i].second);
            txt += buf;
        }
        Log("mesh batching: barriers let through %llu; flushing ones by state:%s",
            (unsigned long long)g_barrierPassed.load(), txt.c_str());
    }
}

// genhooks.S: every other command-list method flushes the batch first.
extern "C" void* GenHookTable[96];
extern "C" void* FlushAndOrig(List* self, int slot) {
    if (!t_inEmu) {
        ClState* s = Cl(self);
        if(s->nscene)FlushScene(self,s);
        if (s->npend) {
            if (slot >= 0 && slot < kFlushReasons) g_flushBy[slot].fetch_add(1, std::memory_order_relaxed);
            FlushBatch(self, s);
        }
        // CommandList4 Begin/EndRenderPass. The previous OM targets are stale
        // after a render pass, so wait for an explicit new OMSetRenderTargets.
        if(slot==68 || slot==69){
            s->insideRenderPass=slot==68;
            s->visTargetsValid=s->shadowBound=false;s->visTargetCount=0;
            s->updateVisibilityBlock();
        }
    }
    return OrigFor(t_gen[slot], self);
}

// The title's pipeline-statistics queries are emulated in list.rs. In the
// diagnostic build only the host visibility sampler emits this native type.
// Keep the two boundaries but do not change the route being sampled.
static bool BlocksVisibility(D3D12_QUERY_TYPE type){
    static const bool sampling=[](){
        char value[8]={};
        return GetEnvironmentVariableA("LARP_VISIBILITY_DIAG",value,8)==1 && value[0]=='1';
    }();
    return type!=D3D12_QUERY_TYPE_TIMESTAMP &&
           !(sampling && type==D3D12_QUERY_TYPE_PIPELINE_STATISTICS);
}
static void STDMETHODCALLTYPE Hk_ClBeginQuery(List* self, ID3D12QueryHeap* h, D3D12_QUERY_TYPE type, UINT idx) {
    if (!t_inEmu) {
        FlushIfPending(self, 52);
        if(BlocksVisibility(type)){
            auto s=Cl(self);++s->blockingQueries;s->updateVisibilityBlock();
        }
    }
    ORIG(t_clBeginQuery, self, decltype(&Hk_ClBeginQuery))(self,h,type,idx);
}

static void STDMETHODCALLTYPE Hk_ClEndQuery(List* self, ID3D12QueryHeap* h, D3D12_QUERY_TYPE type, UINT idx) {
    if (!t_inEmu && type==D3D12_QUERY_TYPE_TIMESTAMP){
        auto s=Cl(self);if(s->nscene)FlushScene(self,s);
    }
    if (type != D3D12_QUERY_TYPE_TIMESTAMP) FlushIfPending(self, kClEndQuery);  // occlusion etc. must see the draws
    ORIG(t_clEndQuery, self, decltype(&Hk_ClEndQuery))(self, h, type, idx);
    if(!t_inEmu && BlocksVisibility(type)){
        auto s=Cl(self);
        if(s->blockingQueries)--s->blockingQueries;
        s->updateVisibilityBlock();
    }
}

// One direct DispatchMesh, batched: its compute passes now, its draws when the batch is flushed.
static void BatchedDispatchMesh(List* self, ClState* s, EmuPso* e, UINT x, UINT y, UINT z, UINT cx, UINT cy, UINT cz) {
    using DispatchFn = void(STDMETHODCALLTYPE*)(List*, UINT, UINT, UINT);
    t_inEmu = true;
    for (UINT oz = 0; oz < z; oz += cz)
        for (UINT oy = 0; oy < y; oy += cy)
            for (UINT ox = 0; ox < x; ox += cx) {
                UINT n[3] = {(std::min)(cx, x - ox), (std::min)(cy, y - oy), (std::min)(cz, z - oz)};
                UINT o[3] = {ox, oy, oz};
                UINT ng = n[0] * n[1] * n[2];
                if (s->npend >= g_batchMax) {
                    g_flushBy[kFlushFull].fetch_add(1, std::memory_order_relaxed);
                    FlushBatch(self, s);
                }
                UINT64 X = BatchAlloc(s, e, ng);
                if (X == ~0ull) {
                    g_flushBy[kFlushRoom].fetch_add(1, std::memory_order_relaxed);
                    FlushBatch(self, s);
                    X = BatchAlloc(s, e, ng);  // an empty batch always has room (slice at 0, ng <= maxGroups)
                    if (X == ~0ull) continue;
                }
                UINT slot = g_emu.uploadHead.fetch_add(1) % kUploadSlots;
                UINT* dims = g_emu.uploadPtr + slot * 4;
                dims[0] = n[0];
                dims[1] = n[1];
                dims[2] = n[2];
                D3D12_GPU_VIRTUAL_ADDRESS dimsVA = g_emu.upload->GetGPUVirtualAddress() + slot * 16;
                if (s->scratchState != D3D12_RESOURCE_STATE_UNORDERED_ACCESS) {
                    D3D12_RESOURCE_BARRIER b = Transition(g_emu.scratch, s->scratchState, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                    s->scratchState = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
                    Barriers(self, 1, &b);
                }
                SetPso(self, e->cs);
                BindAsCompute(self, e->computeRs, s->gfx);
                ((decltype(&Hk_CSetUav))OrigFor(t_clSetRoot[10], self))(self, e->emuUav, g_emu.scratchVA + X);
                ((decltype(&Hk_CSetSrv))OrigFor(t_clSetRoot[8], self))(self, e->emuArgs, dimsVA);
                ((decltype(&Hk_CSetCN))OrigFor(t_clSetRoot[4], self))(self, e->emuOff, kEmuOffDwords, o, 0);
                ((DispatchFn)ClVt(self, kClDispatch))(self, n[0], n[1], n[2]);
                if (s->pend.size() <= s->npend) s->pend.emplace_back();
                ClState::PendingDraw& d = s->pend[s->npend++];
                d.e = e;
                d.base = X;
                memcpy(d.n, n, sizeof n);
                memcpy(d.o, o, sizeof o);
                d.dimsVA = dimsVA;
                d.rs = s->gfx.rs;
                d.args = s->gfx.args;
                if (s->rasCur < 0) {
                    s->rasHist.push_back(s->ras);
                    s->rasCur = (int)s->rasHist.size() - 1;
                }
                d.ras = s->rasCur;
            }
    // The compute passes changed the pipeline and the compute bindings; the graphics state is untouched.
    SetPso(self, s->pso);
    s->cornerBound = nullptr;
    if (s->cmp.rs) BindAsCompute(self, s->cmp.rs, s->cmp);
    t_inEmu = false;
}

static void STDMETHODCALLTYPE Hk_ClDispatchMesh(List* self, UINT x, UINT y, UINT z) {
    ClState* s = Cl(self);
    if (s->skip) { g_gp.skipped++; return; }
    if (ShadowSkip(s)) return;
    EmuPso* e = CurEmu(s);
    if (e && y == 1 && z == 1 && !g_cornerNoDirect.load(std::memory_order_relaxed) && !CornerFiltered(e, false) &&
        CornerReady(e)) {
        // One step: three vertices a primitive slot, one instance a group (the game's dispatches are x only).
        if (!x) return;
        if(x>=32)RequestPre(e);
        if((e->sceneMat || e->cutoutBatch || (s->shadowBound && e->cls==0x1864)) && QueueScene(self,s,e,x,nullptr,1,nullptr,0,nullptr,0)){
            CornerCount(g_cornerDirect);ClsCount(e,0);return;
        }
        FlushIfPending(self, 59);
        if (!CornerBind(self, s, e)) {
            g_cornerSkipped.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        CornerCount(g_cornerDirect);
        ClsCount(e, 0);
        using DrawFn = void(STDMETHODCALLTYPE*)(List*, UINT, UINT, UINT, UINT);
        UINT gp = GpBegin(self, s, s->label, kGpMesh);
        t_inEmu = true;
        if (g_cornerSync.load(std::memory_order_relaxed) >= 2) {
            D3D12_RESOURCE_BARRIER wait = UavBarrier(nullptr);
            Barriers(self, 1, &wait);
        }
        RouteStandalone(self,s,e,x>0xffffff||x>UINT_MAX/e->cornerVerts?0:x*e->cornerVerts,
            1u+UINT(x>=32)+UINT(x>=128)+UINT(x>=512)+UINT(x>=2048),
            [&](bool probe){return PreCorner(self,s,e,x,probe);},[&](){
            ((DrawFn)ClVt(self, kClDrawInstanced))(self, e->cornerVerts, x, 0, 0);
        });
        t_inEmu = false;
        GpEnd(self, gp);
        return;
    }
    if(s->nscene)FlushScene(self,s);
    if (!EmuReady(self, s, e)) {
        if ((g_skippedDispatchMesh.fetch_add(1) & 0xffff) == 0)
            Log("DispatchMesh skipped (%s pipeline), total %llu", e ? "null" : "unknown",
                (unsigned long long)g_skippedDispatchMesh.load());
        return;
    }
    UINT64 groups = (UINT64)x * y * z;
    if (!groups) return;
    g_emulatedDirect.fetch_add(1);
    ClsCount(e, 2);

    // A dispatch larger than scratch holds (maxGroups) is split into chunks of whole xy slices, x rows or x
    // runs, each its own cs + draw with chunk-local group ids; the group offset constants (ABI v10) give the
    // game's code its original SV_GroupID.
    UINT64 mg = e->maxGroups;
    UINT cx = x, cy = y, cz = z;
    if (groups > mg) {
        if ((UINT64)x * y <= mg) cz = (UINT)(mg / ((UINT64)x * y));
        else if (x <= mg) cy = (UINT)(mg / x), cz = 1;
        else cx = (UINT)mg, cy = cz = 1;
        LOG_N(50, "DispatchMesh %ux%ux%u exceeds scratch (%u groups): split into %llu chunks of %ux%ux%u", x, y, z,
              e->maxGroups, (unsigned long long)((x + cx - 1) / cx) * ((y + cy - 1) / cy) * ((z + cz - 1) / cz),
              cx, cy, cz);
    }
    if (g_batch.load(std::memory_order_relaxed)) {
        BatchedDispatchMesh(self, s, e, x, y, z, cx, cy, cz);
        return;
    }
    using DispatchFn = void(STDMETHODCALLTYPE*)(List*, UINT, UINT, UINT);
    using DrawIdxFn = void(STDMETHODCALLTYPE*)(List*, UINT, UINT, UINT, INT, UINT);
    UINT gpSlot = GpBegin(self, s, s->label, kGpMesh);
    t_inEmu = true;
    for (UINT oz = 0; oz < z; oz += cz)
        for (UINT oy = 0; oy < y; oy += cy)
            for (UINT ox = 0; ox < x; ox += cx) {
                UINT n[3] = {(std::min)(cx, x - ox), (std::min)(cy, y - oy), (std::min)(cz, z - oz)};
                UINT o[3] = {ox, oy, oz};
                UINT slot = g_emu.uploadHead.fetch_add(1) % kUploadSlots;
                UINT* dims = g_emu.uploadPtr + slot * 4;
                dims[0] = n[0];
                dims[1] = n[1];
                dims[2] = n[2];
                D3D12_GPU_VIRTUAL_ADDRESS dimsVA = g_emu.upload->GetGPUVirtualAddress() + slot * 16;

                UINT64 prof = ProfBegin(self);
                ToStates(self, s, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                SetPso(self, e->cs);
                BindAsCompute(self, e->computeRs, s->gfx);
                ((decltype(&Hk_CSetUav))OrigFor(t_clSetRoot[10], self))(self, e->emuUav, g_emu.scratchVA);
                ((decltype(&Hk_CSetSrv))OrigFor(t_clSetRoot[8], self))(self, e->emuArgs, dimsVA);
                ((decltype(&Hk_CSetCN))OrigFor(t_clSetRoot[4], self))(self, e->emuOff, kEmuOffDwords, o, 0);
                ((DispatchFn)ClVt(self, kClDispatch))(self, n[0], n[1], n[2]);
                ProfMark(self, prof, 1);

                ToStates(self, s, kScratchRead);
                SetPso(self, e->gfx);
                CL_ORIG(t_clIASetPrimitiveTopology, Hk_ClIASetPrimitiveTopology)(self, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                D3D12_INDEX_BUFFER_VIEW ibv = {g_emu.scratchVA, e->idxRegion, DXGI_FORMAT_R32_UINT};
                CL_ORIG(t_clIASetIndexBuffer, Hk_ClIASetIndexBuffer)(self, &ibv);
                ((decltype(&Hk_GSetSrv))OrigFor(t_clSetRoot[9], self))(self, e->emuSrv, g_emu.scratchVA);
                // ABI v7: a mesh shader run as the VS reads the dispatch size to split SV_VertexID into group
                // coordinates (chunk-local; v10 adds the offset).
                ((decltype(&Hk_GSetSrv))OrigFor(t_clSetRoot[9], self))(self, e->emuArgs, dimsVA);
                ((decltype(&Hk_GSetCN))OrigFor(t_clSetRoot[5], self))(self, e->emuOff, kEmuOffDwords, o, 0);
                UINT draw = n[0] * n[1] * n[2] * e->maxPrims * 3;
                VisibilityDraw(self,s,e,s->ras,draw,[&](){((DrawIdxFn)ClVt(self, kClDrawIndexedInstanced))(self, draw, 1, 0, 0, 0);});
                ProfMark(self, prof, 2);
            }
    RestoreAfterEmu(self, s);
    t_inEmu = false;
    GpEnd(self, gpSlot);
}

// ExecuteIndirect(DISPATCH_MESH) without a count buffer: each command is
//   [scratch -> UAV]  cs via ExecuteIndirect({DISPATCH}) on the game's own argument record
//   [scratch -> read] ExecuteIndirect(DRAW_INDEXED) from the arguments the cs wrote; the game's record is the
//                     count buffer, so a command with x == 0 (no groups, nothing written) draws nothing.
// The group count is only known on the GPU, so unlike direct draws these are not split: groups beyond
// maxGroups are still dropped (their writes land in scratch's trash range).
static const UINT kNoOffset[kEmuOffDwords] = {};
static void EmulateIndirect(List* self, ClState* s, EmuPso* e, UINT argStride, UINT maxCount, ID3D12Resource* args,
                            UINT64 argsOff) {
    auto ei = ORIG(t_clExecuteIndirect, self, decltype(&Hk_ClExecuteIndirect));
    D3D12_GPU_VIRTUAL_ADDRESS argsVA = args->GetGPUVirtualAddress() + argsOff;
    for (UINT k = 0; k < maxCount; k++) {
        g_emulatedIndirect.fetch_add(1);
        UINT64 off = argsOff + (UINT64)k * argStride;
        UINT64 prof = ProfBegin(self);
        ToStates(self, s, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        SetPso(self, e->cs);
        BindAsCompute(self, e->computeRs, s->gfx);
        ((decltype(&Hk_CSetUav))OrigFor(t_clSetRoot[10], self))(self, e->emuUav, g_emu.scratchVA);
        ((decltype(&Hk_CSetSrv))OrigFor(t_clSetRoot[8], self))(self, e->emuArgs, argsVA + (UINT64)k * argStride);
        ((decltype(&Hk_CSetCN))OrigFor(t_clSetRoot[4], self))(self, e->emuOff, kEmuOffDwords, kNoOffset, 0);
        ei(self, g_emu.dispatchSig, 1, args, off, nullptr, 0);
        ProfMark(self, prof, 1);

        ToStates(self, s, kScratchRead);
        SampleDrawSize(self, e);
        SetPso(self, e->gfx);
        CL_ORIG(t_clIASetPrimitiveTopology, Hk_ClIASetPrimitiveTopology)(self, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        D3D12_INDEX_BUFFER_VIEW ibv = {g_emu.scratchVA, e->idxRegion, DXGI_FORMAT_R32_UINT};
        CL_ORIG(t_clIASetIndexBuffer, Hk_ClIASetIndexBuffer)(self, &ibv);
        ((decltype(&Hk_GSetSrv))OrigFor(t_clSetRoot[9], self))(self, e->emuSrv, g_emu.scratchVA);
        ((decltype(&Hk_GSetSrv))OrigFor(t_clSetRoot[9], self))(self, e->emuArgs, argsVA + (UINT64)k * argStride);
        ((decltype(&Hk_GSetCN))OrigFor(t_clSetRoot[5], self))(self, e->emuOff, kEmuOffDwords, kNoOffset, 0);
        VisibilityDraw(self,s,e,s->ras,0,[&](){ei(self, g_emu.drawIndexedSig, 1, g_emu.scratch, kDrawArgs, args, off);});
        ProfMark(self, prof, 2);
    }
    RestoreAfterEmu(self, s);
}

static void STDMETHODCALLTYPE Hk_ClExecuteIndirect(List* self, ID3D12CommandSignature* sig, UINT maxCount,
                                                   ID3D12Resource* args, UINT64 argsOff, ID3D12Resource* count,
                                                   UINT64 countOff) {
    bool mesh = false;
    UINT stride = 0;
    {
        std::shared_lock<std::shared_mutex> lk(g_sigMu);
        auto it = g_meshSigs.find(sig);
        if (it != g_meshSigs.end()) {
            mesh = true;
            stride = it->second;
        }
    }
    if(mesh && !LiveTag(sig,meshSigTag,stride)){mesh=false; ++staleSig;}
    if(!mesh && !t_inEmu && sig && args && maxCount && SceneEnabled() && g_corner.load(std::memory_order_relaxed)){
        auto s=Cl(self);auto e=CurEmu(s);
        if(e && !s->skip && !s->depthOnly && e->cornerReady.load(std::memory_order_acquire))RequestPre(e);
        if(e && !s->skip && (!s->depthOnly || (s->shadowBound && !ShadowSkip(s))) && CornerReady(e) && (e->sceneMat || e->cutoutBatch || (maxCount<=sceneLimit && e->preRs)) && QueueSceneRange(self,s,e,sig,maxCount,args,argsOff,count,countOff)){
            CornerCount(g_cornerIndirect);ClsCount(e,1);return;
        }
    }
    FlushIfPending(self, mesh ? kFlushMeshIndirect : 59);
    if (!mesh) {
        auto orig = ORIG(t_clExecuteIndirect, self, decltype(&Hk_ClExecuteIndirect));
        if (t_inEmu) return orig(self, sig, maxCount, args, argsOff, count, countOff);
        ClState* s = Cl(self);
        if (s->skip) { g_gp.skipped++; return; }
        if (ShadowSkip(s)) return;
        if (g_corner.load(std::memory_order_relaxed)) {
            if (EmuPso* e = CurEmu(s)) {
                // A draw signature with a mesh pipeline bound is the emulator's corner draw (Meshemu_Corner): its
                // records are {vertices, groups, 0, 0}. Nothing else draws with a mesh pipeline.
                bool ready=CornerReady(e) || AwaitIndirectCorner(e,sig);
                if(!ready)++notReady;
                if (!ready || !CornerBind(self, s, e)) {
                    g_cornerSkipped.fetch_add(1, std::memory_order_relaxed);
                    return;
                }
                CornerCount(g_cornerIndirect);
                ClsCount(e, 1);
                if (g_cornerSync.load(std::memory_order_relaxed) >= 1) {
                    D3D12_RESOURCE_BARRIER wait = UavBarrier(nullptr);
                    t_inEmu = true;
                    Barriers(self, 1, &wait);
                    t_inEmu = false;
                }
                UINT g = GpBegin(self, s, s->label, kGpMesh);
                bool was=t_inEmu;t_inEmu=true;
                RouteStandalone(self,s,e,maxCount==1?~0u:0,128u+2*maxCount+UINT(count!=nullptr),
                    [&](bool probe){return PreIndirect(self,s,e,sig,maxCount,args,argsOff,count,countOff,probe);},[&](){
                    orig(self, sig, maxCount, args, argsOff, count, countOff);
                });
                t_inEmu=was;
                GpEnd(self, g);
                return;
            }
        }
        GpNoteDraw(s);
        UINT g = GpBegin(self, s, s->label, kGpIndirect);
        orig(self, sig, maxCount, args, argsOff, count, countOff);
        GpEnd(self, g);
        return;
    }
    ClState* s = Cl(self);
    if (s->skip) { g_gp.skipped++; return; }
    if (ShadowSkip(s)) return;
    EmuPso* e = FindEmu(s->pso);
    if (count) LOG_N(10, "ExecuteIndirect(DispatchMesh) with a count buffer is not supported; skipped");
    if (stride && maxCount && maxCount <= 64 && !count && EmuReady(self, s, e)) {
        LOG_N(30, "ExecuteIndirect(DispatchMesh) emulated: ms=%s maxCount=%u", e->ms.c_str(), maxCount);
        UINT gpSlot = GpBegin(self, s, s->label, kGpMesh);
        ClsCount(e, 3);
        t_inEmu = true;
        EmulateIndirect(self, s, e, stride, maxCount, args, argsOff);
        t_inEmu = false;
        GpEnd(self, gpSlot);
        if ((g_emulatedIndirect.load() & 0x3fff) == 0)
            Log("emulated ExecuteIndirect: %llu, skipped: %llu", (unsigned long long)g_emulatedIndirect.load(),
                (unsigned long long)g_skippedIndirect.load());
        return;
    }
    if ((g_skippedIndirect.fetch_add(1) & 0xfff) == 0)
        Log("ExecuteIndirect(DispatchMesh) skipped (%s), total %llu", !e ? "unknown pipeline" : !e->ready ? "null pipeline" : "other",
            (unsigned long long)g_skippedIndirect.load());
}

static void HookCommandList(void* obj) {
    ID3D12GraphicsCommandList6* l = nullptr;
    if (FAILED(((IUnknown*)obj)->QueryInterface(IID_PPV_ARGS(&l)))) return;
    HookSlot(t_clReset, l, kClReset, (void*)&Hk_ClReset);
    HookSlot(t_clClearState, l, kClClearState, (void*)&Hk_ClClearState);
    HookSlot(t_clSetPipelineState, l, kClSetPipelineState, (void*)&Hk_ClSetPipelineState);
    HookSlot(t_clSetComputeRootSignature, l, kClSetComputeRootSignature, (void*)&Hk_ClSetComputeRootSignature);
    HookSlot(t_clSetGraphicsRootSignature, l, kClSetGraphicsRootSignature, (void*)&Hk_ClSetGraphicsRootSignature);
    void* setters[12] = {(void*)&Hk_CSetTable, (void*)&Hk_GSetTable, (void*)&Hk_CSetC1, (void*)&Hk_GSetC1,
                         (void*)&Hk_CSetCN,    (void*)&Hk_GSetCN,    (void*)&Hk_CSetCbv, (void*)&Hk_GSetCbv,
                         (void*)&Hk_CSetSrv,   (void*)&Hk_GSetSrv,   (void*)&Hk_CSetUav, (void*)&Hk_GSetUav};
    for (int i = 0; i < 12; i++) HookSlot(t_clSetRoot[i], l, 31 + i, setters[i]);
    HookSlot(t_clIASetPrimitiveTopology, l, kClIASetPrimitiveTopology, (void*)&Hk_ClIASetPrimitiveTopology);
    HookSlot(t_clIASetIndexBuffer, l, kClIASetIndexBuffer, (void*)&Hk_ClIASetIndexBuffer);
    HookSlot(t_clExecuteIndirect, l, kClExecuteIndirect, (void*)&Hk_ClExecuteIndirect);
    HookSlot(t_clDispatchMesh, l, kClDispatchMesh, (void*)&Hk_ClDispatchMesh);
    if (g_batch.load()) {
        // Every method that is not a root argument, pipeline, IA or DispatchMesh call (those are hooked above
        // and batch-aware) flushes the pending draws first. Markers (56-58) are left alone.
        static const int kGen[] = {18, 19, 27, 44, 45, 47, 48, 49, 50, 51, 54, 55,
                                   60, 61, 62, 63, 64, 65, 66, 67, 68, 69, 70, 71, 72, 73, 74, 75, 76, 77, 78};
        int maxSlot = 80;  // ID3D12GraphicsCommandList6
        IUnknown* q = nullptr;
        if (SUCCEEDED(l->QueryInterface(__uuidof(ID3D12GraphicsCommandList10), (void**)&q))) maxSlot = 86;
        else if (SUCCEEDED(l->QueryInterface(__uuidof(ID3D12GraphicsCommandList9), (void**)&q))) maxSlot = 84;
        else if (SUCCEEDED(l->QueryInterface(__uuidof(ID3D12GraphicsCommandList8), (void**)&q))) maxSlot = 82;
        else if (SUCCEEDED(l->QueryInterface(__uuidof(ID3D12GraphicsCommandList7), (void**)&q))) maxSlot = 81;
        if (q) q->Release();
        for (int k : kGen) HookSlot(t_gen[k], l, k, GenHookTable[k]);
        for (int k = 80; k < maxSlot; k++) HookSlot(t_gen[k], l, k, GenHookTable[k]);
        HookSlot(visHeaps,l,28,(void*)&VisibilityHeaps);
        HookSlot(visTargets,l,46,(void*)&VisibilityTargets);
        HookSlot(t_clBeginQuery, l, 52, (void*)&Hk_ClBeginQuery);
        HookSlot(t_clEndQuery, l, kClEndQuery, (void*)&Hk_ClEndQuery);
        HookSlot(t_clRSSetScissorRects, l, kClRSSetScissorRects, (void*)&Hk_ClRSSetScissorRects);
        HookSlot(t_clOMSetBlendFactor, l, kClOMSetBlendFactor, (void*)&Hk_ClOMSetBlendFactor);
        HookSlot(t_clOMSetStencilRef, l, kClOMSetStencilRef, (void*)&Hk_ClOMSetStencilRef);
        HookSlot(t_clResourceBarrier, l, kClResourceBarrier, (void*)&Hk_ClResourceBarrier);
        LOG_N(1, "mesh batching: command-list hooks installed (%d vtable slots)", maxSlot);
    }
    if (g_gpWanted.load() || g_skipOn.load() || g_batch.load()) {
        GpInit(l);
        HookSlot(t_clClose, l, kClClose, (void*)&Hk_ClClose);
        HookSlot(t_clDrawInstanced, l, kClDrawInstanced, (void*)&Hk_ClDrawInstanced);
        HookSlot(t_clDrawIndexedInstanced, l, kClDrawIndexedInstanced, (void*)&Hk_ClDrawIndexedInstanced);
        HookSlot(t_clDispatch, l, kClDispatch, (void*)&Hk_ClDispatch);
        HookSlot(t_clCopyBufferRegion, l, kClCopyBufferRegion, (void*)&Hk_ClCopyBufferRegion);
        HookSlot(t_clCopyTextureRegion, l, kClCopyTextureRegion, (void*)&Hk_ClCopyTextureRegion);
        HookSlot(t_clCopyResource, l, kClCopyResource, (void*)&Hk_ClCopyResource);
        HookSlot(t_clRSSetViewports, l, kClRSSetViewports, (void*)&Hk_ClRSSetViewports);
    }
    l->Release();
}

static HRESULT STDMETHODCALLTYPE Hk_CreateCommandList(ID3D12Device* self, UINT node, D3D12_COMMAND_LIST_TYPE type,
                                                      ID3D12CommandAllocator* alloc, ID3D12PipelineState* pso,
                                                      REFIID riid, void** out) {
    HRESULT hr = ORIG(t_devCreateCommandList, self, decltype(&Hk_CreateCommandList))(self, node, type, alloc, pso, riid, out);
    if (SUCCEEDED(hr) && out && *out && type != D3D12_COMMAND_LIST_TYPE_COPY) {
        HookCommandList(*out);
        ClState* s = Cl(*out);
        s->reset(pso);
        s->gpClear();
        PsoInfo(pso, &s->label, &s->skip, &s->depthOnly);
    }
    return hr;
}

static HRESULT STDMETHODCALLTYPE Hk_CreateCommandList1(ID3D12Device4* self, UINT node, D3D12_COMMAND_LIST_TYPE type,
                                                       D3D12_COMMAND_LIST_FLAGS flags, REFIID riid, void** out) {
    HRESULT hr = ORIG(t_devCreateCommandList1, self, decltype(&Hk_CreateCommandList1))(self, node, type, flags, riid, out);
    if (SUCCEEDED(hr) && out && *out && type != D3D12_COMMAND_LIST_TYPE_COPY) {
        HookCommandList(*out);
        Cl(*out)->gpClear();
    }
    return hr;
}

// Set once a feature level 12_2 device request had to be served at 12_1 (no DX12 Ultimate hardware).
static std::atomic<bool> g_spoof122{false};

// Report what the game needs to pick its mesh shader path: mesh shader tier 1 (emulated) and, on 12_1
// hardware, feature level 12_2. This replaces patching ff7rebirth_.exe.
static HRESULT STDMETHODCALLTYPE Hk_CheckFeatureSupport(ID3D12Device* self, D3D12_FEATURE f, void* data, UINT size) {
    HRESULT hr = ORIG(t_devCheckFeatureSupport, self, decltype(&Hk_CheckFeatureSupport))(self, f, data, size);
    if (f == D3D12_FEATURE_D3D12_OPTIONS7 && SUCCEEDED(hr) && size >= sizeof(D3D12_FEATURE_DATA_D3D12_OPTIONS7)) {
        auto o7 = (D3D12_FEATURE_DATA_D3D12_OPTIONS7*)data;
        if (o7->MeshShaderTier == D3D12_MESH_SHADER_TIER_NOT_SUPPORTED) {
            o7->MeshShaderTier = D3D12_MESH_SHADER_TIER_1;
            LOG_N(5, "CheckFeatureSupport(OPTIONS7): reporting MeshShaderTier 1 (emulated)");
        }
    }
    if (f == D3D12_FEATURE_FEATURE_LEVELS && g_spoof122 && size >= sizeof(D3D12_FEATURE_DATA_FEATURE_LEVELS)) {
        auto fl = (D3D12_FEATURE_DATA_FEATURE_LEVELS*)data;
        D3D_FEATURE_LEVEL best = SUCCEEDED(hr) ? fl->MaxSupportedFeatureLevel : (D3D_FEATURE_LEVEL)0;
        for (UINT i = 0; i < fl->NumFeatureLevels; i++)
            if (fl->pFeatureLevelsRequested[i] == D3D_FEATURE_LEVEL_12_2 && best < D3D_FEATURE_LEVEL_12_2)
                best = D3D_FEATURE_LEVEL_12_2;
        if (best == D3D_FEATURE_LEVEL_12_2) {
            fl->MaxSupportedFeatureLevel = best;
            LOG_N(5, "CheckFeatureSupport(FEATURE_LEVELS): reporting 12_2 (was %08x)", hr);
            hr = S_OK;
        }
    }
    return hr;
}

static void HookDevice(void* obj) {
    ID3D12Device4* d = nullptr;
    if (FAILED(((IUnknown*)obj)->QueryInterface(IID_PPV_ARGS(&d)))) {
        Log("device does not implement ID3D12Device4; not hooking");
        return;
    }
    HookSlot(t_devCreateCommandList, d, kDevCreateCommandList, (void*)&Hk_CreateCommandList);
    HookSlot(t_devCreateCommandList1, d, kDevCreateCommandList1, (void*)&Hk_CreateCommandList1);
    HookSlot(t_devCheckFeatureSupport, d, kDevCheckFeatureSupport, (void*)&Hk_CheckFeatureSupport);
    HookSlot(t_devCreateRootSignature, d, kDevCreateRootSignature, (void*)&Hk_CreateRootSignature);
    HookSlot(t_devCreateCommandSignature, d, kDevCreateCommandSignature, (void*)&Hk_CreateCommandSignature);
    HookSlot(t_devCreatePipelineLibrary, d, kDevCreatePipelineLibrary, (void*)&Hk_CreatePipelineLibrary);
    HookSlot(t_devCreatePipelineState, d, kDevCreatePipelineState, (void*)&Hk_CreatePipelineState);
    HookSlot(t_devCreateGraphicsPipelineState, d, kDevCreateGraphicsPipelineState, (void*)&Hk_CreateGraphicsPipelineState);
    HookSlot(t_devCreateComputePipelineState, d, kDevCreateComputePipelineState, (void*)&Hk_CreateComputePipelineState);

    // What the GPU lacks that game shaders may need (the patch only fills in mesh shaders).
    static std::once_flag once;
    std::call_once(once, [d] {
        // Older runtimes reject shader models they do not know, so step down until one is accepted.
        D3D12_FEATURE_DATA_SHADER_MODEL sm = {D3D_SHADER_MODEL_6_8};
        while (sm.HighestShaderModel && FAILED(d->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &sm, sizeof(sm))))
            sm.HighestShaderModel = sm.HighestShaderModel > D3D_SHADER_MODEL_6_0   ? (D3D_SHADER_MODEL)(sm.HighestShaderModel - 1)
                                    : sm.HighestShaderModel == D3D_SHADER_MODEL_6_0 ? D3D_SHADER_MODEL_5_1
                                                                                     : (D3D_SHADER_MODEL)0;
        if (sm.HighestShaderModel < D3D_SHADER_MODEL_6_6)
            Log("WARNING: shader model %x < 6.6; the game and the patch need 6.6 (Windows 10 too old, or the game's "
                "D3D12 Agility SDK did not load)", sm.HighestShaderModel);
        D3D12_FEATURE_DATA_D3D12_OPTIONS4 o4 = {};
        d->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS4, &o4, sizeof(o4));
        g_native16 = o4.Native16BitShaderOpsSupported ? 1 : 0;
        D3D12_FEATURE_DATA_D3D12_OPTIONS5 o5 = {};
        d->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS5, &o5, sizeof(o5));
        D3D12_FEATURE_DATA_D3D12_OPTIONS6 o6 = {};
        d->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS6, &o6, sizeof(o6));
        D3D12_FEATURE_DATA_D3D12_OPTIONS3 o3 = {};
        d->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS3, &o3, sizeof(o3));
        g_bary = o3.BarycentricsSupported ? 1 : 0;
        char measure[8]={};
        g_gpWanted = !quietProxy && ((GetEnvironmentVariableA("LARP_GPU_PHASES",measure,8)==1 && measure[0]==49) || GetFileAttributesW((g_dir + L"gpuprof.txt").c_str()) != INVALID_FILE_ATTRIBUTES);
        std::call_once(g_skipOnce, LoadSkipList);
        Log("GPU: shader model %x, native 16-bit ops %d, barycentrics %d, raytracing tier %x, VRS tier %d",
            sm.HighestShaderModel, o4.Native16BitShaderOpsSupported, o3.BarycentricsSupported, o5.RaytracingTier,
            o6.VariableShadingRateTier);
    });
    d->Release();
}

extern "C" HRESULT WINAPI Proxy_D3D12CreateDevice(IUnknown* adapter, D3D_FEATURE_LEVEL fl, REFIID riid, void** out) {
    HRESULT hr = g_realCreateDevice(adapter, fl, riid, out);
    if (FAILED(hr) && fl == D3D_FEATURE_LEVEL_12_2) {
        // DX12 Ultimate requested on 12_1 hardware: the only 12_2 feature the game cannot do without is
        // mesh shaders, which we emulate.
        HRESULT hr121 = g_realCreateDevice(adapter, D3D_FEATURE_LEVEL_12_1, riid, out);
        LOG_N(20, "D3D12CreateDevice(12_2) failed %08x, retried at 12_1 -> %08x", hr, hr121);
        if (hr == E_INVALIDARG)
            LOG_N(1, "WARNING: the D3D12 runtime does not know feature level 12_2. Windows is older than 10 version 2004 "
                     "or the game's D3D12 Agility SDK did not load; update Windows");
        if (SUCCEEDED(hr121)) {
            g_spoof122 = true;
            hr = hr121;
        }
    }
    LOG_N(20, "D3D12CreateDevice(fl=%x, out=%p) -> %08x", fl, out, hr);
    if (SUCCEEDED(hr) && out && *out) {
        HookDevice(*out);
        static std::once_flag once;
        std::call_once(once, RequestConvert);  // convert anything dumped by earlier sessions
    }
    return hr;
}

// ---------------------------------------------------------------------------------------------
// DllMain
// ---------------------------------------------------------------------------------------------

static void Init(HMODULE self) {
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(self, path, MAX_PATH);
    std::wstring dir(path);
    dir = dir.substr(0, dir.find_last_of(L"\\/") + 1) + L"meshemu\\";
    g_dir = dir;
    CreateDirectoryW(dir.c_str(), nullptr);
    CreateDirectoryW((dir + L"dump").c_str(), nullptr);
    CreateDirectoryW((dir + L"cache").c_str(), nullptr);
    if(!quietProxy) g_log = _wfsopen((dir + L"meshemu.log").c_str(), L"w", _SH_DENYWR);

    wchar_t sys[MAX_PATH];
    GetSystemDirectoryW(sys, MAX_PATH);
    g_real = LoadLibraryW((std::wstring(sys) + L"\\d3d12.dll").c_str());
    if (!g_real) {
        Log("failed to load system d3d12.dll (%lu)", GetLastError());
        return;
    }
    for (int i = 0; i < 18; i++) p_tbl[i] = (void*)GetProcAddress(g_real, kExports[i]);
    g_realCreateDevice = (PFN_D3D12_CREATE_DEVICE)GetProcAddress(g_real, "D3D12CreateDevice");
    g_realCreateRsDeserializer = (PFN_D3D12_CREATE_VERSIONED_ROOT_SIGNATURE_DESERIALIZER)p_tbl[7];
    g_realSerializeRs = (PFN_D3D12_SERIALIZE_VERSIONED_ROOT_SIGNATURE)p_tbl[16];
    Log("meshemu loaded, real d3d12 at %p", g_real);
}

BOOL WINAPI DllMain(HMODULE mod, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(mod);
        Init(mod);
    }
    return TRUE;
}
