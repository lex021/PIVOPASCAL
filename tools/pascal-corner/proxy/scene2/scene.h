// Scene-wide visibility, scoped to consecutive compatible draws of one graphics list.
// R32_UINT: [draw:7][group:17][primitive+1:8]. Limit to 64 draws, group
// IDs come from a one-dimensional DispatchMesh (<=65535 groups). Zero means empty.
// VISGROUP only carries the extra bits to the two PSs. Geometry addressing still
// uses the original instance ID. Do not shift the actual base instance.
static constexpr UINT sceneLimit=64;
struct SceneTotals{
    std::atomic<UINT64> packets{0},records{0},ranges{0},indirect{0},counted{0},single{0};
};
static SceneTotals sceneStats;
#include "../stage3/live.h"
#include "../stage4/dispatch.h"
static route::Choice SceneRoute(ClState* s,UINT n,UINT slots){
    const auto& first=s->scene[0];
    const bool singleID=slots==1 && !first.sig && first.groups>=512 && first.e->sceneMat;
    const bool visibility=(slots>1 || singleID) && !s->sceneCutout;
    unsigned fallback=visibility?route::Visibility:route::Corner;
    if(!CostRouting() || !g_gp.on.load(std::memory_order_acquire))return {fallback,-1};
    unsigned mask=1u|(visibility?route::bit(route::Visibility):0u);
    bool hybrid=n<=8 || (s->sceneCutout && n<=16);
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
static void FlushScene(List* l,ClState* s){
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
    auto run=[&](const ClState::SceneRecord& r){
        if(r.limit>1)ei(l,r.e->sceneSig,r.limit,bins.args,20ull*r.slot,r.count,r.co);
        else if(r.sig)ei(l,r.sig,1,r.args,r.off,r.count,r.co);
        else draw(l,r.e->cornerVerts,r.groups,0,0);
    };
    UINT indirect=0,counted=0;
    for(UINT i=0;i<n;++i){if(s->scene[i].sig)indirect+=s->scene[i].limit;counted+=s->scene[i].count!=nullptr;}
    if(g_cornerSync.load(std::memory_order_relaxed)>=(indirect?1:2)){
        auto barrier=UavBarrier(nullptr);Barriers(l,1,&barrier);
    }
    const std::vector<RootArg>* prev=&s->gfx.args;
    const auto choice=SceneRoute(s,n,slots);
    const bool learning=CostRouting() && g_gp.on.load(std::memory_order_acquire);
    const UINT sample=learning?RouteBegin(l,s,choice):~0u;
    bool valid=true;
    if((learning || s->sceneCutout) && choice.path!=route::Visibility){
        // Original draw order and count buffers. No intermediate ID surface
        // or material replay. Only adjacent uncounted, identical state can join.
        ID3D12PipelineState* current=nullptr;
        auto gp=GpBegin(l,s,s->scene[0].label,kGpMesh,true);
        UINT joined=0;
        for(UINT i=0;i<n;){
            auto& rec=s->scene[i];auto e=rec.e;
            s->label=rec.label;
            ApplyGfxArgs(l,rec.roots,prev);
            if(current!=e->corner){SetPso(l,e->corner);current=e->corner;}
            bool done=false;
            if(choice.path==route::Hybrid){
                s->gfx.args.swap(rec.roots);
                done=rec.sig?PreIndirect(l,s,e,rec.sig,rec.limit,rec.args,rec.off,rec.count,rec.co):PreCorner(l,s,e,rec.groups);
                s->gfx.args.swap(rec.roots);
                if(!done)valid=false;
            }
            UINT j=i+1;
            if(!done){
                UINT span=rec.limit;
                if(choice.path==route::Corner && rec.sig && !rec.count && !s->sceneCutout){
                    while(j<n && CanJoin(rec,s->scene[j],span)){span+=s->scene[j++].limit;++joined;}
                }
                if(rec.sig)ei(l,rec.sig,span,rec.args,rec.off,rec.count,rec.co);
                else draw(l,e->cornerVerts,rec.groups,0,0);
            }
            prev=&rec.roots;
            i=j;
        }
        GpEnd(l,gp);
        if(joined)LOG_N(8,"Corner: joined %u adjacent indirect ranges",joined);
    }else if(slots==1 && !learning){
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
        // around all ranges, and issue one ExecuteIndirect per original range.
        if(slots>n){
            auto gate=GpBegin(l,s,g_gp.lblBatch,GateTime,true);
            auto b=Transition(bins.args,D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
            Barriers(l,1,&b);
            CL_ORIG(t_clSetComputeRootSignature,Hk_ClSetComputeRootSignature)(l,bins.gateRS);
            SetPso(l,bins.scenePack);
            CL_ORIG(t_clSetRoot[10],Hk_CSetUav)(l,3,bins.args->GetGPUVirtualAddress());
            for(UINT j=0;j<n;++j){
                auto& r=s->scene[j];if(r.limit==1)continue;
                // Adjacent draw-only arguments have identical output stride. Keep
                // all count-clipped ranges independent and replay roots in order.
                UINT span=r.limit;
                if(!r.count)while(j+1<n){
                    auto& next=s->scene[j+1];
                    if(!route::joinPack(r.off,r.slot,span,next.off,next.slot,next.limit,
                            next.args==r.args,next.count!=nullptr))break;
                    span+=next.limit;++j;
                }
                UINT data[]={span,r.slot,UINT(r.count!=nullptr)};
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
        auto vp=s->ras.vp[0];
        rect.right=std::min(rect.right,LONG(vp.Width)+LONG(vp.Width>LONG(vp.Width)));
        rect.bottom=std::min(rect.bottom,LONG(vp.Height)+LONG(vp.Height>LONG(vp.Height)));
        auto barrier=Transition(v.ids,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
        const float black[4]={};
        using Clear=void(STDMETHODCALLTYPE*)(List*,D3D12_CPU_DESCRIPTOR_HANDLE,const FLOAT*,UINT,const D3D12_RECT*);
        // Only the ID pass mutates depth/stencil. Both passes preserve submission
        // order, so equal-depth ties resolve to the final actually accepted ID.
        bool tiled=false,filtered=meshletReady.load() && slots>=meshlet.threshold;
        for(UINT j=0;filtered && j<n;++j)filtered=s->scene[j].e->cullSrv>=0;
        auto replay=[&](bool ids){
            ID3D12PipelineState* current=nullptr;
            for(UINT i=0;i<n;++i){
                auto& r=s->scene[i];
                auto p=ids?r.e->sceneId:r.e->sceneMat;
                if(current!=p){SetPso(l,p);current=p;}
                ApplyGfxArgs(l,r.roots,prev);prev=&r.roots;
                if(!ids && !i && r.e->cullSrv>=0)CL_ORIG(t_clSetRoot[9],Hk_GSetSrv)(l,r.e->cullSrv,meshlet.data->GetGPUVirtualAddress());
                if(!ids && i && r.e->cullSrv>=0 && s->scene[i-1].e->cullSrv<0)CL_ORIG(t_clSetRoot[9],Hk_GSetSrv)(l,r.e->cullSrv,meshlet.data->GetGPUVirtualAddress());
                UINT c[3]={r.slot<<17,UINT(!ids && filtered),0};set(l,r.e->sceneOff,3,c,0);
                bool useCS=!ids && realMaterials.ready && r.e->matRoot;
                auto stamp=useCS?~0u:GpBegin(l,s,r.label,ids?IdTime:MaterialTime,true);
                // Scene IDs already account for count clipping and all depth/stencil tests.
                // Each new instance limit is max(visible group)+1, preserving SV_InstanceID.
                auto issue=[&](){if(!ids && tiled){
                    if(r.limit>1)ei(l,r.e->sceneSig,r.limit,bins.indices,20ull*r.slot,r.count,r.co);
                    else ei(l,bins.tileSig,1,bins.indices,20ull*r.slot+4,nullptr,0);
                }else run(r);};
                if(useCS){RunMaterial(l,s,r,issue);current=nullptr;}
                else issue();
                GpEnd(l,stamp);
            }
        };
        auto total=GpBegin(l,s,g_gp.lblBatch,kGpMesh,true);
        Barriers(l,1,&barrier);
        ((Clear)OrigFor(t_gen[48],l))(l,v.handle,black,1,&rect);
        bind(l,1,&v.handle,TRUE,&ds);
        replay(true);
        bind(l,s->visTargetCount,&rt,TRUE,&ds);
        tiled=MaterialTiles(l,s,rect,slots,filtered);
        filtered=filtered && tiled;
        if(!tiled){
            std::swap(barrier.Transition.StateBefore,barrier.Transition.StateAfter);
            Barriers(l,1,&barrier);
        }
        replay(false);
        if(tiled){
            auto b=Transition(bins.indices,D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT,D3D12_RESOURCE_STATE_COMMON);
            Barriers(l,1,&b);
        }
        if(slots>n){
            auto b=Transition(bins.args,D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT,D3D12_RESOURCE_STATE_COMMON);
            Barriers(l,1,&b);
        }
        GpEnd(l,total);
        UINT zero[3]={};set(l,s->scene[0].e->sceneOff,3,zero,0);
        auto num=sceneStats.packets.fetch_add(1,std::memory_order_relaxed)+1;
        auto draws=sceneStats.records.fetch_add(slots,std::memory_order_relaxed)+slots;
        sceneStats.ranges.fetch_add(n,std::memory_order_relaxed);
        sceneStats.indirect.fetch_add(indirect,std::memory_order_relaxed);
        sceneStats.counted.fetch_add(counted,std::memory_order_relaxed);
        if(!(num&(num-1)) || !(num%8192))Log("Scene visibility packets=%llu maxRecords=%llu ranges=%llu indirectSlots=%llu countedRanges=%llu single=%llu clears=%llu lastRanges=%u",num,draws,sceneStats.ranges.load(),sceneStats.indirect.load(),sceneStats.counted.load(),sceneStats.single.load(),num,n);
    }
    RouteEnd(l,sample,valid?-1:3);
    ApplyGfxArgs(l,s->gfx.args,prev);
    if(old)SetPso(l,old);
    if(topology && s->topo!=D3D_PRIMITIVE_TOPOLOGY_UNDEFINED)
        CL_ORIG(t_clIASetPrimitiveTopology,Hk_ClIASetPrimitiveTopology)(l,s->topo);
    s->label=savedLabel;
    t_inEmu=was;
}
static bool QueueScene(List* l,ClState* s,EmuPso* e,UINT groups,ID3D12CommandSignature* sig,
                       UINT limit,ID3D12Resource* args,UINT64 off,ID3D12Resource* count,UINT64 co){
    const bool cutout=!e->sceneMat && e->cutoutBatch && e->routeClass!=4 && e->preRs &&
        SceneEnabled() && CostRouting() && s->visTargetCount==3 &&
        (limit==1 || (sig && e->mapCS && bins.indirect));
    if(t_inEmu || s->npend || s->visibilityBlocked || !s->visTargetsValid || !s->visBound ||
       !s->visDS || !s->visRT || (!cutout && s->visTargetCount!=e->sceneTargets) || s->gfx.rs!=e->rs ||
       (!cutout && (!e->sceneId || !e->sceneMat || e->sceneOff<0)) || e->cornerVerts!=384 ||
       s->ras.nvp!=1 || s->ras.nsc!=1 || !limit || limit>sceneLimit ||
       (!sig && (!groups || groups>65535 || limit!=1)) || l->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT)return false;
    const auto& vp=s->ras.vp[0];const auto& r=s->ras.sc[0];
    if(vp.TopLeftX!=0 || vp.TopLeftY!=0 || !(vp.Width>0 && vp.Height>0) ||
       vp.Width>visWidth || vp.Height>visHeight || vp.MinDepth>=vp.MaxDepth ||
       r.left<0 || r.top<0 || r.right>LONG(visWidth) || r.bottom>LONG(visHeight) ||
       r.left>=r.right || r.top>=r.bottom || r.left>=vp.Width || r.top>=vp.Height)return false;
    if(sig){
        // Only LARP's unadorned {384, groups, 0, 0} draw. Never split a
        // counted range into independent draws using the same count.
        if(!args)return false;
        if(limit>1){
            auto readable=[](ID3D12Resource* b){return !(b->GetDesc().Flags&D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE) && b->GetGPUVirtualAddress();};
            if((!cutout && (!e->sceneSig || !bins.scenePack)) || !bins.indirect || !readable(args) || (count&&!readable(count)))return false;
        }
        UINT tag=0,z=sizeof(tag);
        if(FAILED(sig->GetPrivateData(preDrawTag,&z,&tag)) || tag!=16)return false;
        auto valid=[](ID3D12Resource* b,UINT64 off,UINT bytes){
            auto d=b->GetDesc();return d.Dimension==D3D12_RESOURCE_DIMENSION_BUFFER &&
                !(off&3) && off<=d.Width && bytes<=d.Width-off;
        };
        if(!valid(args,off,16*limit) || (count && !valid(count,co,4)))return false;
    }
    if(s->nscene){
        auto first=s->scene[0].e;
        if(s->sceneCutout!=cutout || (cutout && first!=e) || s->sceneSlots+limit>sceneLimit || first->sceneMask!=e->sceneMask ||
           first->sceneReverse!=e->sceneReverse || first->rs!=e->rs)FlushScene(l,s);
    }
    {
        s->sceneCutout=cutout;
        if(s->nscene==s->scene.size())s->scene.emplace_back();
        auto& rec=s->scene[s->nscene++];
        rec.e=e;rec.label=s->label;rec.roots=s->gfx.args;rec.groups=groups;
        rec.sig=sig;rec.args=args;rec.slot=s->sceneSlots;rec.limit=limit;s->sceneSlots+=limit;rec.off=off;rec.count=count;rec.co=co;
    }
    if(s->sceneSlots==sceneLimit)FlushScene(l,s);
    return true;
}
