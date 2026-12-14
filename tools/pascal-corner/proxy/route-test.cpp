#include "route.h"
#include <cassert>
#include <thread>
#include <vector>
int main(){
    using namespace route;
    for(unsigned mask: {1u,3u,5u,7u}){
        auto key=mix(314,mask);
        for(int i=0;i<192;i++){
            auto c=choose(key,mask,Corner);
            assert(mask&bit(c.path));
            if(c.sample>=0)table[c.sample/4].update(c.path,30-10*c.path);
        }
        auto best=choose(key,mask,Corner);
        assert(best.path==((mask&4)?Visibility:(mask&2)?Hybrid:Corner));
    }
    Model material;material.id=bit(Corner)|bit(Visibility);
    material.winner=Corner;
    for(unsigned i=0;i<minSamples;i++){
        assert(!material.update(Corner,20,true));
        assert(material.update(Visibility,10,true)==(i+1==minSamples));
    }
    assert(material.winner==Visibility);
    for(int i=0;i<128;i++)material.update(Visibility,20,true);
    assert(material.winner==Corner);
    auto h=mix(901,142);
    for(unsigned i=0;i<2048;i++){
        auto c=choose(h,bit(Corner)|bit(Visibility),Corner,true);
        if(c.sample<0)assert(c.path==Corner);
        else materials[c.sample/4].update(c.path,c.path==Corner?10:50,true);
    }
    Model m; m.id=7;
    for(int i=0;i<20;i++){m.update(0,10);m.update(1,9.8);m.update(2,11);}
    assert(m.winner==Corner);
    assert(!m.update(2,NAN)&&!m.update(1,0)&&!m.update(0,51000));
    std::vector<std::thread> v;
    for(unsigned i=0;i<8;i++) v.emplace_back([=]{
        for(unsigned j=0;j<32768;j++){
            unsigned mask=1|((j+i)&6);
            auto c=choose(mix(j%10000,i%3),mask,Visibility);
            assert(mask&bit(c.path));
        }
    });
    for(auto& t:v)t.join();
}
