#include <poplar/Vertex.hpp>
#include "world_abi.h"
#include "settle_generated.h"
using namespace poplar;

template <class T,class V> static inline T readAt(const V &v,unsigned offset=0) {
    T value;
    __builtin_memcpy(&value,&v[offset],sizeof(value));
    return value;
}
template <class T,class V> static inline void writeAt(V &v,const T &value,unsigned offset=0) {
    __builtin_memcpy(&v[offset],&value,sizeof(value));
}

static inline unsigned balance(const bdvp8_tile &t) {
    unsigned sum=t.reservoir;
    for(unsigned i=0;i<6;++i) sum+=t.energy[i];
    return sum;
}
static inline unsigned distance(unsigned a,unsigned b) { return a>=b?a-b:b-a; }

class InitialiseWorldTile : public Vertex {
public:
    Input<Vector<unsigned>> config;
    Output<Vector<unsigned>> state;
    Output<unsigned> generation;
    Output<Vector<unsigned>> drift;
    unsigned id;
    bool compute() {
        auto cf=readAt<bdvp8_cfg>(config);
        bdvp8_tile t={};
        bdvp8_tile_init(&cf,&t,id);
        writeAt(state,t);
        *generation=0; drift[0]=0; drift[1]=0;
        return true;
    }
};
class MakeWorld : public Vertex {
public:
    Input<Vector<unsigned>> config;
    Input<unsigned> generation;
    Output<Vector<unsigned>> table;
    bool compute() {
        auto cf=readAt<bdvp8_cfg>(config);
        abi::World world={};
        unsigned regime=cf.regime_every_log2 ? *generation >> cf.regime_every_log2 : 0;
        bdvp8_world_build(&world.value,cf.seed,regime);
        writeAt(table,world);
        return true;
    }
};
class PairEpisodes : public MultiVertex {
public:
    Input<Vector<unsigned>> config, table, state;
    Input<unsigned> generation;
    Output<Vector<unsigned>> contributions;
    unsigned id;
    bool compute(unsigned sender) {
        auto cf=readAt<bdvp8_cfg>(config);
        auto world=readAt<abi::World>(table);
        auto t=readAt<bdvp8_tile>(state);
        bdvp8_scratch row={};
        unsigned gen=*generation;
        if(t.alive & (1u<<sender)) for(unsigned j=0;j<BDVP8_SLOTS;++j) {
            if(j==sender || !(t.alive & (1u<<j))) continue;
            auto e=bdvp8_episode(&cf,&world.value,bdvp8_k_at(&cf,gen),t.genome[sender],
                                 t.genome[j]+BDVP8_BANK,0,0,gen,id,8*sender+j,0,P_PLAY,0);
            row.credit[sender]+=e.credit; row.credit[j]+=e.credit;
            row.ops[sender]+=e.sops; row.ops[j]+=e.rops;
            row.chirp[sender]+=e.chirp; row.shockfail[j]+=e.shockfail;
            ++row.partners[sender]; ++row.partners[j];
            row.stages_exact+=e.exact; row.stages_scored+=e.scored;
        }
        writeAt(contributions,row,sender*abi::scratch);
        return true;
    }
};
class SettleAndOffer : public Vertex {
public:
    InOut<unsigned> drift;
    Input<Vector<unsigned>> config, contributions;
    InOut<Vector<unsigned>> state;
    Output<Vector<unsigned>> offer;
    Input<unsigned> generation;
    unsigned id;
    bool compute() {
        auto cf=readAt<bdvp8_cfg>(config);
        auto t=readAt<bdvp8_tile>(state);
        unsigned totals[abi::scratch]={};
        for(unsigned sender=0;sender<6;++sender)
            for(unsigned k=0;k<abi::scratch;++k) totals[k]+=contributions[sender*abi::scratch+k];
        bdvp8_scratch scratch;
        __builtin_memcpy(&scratch,totals,sizeof(scratch));
        bdvp8_offer out={};
        unsigned before=balance(t);
        settle_after_play(&cf,0,&t,0,*generation,id,&out,0,&scratch);
        writeAt(state,t);
        writeAt(offer,out);
        unsigned delta=distance(before,balance(t)+(out.valid?out.energy:0));
        if(delta>*drift) *drift=delta;
        return true;
    }
};
class ReceiveOffer : public Vertex {
public:
    unsigned id;
    InOut<unsigned> drift;
    Input<Vector<unsigned>> config, inbox;
    InOut<Vector<unsigned>> state;
    InOut<unsigned> generation;
    bool compute() {
        auto cf=readAt<bdvp8_cfg>(config);
        auto t=readAt<bdvp8_tile>(state);
        auto migrant=readAt<bdvp8_offer>(inbox);
        unsigned before=balance(t)+(migrant.valid?migrant.energy:0);
        bdvp8_tile_phaseB(&cf,&t,&migrant,0,0,*generation,id);
        writeAt(state,t);
        unsigned delta=distance(before,balance(t));
        if(delta>*drift) *drift=delta;
        ++*generation;
        return true;
    }
};
class SwapReceiver : public MultiVertex {
public:
    Input<Vector<unsigned>> foreign;
    InOut<Vector<unsigned>> state;
    bool compute(unsigned w) {
        constexpr unsigned bankWords=BDVP8_BANK/2;
        const unsigned off=(2*w+1)*bankWords;
        for(unsigned k=0;k<bankWords;++k) state[off+k]=foreign[off+k];
        return true;
    }
};
