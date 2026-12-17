#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <fstream>
#include <vector>
#include <string>
#include <cstdio>
using Microsoft::WRL::ComPtr;
int main(int argc, char** argv){
 if(argc!=2)return 2;
 ComPtr<IDXGIFactory1> factory;
 if(FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))))return 3;
 ComPtr<ID3D12Device> dev;
 for(UINT i=0;;i++){
  ComPtr<IDXGIAdapter1> ad;
  if(FAILED(factory->EnumAdapters1(i,&ad)))break;
  DXGI_ADAPTER_DESC1 desc{};ad->GetDesc1(&desc);
  if(desc.VendorId!=0x10de)continue;
  if(SUCCEEDED(D3D12CreateDevice(ad.Get(), D3D_FEATURE_LEVEL_12_0,IID_PPV_ARGS(&dev)))){
    printf("GPU %ls\n",desc.Description);break;
  }
 }
 if(!dev)return 4;
 D3D12_DESCRIPTOR_RANGE ranges[8]{};
 D3D12_ROOT_PARAMETER params[8]{};
 for(UINT i=0;i<8;i++){
  auto &r=ranges[i]; r.RangeType=D3D12_DESCRIPTOR_RANGE_TYPE(i%4);
  r.RegisterSpace=i/4; r.NumDescriptors=i%4==3?16:512;
  params[i].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
  params[i].DescriptorTable={1,&r};
 }
 D3D12_ROOT_SIGNATURE_DESC root{8,params,0,nullptr,D3D12_ROOT_SIGNATURE_FLAGS(D3D12_ROOT_SIGNATURE_FLAG_CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED|D3D12_ROOT_SIGNATURE_FLAG_SAMPLER_HEAP_DIRECTLY_INDEXED)};
 ComPtr<ID3DBlob> blob,err;
 if(FAILED(D3D12SerializeRootSignature(&root,D3D_ROOT_SIGNATURE_VERSION_1,&blob,&err)))return 5;
 ComPtr<ID3D12RootSignature> sig;
 if(FAILED(dev->CreateRootSignature(0,blob->GetBufferPointer(),blob->GetBufferSize(),IID_PPV_ARGS(&sig))))return 6;
 std::ifstream files(argv[1]);std::string path;int ok=0,bad=0;
 while(std::getline(files,path)){
  std::ifstream f(path,std::ios::binary);
  std::vector<char> code((std::istreambuf_iterator<char>(f)),{});
  if(code.empty())return 7;
  D3D12_GRAPHICS_PIPELINE_STATE_DESC p{};p.pRootSignature=sig.Get();
  p.SampleMask=~0u;p.SampleDesc.Count=1;p.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
  p.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;p.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;p.RasterizerState.DepthClipEnable=TRUE;
  p.DepthStencilState.DepthEnable=TRUE;p.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_LESS;p.DepthStencilState.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ALL;p.DSVFormat=DXGI_FORMAT_D32_FLOAT;
  p.VS={code.data(),code.size()};
  ComPtr<ID3D12PipelineState> obj;
  auto h=dev->CreateGraphicsPipelineState(&p,IID_PPV_ARGS(&obj));
  printf("%08lX %s\n",(unsigned long)h,path.c_str());fflush(stdout);
  if(FAILED(h))bad++;else ok++;
 }
 printf("created %d failed %d\n",ok,bad);return bad||!ok;
}
