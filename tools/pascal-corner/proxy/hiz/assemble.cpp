#include <string>
#include <windows.h>
#include <dxcapi.h>
#include <wrl/client.h>
#include <fstream>
#include <vector>
#include <cstdio>
using Microsoft::WRL::ComPtr;
int main(int argc,char** argv){
ComPtr<IDxcLibrary> lib;ComPtr<IDxcAssembler> a;ComPtr<IDxcValidator> v;
if(FAILED(DxcCreateInstance(CLSID_DxcLibrary,IID_PPV_ARGS(&lib)))||FAILED(DxcCreateInstance(CLSID_DxcAssembler,IID_PPV_ARGS(&a)))||FAILED(DxcCreateInstance(CLSID_DxcValidator,IID_PPV_ARGS(&v))))return 1;
for(int i=1;i<argc;i++){
 std::string p=argv[i];std::ifstream f(p+".ll",std::ios::binary);std::vector<char>b((std::istreambuf_iterator<char>(f)),{});
 ComPtr<IDxcBlobEncoding> in;if(b.empty()||FAILED(lib->CreateBlobWithEncodingFromPinned(b.data(),(UINT)b.size(),CP_UTF8,&in)))return 2;
 ComPtr<IDxcOperationResult> r;ComPtr<IDxcBlob> o;
 for(int k=0;k<2;k++){
 r.Reset();HRESULT h=k?v->Validate(o.Get(),DxcValidatorFlags_InPlaceEdit,&r):a->AssembleToContainer(in.Get(),&r);
 if(FAILED(h)||!r)return 3;r->GetStatus(&h);if(FAILED(h)){ComPtr<IDxcBlobEncoding> err;r->GetErrorBuffer(&err);if(err)fwrite(err->GetBufferPointer(),1,err->GetBufferSize(),stderr);return 4;}
 if(!k)r->GetResult(&o);
 }
 std::ofstream out(p+".dxil",std::ios::binary);out.write((char*)o->GetBufferPointer(),o->GetBufferSize());if(!out)return 5;
}}
