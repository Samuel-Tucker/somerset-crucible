#define main historical_main
#include "rung1_cpu.cpp"
#undef main
#include <filesystem>
static void dump(const std::string& p,const std::vector<uint32_t>& a){std::ofstream f(p,std::ios::binary); f.write((const char*)a.data(),a.size()*4);if(!f)throw std::runtime_error("write failed");}
int main(int argc,char**argv){
 if(argc!=5)return 2;
 uint32_t seed=std::stoul(argv[1]),gens=std::stoul(argv[2]),pivot=std::stoul(argv[3]);std::string dir=argv[4];std::filesystem::create_directories(dir);
 SimState s;s.init(seed);uint64_t solves=0,trials=0,ts=0,tt=0;auto t0=std::chrono::steady_clock::now();
 for(uint32_t gen=0;gen<gens;++gen){step_generation(s,seed,gen,false,false,pivot,solves,trials);ts+=solves;tt+=trials;if(s.check_energy_drift())return 3;}
 dump(dir+"/genomes.u32",s.genomes);dump(dir+"/energy.u32",s.energy);dump(dir+"/mem.u32",s.mem);dump(dir+"/gscore.u32",s.gen_score);dump(dir+"/chemostat.u32",s.chemostat);dump(dir+"/gen_idx.u32",std::vector<uint32_t>(N_TILES,gens));dump(dir+"/tr_idx.u32",std::vector<uint32_t>(N_TILES,TRIALS_PER_GEN));
 double secs=std::chrono::duration<double>(std::chrono::steady_clock::now()-t0).count();
 std::ofstream f(dir+"/receipt.json");f<<"{\"source\":\"CPU\",\"seed\":"<<seed<<",\"gens\":"<<gens<<",\"pivot\":"<<pivot<<",\"n_organisms\":"<<N_ORG<<",\"solves\":"<<ts<<",\"pair_trials\":"<<tt<<",\"organism_ticks\":"<<tt*2<<",\"evolve_s\":"<<secs<<",\"max_energy_drift\":0,\"state_digest\":\"0x"<<std::hex<<s.compute_digest()<<"\"}\n";
}
