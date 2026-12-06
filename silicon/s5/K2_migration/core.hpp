#pragma once
#include "isa.hpp"
#include "training.hpp"
namespace s5 {
inline U selectWord(U yes,U no,U pred) { return no ^ ((no^yes) & (0u-pred)); }
inline U lcg(U x) { return x*1664525u+1013904223u; }
inline U noise(U x){
    x^=x>>16;x*=0x7feb352du;x^=x>>15;x*=0x846ca68bu;return x^(x>>16);
}
inline U law(U key,U a,U b,U past){
    U left=a^(key&15),right=b^((key>>4)&15);
    U delayed=((past>>8)^key)&(past>>9)&1;
    return (left&right)^rotate4(left,1)^((key>>8)&15)^delayed;
}
template<bool Compare> inline void solverTick(U *s) {
    const U x=s[Random]=lcg(s[Random]),tick=s[Tick],phase=tick&7,age=s[Age];
    const U key=s[Rule], id=training[((x>>16)*192u)>>16], a=id&15,b=id>>4;
    const U z=noise(x^0x9e3779b9u);
    const U shock=U((z&7)==0),bel=choose(3*((z>>8)&1),1,shock);
    const U gate=choose(0,15,shock), seen=choose(choose((z>>12)&15,0,bel==3),a,shock);
    s[Shock]=bel;
    if(!s[Energy] || !s[Paired]){
        U cost=choose(s[Upkeep],s[Energy],s[Energy]>=s[Upkeep]);
        s[Deaths]+=U(s[Energy]!=0)&U(s[Energy]==cost);
        s[Energy]-=cost;s[Reserve]+=cost;++s[Tick];return;
    }
    ++s[Live];
    const U slot=tick&31, past=s[Ring+slot]&(0u-U(age>=32));
    const U keep=0xfff00000u & (0u-U(phase!=0));
    const U sr=bank((s[Reg]&keep)|((past&15)<<16)|(gate<<12)|(bel<<8)|(seen<<4)|((z>>16)&15),s+Tx,s+Macro);
    const U rr=bank((s[Receiver]&keep)|(past&240)<<12|(gate<<12)|(b<<8)|((sr&15)<<4)|((z>>20)&15),s+Partner,s+Partner+8);
    const U target=law(key,a,b,past)&gate;
    const U y=rr&15, hit=U(y==target),lure=(hit^1)&U(y==b);
    if(Compare){
        s[Comparable]+=1-shock;s[CandidateHits]+=hit&(1-shock);
        s[ControlHits]+=U(y==law(s[Comparator],a,b,past))&(1-shock);
    }
    const U failed=(s[Progress]&U(phase!=0))|(hit^1);
    const U vault=(failed^1)&U(phase==7)&U(age>=7);
    U match=(~(y^target))&15;
    U partial=(match&1)+((match>>1)&1)+((match>>2)&1)+(match>>3);
    const U wanted=choose(8,choose(3,partial,lure),hit)+vault*16;
    const U fee=choose(s[Upkeep],s[Energy],s[Energy]>=s[Upkeep]),pool=s[Reserve]+fee;
    const U payout=choose(wanted,pool,pool>=wanted),balance=s[Energy]-fee+payout;
    const U dead=U(balance==0);
    // An empty slot stays dead until Prepare finds a separate living parent.
    s[Energy]=balance;s[Reserve]=pool-payout;s[Deaths]+=dead;
    s[Tick]=tick+1;s[Hits]+=hit;s[Lures]+=lure;s[Vaults]+=vault;
    s[Age]=(age+1)&(0u-(dead^1));s[Reg]=sr&(0u-(dead^1));s[Receiver]=rr&(0u-(dead^1));
    s[Progress]=failed&(dead^1);s[Shock]=bel;s[Surprises]+=shock;
    s[Ring+slot]=((sr>>16)&15)|((rr>>12)&240)|((a&1)<<8)|((shock^1)<<9);

}
inline void challengeTick(U *s) {
    // A challenger is an evolving lock genome. A mirror solver trials the candidate locally.
    s[Rule]=s[Cand]; solverTick<false>(s);
}
inline void settleMeme(U *s){
    if(!s[Shadow])return;
    U off=s[Shadow]-1;
    if(!s[Live] || (s[Hits]-s[Trials])*s[OldLive]<s[OldHits]*s[Live]){
        s[Macro+off]=s[OldLo];s[Macro+off+1]=s[OldHi];++s[Reverts];
    }
    s[Shadow]=0;
}
inline void applyMeme(U *s,U low,U high) {
    U off=2*((s[Tick]>>7)&3);
    if(s[Shock]==1 || s[Energy]<=8 || !s[Live] || !(low|high))return;
    if(s[Macro+off]==low && s[Macro+off+1]==high)return;
    s[OldLo]=s[Macro+off];s[OldHi]=s[Macro+off+1];s[Shadow]=off+1;
    s[OldHits]=s[Hits]-s[Trials];s[OldLive]=s[Live];s[Energy]-=8;s[Reserve]+=8;
    s[Macro+off]=low;s[Macro+off+1]=high;++s[Adopted];
}
inline void selectChallenge(U *s,U counts,U trials,U emitted,U baseline){
    U accept=U((counts&65535)<(counts>>16)) & U(trials!=0) & U(s[ChallEpoch]!=0)
             & U(s[PendingBase]==s[Incumbent]);
    s[Incumbent]=selectWord(s[Parent],s[Incumbent],accept);s[Promotions]+=accept;
    s[Parent]=emitted;s[PendingBase]=baseline;
    s[Cand]=s[Incumbent]^(1u<<(((s[Random]>>28)*12)>>4));++s[ChallEpoch];
}
}
