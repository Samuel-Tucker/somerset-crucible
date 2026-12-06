#pragma once
#include "layout.hpp"
#include "training.hpp"
#include "upstream/bdvp8_c2_spec.h"
#include <algorithm>
#include <array>
#include <vector>
namespace ref {
using namespace s5;
using Row=std::array<U,Words>;
using Packet=std::array<U,2>;
inline U referenceBank(U packed,const Row &r,U base){
    uint8_t regs[8];uint16_t program[16];
    for(U j=0;j<8;j++)regs[j]=(packed>>(4*j))&15;
    for(U j=0;j<16;j+=4){
        U p=base+j/2;uint16_t first=r[p];
        if((first&0x800f)==0x8000)p=(base==Partner?Partner+8:Macro)+2*((first>>11)&3);
        for(U n=0;n<4;n++)program[j+n]=r[p+n/2]>>(16*(n%2));
    }
    bdvp8_run_bank(program,regs);
    U out=0;for(U j=0;j<8;j++)out|=U(regs[j])<<(4*j);
    return out;
}
inline void step(Row &r,bool mirror,bool comparison) {
    if(mirror)r[Rule]=r[Cand];
    U x=r[Random]*1664525u+1013904223u;r[Random]=x;
    U id=training[(uint64_t(x>>16)*192)/65536], a=id%16,b=id/16,phase=r[Tick]%8;
    U pos=r[Tick]%32,past=r[Age]>=32?r[Ring+pos]:0;
    U z=bdvp8_mix32(x^0x9e3779b9u);bool shocked=(z%8)==0;
    U bel=shocked?(((z>>8)%2)?3:0):1, gate=shocked?0:15;
    r[Shock]=bel;
    if(!r[Energy]||!r[Paired]){
        if(r[Energy]){U upkeep=std::min(r[Upkeep],r[Energy]);r[Energy]-=upkeep;r[Reserve]+=upkeep;if(!r[Energy])++r[Deaths];}
        ++r[Tick];return;
    }
    ++r[Live];
    U observed=bel==3?(z>>12)%16:(bel==0?0:a);
    auto inputs=[&](U saved,U hist,U n,U first,U second){
        U val=phase?(saved&0xfff00000u):0u;
        return val|(hist<<16)|(gate<<12)|(second<<8)|(first<<4)|n;
    };
    U tx=referenceBank(inputs(r[Reg],past%16,(z>>16)%16,observed,bel),r,Tx);
    U rx=referenceBank(inputs(r[Receiver],(past>>4)%16,(z>>20)%16,tx%16,b),r,Partner);
    auto answerFor=[&](U key){
        U memo=(past&512)?(((past>>8)^key)&1):0;
        return bdvp8_T0(a^(key%16),b^((key/16)%16))^((key/256)%16)^memo;
    };
    U y=rx%16,answer=shocked?0:answerFor(r[Rule]);bool hit=y==answer,lure=!hit&&y==b;
    if(comparison&&!shocked){++r[Comparable];r[CandidateHits]+=hit;r[ControlHits]+=y==answerFor(r[Comparator]);}
    if(!phase)r[Progress]=0;
    if(!hit)r[Progress]=1;
    bool vault=phase==7&&!r[Progress]&&r[Age]>=7;
    U reward=hit?8:(lure?3:bdvp8_pop4(~(y^answer)));if(vault)reward+=16;
    U cost=std::min(r[Upkeep],r[Energy]);r[Energy]-=cost;r[Reserve]+=cost;
    U won=std::min(reward,r[Reserve]);r[Reserve]-=won;r[Energy]+=won;
    ++r[Tick];++r[Age];r[Hits]+=hit;r[Lures]+=lure;r[Vaults]+=vault;r[Shock]=bel;r[Surprises]+=shocked;
    r[Reg]=tx;r[Receiver]=rx;
    r[Ring+pos]=(tx>>16)%16+16*((rx>>16)%16)+256*(a%2)+512*(!shocked);
    if(!r[Energy]){
        ++r[Deaths];r[Reg]=r[Receiver]=r[Age]=r[Progress]=0;
    }
}
inline void prepare(Row *r){
    unsigned richest=0;
    for(unsigned i=1;i<Workers;++i)if(r[i][Energy]>r[richest][Energy])richest=i;
    if(r[richest][Energy]>=192){
        for(unsigned i=0;i<Workers;++i)if(!r[i][Energy]&&r[i][Reserve]>=192){
            auto &child=r[i];std::copy_n(r[richest].begin(),24,child.begin());
            U draw=child[Random]*1664525u+1013904223u;child[Random]=draw;
            child[(uint64_t(draw>>16)*24)/65536]^=1u<<(draw/134217728);
            child[Energy]=192;child[Reserve]-=192;++child[Births];
            child[Age]=child[Reg]=child[Receiver]=child[Progress]=child[Shadow]=0;
        }
    }
    for(unsigned i=0;i<Workers;++i){
        unsigned p=(i+1)%Workers;
        while(p!=i&&!r[p][Energy])p=(p+1)%Workers;
        r[i][Paired]=p!=i;
        std::copy_n(r[p].begin()+Rx,16,r[i].begin()+Partner);
    }
}

struct Colony {
 std::vector<Row> rows; unsigned transfers=0,skips=0;
 explicit Colony(const std::vector<Row>& seed):rows(seed){}
 void advance(int k,bool migration=false) {
    std::vector<Packet> wire(Tiles);
    for(U t=0;t<Tiles;++t){
        auto *r=rows.data()+Workers*t;
        prepare(r);U fitness[Workers];
        U alt=0,base=0,num=0;
        for(U w=0;w<Workers;++w) {
            Row &a=r[w];a[Trials]=a[Hits];a[Live]=0;if(k==3)a[CandidateHits]=a[ControlHits]=a[Comparable]=0;
            for(U n=0;n<(k==1?8u:128u);++n)step(a,k==3&&t>=Half,k==3&&t<Half);
            fitness[w]=a[Hits]-a[Trials]+128-a[Live];alt+=a[CandidateHits];base+=a[ControlHits];num+=a[Comparable];
            if(k==2&&a[Shadow]){
                U off=Macro+a[Shadow]-1;
                if(!a[Live]||uint64_t(a[Hits]-a[Trials])*a[OldLive]<uint64_t(a[OldHits])*a[Live]){
                    ++a[Reverts];a[off]=a[OldLo];a[off+1]=a[OldHi];
                }
                a[Shadow]=0;
            }
        }
        U i=2*((r[0][Tick]/128)%4);
        if(k==2){for(U w=0;w<Workers;++w)if(r[w][Energy]&&r[w][Shock]!=1){wire[t]={r[w][Macro+i],r[w][Macro+i+1]};break;}}
        if(k==3&&t<Half)wire[t]={alt+65536*base,num};
        if(k==3&&t>=Half)wire[t]={r[std::min_element(fitness,fitness+Workers)-fitness][Cand],r[0][Incumbent]};
    }
    if(k==1)return;
    if(k==2 && rows.front()[Shock]==1){++skips;return;}
    ++transfers;
    for(U src=0;src<Tiles;++src){
        U dst=k==3?(src<Half?src+Half:src-Half):(src%Half==0?src+Half-1:src-1);
        auto msg=wire[src];
        for(U w=0;w<Workers;++w){
            auto &r=rows[dst*Workers+w];
            if(k==2){
                U off=2*((r[Tick]/128)%4);
                if(r[Shock]!=1&&r[Energy]>8&&r[Live]&&(msg[0]||msg[1])&&(msg[0]!=r[Macro+off]||msg[1]!=r[Macro+off+1])){
                    r[Shadow]=off+1;r[OldLo]=r[Macro+off];r[OldHi]=r[Macro+off+1];
                    r[OldHits]=r[Hits]-r[Trials];r[OldLive]=r[Live];r[Reserve]+=8;r[Energy]-=8;
                    ++r[Adopted];r[Macro+off]=msg[0];r[Macro+off+1]=msg[1];
                }
            }else if(dst<Half){r[Rule]=msg[0];r[Comparator]=msg[1];}
            else{
                if(r[ChallEpoch]&&msg[1]&&r[PendingBase]==r[Incumbent]&&(msg[0]%65536)<(msg[0]/65536)){
                    r[Incumbent]=r[Parent];++r[Promotions];
                }
                r[Parent]=wire[dst][0];r[PendingBase]=wire[dst][1];r[Cand]=r[Incumbent]^(1u<<(((r[Random]>>28)*12)/16));++r[ChallEpoch];
            }
        }
    }
    if(migration){
        struct Export { bool valid=false;std::array<U,24> inherited{}; };
        std::vector<Export> exports(Tiles);
        for(U src=0;src<Tiles;++src)for(U w=0;w<Workers;++w){
            auto &r=rows[src*Workers+w];
            if(r[Energy]<192||r[Shock]==1)continue;
            exports[src].valid=true;std::copy_n(r.begin(),24,exports[src].inherited.begin());break;
        }
        for(U dst=0;dst<Tiles;++dst){
            U src=dst+1;if(src==Half||src==Tiles)src-=Half;
            if(!exports[src].valid)continue;
            for(U w=0;w<Workers;++w){
                auto &r=rows[dst*Workers+w];
                if(!r[Energy]&&r[Reserve]>=192){
                    std::copy(exports[src].inherited.begin(),exports[src].inherited.end(),r.begin());
                    r[Energy]=192;r[Reserve]-=192;
                    r[Age]=r[Reg]=r[Receiver]=r[Progress]=r[Shadow]=0;++r[ChallEpoch];break;
                }
            }
        }
    }


 }
};
}
