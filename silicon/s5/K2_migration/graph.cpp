#include <poplar/Engine.hpp>
#include <poplar/Program.hpp>
#include <fstream>
#include <stdexcept>
#include "layout.hpp"
using namespace poplar;
using namespace poplar::program;
using namespace s5;

Executable build(const Target &target,int k,const char *gp,bool model=false) {
    Graph g(target); g.addCodelets(gp);
    auto rows=[&](U n,const char *name){
        auto x=g.addVariable(UNSIGNED_INT,{Tiles,n},name);
        for(U t=0;t<Tiles;t++) g.setTileMapping(x[t],t);
        return x;
    };
    auto state=rows(Workers*Words,"organisms");
    auto upload=g.addHostToDeviceFIFO("upload",UNSIGNED_INT,state.numElements());
    auto dump=g.addDeviceToHostFIFO("dump",UNSIGNED_INT,state.numElements());
    auto work=g.addComputeSet("local_epoch");
    auto place=[&](ComputeSet cs,std::string name,U t){
        auto v=g.addVertex(cs,name);g.setTileMapping(v,t);
        if(model) g.setPerfEstimate(v,1);
        return v;
    };
    auto prepare=g.addComputeSet("local_births_and_pairing");
    for(U t=0;t<Tiles;t++) {
        auto prep=place(prepare,"Prepare",t);g.connect(prep["state"],state[t]);
        std::string cls=k==1?"Epoch<1,false>":(k==3 && t>=Half?"Epoch<16,true>":"Epoch<16,false>");
        auto v=place(work,cls,t);
        g.connect(v["state"],state[t]);
    }
    Sequence migrationEpoch;Sequence epoch;epoch.add(Execute(prepare));epoch.add(Execute(work));
    if(k!=1) {
        auto tx=rows(2,"tx64"),rx=rows(2,"rx64");
        auto pack=g.addComputeSet("pack_descriptor"),apply=g.addComputeSet("apply_descriptor");
        std::vector<Tensor> peers;
        for(U t=0;t<Tiles;t++){
            U role=k==2?0:1+U(t>=Half);
            auto p=place(pack,"Pack<"+std::to_string(role)+">",t);
            g.connect(p["state"],state[t]);g.connect(p["packet"],tx[t]);
            auto v=place(apply,"Receive<"+std::to_string(role)+">",t);
            g.connect(v["state"],state[t]);g.connect(v["packet"],rx[t]);g.connect(v["emitted"],tx[t]);
            U src=k==2?(t/Half*Half+(t+1)%Half):(t+Half)%Tiles;
            peers.push_back(tx[src].expand({0}));
        }
        epoch.add(Execute(pack));
        Sequence traffic;
        traffic.add(Copy(concat(peers),rx,false,k==2?"island_ring64":"paired_ipu64"));
        traffic.add(Execute(apply));
        if(k==2){
            auto cs=g.addComputeSet("sentinel_surprise");
            auto gate=place(cs,"Gate",0); auto due=g.addVariable(BOOL,{},"trigger");
            g.setTileMapping(due,0);g.connect(gate["tag"],state[0][Shock]);g.connect(gate["due"],due);
                        Sequence wideTraffic;
            auto offer=rows(25,"migrant_genome"), mail=rows(25,"migrant_inbox");
            auto post=g.addComputeSet("post_migrant"),arrive=g.addComputeSet("admit_migrant");
            std::vector<Tensor> route;
            for(U t=0;t<Tiles;++t){
                auto p=place(post,"PackMigrant",t),a=place(arrive,"ReceiveMigrant",t);
                g.connect(p["state"],state[t]);g.connect(p["packet"],offer[t]);
                g.connect(a["state"],state[t]);g.connect(a["packet"],mail[t]);
                route.push_back(offer[t/Half*Half+(t+1)%Half].expand({0}));
            }
            wideTraffic.add(Execute(post));
            wideTraffic.add(Copy(concat(route),mail,false,"live_migrant_ring"));
            wideTraffic.add(Execute(arrive));
            Sequence optionalTraffic;optionalTraffic.add(traffic);optionalTraffic.add(wideTraffic);
            migrationEpoch.add(Execute(prepare));migrationEpoch.add(Execute(work));migrationEpoch.add(Execute(pack));migrationEpoch.add(Execute(cs));migrationEpoch.add(If(due,optionalTraffic,Sequence{}));

            epoch.add(Execute(cs));epoch.add(If(due,traffic,Sequence{}));
        }else epoch.add(traffic);
    }
    return compileGraph(g,{Copy(upload,state),epoch,Copy(state,dump),migrationEpoch});
}
#ifndef S5_MODEL
int main(int argc,char**argv){
    if(argc!=2) return 2;
    auto exe=build(Target::createIPUTarget(2,"ipu1"),std::stoi(argv[1]),"kernel.gp");
    std::ofstream out("kernel.popexe",std::ios::binary);exe.serialize(out);out.close();return !out.good();
}
#endif
