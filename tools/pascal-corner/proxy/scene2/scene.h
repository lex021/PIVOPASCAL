// Scene-wide visibility, scoped to consecutive compatible draws of one graphics list.
// R32_UINT: [draw:7][group:17][primitive+1:8]. Limit to 64 draws, group
// IDs come from a one-dimensional DispatchMesh (<=65535 groups). Zero means empty.
// VISGROUP only carries the extra bits to the two PSs. Geometry addressing still
// uses the original instance ID. Do not shift the actual base instance.
static constexpr UINT sceneLimit=64;
// Match the rectangle the rasterizer can actually touch, including
// atlas subviews and the common full-resource scissor on a smaller viewport.
static bool SceneRect(const D3D12_VIEWPORT& vp,D3D12_RECT& r){
    if(!(vp.TopLeftX>=0 && vp.TopLeftY>=0 && vp.Width>0 && vp.Height>0 &&
         vp.TopLeftX+vp.Width<=visWidth && vp.TopLeftY+vp.Height<=visHeight &&
         vp.MinDepth<vp.MaxDepth))return false;
    auto ceilEdge=[](float f){return LONG(f)+LONG(f>LONG(f));};
    r.left=std::max(r.left,LONG(vp.TopLeftX));
    r.top=std::max(r.top,LONG(vp.TopLeftY));
    r.right=std::min(r.right,ceilEdge(vp.TopLeftX+vp.Width));
    r.bottom=std::min(r.bottom,ceilEdge(vp.TopLeftY+vp.Height));
    return r.left<r.right && r.top<r.bottom;
}
#ifdef LARP_QUIET_PROXY
struct SceneCounter{
    constexpr SceneCounter(UINT64){}
    constexpr UINT64 fetch_add(UINT64,std::memory_order=std::memory_order_seq_cst) const{return 0;}
    constexpr UINT64 load(std::memory_order=std::memory_order_seq_cst) const{return 0;}
};
#else
using SceneCounter=std::atomic<UINT64>;
#endif
struct SceneTotals{
    SceneCounter packets{0},records{0},ranges{0},indirect{0},counted{0},single{0};
    SceneCounter three{0},six{0},compute{0},light{0},batches{0},dense{0};
    SceneCounter sourceSaved{0},replaySaved{0},bulkSlots{0},multi{0},hybrid{0};
    SceneCounter query{0},pass{0},pending{0},targets{0},heap{0},layout{0},rect{0},other{0};
    SceneCounter merged{0},tested{0},raster{0},saved{0},probes{0};
    SceneCounter differentPSO{0},differentRoots{0},countBoundary{0},noSignature{0};
};
static SceneTotals sceneStats;
static void SceneReport(){
    auto& t=sceneStats;
    Log("Scene coverage packets=%llu slots=%llu ranges=%llu indirect=%llu MRT3=%llu MRT6=%llu singleBypass=%llu hybridSlots=%llu",
        t.packets.load(),t.records.load(),t.ranges.load(),t.indirect.load(),t.three.load(),t.six.load(),t.single.load(),t.hybrid.load());
    Log("Scene batching multiRequests=%llu bulkSlots=%llu joinedID=%llu joinedReplay=%llu boundaries(pso=%llu roots=%llu counter=%llu signature=%llu)",
        t.multi.load(),t.bulkSlots.load(),t.sourceSaved.load(),t.replaySaved.load(),t.differentPSO.load(),t.differentRoots.load(),t.countBoundary.load(),t.noSignature.load());
    Log("Scene reject query=%llu pass=%llu pending=%llu targets=%llu heap=%llu layout=%llu rect=%llu other=%llu",
        t.query.load(),t.pass.load(),t.pending.load(),t.targets.load(),t.heap.load(),t.layout.load(),t.rect.load(),t.other.load());
    Log("Material groups eligible=%llu raster=%llu probes=%llu shared=%llu dispatchesSaved=%llu",
        t.tested.load(),t.raster.load(),t.probes.load(),t.merged.load(),t.saved.load());
    Log("Scene material batches=%llu slots=%llu lightSlots=%llu denseSlots=%llu",
        t.batches.load(),t.compute.load(),t.light.load(),t.dense.load());
}
#include "../stage3/live.h"
#include "../stage4/dispatch.h"
static bool CanJoin(const ClState::SceneRecord&,const ClState::SceneRecord&,UINT);
// A scene slot is not necessarily a separate ExecuteIndirect call. Runs
// can use either a linear source or the dense per-slot tiled replay buffer.
struct SceneRuns {
    UINT source[sceneLimit]={},stride[sceneLimit]={},replay[sceneLimit]={};
    UINT sourceSaved=0,replaySaved=0;
    UINT replaySlots[sceneLimit]={};
    bool packed=false;
    static bool compatible(const ClState::SceneRecord& a,const ClState::SceneRecord& b){
        return b.sig && !b.count && b.limit==1 && a.e==b.e &&
            a.roots.size()==b.roots.size() &&
            std::equal(a.roots.begin(),a.roots.end(),b.roots.begin(),RootArgEq);
    }
    void plan(ClState* s,UINT n,bool tiles){
        for(UINT i=0;i<n;++i){
            const auto& a=s->scene[i];
            packed|=a.limit>1;
            source[i]=replay[i]=1;replaySlots[i]=a.limit;
        }
        if(n<2 || !bins.scenePack || !bins.indirect)return;
        // MaterialTiles produces one dense GPU draw per slot. Direct and indirect
        // records may share a replay, regardless of spacing in their source buffers.
        // Never merge a counted record: it still owns its ExecuteIndirect counter.
        if(tiles)for(UINT i=0;i<n;){
            const auto& a=s->scene[i];
            if(a.count || !a.e->sceneSig){++i;continue;}
            UINT j=i+1,total=a.limit;
            while(j<n){
                const auto& b=s->scene[j];
                if(b.count || b.e!=a.e || b.limit>sceneLimit-total ||
                   a.roots.size()!=b.roots.size() ||
                   !std::equal(a.roots.begin(),a.roots.end(),b.roots.begin(),RootArgEq))break;
                total+=b.limit;++j;
            }
            replay[i]=j-i;replaySlots[i]=total;replaySaved+=j-i-1;i=j;
        }
        UINT pso=0,roots=0,count=0,signature=0;
        for(UINT j=1;j<n;++j){
            const auto& a=s->scene[j-1];const auto& b=s->scene[j];
            if(!a.sig || !b.sig || a.limit!=1 || b.limit!=1)continue;
            if(a.count || b.count)++count;
            else if(a.e!=b.e)++pso;
            else if(!a.e->sceneSig)++signature;
            else if(!compatible(a,b))++roots;
        }
        if(pso)sceneStats.differentPSO.fetch_add(pso,std::memory_order_relaxed);
        if(roots)sceneStats.differentRoots.fetch_add(roots,std::memory_order_relaxed);
        if(count)sceneStats.countBoundary.fetch_add(count,std::memory_order_relaxed);
        if(signature)sceneStats.noSignature.fetch_add(signature,std::memory_order_relaxed);
        for(UINT i=0;i<n;){
            const auto& a=s->scene[i];
            if(!a.sig || a.count || a.limit!=1 || !a.e->sceneSig){++i;continue;}
            UINT end=i+1;
            while(end<n && compatible(a,s->scene[end]))++end;
            for(UINT j=i;j+1<end;){
                const auto& r=s->scene[j];
                const auto& next=s->scene[j+1];
                if(r.args!=next.args || next.off<r.off || next.off-r.off>0x03ffffffu ||
                   (r.args->GetDesc().Flags&D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE) ||
                   !r.args->GetGPUVirtualAddress()){++j;continue;}
                const UINT step=UINT(next.off-r.off);
                UINT k=j+2;
                while(k<end && s->scene[k].args==r.args &&
                      s->scene[k].off==r.off+UINT64(step)*(k-j))++k;
                // Amortize the dispatch and transitions. Short runs are
                // still eligible for tiled replay without any packing.
                if(k-j>=4){
                    source[j]=k-j;stride[j]=step;sourceSaved+=k-j-1;
                    packed=true;j=k;
                }else ++j;
            }
            i=end;
        }
    }
};
static route::Choice SceneRoute(ClState* s,UINT n,UINT slots){
    const auto& first=s->scene[0];
    const auto e0=first.e;
    const bool expensive=e0->matRoot && MaterialCost() && e0->worldSamples>=24;
    const bool singleID=slots==1 && e0->sceneMat && !s->sceneCutout &&
        (first.sig ? (expensive && !first.count && e0->worldSamples>=48) :
         (first.groups>=512 || (expensive && first.groups>=192)));
    const bool visibility=(slots>1 || singleID) && !s->sceneCutout;
    unsigned fallback=visibility?route::Visibility:route::Corner;
    if(!CostRouting() || !g_gp.on.load(std::memory_order_acquire)){
        // One contiguous range needs a single compaction, even with timing off.
        // Keep the shared ID pass for mixed materials and large direct packets.
        if(!bins.wave32)return {fallback,-1};
        if(visibility){
            if(expensive || (slots>=8 && e0->sceneTargets==3))return {route::Visibility,-1};
            // Evaluate the packet, not just its first (often cheap) draw.
            UINT materialSlots=0;
            for(UINT i=0;i<n;++i){
                const auto& r=s->scene[i];
                if(!MaterialCost() || !r.e->matRoot)continue;
                if(r.e->worldSamples>=24)return {route::Visibility,-1};
                materialSlots+=r.limit;
            }
            if(materialSlots>=2)return {route::Visibility,-1};
        }
        if(slots>1 && first.sig && first.e->preRs){
            UINT span=first.limit;
            for(UINT i=1;i<n && CanJoin(first,s->scene[i],span);++i)span+=s->scene[i].limit;
            if(span==slots && PreIndirect(nullptr,s,first.e,first.sig,span,first.args,
                    first.off,first.count,first.co,true,first.countBase))return {route::Hybrid,-1};
        }
        if(slots>1 && n<=4 && !first.sig){
            bool eligible=true;
            for(UINT i=0;i<n;++i){
                auto& r=s->scene[i];
                if(r.sig || r.groups<96 || r.groups>=512 || !PreCorner(nullptr,s,r.e,r.groups,true)){
                    eligible=false;break;
                }
            }
            if(eligible)return {route::Hybrid,-1};
        }
        return {fallback,-1};
    }
    unsigned mask=1u|(visibility?route::bit(route::Visibility):0u);
    bool hybrid=n<=8;
    const auto& rect=s->ras.sc[0];
    uint64_t key=route::mix(slots,(uint64_t(rect.right-rect.left)<<32)|UINT(rect.bottom-rect.top));
    for(unsigned i=0;i<n;++i){
        auto& rec=s->scene[i];auto e=rec.e;
        // Never infer an indirect's group count from the allocation length.
        const unsigned bucket=rec.sig?0u:1u+unsigned(rec.groups>31)+unsigned(rec.groups>127)+unsigned(rec.groups>511)+unsigned(rec.groups>2048);
        key=route::mix(key,uintptr_t(e));
        key=route::mix(key,(rec.limit<<8)|(rec.count?16:0)|bucket);
        hybrid=hybrid && e->preRs && (rec.sig ?
            PreIndirect(nullptr,s,e,rec.sig,rec.limit,rec.args,rec.off,rec.count,rec.co,true) :
            PreCorner(nullptr,s,e,rec.groups,true));
    }
    if(hybrid)mask|=route::bit(route::Hybrid);
    if(!visibility && hybrid)fallback=route::Hybrid;
    return route::choose(key,mask,fallback);
}
static bool CanJoin(const ClState::SceneRecord& a,const ClState::SceneRecord& b,UINT span){
    if(!a.sig || a.sig!=b.sig || a.count || b.count || a.args!=b.args || a.e!=b.e ||
       b.off<a.off || b.off-a.off!=UINT64(span)*16 || a.roots.size()!=b.roots.size())return false;
    return std::equal(a.roots.begin(),a.roots.end(),b.roots.begin(),RootArgEq);
}
static_assert(1310720+4096<=288+WorldBins::capacity*528,"scene range scratch");
#include "fused-policy.h"
#include "untimed.h"
static void FlushSceneImpl(List* l,ClState* s,UINT packedBase){
    const bool bulk=packedBase!=~0u;
    List* self=l; const UINT n=s->nscene;
    if(!n)return;
    const UINT slots=s->sceneSlots;s->nscene=s->sceneSlots=0;
    const bool was=t_inEmu;t_inEmu=true;
    const auto savedLabel=s->label;
    auto old=s->cornerBound?s->cornerBound:s->pso;
    const bool topology=!s->cornerTopo && s->topo!=D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
    if(topology)CL_ORIG(t_clIASetPrimitiveTopology,Hk_ClIASetPrimitiveTopology)(l,D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    auto ei=CL_ORIG(t_clExecuteIndirect,Hk_ClExecuteIndirect);
    using Draw=void(STDMETHODCALLTYPE*)(List*,UINT,UINT,UINT,UINT);
    auto draw=(Draw)ClVt(l,kClDrawInstanced);
    // For the first range the original GPU counter is already correct.
    // Later chunks use a GPU-clamped count stored alongside the packed args.
    auto packedDraw=[&](const ClState::SceneRecord& r,ID3D12Resource* buffer){
        if(bulk){
            ei(l,r.e->sceneSig,r.limit,buffer,20ull*(buffer==bins.args?packedBase:0),r.count?bins.args:nullptr,r.count?1310720ull+4ull*((packedBase+63)/64):0);
            return;
        }
        const bool local=r.count && r.countBase;
        ei(l,r.e->sceneSig,r.limit,buffer,20ull*r.slot,local?bins.args:r.count,
           local?20ull*sceneLimit+4ull*r.slot:r.co);
    };
    auto run=[&](const ClState::SceneRecord& r){
        if(r.limit>1)packedDraw(r,bins.args);
        else if(r.sig)ei(l,r.sig,1,r.args,r.off,r.count,r.co);
        else draw(l,r.e->cornerVerts,r.groups,0,0);
    };
    UINT indirect=0,counted=0;
    for(UINT i=0;i<n;++i){if(s->scene[i].sig)indirect+=s->scene[i].limit;counted+=s->scene[i].count!=nullptr;}
    if(g_cornerSync.load(std::memory_order_relaxed)>=(indirect?1:2)){
        auto barrier=UavBarrier(nullptr);Barriers(l,1,&barrier);
    }
    const std::vector<RootArg>* prev=&s->gfx.args;
    bool splitCount=false;
    for(UINT i=0;i<n;++i)splitCount|=s->scene[i].countBase!=0;
    const bool learningSplit=splitCount && CostRouting() && g_gp.on.load(std::memory_order_acquire);
    const auto choice=(bulk||learningSplit)?route::Choice{route::Visibility,-1}:SceneRoute(s,n,slots);
    const bool learning=CostRouting() && g_gp.on.load(std::memory_order_acquire);
    const UINT sample=choice.sample<0?~0u:GpBegin(l,s,choice.sample,kRouteSample,true);
    bool valid=true;
    if((learning || s->sceneCutout || choice.path==route::Hybrid) && choice.path!=route::Visibility){
        // Original draw order and count buffers. No intermediate ID surface
        // or material replay. Only adjacent uncounted, identical state can join.
        if(choice.path==route::Hybrid)sceneStats.hybrid.fetch_add(slots,std::memory_order_relaxed);
        ID3D12PipelineState* current=nullptr;
        auto gp=GpBegin(l,s,s->scene[0].label,kGpMesh,true);
        UINT joined=0;
        for(UINT i=0;i<n;){
            auto& rec=s->scene[i];auto e=rec.e;
            s->label=rec.label;
            ApplyGfxArgs(l,rec.roots,prev);
            if(current!=e->corner){SetPso(l,e->corner);current=e->corner;}
            UINT j=i+1,span=rec.limit;
            if(rec.sig && !rec.count){
                while(j<n && CanJoin(rec,s->scene[j],span)){span+=s->scene[j++].limit;++joined;}
            }
            bool done=false;
            if(choice.path==route::Hybrid || (!learning && s->sceneCutout)){
                s->gfx.args.swap(rec.roots);
                if(rec.countBase){
                    // SceneRoute already validated the chunk and its counter.
                    if(g_cornerSync.load(std::memory_order_relaxed)<1){
                        auto order=UavBarrier(nullptr);Barriers(l,1,&order);
                    }
                    IssuePreRange(l,s,e,rec.sig,span,rec.args,rec.off,rec.count,rec.co,false,rec.countBase);
                    done=true;
                }else done=rec.sig?PreIndirect(l,s,e,rec.sig,span,rec.args,rec.off,rec.count,rec.co):PreCorner(l,s,e,rec.groups);
                s->gfx.args.swap(rec.roots);
                if(!done)valid=false;
            }
            if(!done){
                if(rec.sig)ei(l,rec.sig,span,rec.args,rec.off,rec.count,rec.co);
                else draw(l,e->cornerVerts,rec.groups,0,0);
            }
            prev=&rec.roots;
            i=j;
        }
        GpEnd(l,gp);
        if(joined)LOG_N(8,"Corner: joined %u adjacent indirect ranges",joined);
    }else if(slots==1 && !learning && choice.path!=route::Visibility){
        // No second compatible draw. Preserve existing pre-Corner, Hi-Z,
        // binning and adaptive routing, without allocating a second ID pass.
        auto& r=s->scene[0];
        auto e=r.e;
        s->label=r.label;
        ApplyGfxArgs(l,r.roots,prev);
        s->gfx.args.swap(r.roots);
        SetPso(l,e->corner);
        auto gp=GpBegin(l,s,r.label,kGpMesh,true);
        const bool done=r.sig?PreIndirect(l,s,e,r.sig,1,r.args,r.off,r.count,r.co):PreCorner(l,s,e,r.groups);
        if(!done)VisibilityDraw(l,s,e,s->ras,r.sig?~0u:r.groups*384,[&](){run(r);},true);
        GpEnd(l,gp);
        s->gfx.args.swap(r.roots);
        prev=&r.roots;
        auto num=sceneStats.single.fetch_add(1,std::memory_order_relaxed)+1;
        if(!(num&(num-1)))Log("Scene single %llu packets=%llu",num,sceneStats.packets.load());
    }else{
        // Scratch aliases the idle WorldBins argument storage. No prepass or
        // material compaction runs inside a packet. Keep the two transitions
        // around all ranges, including runs of compatible singleton draws.
        SceneRuns runs;
        runs.plan(s,n,true);
        if(!bulk && runs.packed){
            auto gate=GpBegin(l,s,g_gp.lblBatch,GateTime,true);
            auto b=Transition(bins.args,D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
            Barriers(l,1,&b);
            CL_ORIG(t_clSetComputeRootSignature,Hk_ClSetComputeRootSignature)(l,bins.gateRS);
            SetPso(l,bins.scenePack);
            CL_ORIG(t_clSetRoot[10],Hk_CSetUav)(l,3,bins.args->GetGPUVirtualAddress());
            for(UINT j=0;j<n;j+=runs.source[j]){
                auto& r=s->scene[j];const UINT len=runs.source[j];
                if(r.limit==1 && len==1)continue;
                UINT data[]={len>1?len:r.limit,len>1?(0x40000000u|r.slot):r.slot,len>1?runs.stride[j]:(r.count?r.countBase:~0u)};
                auto va=r.args->GetGPUVirtualAddress()+r.off;
                CL_ORIG(t_clSetRoot[4],Hk_CSetCN)(l,0,3,data,0);
                CL_ORIG(t_clSetRoot[8],Hk_CSetSrv)(l,1,va);
                CL_ORIG(t_clSetRoot[8],Hk_CSetSrv)(l,2,r.count?r.count->GetGPUVirtualAddress()+r.co:va);
                l->Dispatch(1,1,1);
            }
            b=Transition(bins.args,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);
            Barriers(l,1,&b);
            if(s->cmp.rs)BindAsCompute(l,s->cmp.rs,s->cmp);
            GpEnd(l,gate);
        }
        auto& v=visibilitySurface;
        auto rt=s->visRT->GetCPUDescriptorHandleForHeapStart();
        auto ds=s->visDS->GetCPUDescriptorHandleForHeapStart();
        auto bind=ORIG(visTargets,l,BindRT);
        auto set=(decltype(&Hk_GSetCN))OrigFor(t_clSetRoot[5],l);
        auto rect=s->ras.sc[0];
        SceneRect(s->ras.vp[0],rect); // validated before enqueue
        auto barrier=Transition(v.ids,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
        const float black[4]={};
        using Clear=void(STDMETHODCALLTYPE*)(List*,D3D12_CPU_DESCRIPTOR_HANDLE,const FLOAT*,UINT,const D3D12_RECT*);
        // Only the ID pass mutates depth/stencil. Both passes preserve submission
        // order, so equal-depth ties resolve to the final actually accepted ID.
        // Decide before the first ID draw. Mixed packets must preserve depth ties.
        bool fused=FusedPacketEligible(s,n,FusedVisibility(),learning);
        if(fused && FusedMode()==2){
            for(UINT j=0;j<n && fused;++j){
                const auto e=s->scene[j].e;
                fused=untimed::single(e->worldSamples,slots,e->scenePrepass,e->sceneTargets!=6);
            }
        }
        bool tiled=false;
        UINT64 remap=0;
        UINT rows=1;
        if(!fused && meshletReady.load() && slots>=meshlet.threshold){
            for(UINT j=0;j<n;++j){
                const auto& r=s->scene[j];
                if(r.e->cullSrv<0)continue;
                // The fallback for large indirect ranges is per slot. Never
                // interpret a prefix length as a compacted instance list.
                remap|=(~UINT64(0)>>(64-r.limit))<<r.slot;
                rows=std::max(rows,r.sig?2048u:std::min(2048u,r.groups));
            }
        }
        UINT materialBatches=0,materialSlots=0,lightSlots=0,denseSlots=0,replaySaved=0;
        auto replay=[&](bool ids){
            ID3D12PipelineState* current=nullptr;
            int boundRemap=-1;
            auto issue=[&](UINT i){
                const auto& r=s->scene[i];
                const UINT len=(!ids && tiled)?runs.replay[i]:runs.source[i];
                ApplyGfxArgs(l,r.roots,prev);
                prev=&r.roots;
                const bool compact=!ids && tiled && ((remap>>r.slot)&1ull);
                if(!ids && r.e->cullSrv>=0 && boundRemap!=r.e->cullSrv){
                    boundRemap=r.e->cullSrv;
                    CL_ORIG(t_clSetRoot[9],Hk_GSetSrv)(l,boundRemap,meshlet.data->GetGPUVirtualAddress());
                }
                UINT c[3]={r.slot<<17,UINT(compact),0};
                set(l,r.e->sceneOff,3,c,0);
                if(len>1){
                    if(!ids)replaySaved+=len-1;
                    ei(l,r.e->sceneSig,(!ids && tiled)?runs.replaySlots[i]:len,(!ids && tiled)?bins.indices:bins.args,20ull*r.slot,nullptr,0);
                }else if(ids || !tiled)run(r);
                else if(r.limit>1)packedDraw(r,bins.indices);
                else ei(l,bins.tileSig,1,bins.indices,20ull*r.slot+4,nullptr,0);
                return len;
            };
            // Keep the ID pass in application order. During replay every pixel
            // has a single owner and no material can update depth or stencil.
            // Index whole runs, never their interior records. A root change can
            // split indirect draws without splitting the compute dispatch.
            UINT nextRun[sceneLimit],head[64],span[sceneLimit];
            const bool timed=MaterialCost() && g_gp.on.load(std::memory_order_relaxed);
            const bool group=!ids && realMaterials.ready && MaterialSetting() && sample==~0u &&
                (timed || (StaticMaterials() && tiled && !counted && s->visTargetCount==6));
            if(group){
                UINT starts[sceneLimit],count=0;
                for(UINT j=0;j<n;){
                    starts[count++]=j;
                    span[j]=tiled?runs.replay[j]:runs.source[j];
                    j+=span[j];
                }
                std::fill_n(head,64,n);
                bool hasHead=false;
                while(count){
                    const UINT j=starts[--count];
                    const auto& rec=s->scene[j];
                    if(!rec.e->matRoot){
                        if(hasHead)std::fill_n(head,64,n);
                        hasHead=false;continue;
                    }
                    hasHead=true;
                    const UINT bucket=MaterialBucket(rec);
                    nextRun[j]=head[bucket];head[bucket]=j;
                }
            }
            UINT64 consumed=0;
            for(UINT i=0;i<n;++i){
                if(consumed&(1ull<<i)){i+=span[i]-1;continue;}
                const auto& r=s->scene[i];
                if(group && r.e->matRoot){
                    UINT members[sceneLimit],size=1,work=tiled?runs.replaySlots[i]:(span[i]>1?span[i]:r.limit);
                    // Every slot keeps its own argument offset, count and graphics roots.
                    // Only shade records with identical CS resources in a shared dispatch.
                    members[0]=i;
                    for(UINT j=nextRun[i];j<n;j=nextRun[j]){
                        if(consumed&(1ull<<j))continue;
                        const auto& next=s->scene[j];
                        // Do not move a material past legacy passes with
                        // unknown side effects. Keep slots, IDs and roots.
                        if(!next.e->matRoot)break;
                        if(!SameMaterial(r,next))continue;
                        consumed|=1ull<<j;
                        members[size++]=j;work+=tiled?runs.replaySlots[j]:(span[j]>1?span[j]:next.limit);
                    }
                    const UINT threshold=MaterialSetting();
                    // Respect the selected sample threshold during replay as well as PSO creation.
                    // Keep the existing ID pass and avoid creating new passes for tiny single draws.
                    const bool eligible=threshold && r.e->worldSamples>=threshold &&
                        (timed || untimed::shade(r.e->worldSamples,work,tiled,counted!=0,s->visTargetCount==6));
                    if(eligible){
                        // Compare full capture+dispatch+replay with the same group's raster replay.
                        // A packet already being timed must not also train the material model.
                        route::Choice mode{route::Corner,-1};
                        sceneStats.tested.fetch_add(1,std::memory_order_relaxed);
                        if(!timed)mode.path=route::Visibility;
                        else {
                            auto h=route::mix(0x5ab31d06c782f4e1ull,uintptr_t(r.e));
                            h=route::mix(h,(UINT64(work)<<32)|(UINT64(size)<<16)|(r.sig?0u:std::min(r.groups,65535u)));
                            for(UINT k=1;k<size;++k){
                                const auto& member=s->scene[members[k]];
                                h=route::mix(h,uintptr_t(member.e));
                                h=route::mix(h,member.sig?(UINT64(member.limit)<<32)|UINT64(member.count!=nullptr):member.groups);
                            }
                            h=route::mix(h,(UINT64(rect.right-rect.left)<<32)|UINT(rect.bottom-rect.top));
                            h=route::mix(h,(UINT64(r.count!=nullptr)<<2)|(UINT64(tiled)<<1)|UINT64(remap!=0));
                            mode=route::choose(h,route::bit(route::Corner)|route::bit(route::Visibility),route::Corner,true);
                        }
                        UINT timing=mode.sample<0?~0u:GpBegin(l,s,mode.sample,kMaterialSample,true);
                        if(mode.sample>=0 && timing==~0u)mode.path=route::Corner;
                        if(timing!=~0u)sceneStats.probes.fetch_add(1,std::memory_order_relaxed);
                        i+=span[i]-1;
                        if(mode.path==route::Corner){
                            sceneStats.raster.fetch_add(1,std::memory_order_relaxed);
                            for(UINT k=0;k<size;){
                                const UINT member=members[k];
                                auto p=s->scene[member].e->sceneMat;
                                if(current!=p){SetPso(l,p);current=p;}
                                issue(member);++k;
                            }
                            GpEnd(l,timing);
                            continue;
                        }
                        if(size>1){
                            sceneStats.merged.fetch_add(1,std::memory_order_relaxed);
                            sceneStats.saved.fetch_add(size-1,std::memory_order_relaxed);
                        }
                        ++materialBatches;materialSlots+=work;
                        if(r.e->worldSamples<16)lightSlots+=work;
                        if(r.e->matDense)denseSlots+=work;
                        RunMaterial(l,s,r,[&](bool capture){
                            ID3D12PipelineState* bound=nullptr;
                            for(UINT k=0;k<size;){
                                const auto* pipeline=s->scene[members[k]].e;
                                auto p=capture?pipeline->captureQuad:pipeline->replayQuad;
                                if(bound!=p){SetPso(l,p);bound=p;}
                                issue(members[k]);++k;
                            }
                        });
                        GpEnd(l,timing);
                        current=nullptr;
                        continue;
                    }
                    // Release provisional members when replay stays on PS.
                    for(UINT k=1;k<size;++k)consumed&=~(1ull<<members[k]);
                }
                auto p=ids?(fused?r.e->sceneFused:r.e->sceneId):r.e->sceneMat;
                if(current!=p){SetPso(l,p);current=p;}
                auto stamp=GpBegin(l,s,r.label,(ids&&!fused)?IdTime:MaterialTime,true);
                i+=issue(i)-1;
                GpEnd(l,stamp);
            }
        };
        auto total=GpBegin(l,s,g_gp.lblBatch,kGpMesh,true);
        Barriers(l,1,&barrier);
        if(!fused)((Clear)OrigFor(t_gen[48],l))(l,v.handle,black,1,&rect);
        if(fused){
            D3D12_CPU_DESCRIPTOR_HANDLE outputs[7]={};
            for(UINT i=0;i<s->visTargetCount;++i)outputs[i].ptr=rt.ptr+SIZE_T(i)*v.step;
            outputs[s->visTargetCount]=v.handle;
            bind(l,s->visTargetCount+1,outputs,FALSE,&ds);
        }else bind(l,1,&v.handle,TRUE,&ds);
        replay(true);
        bind(l,s->visTargetCount,&rt,TRUE,&ds);
        if(!fused)tiled=MaterialTiles(l,s,rect,slots,remap,rows);
        if(!tiled){
            std::swap(barrier.Transition.StateBefore,barrier.Transition.StateAfter);
            Barriers(l,1,&barrier);
        }
        if(!fused)replay(false);
        else{
            static std::atomic<UINT64> fusedPackets{0},fusedSlots{0};
            const auto num=fusedPackets.fetch_add(1,std::memory_order_relaxed)+1;
            const auto totalSlots=fusedSlots.fetch_add(slots,std::memory_order_relaxed)+slots;
            if(!(num&(num-1)))Log("Fused visibility packets=%llu slots=%llu geometry replay=0",num,totalSlots);
        }
        if(tiled){
            auto b=Transition(bins.indices,D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT,D3D12_RESOURCE_STATE_COMMON);
            Barriers(l,1,&b);
        }
        if(!bulk && runs.packed){
            auto b=Transition(bins.args,D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT,D3D12_RESOURCE_STATE_COMMON);
            Barriers(l,1,&b);
        }
        GpEnd(l,total);
        UINT zero[3]={};set(l,s->scene[0].e->sceneOff,3,zero,0);
        if(s->visTargetCount==3)sceneStats.three.fetch_add(slots,std::memory_order_relaxed);
        if(s->visTargetCount==6)sceneStats.six.fetch_add(slots,std::memory_order_relaxed);
        if(bulk)sceneStats.bulkSlots.fetch_add(slots,std::memory_order_relaxed);
        if(runs.sourceSaved)sceneStats.sourceSaved.fetch_add(runs.sourceSaved,std::memory_order_relaxed);
        if(replaySaved)sceneStats.replaySaved.fetch_add(replaySaved,std::memory_order_relaxed);
        if(materialBatches){
            sceneStats.batches.fetch_add(materialBatches,std::memory_order_relaxed);
            sceneStats.compute.fetch_add(materialSlots,std::memory_order_relaxed);
            if(lightSlots)sceneStats.light.fetch_add(lightSlots,std::memory_order_relaxed);
            if(denseSlots)sceneStats.dense.fetch_add(denseSlots,std::memory_order_relaxed);
        }
        auto num=sceneStats.packets.fetch_add(1,std::memory_order_relaxed)+1;
        auto draws=sceneStats.records.fetch_add(slots,std::memory_order_relaxed)+slots;
        sceneStats.ranges.fetch_add(n,std::memory_order_relaxed);
        sceneStats.indirect.fetch_add(indirect,std::memory_order_relaxed);
        sceneStats.counted.fetch_add(counted,std::memory_order_relaxed);
        if(!(num&(num-1)) || !(num%8192))Log("Scene visibility packets=%llu maxRecords=%llu ranges=%llu indirectSlots=%llu countedRanges=%llu single=%llu clears=%llu lastRanges=%u",num,draws,sceneStats.ranges.load(),sceneStats.indirect.load(),sceneStats.counted.load(),sceneStats.single.load(),num,n);
    }
    if(sample!=~0u){
        if(!valid)g_gp.rec[sample/2].label=-1;
        GpEnd(l,sample);
    }
    ApplyGfxArgs(l,s->gfx.args,prev);
    if(old)SetPso(l,old);
    if(topology && s->topo!=D3D_PRIMITIVE_TOPOLOGY_UNDEFINED)
        CL_ORIG(t_clIASetPrimitiveTopology,Hk_ClIASetPrimitiveTopology)(l,s->topo);
    s->label=savedLabel;
    t_inEmu=was;
}
static void FlushScene(List* l,ClState* s){FlushSceneImpl(l,s,~0u);}
static bool QueueScene(List* l,ClState* s,EmuPso* e,UINT groups,ID3D12CommandSignature* sig,
                       UINT limit,ID3D12Resource* args,UINT64 off,ID3D12Resource* count,UINT64 co,bool defer=false){
    // Only reuse shadow work inside the current uninterrupted packet.
    // 0x1864 is depth LESS, no pixel shader, no stencil and no color.
    const bool shadow=s->shadowBound && e->cls==0x1864 && !e->amplification &&
        !e->sceneMat && e->preRs && limit==1 && SceneEnabled();
    const bool cutout=shadow || (!e->sceneMat && e->routeClass!=4 && e->preRs && SceneEnabled() &&
        ((e->cutoutBatch && s->visTargetCount==3 && limit==1) ||
         (sig && (s->visTargetCount==3 || s->visTargetCount==6) && !e->prePrefix.empty())));
    auto reject=[](SceneCounter& reason){reason.fetch_add(1,std::memory_order_relaxed);return false;};
    if(t_inEmu)return false;
    if(s->visibilityBlocked)return reject(s->insideRenderPass?sceneStats.pass:sceneStats.query);

    if(!shadow && !s->visBound)return reject(sceneStats.heap);
    if((!shadow && (!s->visTargetsValid || !s->visDS || !s->visRT)) ||
       (!cutout && s->visTargetCount!=e->sceneTargets))return reject(sceneStats.targets);
    if(!SameMeshLayout(s->gfx.rs,e->rs))return reject(sceneStats.layout);
    if((!cutout && (!e->sceneId || !e->sceneMat || e->sceneOff<0)) || e->cornerVerts!=384 ||
       s->ras.nvp!=1 || s->ras.nsc!=1 || !limit || limit>sceneLimit ||
       (!sig && (!groups || groups>65535 || limit!=1)) || l->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT)return reject(sceneStats.other);
    auto rect=s->ras.sc[0];
    if(!SceneRect(s->ras.vp[0],rect))return reject(sceneStats.rect);
    if(sig){
        // Only LARP's unadorned {384, groups, 0, 0} draw. Never split a
        // counted range into independent draws using the same count.
        if(!args)return reject(sceneStats.other);
        if(limit>1){
            auto readable=[](ID3D12Resource* b){return !(b->GetDesc().Flags&D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE) && b->GetGPUVirtualAddress();};
            if((!cutout && (!e->sceneSig || !bins.scenePack)) || !bins.indirect || !readable(args) || (count&&!readable(count)))return reject(sceneStats.other);
        }
        UINT tag=0,z=sizeof(tag);
        if(FAILED(sig->GetPrivateData(preDrawTag,&z,&tag)) || tag!=16)return reject(sceneStats.other);
        auto valid=[](ID3D12Resource* b,UINT64 off,UINT bytes){
            auto d=b->GetDesc();return d.Dimension==D3D12_RESOURCE_DIMENSION_BUFFER &&
                !(off&3) && off<=d.Width && bytes<=d.Width-off;
        };
        if(!valid(args,off,16*limit) || (count && !valid(count,co,4)))return reject(sceneStats.other);
    }
    // The fallback would flush this legacy batch immediately anyway.
    // Order it first, then admit this record instead of losing the packet head.
    if(s->npend){
        FlushIfPending(l,59);
        if(s->npend)return reject(sceneStats.pending);
    }
    if(s->nscene){
        auto first=s->scene[0].e;
        if(s->sceneCutout!=cutout || (cutout && first!=e) || s->sceneSlots+limit>sceneLimit || first->sceneMask!=e->sceneMask ||
           first->scenePrepass!=e->scenePrepass || first->sceneReverse!=e->sceneReverse || !SameMeshLayout(first->rs,e->rs))FlushScene(l,s);
    }
    {
        const bool repeatable=shadow || (e->sceneMat && e->worldPair && !(e->cls & 0x4000) && ((e->cls>>1&15)==D3D12_COMPARISON_FUNC_LESS_EQUAL || (e->cls>>1&15)==D3D12_COMPARISON_FUNC_GREATER_EQUAL || e->scenePrepass));
        if(repeatable && s->nscene && (!count || shadow) && !g_gpWanted.load(std::memory_order_relaxed) && !CostRouting()){
            // Only pure shadow depth can commute across intervening records.
            const UINT window=shadow?s->nscene:1;
            for(UINT back=1;back<=window;++back){
            auto& last=s->scene[s->nscene-back];
            if(window>1 && last.e!=e)break;
            if(last.e==e && last.sig==sig && last.count==count &&
               untimed::covers(shadow,sig!=nullptr,count!=nullptr,last.groups,groups) &&
               untimed::repeat(shadow,last.limit==limit,sig!=nullptr,count!=nullptr,last.co==co && last.countBase==0) &&
               last.args==args && last.off==off &&
               last.roots.size()==s->gfx.args.size() &&
               std::equal(last.roots.begin(),last.roots.end(),s->gfx.args.begin(),RootArgEq)){
                if(!sig)last.groups=std::max(last.groups,groups);
                LOG_N(4,"Corner depth and vertex work reused inside packet");
                return true;
            }
            }
        }
        s->sceneCutout=cutout;
        if(s->nscene==s->scene.size())s->scene.emplace_back();
        auto& rec=s->scene[s->nscene++];
        rec.e=e;rec.label=s->label;rec.roots=s->gfx.args;rec.groups=groups;
        rec.sig=sig;rec.countBase=0;rec.args=args;rec.slot=s->sceneSlots;rec.limit=limit;s->sceneSlots+=limit;rec.off=off;rec.count=count;rec.co=co;
    }
    if(!defer && s->sceneSlots==sceneLimit)FlushScene(l,s);
    return true;
}

// Validate the entire range before recording its first draw. A partial
// submission must never fall back to executing the original range.
static bool QueueSceneRange(List* l,ClState* s,EmuPso* e,ID3D12CommandSignature* sig,
                            UINT limit,ID3D12Resource* args,UINT64 off,ID3D12Resource* count,UINT64 co){
    if(limit>1)sceneStats.multi.fetch_add(1,std::memory_order_relaxed);
    if(limit<=sceneLimit)return QueueScene(l,s,e,0,sig,limit,args,off,count,co);
    if(!args || !e->sceneMat || !e->sceneSig || !bins.indirect || !bins.scenePack)return false;
    const auto d=args->GetDesc();
    if(off>d.Width || limit>(d.Width-off)/16)return false;
    // Keep at least two records in each chunk, including a tail of 65.
    // No single-record shortcut may consume the unadjusted global counter.
    auto chunk=[](UINT left){return left==sceneLimit+1?sceneLimit-1:std::min(left,sceneLimit);};
    const UINT first=chunk(limit);
    // A long range needs a single source scan. Keep the 64-slot raster ABI:
    // each group owns an independent local count and starts numbering at 0.
    if(limit<=65535 && !g_gpWanted.load(std::memory_order_relaxed) && !CostRouting() &&
       (e->matRoot || e->sceneTargets==3 || !e->preRs || !PreIndirect(nullptr,s,e,sig,limit,args,off,count,co,true))){
        if(s->nscene)FlushScene(l,s);
        if(!QueueScene(l,s,e,0,sig,first,args,off,count,co,true))return false;
        const bool prev=t_inEmu;t_inEmu=true;
        auto old=s->cornerBound?s->cornerBound:s->pso;
        auto b=Transition(bins.args,D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        Barriers(l,1,&b);
        List* self=l;
        CL_ORIG(t_clSetComputeRootSignature,Hk_ClSetComputeRootSignature)(l,bins.gateRS);
        SetPso(l,bins.scenePack);
        UINT data[]={limit,0x80000000u,count?0u:~0u};
        auto va=args->GetGPUVirtualAddress()+off;
        CL_ORIG(t_clSetRoot[4],Hk_CSetCN)(l,0,3,data,0);
        CL_ORIG(t_clSetRoot[8],Hk_CSetSrv)(l,1,va);
        CL_ORIG(t_clSetRoot[8],Hk_CSetSrv)(l,2,count?count->GetGPUVirtualAddress()+co:va);
        CL_ORIG(t_clSetRoot[10],Hk_CSetUav)(l,3,bins.args->GetGPUVirtualAddress());
        l->Dispatch((limit+63)/64,1,1);
        b=Transition(bins.args,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);
        Barriers(l,1,&b);
        if(s->cmp.rs)BindAsCompute(l,s->cmp.rs,s->cmp);
        if(old)SetPso(l,old);
        for(UINT base=0;base<limit;){
            auto& rec=s->scene[0];
            rec.limit=chunk(limit-base);
            rec.off=off+16ull*base;
            s->nscene=1;s->sceneSlots=rec.limit;
            const UINT advance=rec.limit;
            FlushSceneImpl(l,s,base);
            base+=advance;
        }
        b=Transition(bins.args,D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT,D3D12_RESOURCE_STATE_COMMON);
        Barriers(l,1,&b);
        t_inEmu=prev;
        LOG_N(4,"Scene GPU multi-packet pack records=%u",limit);
        return true;
    }
    if(!QueueScene(l,s,e,0,sig,first,args,off,count,co))return false;
    for(UINT base=first;base<limit;){
        if(s->nscene)FlushScene(l,s);
        // Same immutable signature, buffers, PSO, targets and root layout.
        // Reuse storage after the preceding chunk has been recorded.
        const UINT size=chunk(limit-base);
        auto& r=s->scene[0];
        r.e=e;r.label=s->label;r.roots=s->gfx.args;r.groups=0;
        r.sig=sig;r.args=args;r.slot=0;r.limit=size;r.off=off+16ull*base;
        r.count=count;r.co=co;r.countBase=count?base:0;
        s->sceneCutout=false;s->nscene=1;s->sceneSlots=size;
        base+=size;
    }
    if(s->sceneSlots==sceneLimit)FlushScene(l,s);
    return true;
}
