#include "untimed.h"
#include <cassert>
#include <random>
int main(){
    using namespace untimed;
    assert(shade(32,2,true,false,true));
    assert(!shade(31,2,true,false,true));
    assert(!shade(32,1,true,false,true));
    assert(!shade(32,2,true,true,true));
    assert(!shade(32,2,false,false,true));
    assert(!shade(32,2,true,false,false));
    assert(!single(1,1,true,true));
    assert(!single(32,5,false,false));
    assert(single(32,5,true,false));
    assert(!repeat(false,true,true,true,true));
    assert(!repeat(true,true,true,true,false));
    assert(repeat(true,true,true,true,true));
    assert(covers(false,false,false,13,16));
    assert(!covers(false,false,false,16,13));
    assert(!covers(false,true,false,13,16));
    assert(!covers(false,false,true,13,16));
    std::mt19937 rng(1070);
    for(unsigned t=0;t<50000;++t){
        unsigned end=0,needed=0;
        unsigned words[16][4]={};
        const unsigned n=rng()%128;
        for(unsigned j=0;j<n;++j){
            unsigned tri=rng()%128,word=tri>>5,g=rng()%16;
            if((1u<<(tri&31))>words[g][word])end=std::max(end,3u*(tri+1));
            words[g][word]|=1u<<(tri&31);
            needed=std::max(needed,3*(tri+1));
        }
        assert(end<=384 && end==needed);
    }
}
