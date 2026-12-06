#pragma once
#include <chrono>
#include <cstdint>
#include <fstream>

#include <stdexcept>
#include <string>
#include <vector>
#include <poplar/Engine.hpp>

// All cases belong to one compiled graph with fixed stream dimensions. Program
// zero loads a fresh complete input. The named execution program advances the
// experiment. The readback program copies every state word to a D2H stream.
inline void capture(poplar::Engine &engine, const std::string &output) {
    std::ifstream plan("expected/plan.txt");
    size_t inputWords=0, stateWords=0, cases=0;
    unsigned readback=0;
    if(!(plan>>inputWords>>stateWords>>readback>>cases) ||
       !inputWords || !stateWords || !cases || !readback ||
       inputWords>64*1024*1024 || stateWords>64*1024*1024 || cases>256)
        throw std::runtime_error("invalid stream plan");
    std::vector<uint32_t> input(inputWords), state(stateWords);
    engine.connectStream("input",input.data(),input.data()+input.size());
    engine.connectStream("state",state.data(),state.data()+state.size());
    std::ofstream times(output+"/host-timings.tsv");
    times.exceptions(std::ios::badbit|std::ios::failbit);
    times<<"case\texecute_wall_s\n";
    std::string name;
    for(size_t i=0;i<cases;++i) {
        unsigned program=0,repeats=0;
        if(!(plan>>name>>program>>repeats) || name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-")!=std::string::npos ||
           program==0 || program>4 || readback!=9 || repeats==0 || repeats>65536)
            throw std::runtime_error("invalid case in stream plan");
        std::ifstream initial("expected/"+name+".input",std::ios::binary);
        initial.read(reinterpret_cast<char *>(input.data()),input.size()*sizeof(uint32_t));
        if(!initial || initial.peek()!=EOF) throw std::runtime_error("input size mismatch: "+name);
        engine.run(0);
        auto start=std::chrono::steady_clock::now();
        for(unsigned k=0;k<repeats;++k) {
            if(program==3 && k+1==repeats) engine.run(10);
            unsigned advance=program==1 ? 1+(k&7) : (program==2 && (k&63)==63 ? 12 : 11);
            engine.run(advance);
        }
        double wall=std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count();
        engine.run(readback);
        std::ofstream blob(output+"/"+name+".u32",std::ios::binary);
        blob.exceptions(std::ios::badbit|std::ios::failbit);
        blob.write(reinterpret_cast<const char *>(state.data()),sizeof(uint32_t)*state.size());
        blob.close();
        times<<name<<'\t'<<wall<<'\n';
    }
    if(plan>>name) throw std::runtime_error("trailing data in stream plan");
    times.close();
}

