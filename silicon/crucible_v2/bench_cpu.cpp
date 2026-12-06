#define main frozen_reference_main
#include "frozen/bdvp8_cpu_ref.cpp"
#undef main
#include <algorithm>
#include <iomanip>
#include <iostream>
int main() {
    std::vector<double> times;
    uint64_t digest=0;
    for(unsigned i=0;i<6;++i) {
        auto start=std::chrono::steady_clock::now();
        if(run(20261206,1,0,0,true,&digest)) return 2;
        auto end=std::chrono::steady_clock::now();
        if(i) times.push_back(std::chrono::duration<double>(end-start).count());
    }
    std::cout<<std::setprecision(12)<<"{\"scope\":\"unmodified single-thread pinned CPU run, including init, ledger checks and digest\",\"warmups\":1,\"seconds\":[";
    for(unsigned i=0;i<times.size();++i) std::cout<<(i?",":"")<<times[i];
    std::sort(times.begin(),times.end());
    auto cfg=bdvp8_default_cfg(20261206u);
    auto median=times[times.size()/2];
    std::cout<<"],\"median_s\":"<<median<<",\"organism_generations_per_s\":"<<(2432.*6/median)
             <<",\"live_pair_stages_per_s\":"<<(2432.*6*5*bdvp8_k_at(&cfg,0)/median)<<",\"fnv1a64\":\""<<std::hex<<std::setw(16)<<std::setfill('0')<<digest<<"\"}\n";
}

