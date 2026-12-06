#define main historical_main
#include "rung1_cpu.cpp"
#undef main
static void load(const std::string&p,std::vector<uint32_t>&a){std::ifstream f(p,std::ios::binary);f.read((char*)a.data(),a.size()*4);if(!f)throw std::runtime_error(p);}
int main(int argc,char**argv){if(argc!=4)return 2;std::string dir=argv[1];uint32_t seed=std::stoul(argv[2]),gens=std::stoul(argv[3]);SimState s;load(dir+"/genomes.u32",s.genomes);load(dir+"/energy.u32",s.energy);load(dir+"/mem.u32",s.mem);load(dir+"/gscore.u32",s.gen_score);load(dir+"/chemostat.u32",s.chemostat);for(uint32_t mode=0;mode<3;mode++){auto r=evaluate_mode(s,seed,gens+1,(EvalMode)mode);std::cout<<std::setprecision(12)<<"{\"source\":\"CPU\",\"mode\":"<<mode<<",\"eval_gen\":"<<gens+1<<",\"solves\":"<<r.total_solves<<",\"pair_trials\":"<<r.total_trials<<",\"solve_rate\":"<<r.solve_rate<<",\"mi_cond_tile_bits\":"<<r.mi_cond_tile_bits<<",\"mean_chirp_popc\":"<<r.mean_chirp_popc<<",\"max_energy_drift\":"<<r.max_drift<<"}\n";}}
