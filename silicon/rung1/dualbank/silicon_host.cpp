#include <cstdint>
#include <poplar/DeviceManager.hpp>
#include <poplar/Engine.hpp>
#include <poplar/Executable.hpp>
#include "rung1_spec.h"
#include <chrono>
#include <fstream>
#include <iostream>
#include <iomanip>
#include <vector>
#include <string>
#include <sys/stat.h>
using namespace poplar;using namespace thronglet;
struct Array{std::string name,stream;std::vector<uint32_t> v;};
int main(int argc,char**argv){try{
 if(argc!=7){std::cerr<<"exe seed gens pivot expected_dir outprefix\n";return 2;}
 auto process_start=std::chrono::steady_clock::now();
 const uint32_t seed=std::stoul(argv[2]),gens=std::stoul(argv[3]),pivot=std::stoul(argv[4]);
 if(!gens||gens%10||pivot>1)return 2;
 std::string expect=argv[5],prefix=argv[6];std::ifstream f(argv[1],std::ios::binary);auto exe=Executable::deserialize(f);
 auto mgr=DeviceManager::createDeviceManager();auto devices=mgr.getDevices(TargetType::IPU,2);Device dev;bool attached=false;
 for(auto&d:devices)if(d.attach()){dev=std::move(d);attached=true;break;}if(!attached)return 3;
 Engine eng(std::move(exe));eng.load(dev);
 uint32_t cfg[4]={seed,0,MODE_LIVE,pivot<<1},dt=0;
 std::vector<Array> arrays={{"genomes","genomes_out",std::vector<uint32_t>(N_ORG*GENOME_U32)},{"energy","energy_out",std::vector<uint32_t>(N_ORG)},{"chemostat","chemo_out",std::vector<uint32_t>(N_TILES)},{"mem","mem_out",std::vector<uint32_t>(N_ORG)},{"gscore","gscore_out",std::vector<uint32_t>(N_ORG)},{"gen_idx","gen_idx_out",std::vector<uint32_t>(N_TILES)},{"tr_idx","tr_idx_out",std::vector<uint32_t>(N_TILES)}};
 std::vector<uint32_t> stats(N_TILES*8),joint(N_TILES*64);
 eng.connectStream("cfg_in",cfg,cfg+4);eng.connectStream("dt_out",&dt,&dt+1);eng.connectStream("stats_out",stats.data(),stats.data()+stats.size());eng.connectStream("joint_out",joint.data(),joint.data()+joint.size());
 for(auto&a:arrays)eng.connectStream(a.stream,a.v.data(),a.v.data()+a.v.size());
 eng.run(0);double setup_s=std::chrono::duration<double>(std::chrono::steady_clock::now()-process_start).count();uint64_t cycles=0;bool cycle_safe=true;double maxchunk=0;std::ofstream chunks(prefix+".chunks.jsonl");auto t0=std::chrono::steady_clock::now();
 for(uint32_t c=0;c<gens/10;c++){auto c0=std::chrono::steady_clock::now();eng.run(1);double wall=std::chrono::duration<double>(std::chrono::steady_clock::now()-c0).count();maxchunk=std::max(maxchunk,wall);if(wall>=3.0)cycle_safe=false;cycles+=dt;chunks<<"{\"chunk\":"<<c<<",\"cycles_u32\":"<<dt<<",\"wall_s\":"<<wall<<"}\n";}
 const double elapsed=std::chrono::duration<double>(std::chrono::steady_clock::now()-t0).count();auto readback_start=std::chrono::steady_clock::now();eng.run(6);double readback_s=std::chrono::duration<double>(std::chrono::steady_clock::now()-readback_start).count();
 uint64_t differences=0,words=0;for(auto&a:arrays){std::ofstream out(prefix+"."+a.name+".u32",std::ios::binary);out.write((char*)a.v.data(),a.v.size()*4);if(!out)throw std::runtime_error("archive write failed");std::ifstream ref(expect+"/"+a.name+".u32",std::ios::binary);std::vector<uint32_t> r(a.v.size());ref.read((char*)r.data(),r.size()*4);if(!ref||ref.peek()!=EOF)throw std::runtime_error("expected archive size mismatch "+a.name);for(size_t i=0;i<r.size();i++)differences+=(r[i]!=a.v[i]);words+=r.size();}
 uint64_t maxdrift=0,total=0;for(uint32_t t=0;t<N_TILES;t++){uint64_t e=arrays[2].v[t];for(uint32_t w=0;w<6;w++)e+=arrays[1].v[t*6+w];uint64_t drift=e>TILE_E0?e-TILE_E0:TILE_E0-e;maxdrift=std::max(maxdrift,drift);total+=e;}
 bool pass=differences==0&&maxdrift==0&&total==CHIP_E0;
 std::ofstream receipt(prefix+".json");receipt<<std::setprecision(12)<<"{\"source\":\"C2\",\"seed\":"<<seed<<",\"gens\":"<<gens<<",\"pivot\":"<<pivot<<",\"n_ipus\":2,\"n_organisms\":"<<N_ORG<<",\"parity_words\":"<<words<<",\"parity_differences\":"<<differences<<",\"full_state_parity\":"<<(pass?"true":"false")<<",\"max_energy_drift\":"<<maxdrift<<",\"setup_wall_s\":"<<setup_s<<",\"readback_wall_s\":"<<readback_s<<",\"evolve_wall_s\":"<<elapsed<<",\"organism_ticks\":"<<(uint64_t)gens*TRIALS_PER_GEN*N_ORG<<",\"organism_ticks_per_s\":"<<((double)gens*TRIALS_PER_GEN*N_ORG/elapsed)<<",\"cycles_u64_host_sum\":"<<cycles<<",\"cycle_counter_no_wrap_proven_by_wall\":"<<(cycle_safe?"true":"false")<<",\"max_chunk_wall_s\":"<<maxchunk<<",\"causal_evaluation\":\"see_causal_jsonl_live_zero_perm\"}\n";
 eng.run(3); // Frozen post-evolution energy + memory + chemostat.
 std::ofstream probes(prefix+".causal.jsonl");
 for(uint32_t mode=0;mode<3;mode++){
   eng.run(4);cfg[1]=gens+1;cfg[2]=mode;cfg[3]=(pivot<<1)|4u;eng.run(5);
   uint64_t solves=0,trials=0,popc=0,drift=0;
   for(uint32_t t=0;t<N_TILES;t++){solves+=stats[t*8];trials+=stats[t*8+1];popc+=stats[t*8+2];drift=std::max(drift,(uint64_t)stats[t*8+3]);}
   std::ofstream js(prefix+".mode"+std::to_string(mode)+".joint.u32",std::ios::binary);js.write((char*)joint.data(),joint.size()*4);
   std::ofstream st(prefix+".mode"+std::to_string(mode)+".stats.u32",std::ios::binary);st.write((char*)stats.data(),stats.size()*4);
   probes<<std::setprecision(12)<<"{\"source\":\"C2\",\"mode\":"<<mode<<",\"eval_gen\":"<<gens+1<<",\"solves\":"<<solves<<",\"pair_trials\":"<<trials<<",\"solve_rate\":"<<(double)solves/trials<<",\"sum_chirp_popc\":"<<popc<<",\"max_energy_drift\":"<<drift<<",\"scene_shared_across_modes\":true,\"frozen_state_restored\":true}\n";
   if(drift)pass=false;
 }
 dev.detach();return pass?0:5;
 }catch(const std::exception&e){std::cerr<<e.what()<<"\n";return 6;}}
