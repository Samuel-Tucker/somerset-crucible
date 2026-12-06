#include <cstdint>
#include <fstream>
#include <iostream>
#include <poplar/Engine.hpp>
#include "world_abi.h"
#include "dual_ipu_redqueen_template.cpp"

using namespace poplar;
using namespace poplar::program;
using namespace redqueen;
Executable worldGraph(const Target &target,const char *codelets,bool model) {
    Graph graph(target);
    graph.addCodelets(codelets);
    auto rows=[&](unsigned width,const char *name) {
        auto tensor=graph.addVariable(UNSIGNED_INT,{tiles,width},name);
        for(unsigned t=0;t<tiles;++t) graph.setTileMapping(tensor[t],t);
        return tensor;
    };
    auto global=graph.addVariable(UNSIGNED_INT,{abi::cfg},"global_config");
    graph.setTileMapping(global,0);
    auto table=graph.addVariable(UNSIGNED_INT,{abi::world},"world_source");
    graph.setTileMapping(table,0);
    auto cfg=rows(abi::cfg,"config"), worlds=rows(abi::world,"world");
    auto states=rows(abi::tile,"state"), generation=rows(1,"generation"), drift=rows(2,"drift");
    auto contributions=rows(6*abi::scratch,"six_workers");
    auto offers=rows(abi::offer,"offers"), inbox=rows(abi::offer,"inbox");
    constexpr unsigned genomeWords=BDVP8_SLOTS*BDVP8_CODONS/2;
    auto foreign=rows(genomeWords,"assay_genomes");
    auto init=graph.addComputeSet("initialise"), make=graph.addComputeSet("environment");
    auto pairs=graph.addComputeSet("pair_episodes"), settle=graph.addComputeSet("settle_and_offer");
    auto receive=graph.addComputeSet("receive"), swap=graph.addComputeSet("swap_receivers");
    auto vertex=[&](ComputeSet cs,const char *name,unsigned t) {
        auto v=graph.addVertex(cs,name); graph.setTileMapping(v,t);
        if(model) graph.setPerfEstimate(v,100); // Functional-model placeholder, excluded from timing.
        return v;
    };
    auto source=vertex(make,"MakeWorld",0);
    graph.connect(source["config"],global);
    graph.connect(source["generation"],generation[0][0]); graph.connect(source["table"],table);
    for(unsigned t=0;t<tiles;++t) {
        auto a=vertex(init,"InitialiseWorldTile",t);
        graph.connect(a["config"],cfg[t]); graph.connect(a["state"],states[t]);
        graph.connect(a["generation"],generation[t][0]); graph.connect(a["drift"],drift[t]); graph.setInitialValue(a["id"],t);
        auto b=vertex(pairs,"PairEpisodes",t);
        graph.connect(b["config"],cfg[t]); graph.connect(b["state"],states[t]); graph.connect(b["table"],worlds[t]);
        graph.connect(b["generation"],generation[t][0]); graph.connect(b["contributions"],contributions[t]); graph.setInitialValue(b["id"],t);
        auto c=vertex(settle,"SettleAndOffer",t);
        graph.connect(c["config"],cfg[t]); graph.connect(c["state"],states[t]); graph.connect(c["generation"],generation[t][0]);
        graph.connect(c["contributions"],contributions[t]); graph.connect(c["offer"],offers[t]); graph.connect(c["drift"],drift[t][0]); graph.setInitialValue(c["id"],t);
        auto d=vertex(receive,"ReceiveOffer",t); graph.setInitialValue(d["id"],t);
        graph.connect(d["config"],cfg[t]); graph.connect(d["inbox"],inbox[t]); graph.connect(d["state"],states[t]);
        graph.connect(d["generation"],generation[t][0]); graph.connect(d["drift"],drift[t][1]);
        auto e=vertex(swap,"SwapReceiver",t);
        graph.connect(e["foreign"],foreign[t]); graph.connect(e["state"],states[t]);
    }
    auto input=graph.addHostToDeviceFIFO("input",UNSIGNED_INT,abi::cfg);
    auto readback=concat({states,generation,drift},1);
    auto output=graph.addDeviceToHostFIFO("state",UNSIGNED_INT,readback.numElements());
    Sequence load;
    load.add(Copy(input,global)); load.add(Copy(global.expand({0}).broadcast(tiles,0),cfg)); load.add(Execute(init));
    Sequence play;
    play.add(Execute(make)); play.add(Copy(table.expand({0}).broadcast(tiles,0),worlds));
    play.add(Execute(pairs)); play.add(Execute(settle));
    auto step=[&](unsigned epoch,bool rq,bool gateway) {
        std::vector<Tensor> lanes;
        for(unsigned t=0;t<tiles;++t) {
            unsigned dest=gateway && (t==0 || t==island) ? opposite(t) : t;
            unsigned donor=bdvp8_donor_tile(dest,epoch);
            if(rq) donor=next(dest);
            lanes.push_back(offers[donor].expand({0}));
        }
        Sequence seq; seq.add(play); seq.add(Copy(concat(lanes,0),inbox)); seq.add(Execute(receive));
        return seq;
    };
    std::vector<Program> progs{load};
    for(unsigned g=0;g<8;++g) progs.push_back(step(g,false,false));   // 1..8 frozen routing
    progs.push_back(Copy(readback,output));                           // 9 full state
    std::vector<Tensor> other;
    for(unsigned t=0;t<tiles;++t) other.push_back(states[opposite(t)].slice(0,genomeWords).expand({0}));
    Sequence assay; assay.add(Copy(concat(other,0),foreign)); assay.add(Execute(swap));
    progs.push_back(assay);                                           // 10 receiver-bank intervention
    progs.push_back(step(0,true,false));                              // 11 two independent 1216 rings
    progs.push_back(step(0,true,true));                               // 12 rare inter-IPU gateway exchange
    return compileGraph(graph,progs);
}
#ifndef WORLD_MODEL
int main() {
    auto exe=worldGraph(Target::createIPUTarget(2,"ipu1"),"world.gp",false);
    std::ofstream out("thronglet_v2_d2.popexe",std::ios::binary);
    out.exceptions(std::ios::failbit|std::ios::badbit); exe.serialize(out); out.close();
}
#endif
