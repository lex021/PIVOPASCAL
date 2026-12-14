#include <initializer_list>
#include <cassert>
using UINT=unsigned;
constexpr UINT sceneLimit=64;
struct Pipeline { bool sceneFused; UINT sceneTargets; };
struct ClState{
    bool sceneCutout=false;
    UINT visTargetCount=6;
    struct Record { Pipeline* e; } scene[sceneLimit];
};
#include "fused-policy.h"
int main(){
    ClState s{};
    for(UINT targets:{3u,6u}){
        Pipeline ok{true,targets},missing{false,targets},wrong{true,9-targets};
        s.visTargetCount=targets;
        for(auto& r:s.scene)r.e=&ok;
        assert(!FusedPacketEligible(&s,0,true,false));
        for(UINT n=1;n<=64;++n){
            assert(FusedPacketEligible(&s,n,true,false));
            assert(!FusedPacketEligible(&s,n,false,false));
            assert(!FusedPacketEligible(&s,n,true,true));
            s.sceneCutout=true;
            assert(!FusedPacketEligible(&s,n,true,false));
            s.sceneCutout=false;
            for(UINT i=0;i<n;++i){
                for(auto bad:{&missing,&wrong}){
                    s.scene[i].e=bad;
                    assert(!FusedPacketEligible(&s,n,true,false));
                }
                s.scene[i].e=&ok;
            }
        }
    }
}
