#pragma once
#include <atomic>
#include <cstdint>
#include <algorithm>
#include <cmath>

// Cost in microseconds per whole packet. Only the reporting thread writes
// costs. Recording threads use the last published winner, never wait on GPU.
namespace route {
enum Path : unsigned { Corner, Hybrid, Visibility };
constexpr unsigned capacity=8192, minSamples=6;
constexpr unsigned bit(unsigned i){return 1u<<i;}
struct Choice { unsigned path; int sample; };
struct Model {
    std::atomic<uint64_t> id{0};
    std::atomic<unsigned> calls{0}, winner{0};
    unsigned hits[3]{};
    double us[3]{};
    bool update(unsigned p,double time,bool material=false){
        if(p>2 || !(time>0 && time<50000))return false;
        const auto key=id.load(std::memory_order_acquire);
        if(!(key&bit(p)))return false;
        auto& avg=us[p];
        const unsigned n=++hits[p];
        // Clip isolated GPU stalls after the initial calibration.
        avg=n==1?time:avg+((n<=minSamples?time:std::clamp(time,avg*0.25,avg*4.0))-avg)/std::min(n,16u);
        unsigned old=winner.load(std::memory_order_relaxed),best=old;
        if(old>2)return false;
        for(unsigned i=0;i<3;i++)if(key&bit(i)){
            if(hits[i]<minSamples)return false;
            if(us[i]<us[best])best=i;
        }
        // Leaving compute must not require raster to beat it by 10% too.
        // Require a margin to enter compute and a smaller one to stay.
        if(material){
            const double margin=old==Visibility?1.03:1.10;
            best=us[Visibility]*margin+0.15<us[Corner]?Visibility:Corner;
            if(best==old)return false;
        }else if(best==old || us[best]*1.10+0.15>=us[old])return false;
        winner.store(best,std::memory_order_release);
        return true;
    }
};
static Model table[capacity],materials[capacity];
inline uint64_t mix(uint64_t a,uint64_t b){
    return (a^(b+0x9e3779b97f4a7c15ull+(a<<6)+(a>>2)))*0xbf58476d1ce4e5b9ull;
}
inline Choice choose(uint64_t hash,unsigned mask,unsigned fallback,bool material=false){
    if(!(mask&bit(fallback)))fallback=Corner;
    if((mask&(mask-1))==0)return {fallback,-1};
    const uint64_t key=(hash&~7ull)|mask;
    unsigned slot=unsigned((hash>>32)^hash)&(capacity-1);
    for(unsigned probe=0;probe<4;++probe,slot=(slot+1)&(capacity-1)){
        Model& m=material?materials[slot]:table[slot];
        uint64_t id=m.id.load(std::memory_order_acquire);
        if(!id && m.id.compare_exchange_strong(id,8ull)){
            m.winner.store(fallback,std::memory_order_relaxed);
            m.id.store(key,std::memory_order_release);
            id=key;
        }
        if(id!=key)continue;
        unsigned n=m.calls.fetch_add(1,std::memory_order_relaxed);
        unsigned p=m.winner.load(std::memory_order_acquire);
        if(material){
            // Default to the single raster pass. Balance paired samples,
            // then amortize exploration over long runs, including losing paths.
            unsigned interval=n<128?8:512;
            if(n%interval)return {p,-1};
            p=(n/interval)&1u ? Visibility : Corner;
            return {p,int(slot*4+p)};
        }
        // Probe with diminishing frequency. Decouple rotation from the frame.
        unsigned interval=n<192?8:128;
        if(n%interval)return {p,-1};
        p=(n/interval)%3;
        if(!(mask&bit(p)))p=fallback;
        return {p,int(slot*4+p)};
    }
    return {fallback,-1};
}
}
