#include <cstdint>
#include <cstdio>
#include <cassert>
#include "core.hpp"
#include "ref.hpp"
using namespace s5;
int main(){
    for(U c=0;c<65536;++c){
        for(U salt=0;salt<4;++salt){
            U packed=bdvp8_mix32(c^((salt+1)*0x632be59bu));uint8_t r[8];uint16_t ops[16]={};
            for(U j=0;j<8;++j)r[j]=reg(packed,j);
            ops[0]=c;bdvp8_run_bank(ops,r);U expected=0;
            for(U j=0;j<8;++j)expected|=U(r[j])<<(4*j);
            assert(codon(packed,c)==expected);
        }
    }
    // Fix all genomes to zero, run ordinary non-shock cues and change only the slot at delay 32.
    // Pick a stimulus on which toggling that bit changes exact-hit status.
    U age31=0,age32=0;
    for(U seed=1;seed<10000 && !age32;++seed){
        ref::Row r{};r[Upkeep]=2;r[Random]=seed;r[Energy]=100;r[Reserve]=3996;r[Paired]=1;r[Tick]=32;
        for(U age:{31u,32u}){
            r[Age]=age;auto a=r,b=r;
            a[Ring]=512;b[Ring]=768;
            solverTick<false>(a.data());solverTick<false>(b.data());
            if(age==31){assert(a[Hits]==b[Hits]);++age31;}else if(a[Hits]!=b[Hits])++age32;
        }
    }
    assert(age31&&age32);
    ref::Row s{};s[Shadow]=0;s[Live]=32;s[Energy]=100;s[Reserve]=3996;
    s[Shock]=1;applyMeme(s.data(),7,9);assert(!s[Adopted]);
    s[Shock]=3;s[Hits]=10;applyMeme(s.data(),7,9);assert(s[Adopted]==1&&s[Energy]==92&&s[Reserve]==4004);
    s[Trials]=10;s[Hits]=12;settleMeme(s.data());assert(s[Reverts]==1&&s[Macro]==0&&s[Macro+1]==0);
    s={};s[Incumbent]=4;s[Parent]=9;s[PendingBase]=4;s[ChallEpoch]=1;
    selectChallenge(s.data(),1u+(5u<<16),64,14,4);assert(s[Incumbent]==9&&s[Promotions]==1);
    selectChallenge(s.data(),0u+(9u<<16),64,11,9);assert(s[Incumbent]==9&&s[Promotions]==1);
    ref::Row vacant{};vacant[Paired]=1;vacant[Reserve]=4096;solverTick<false>(vacant.data());
    assert(!vacant[Energy]&&!vacant[Live]&&!vacant[Births]);
    vacant[Upkeep]=2;vacant[Paired]=0;vacant[Energy]=3;vacant[Reserve]=4093;solverTick<false>(vacant.data());solverTick<false>(vacant.data());
    assert(!vacant[Energy]&&vacant[Reserve]==4096&&vacant[Deaths]==1);
    std::printf("{\"isa_codon_vectors\":262144,\"lone_worker_starves\":true,\"H31_masks_oldest\":true,\"H32_changes_exact_hit\":true,\"stable_meme_rejected\":true,\"charged_and_reverted\":true,\"matched_promotion_and_stale_rejection\":true,\"vacant_slot_stays_dead\":true}\n");
}
