#include <cstdint>
#include <iostream>
#include "island_ecology.h"
int main() {
    using namespace ecology;
    unsigned long long trials=0,deaths=0,replacements=0;
    for (unsigned e=0;e<34;e++) for (unsigned r=0;r<34;r++)
    for (unsigned c:{0u,1u,8u,32u,~0u}) for (unsigned reward:{0u,8u,~0u}) {
        Account a{e,r};
        auto s=settle(a,c,reward,16);
        if ((uint64_t)a.energy+a.reserve!=(uint64_t)e+r ||
            s.starved!=(e<=c) || s.replaced!=(s.starved && e+r>0) ||
            (s.starved && s.earned!=0)) return 1;
        ++trials; deaths+=s.starved; replacements+=s.replaced;
    }
    Account large{~0u,~0u-1};
    auto before=(uint64_t)large.energy+large.reserve;
    settle(large,~0u,~0u,16);
    if((uint64_t)large.energy+large.reserve!=before) return 2;
    unsigned sender[8]={},receiver[8]={};
    Packet packet{(3u<<29)|3,(5u<<29)|7};
    for(bool surprise:{false,true}) for(bool accepted:{false,true}){
        acceptPacket(surprise,accepted,packet,sender,receiver);
        for(unsigned i=0;i<8;++i)
            if(sender[i]!=(i==3 && surprise && accepted?packet.lo:0) ||
               receiver[i]!=(i==5 && surprise && accepted?packet.hi:0)) return 3;
    }
    std::cout<<"{\"scope\":\"template ecology only\",\"ledger_cases\":"<<trials
             <<",\"deaths\":"<<deaths<<",\"funded_replacements\":"<<replacements
             <<",\"max_energy_drift\":0,\"gate_combinations\":4}\n";
}
