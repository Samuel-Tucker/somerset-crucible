#include <cstdint>
#include <cstddef>
#include <fstream>
#include <iomanip>
#include <stdexcept>
#include <string>
#include "world_abi.h"
#define main reference_cli_main
#include "frozen/bdvp8_cpu_ref.cpp"
#undef main

struct Case { const char *name; unsigned mode, gens, mute, meme; bool deep, funded; };
static const Case cases[]={
    {"canonical_1",1,1,0,0,false,false},
    {"default_10",1,10,0,0,false,false},
    {"default_100",1,100,0,0,false,false},
    {"default_250",1,250,0,0,false,false},
    {"default_500",1,500,0,0,false,false},
    {"meme2_1",1,1,0,2,false,false},
    {"meme2_10",1,10,0,2,false,false},
    {"meme2_100",1,100,0,2,false,false},
    {"canonical_20",1,20,0,2,false,false},
    {"muted_8",1,8,1,1,false,false},
    {"k8_regime",1,9,0,2,true,false},
    {"depth_transition",1,6,0,2,false,false},
    {"frozen_control",1,6,0,0,true,false},
    {"rq_isolated",4,64,0,2,true,true},
    {"rq_gateway",2,64,0,2,true,true},
    {"intact_partner",4,8,0,2,true,true},
    {"swapped_partner",3,8,0,2,true,true},
    {"open_gateway_control",4,64,0,2,true,true},
    {"open_gateway_migrate",2,64,0,2,true,true}
};

int main(int argc,char **argv) {
    std::ofstream plan("expected/plan.txt"),meta("expected-meta.tsv");
    bool justOpen=argc>1 && std::string(argv[1])=="--open-gateways";
    plan<<abi::cfg<<" "<<BDVP8_N_TILES*(abi::tile+3)<<" 9 "<<(justOpen?2:sizeof(cases)/sizeof(*cases))<<"\n";
    for(const auto &test:cases) {
        bool open=std::string(test.name).find("open_gateway_")==0;
        if(justOpen && !open) continue;
        auto cf=bdvp8_default_cfg(20261206u);
        if(std::string(test.name)=="depth_transition") {cf.seed=271828u;cf.k_early=4;cf.k_late=8;cf.k_switch_gen=2;cf.regime_every_log2=1;}
        if(std::string(test.name)=="frozen_control") cf.frozen=1;
        cf.mute=test.mute; cf.meme_mode=test.meme;
        if(test.deep){cf.k_switch_gen=0; cf.regime_every_log2=2;}
        if(test.funded){cf.MIG_LOG2=0; cf.THETA_MIG=80; cf.E_CHILD=24; cf.M_BASE=3; cf.THETA=180; cf.TAX=8;}
        if(open){cf.THETA=cf.CAP+1;cf.HAZ_LOG2=2;}
        std::string prefix=std::string("expected/")+test.name;
        std::ofstream init(prefix+".input",std::ios::binary);
        init.write(reinterpret_cast<const char*>(&cf),sizeof(cf)); init.close(); if(!init) return 2;
        plan<<test.name<<" "<<test.mode<<" "<<test.gens<<"\n";
        std::vector<bdvp8_tile> pop(BDVP8_N_TILES);
        std::vector<bdvp8_offer> offers(pop.size());
        for(unsigned i=0;i<pop.size();++i) bdvp8_tile_init(&cf,&pop[i],i);
        uint64_t initial=ledger(pop), liveEpisodes=0, liveStages=0, paidGateways=0;
        bdvp8_world world; bdvp8_scratch scratch;
        auto start=std::chrono::steady_clock::now();
        for(unsigned gen=0;gen<test.gens;++gen) {
            unsigned regime=cf.regime_every_log2?gen>>cf.regime_every_log2:0;
            bdvp8_world_build(&world,cf.seed,regime);
            if(test.mode==3 && gen+1==test.gens){
                for(unsigned t=0;t<1216;++t) for(unsigned w=0;w<6;++w)
                    for(unsigned codon=16;codon<32;++codon) std::swap(pop[t].genome[w][codon],pop[t+1216].genome[w][codon]);
            }
            uint64_t escrow=0;
            for(unsigned t=0;t<pop.size();++t) {
                unsigned n=bdvp8_popcount32(pop[t].alive);
                unsigned episodes=n*(n?n-1:0);
                liveEpisodes+=episodes; liveStages+=episodes*bdvp8_k_at(&cf,gen);
                bdvp8_tile_phaseA(&cf,&world,&pop[t],0,gen,t,&offers[t],0,&scratch);
                escrow+=offers[t].valid?offers[t].energy:0;
            }
            if(ledger(pop)+escrow!=initial) throw std::runtime_error("reference mid-generation energy drift");
            for(unsigned t=0;t<pop.size();++t){
                unsigned donor=bdvp8_donor_tile(t,gen);
                if(test.mode!=1) {
                    donor=(t<1216?0:1216)+((t%1216+1)%1216);
                    if(test.mode==2 && (gen+1)%64==0 && (t==0 || t==1216)){
                        donor=(donor+1216)%2432; paidGateways+=offers[donor].valid;
                    }
                }
                bdvp8_tile_phaseB(&cf,&pop[t],&offers[donor],0,0,gen,t);
            }
            if(ledger(pop)!=initial) throw std::runtime_error("reference closed-generation energy drift");
        }
        double secs=std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count();
        auto digest=digest_all(cf,pop,test.gens);
        std::ofstream out(prefix+".u32",std::ios::binary);
        uint32_t extra[3]={test.gens,0,0};
        uint64_t starved=0,births=0,memes=0,reverts=0;
        for(auto &t:pop) {
            out.write(reinterpret_cast<const char*>(&t),sizeof(t));
            out.write(reinterpret_cast<const char*>(extra),sizeof(extra));
            starved+=t.starved;births+=t.births;memes+=t.meme_up;reverts+=t.meme_revert;
        }
        out.close(); if(!out) return 3;
        meta<<test.name<<" "<<test.mode<<" "<<test.gens<<" "<<initial<<" "<<std::hex<<std::setfill('0')<<std::setw(16)<<digest<<std::dec<<" "
            <<std::setprecision(12)<<secs<<" "<<liveEpisodes<<" "<<liveStages<<" "<<paidGateways<<" "<<starved<<" "<<births<<" "<<memes<<" "<<reverts<<"\n";
    }
    std::ofstream abiFile("abi.json");
    abiFile<<"{\"config_words\":"<<abi::cfg<<",\"tile_words\":"<<abi::tile
           <<",\"world_bytes\":"<<sizeof(bdvp8_world)<<",\"scratch_bytes\":"<<sizeof(bdvp8_scratch)
           <<",\"offer_bytes\":"<<sizeof(bdvp8_offer)<<",\"energy_offset\":"<<offsetof(bdvp8_tile,energy)/4
           <<",\"reservoir_offset\":"<<offsetof(bdvp8_tile,reservoir)/4<<",\"version\":"<<BDVP8_SPEC_VERSION<<"}\n";
}

