#include <windows.h>
#include <d3d12.h>
#include <fstream>
#include <vector>
#include <cstdio>
#pragma comment(lib,"d3d12.lib")
#define OK(call) do{HRESULT result=(call);if(FAILED(result)){printf("line %d %08x\n",__LINE__,result);return 1;}}while(0)
std::vector<char> read(const char* path){std::ifstream f(path,std::ios::binary);return std::vector<char>(std::istreambuf_iterator<char>(f),{});}
int main(){
 auto dll=GetModuleHandleA("d3d12.dll");
 auto reg=(UINT(WINAPI*)(ID3D12DescriptorHeap*,UINT))GetProcAddress(dll,"MeshemuVisibility");
 auto run=(UINT(WINAPI*)(ID3D12GraphicsCommandList*,ID3D12PipelineState*,ID3D12PipelineState*))GetProcAddress(dll,"TestVisibility");
 if(!reg||!run)return 2;
 ID3D12Device* d;OK(D3D12CreateDevice(nullptr,D3D_FEATURE_LEVEL_12_0,IID_PPV_ARGS(&d)));
 ID3D12DescriptorHeap *heap,*rt,*ds;
 D3D12_DESCRIPTOR_HEAP_DESC hd{};hd.NumDescriptors=1000000;hd.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
 OK(d->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&heap)));
 if(!reg(heap,606785))return 3;
 hd.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_NONE;hd.NumDescriptors=3;hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
 OK(d->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&rt)));
 hd.NumDescriptors=1;hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_DSV;OK(d->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&ds)));
 D3D12_ROOT_SIGNATURE_DESC root{};root.Flags=D3D12_ROOT_SIGNATURE_FLAG_CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED;
 ID3DBlob* blob;OK(D3D12SerializeRootSignature(&root,D3D_ROOT_SIGNATURE_VERSION_1,&blob,nullptr));
 ID3D12RootSignature* sig;OK(d->CreateRootSignature(0,blob->GetBufferPointer(),blob->GetBufferSize(),IID_PPV_ARGS(&sig)));
 auto vs=read("VS.dxil"),ps=read("IDs.dxil"),mat=read("Shade.dxil");
 D3D12_GRAPHICS_PIPELINE_STATE_DESC p{};p.pRootSignature=sig;p.SampleMask=~0u;p.SampleDesc.Count=1;p.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
 p.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;p.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;p.RasterizerState.DepthClipEnable=TRUE;
 p.DepthStencilState.DepthEnable=TRUE;p.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_LESS_EQUAL;p.DepthStencilState.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ALL;p.DSVFormat=DXGI_FORMAT_D32_FLOAT;
 p.VS={vs.data(),vs.size()};p.PS={ps.data(),ps.size()};p.NumRenderTargets=1;p.RTVFormats[0]=DXGI_FORMAT_R32_UINT;p.BlendState.RenderTarget[0].RenderTargetWriteMask=15;
 ID3D12PipelineState *id,*shade;OK(d->CreateGraphicsPipelineState(&p,IID_PPV_ARGS(&id)));
 p.PS={mat.data(),mat.size()};p.NumRenderTargets=3;for(int i=0;i<3;i++)p.RTVFormats[i]=DXGI_FORMAT_R8G8B8A8_UNORM;
 OK(d->CreateGraphicsPipelineState(&p,IID_PPV_ARGS(&shade)));
 ID3D12CommandQueue* q;D3D12_COMMAND_QUEUE_DESC qd{};OK(d->CreateCommandQueue(&qd,IID_PPV_ARGS(&q)));
 ID3D12CommandAllocator* alloc;OK(d->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&alloc)));
 ID3D12GraphicsCommandList* l;OK(d->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,alloc,nullptr,IID_PPV_ARGS(&l)));
 ID3D12Resource* tex[4];D3D12_HEAP_PROPERTIES hp{};hp.Type=D3D12_HEAP_TYPE_DEFAULT;hp.CreationNodeMask=hp.VisibleNodeMask=1;
 D3D12_RESOURCE_DESC t{};t.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;t.Width=t.Height=64;t.DepthOrArraySize=t.MipLevels=t.SampleDesc.Count=1;
 auto r=rt->GetCPUDescriptorHandleForHeapStart(),z=ds->GetCPUDescriptorHandleForHeapStart();
 for(int i=0;i<4;i++){
    t.Format=i==3?p.DSVFormat:p.RTVFormats[0];t.Flags=i==3?D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL:D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    OK(d->CreateCommittedResource(&hp,D3D12_HEAP_FLAG_NONE,&t,i==3?D3D12_RESOURCE_STATE_DEPTH_WRITE:D3D12_RESOURCE_STATE_RENDER_TARGET,nullptr,IID_PPV_ARGS(tex+i)));
    if(i==3)d->CreateDepthStencilView(tex[i],nullptr,z);else d->CreateRenderTargetView(tex[i],nullptr,{r.ptr+i*d->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV)});
 }
 l->SetDescriptorHeaps(1,&heap);l->SetGraphicsRootSignature(sig);l->SetPipelineState(shade);
 l->ClearDepthStencilView(z,D3D12_CLEAR_FLAG_DEPTH,1,0,0,nullptr);l->OMSetRenderTargets(3,&r,TRUE,&z);
 D3D12_VIEWPORT vp{0,0,64,64,0,1};D3D12_RECT sc{0,0,64,64};l->RSSetViewports(1,&vp);l->RSSetScissorRects(1,&sc);
 l->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
 for(int iteration=0;iteration<3;iteration++)if(run(l,id,shade)!=2)return 4;
 D3D12_RESOURCE_BARRIER b{};b.Transition.pResource=tex[0];b.Transition.StateBefore=D3D12_RESOURCE_STATE_RENDER_TARGET;b.Transition.StateAfter=D3D12_RESOURCE_STATE_COPY_SOURCE;l->ResourceBarrier(1,&b);
 ID3D12Resource* out;hp.Type=D3D12_HEAP_TYPE_READBACK;t.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;t.Width=64*256;t.Height=1;t.Format=DXGI_FORMAT_UNKNOWN;t.Flags=D3D12_RESOURCE_FLAG_NONE;t.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
 OK(d->CreateCommittedResource(&hp,D3D12_HEAP_FLAG_NONE,&t,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&out)));
 D3D12_TEXTURE_COPY_LOCATION dst{},src{};dst.pResource=out;dst.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;dst.PlacedFootprint.Footprint={DXGI_FORMAT_R8G8B8A8_UNORM,64,64,1,256};src.pResource=tex[0];src.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
 l->CopyTextureRegion(&dst,0,0,0,&src,nullptr);OK(l->Close());ID3D12CommandList* lists[]={l};q->ExecuteCommandLists(1,lists);
 ID3D12Fence* fence;OK(d->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)));OK(q->Signal(fence,1));
 HANDLE ev=CreateEventW(nullptr,FALSE,FALSE,nullptr);OK(fence->SetEventOnCompletion(1,ev));if(WaitForSingleObject(ev,10000)!=WAIT_OBJECT_0)return 5;
 OK(d->GetDeviceRemovedReason());UINT* pixels;OK(out->Map(0,nullptr,(void**)&pixels));int bad=0;
 for(int i=0;i<4096;i++)bad+=pixels[i]!=(i%64<32?0xff0000ff:0xff00ff00);
 printf("4096 pixels, wrong %d\n",bad);return bad!=0;
}