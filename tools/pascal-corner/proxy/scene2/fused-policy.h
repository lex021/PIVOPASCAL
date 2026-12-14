static bool FusedPacketEligible(const ClState* s,UINT n,bool enabled,bool learning){
    if(!enabled || learning || s->sceneCutout || !n || n>sceneLimit ||
       (s->visTargetCount!=3 && s->visTargetCount!=6))return false;
    for(UINT i=0;i<n;++i){
        auto e=s->scene[i].e;
        if(!e || !e->sceneFused || e->sceneTargets!=s->visTargetCount)return false;
    }
    return true;
}

