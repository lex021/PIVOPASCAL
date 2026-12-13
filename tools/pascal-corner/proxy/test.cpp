#include <windows.h>
#include <d3d12.h>
#include <d3dcompiler.h>
#include <atomic>
#include <vector>
#include <mutex>
#include <shared_mutex>
#include <unordered_map>
#include <cstdio>
#include <cassert>
#include <wrl/client.h>
using Microsoft::WRL::ComPtr;
struct EmuPso{};
std::shared_mutex g_rsMu;
std::unordered_map<ID3D12RootSignature*,std::vector<unsigned char>> meshLayouts;
#include "bindings.h"
int main(){
 ComPtr<ID3D12Device> d;
 assert(SUCCEEDED(D3D12CreateDevice(nullptr,D3D_FEATURE_LEVEL_12_0,IID_PPV_ARGS(&d))));
 D3D12_ROOT_SIGNATURE_DESC rd={};
 ComPtr<ID3DBlob> blob,cs;
 assert(SUCCEEDED(D3D12SerializeRootSignature(&rd,D3D_ROOT_SIGNATURE_VERSION_1,&blob,nullptr)));
 ComPtr<ID3D12RootSignature> root;
 assert(SUCCEEDED(d->CreateRootSignature(0,blob->GetBufferPointer(),blob->GetBufferSize(),IID_PPV_ARGS(&root))));
 const char h[]="[numthreads(1,1,1)]void main(){}";
 assert(SUCCEEDED(D3DCompile(h,sizeof(h)-1,nullptr,nullptr,nullptr,"main","cs_5_1",0,0,&cs,nullptr)));
 D3D12_COMPUTE_PIPELINE_STATE_DESC pd={};pd.pRootSignature=root.Get();pd.CS={cs->GetBufferPointer(),cs->GetBufferSize()};
 ComPtr<ID3D12PipelineState> p;
 assert(SUCCEEDED(d->CreateComputePipelineState(&pd,IID_PPV_ARGS(&p))));
 EmuPso emu;auto ptr=&emu;g_emuPso[p.Get()]=ptr;
 assert(!FindEmu(p.Get()) && stalePso==1);
 assert(SUCCEEDED(p->SetPrivateData(meshPsoTag,sizeof(ptr),&ptr)));
 g_emuPso[p.Get()]=ptr;assert(FindEmu(p.Get())==ptr);
 D3D12_INDIRECT_ARGUMENT_DESC arg={};arg.Type=D3D12_INDIRECT_ARGUMENT_TYPE_DRAW;
 D3D12_COMMAND_SIGNATURE_DESC sd={16,1,&arg,0};ComPtr<ID3D12CommandSignature> sig;
 assert(SUCCEEDED(d->CreateCommandSignature(&sd,nullptr,IID_PPV_ARGS(&sig))));
 UINT stride=16;assert(!LiveTag(sig.Get(),meshSigTag,stride));
 assert(SUCCEEDED(sig->SetPrivateData(meshSigTag,sizeof(stride),&stride)));
 assert(LiveTag(sig.Get(),meshSigTag,stride)&&!LiveTag(sig.Get(),meshSigTag,12u));
 auto a=root.Get();auto b=reinterpret_cast<ID3D12RootSignature*>(&emu);
 assert(!SameMeshLayout(a,nullptr)&&SameMeshLayout(a,a)&&!SameMeshLayout(a,b));
 meshLayouts[a]={1,2};meshLayouts[b]={1,2};assert(SameMeshLayout(a,b));
 meshLayouts[b]={1,3};assert(!SameMeshLayout(a,b));puts("D3D12 PSO lifetime, signature and root layout checks OK");
}
