#include <algorithm>
#include <atomic>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <vector>
#include <random>
using UINT=uint32_t;
using UINT64=uint64_t;
struct FakeBuffer {
    UINT flags=0;
    struct Desc{UINT Flags;};
    Desc GetDesc(){return {flags};}
    UINT64 GetGPUVirtualAddress(){return 4096;}
};
constexpr UINT D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE=8,sceneLimit=64;
struct FakePipeline {bool sceneSig=true;};
struct ClState{
    struct SceneRecord{
        FakePipeline* e;
        bool sig,count;
        UINT limit;
        FakeBuffer* args;
        UINT64 off;
        std::vector<UINT> roots;
    };
    SceneRecord scene[sceneLimit];
};
struct {bool scenePack=true,indirect=true;} bins;
struct {std::atomic<UINT64> differentPSO{0},differentRoots{0},countBoundary{0},noSignature{0};} sceneStats;
static bool RootArgEq(UINT a,UINT b){return a==b;}
#include "scene-runs.h"
int main(){
    std::mt19937 rng(1070);
    FakePipeline pipes[3]={{true},{true},{false}};
    FakeBuffer buffers[3]={{0},{0},{8}};
    ClState state{};
    for(UINT trial=0;trial<10000;trial++){
        const UINT n=trial<3?64:1+rng()%64;
        for(UINT i=0;i<n;++i){
            auto& r=state.scene[i];
            r={pipes,true,false,1,buffers,UINT64(i)*32,{1,2}};
            if(trial==1)r.args=&buffers[i%2];
            if(trial==2)r.roots[1]=i;
            if(trial<3)continue;
            if(rng()%5==0)r.e=pipes+rng()%3;
            if(rng()%7==0)r.sig=false;
            if(rng()%9==0)r.count=true;
            if(rng()%7==0)r.limit=2;
            if(rng()%4==0)r.args=buffers+rng()%3;
            if(rng()%3==0)r.off=UINT64(rng())*4;
            if(rng()%4==0)r.roots[0]=rng();
        }
        SceneRuns runs;
        runs.plan(&state,n,true);
        if(trial==0)assert(runs.source[0]==64 && runs.stride[0]==32 && runs.replay[0]==64);
        if(trial==1)assert(!runs.sourceSaved && runs.replaySaved==63);
        if(trial==2)assert(!runs.sourceSaved && !runs.replaySaved);
        for(bool replay : {false,true}){
            UINT saved=0;
            for(UINT i=0;i<n;){
                const auto& a=state.scene[i];
                const UINT len=replay?runs.replay[i]:runs.source[i];
                assert(len && i+len<=n);
                if(len>1)for(UINT j=0;j<len;++j){
                    const auto& b=state.scene[i+j];
                    assert(b.e==a.e && b.e->sceneSig && !b.count && b.roots==a.roots);
                    if(!replay)assert(b.sig && b.limit==1);
                    if(!replay)assert(b.args==a.args && !b.args->flags && b.off==a.off+j*runs.stride[i]);
                }
                if(replay){
                    UINT slots=0;
                    for(UINT j=0;j<len;j++)slots+=state.scene[i+j].limit;
                    assert(slots==runs.replaySlots[i] && (len==1||slots<=64));
                }
                saved+=len-1;i+=len;
            }
            assert(saved==(replay?runs.replaySaved:runs.sourceSaved));
        }
    }
    puts("Scene runs OK: 10000 mixed packets and 64 singleton draws");
}
