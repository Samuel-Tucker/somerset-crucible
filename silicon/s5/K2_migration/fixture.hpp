#pragma once
#include "ref.hpp"
namespace ref { inline std::vector<Row> fixture(U fee=2,U seedValue=20261206){U rand=seedValue;
    std::vector<Row> initial(Tiles*Workers);
    for(U i=0;i<initial.size();++i){
        auto &r=initial[i];
        auto next=[&](){rand=rand*1664525u+1013904223u;return rand;};
        for(U j=0;j<24;++j)r[j]=next();
        r[Random]=next();r[Rule]=next();r[Incumbent]=r[Cand]=r[Parent]=next();
        r[Incumbent]=initial[(i/Workers)*Workers][Incumbent];r[Comparator]=r[Rule];r[Energy]=i%5?321:1;r[Reserve]=4096-r[Energy];r[Upkeep]=fee;
    }
    // Deterministic sentinel: ensure both dispatch routes are exercised within eight epochs.
    // Search only a control seed for the branch-coverage fixture, never a fitness score.
    for(U seed=0;;++seed){
        U x=seed, fired=0;bool first=false;
        for(U n=1;n<=1024;++n){x=x*1664525u+1013904223u;if(n%128==0&&(bdvp8_mix32(x^0x9e3779b9u)&7)==0){++fired;if(n==128)first=true;}}
        if(fired>=2&&fired<8&&first){initial[0][Random]=seed;break;}
    }
    return initial;
}}
