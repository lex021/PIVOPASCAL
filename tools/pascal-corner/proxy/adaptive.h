#pragma once
static bool AdaptiveVisibility(){
    static const bool active=[](){
        char v[8]={};
        return GetEnvironmentVariableA("LARP_VISIBILITY_ADAPTIVE",v,sizeof(v))!=1||v[0]!='0';
    }();
    return active;
}
// IDs differ between the converted Corner variants and the original hybrid shaders.
static unsigned GeometryClass(const std::string& ms,const std::string& ps){
    if(ps=="9acd0137cc7bf263d1b8dc3395be8433"&&(ms=="78b00115d3769362345f9a28fbd0b96e"||ms=="ae397d01ca1c82c49eeb2f628834a115"))return 1;
    if(ps=="eca78b5425087753e5827ccda99bd65a"&&(ms=="62c97b842526bd40d335206e5366d44d"||ms=="9758b90032d9974fd54c5392912edf4a"))return 2;
    if(ps=="52a4aaae34be58fb4df6428dd183b87e"&&(ms=="7695bb55caca3c62e3d04ef2929a4d8a"||ms=="957648872da35fc81f0b99d1b967ad67"))return 3;
    if(ps=="e4d672e3afc6f929989c62da9a55d4f5"&&(ms=="41ef05410ee3dd736960acc90a405e22"||ms=="49b7c1c3e84af71e5ea49cf28f25edfb"||ms=="9f032c60b6d2a2f60f58c5b1ef608fee"))return 4;
    return 0;
}
// Capacity is only an upper bound. Never pay for clearing the ID surface
// and drawing twice just because a GPU argument is unavailable to the CPU.
static inline bool UseMaterialIDs(unsigned kind,unsigned indices,unsigned long long pixels){
    if(!indices||indices==~0u||kind==4||!pixels)return false;
    return 1ull*indices*(kind==3?3u:4u)>=pixels;
}
