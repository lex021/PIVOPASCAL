// Run from the shader directory. Test the same kernels via D3D11 on Pascal.
#include <d3d11.h>
#include <d3dcompiler.h>
#include <dxgi.h>
#include <cstdio>
#include <cmath>
#include <cstdlib>
#include <algorithm>
#pragma comment(lib,"d3d11.lib")
#pragma comment(lib,"d3dcompiler.lib")
#define OK(x) do {HRESULT hr=(x);if(FAILED(hr)){printf("line %d %08x\n",__LINE__,hr);exit(1);}}while(0)
constexpr UINT W=641,H=359;
int main(){
 ID3D11Device* d; ID3D11DeviceContext* c;
 OK(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&d,nullptr,&c));
 IDXGIDevice* gd; OK(d->QueryInterface(IID_PPV_ARGS(&gd))); IDXGIAdapter* ad; OK(gd->GetAdapter(&ad));
 DXGI_ADAPTER_DESC desc; ad->GetDesc(&desc); printf("%ls\n",desc.Description);
 auto compile=[](const char* entry,const char* stage){
 ID3DBlob* code=nullptr,*err=nullptr;
 HRESULT hr0=D3DCompileFromFile(L"buffer.hlsl",nullptr,nullptr,entry,stage,D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,&err);
 if(err)puts((char*)err->GetBufferPointer()); OK(hr0);return code;};
 #define SH(type,obj,entry,stage) ID3D11##type##Shader* obj; {auto b=compile(entry,stage);OK(d->Create##type##Shader(b->GetBufferPointer(),b->GetBufferSize(),nullptr,&obj));b->Release();}
 SH(Vertex,vs,"Raster","vs_5_0")
 SH(Pixel,ref,"Reference","ps_5_0")
 SH(Pixel,vis,"Visibility","ps_5_0")
 SH(Compute,cs,"Resolve","cs_5_0")

 ID3D11ShaderResourceView* srv[5]={};
 auto buf=[&](void* data,UINT size,UINT stride,int slot){
 D3D11_BUFFER_DESC b{};b.ByteWidth=size;b.BindFlags=stride?D3D11_BIND_SHADER_RESOURCE:D3D11_BIND_CONSTANT_BUFFER;
 b.StructureByteStride=stride;if(stride)b.MiscFlags=D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
 D3D11_SUBRESOURCE_DATA init{data};ID3D11Buffer* out;OK(d->CreateBuffer(&b,&init,&out));
 if(stride)OK(d->CreateShaderResourceView(out,nullptr,&srv[slot]));return out;};
 struct {float w,h;UINT first,count;} view{W,H,0,2};
 auto cb=buf(&view,16,0,0);
 float vert[6][16]={};
 for(int j=0;j<6;j++){
 int k=j%3;float* v=vert[j];float w=1+k*.35f;
 v[0]=(k==1?1.6f:-.85f)*w;v[1]=(k==2?1.7f:-.8f)*w;v[2]=(j<3?.8f:.2f)*w;v[3]=w;
 v[4]=v[0]+.07f;v[5]=v[1];v[7]=w;v[8]=k==1;v[9]=k==2;v[12]=k*.2f;v[13]=.2f;v[14]=1;}
 buf(vert,sizeof vert,64,0);
 UINT tris[]={0,1,2,0,3,4,5,1};buf(tris,sizeof tris,16,1);
 float mats[]={1,0,0,1,0,0,0,0,0,1,0,1,.5f,0,0,0};buf(mats,sizeof mats,32,2);
 auto tex=[&](DXGI_FORMAT fmt,UINT bind,UINT w=W,UINT h=H, D3D11_SUBRESOURCE_DATA* init=nullptr){
 D3D11_TEXTURE2D_DESC t{};t.Width=w;t.Height=h;t.ArraySize=t.MipLevels=t.SampleDesc.Count=1;t.Format=fmt;t.BindFlags=bind;
 if(!bind){t.Usage=D3D11_USAGE_STAGING;t.CPUAccessFlags=D3D11_CPU_ACCESS_READ;}
 ID3D11Texture2D* out;OK(d->CreateTexture2D(&t,init,&out));return out;};
 UINT pixels[]={0xffffffff,0xffffff,0xffffff,0xffffffff};D3D11_SUBRESOURCE_DATA init{pixels,8};
 auto diffuse=tex(DXGI_FORMAT_R8G8B8A8_UNORM,8,2,2,&init);
 D3D11_SHADER_RESOURCE_VIEW_DESC s{};s.Format=DXGI_FORMAT_R8G8B8A8_UNORM;s.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2DARRAY;s.Texture2DArray.MipLevels=s.Texture2DArray.ArraySize=1;
 OK(d->CreateShaderResourceView(diffuse,&s,srv+3));
 D3D11_SAMPLER_DESC samp{};samp.AddressU=samp.AddressV=samp.AddressW=D3D11_TEXTURE_ADDRESS_WRAP;samp.Filter=D3D11_FILTER_MIN_MAG_MIP_LINEAR;samp.ComparisonFunc=D3D11_COMPARISON_NEVER;samp.MaxAnisotropy=1;
 ID3D11SamplerState* sampler;OK(d->CreateSamplerState(&samp,&sampler));
 auto ids=tex(DXGI_FORMAT_R32_UINT,40);ID3D11RenderTargetView* idrt;OK(d->CreateRenderTargetView(ids,nullptr,&idrt));OK(d->CreateShaderResourceView(ids,nullptr,srv+4));
 DXGI_FORMAT fmt[]={DXGI_FORMAT_R32G32B32A32_FLOAT,DXGI_FORMAT_R32G32B32A32_FLOAT,DXGI_FORMAT_R32G32_FLOAT,DXGI_FORMAT_R32_TYPELESS};
 ID3D11Texture2D* dst[2][4];float zero[4]={};
 D3D11_VIEWPORT vp{0,0,W,H,0,1};c->RSSetViewports(1,&vp);
 D3D11_RASTERIZER_DESC rs{};rs.FillMode=D3D11_FILL_SOLID;rs.CullMode=D3D11_CULL_NONE;rs.DepthClipEnable=TRUE;
 ID3D11RasterizerState* state;OK(d->CreateRasterizerState(&rs,&state));c->RSSetState(state);
 c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
 c->VSSetShader(vs,nullptr,0);c->VSSetConstantBuffers(0,1,&cb);c->VSSetShaderResources(0,4,srv);
 c->PSSetConstantBuffers(0,1,&cb);c->PSSetShaderResources(0,4,srv);c->PSSetSamplers(0,1,&sampler);
 for(int j=0;j<2;j++){
 ID3D11RenderTargetView* rt[3];ID3D11UnorderedAccessView* ua[3];
 for(int i=0;i<3;i++){auto t=dst[j][i]=tex(fmt[i],160);OK(d->CreateRenderTargetView(t,nullptr,rt+i));OK(d->CreateUnorderedAccessView(t,nullptr,ua+i));c->ClearRenderTargetView(rt[i],zero);}
 D3D11_DEPTH_STENCIL_VIEW_DESC ds{};ds.Format=DXGI_FORMAT_D32_FLOAT;ds.ViewDimension=D3D11_DSV_DIMENSION_TEXTURE2D;
 ID3D11DepthStencilView* depth;dst[j][3]=tex(fmt[3],64);OK(d->CreateDepthStencilView(dst[j][3],&ds,&depth));c->ClearDepthStencilView(depth,D3D11_CLEAR_DEPTH,1,0);
 c->ClearRenderTargetView(idrt,zero);c->OMSetRenderTargets(j?1:3,j?&idrt:rt,depth);c->PSSetShader(j?vis:ref,nullptr,0);c->Draw(6,0);c->OMSetRenderTargets(0,nullptr,nullptr);
 if(j){c->CSSetShader(cs,nullptr,0);c->CSSetConstantBuffers(0,1,&cb);c->CSSetShaderResources(0,5,srv);c->CSSetSamplers(0,1,&sampler);c->CSSetUnorderedAccessViews(0,3,ua,nullptr);c->Dispatch((W+7)/8,(H+7)/8,1);}
 }
 c->ClearState();int red=0,green=0,bad=0,coverage=0;
 for(int i=0;i<4;i++){
 D3D11_MAPPED_SUBRESOURCE map[2];ID3D11Texture2D* read[2];
 for(int j=0;j<2;j++){read[j]=tex(fmt[i],0);c->CopyResource(read[j],dst[j][i]);OK(c->Map(read[j],0,D3D11_MAP_READ,0,map+j));}
 float peak=0;int channels=i==3?1:i==2?2:4;
 for(UINT y=0;y<H;y++){
 auto row=[&](int j){return (float*)((char*)map[j].pData+y*map[j].RowPitch);};
 for(UINT x=0;x<W*channels;x++){
 float a=row(0)[x],b=row(1)[x];float delta=fabsf(a-b);
 if(!std::isfinite(delta)||delta>(i==3?0:i==0?1.f/255:.0001f))bad++;
 peak=(std::max)(peak,delta);
 if(!i && x%4==0){coverage+=(a>.9f)!=(b>.9f)||(row(0)[x+1]>.9f)!=(row(1)[x+1]>.9f);red+=a>.9f;green+=row(0)[x+1]>.9f;}
 }}
 printf("target %d peak %.9g\n",i,peak);for(int j=0;j<2;j++)c->Unmap(read[j],0);
 }
 printf("back %d front %d mismatches %d\n",red,green,bad);printf("coverage errors %d\n",coverage);return coverage||bad||!red||!green;
}