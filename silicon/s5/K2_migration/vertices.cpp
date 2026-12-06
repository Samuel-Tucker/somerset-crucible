#include <poplar/Vertex.hpp>
#include "core.hpp"
using namespace poplar;
using namespace s5;
class Prepare : public Vertex {
public:
    InOut<Vector<unsigned,VectorLayout::ONE_PTR>> state;
    bool compute(){
        U *rows=&state[0],best=0;
        for(U w=1;w<Workers;++w) if(rows[w*Words+Energy]>rows[best*Words+Energy]) best=w;
        U *parent=rows+best*Words;
        for(U w=0;w<Workers;++w){
            U *s=rows+w*Words;
            if(s[Energy]==0 && parent[Energy]>=192 && s[Reserve]>=192){
                for(U j=0;j<24;++j)s[j]=parent[j];
                U draw=lcg(s[Random]);s[Random]=draw;
                s[((draw>>16)*24)>>16]^=1u<<(draw>>27);
                s[Energy]=192;s[Reserve]-=192;++s[Births];
                s[Age]=s[Reg]=s[Receiver]=s[Progress]=s[Shadow]=0;
            }
        }
        // Snapshot a distinct living partner's receiver genes before all six workers start.
        for(U w=0;w<Workers;++w){
            U partner=w;
            for(U n=1;n<Workers;++n){
                U p=w+n;if(p>=Workers)p-=Workers;
                if(rows[p*Words+Energy]){partner=p;break;}
            }
            U *s=rows+w*Words;const U *other=rows+partner*Words;
            s[Paired]=U(partner!=w);
            for(U j=0;j<16;++j)s[Partner+j]=other[Rx+j];
        }
        return true;
    }
};

template<unsigned Generations,bool Challenger>
class Epoch : public MultiVertex {
public:
    InOut<Vector<unsigned,VectorLayout::ONE_PTR>> state;
    bool compute(unsigned worker) {
        U *s=&state[worker*Words];
        s[Trials]=s[Hits];s[Live]=0;
        if(KERNEL==3)s[CandidateHits]=s[ControlHits]=s[Comparable]=0;
        for(U i=0;i<Generations*K;++i) {
            if(Challenger) challengeTick(s); else solverTick<KERNEL==3>(s);
        }
        if(KERNEL==2) settleMeme(s);
        return true;
    }
};

#if KERNEL == 1
template class Epoch<1,false>;
#endif


#if KERNEL != 1
template class Epoch<16,false>;
#endif


#if KERNEL == 3
template class Epoch<16,true>;
#endif


template<unsigned Role> class Pack : public Vertex {
public:
    Input<Vector<unsigned,VectorLayout::ONE_PTR>> state;
    Output<Vector<unsigned,VectorLayout::ONE_PTR>> packet;
    bool compute() {
        const U *s=&state[0];
        if(Role==0) {
            U base=0, valid=0;
            for(U w=0;w<Workers;++w){
                U z=w*Words;
                if(state[z+Energy] && state[z+Shock]!=1){base=z;valid=1;break;}
            }
            U off=base+Macro+2*((s[Tick]>>7)&3);
            packet[0]=valid?state[off]:0;packet[1]=valid?state[off+1]:0;
        } else if(Role==1) {
            U win=0,base=0,n=0;
            for(U w=0;w<Workers;++w){
                win+=state[w*Words+CandidateHits];base+=state[w*Words+ControlHits];n+=state[w*Words+Comparable];
            }
            packet[0]=win|(base<<16);packet[1]=n;
        } else {
            U best=0;
            for(U w=1;w<Workers;++w) {
                U a=w*Words,b=best*Words;
                if(state[a+Hits]-state[a+Trials]+M*K-state[a+Live]<state[b+Hits]-state[b+Trials]+M*K-state[b+Live]) best=w;
            }
            packet[0]=state[best*Words+Cand];packet[1]=s[Incumbent];
        }
        return true;
    }
};

#if KERNEL == 2
template class Pack<0>;
#endif

#if KERNEL == 3
template class Pack<1>;
#endif

#if KERNEL == 3
template class Pack<2>;
#endif

#if KERNEL == 2
class Gate : public Vertex {
public:
    Input<unsigned> tag; Output<bool> due;
    bool compute(){*due=*tag!=1;return true;}
};
#endif
template<unsigned Role> class Receive : public MultiVertex {
public:
    InOut<Vector<unsigned,VectorLayout::ONE_PTR>> state;
    Input<Vector<unsigned,VectorLayout::ONE_PTR>> packet;
    Input<Vector<unsigned,VectorLayout::ONE_PTR>> emitted;
    bool compute(U w) {
        U *s=&state[w*Words];
        if(Role==0) applyMeme(s,packet[0],packet[1]);
        if(Role==1){s[Rule]=packet[0];s[Comparator]=packet[1];}
        if(Role==2) selectChallenge(s,packet[0],packet[1],emitted[0],emitted[1]);
        return true;
    }
};

#if KERNEL == 2
template class Receive<0>;
#endif

#if KERNEL == 3
template class Receive<1>;
#endif

#if KERNEL == 3
template class Receive<2>;
#endif


#if KERNEL == 2
class PackMigrant : public Vertex {
public:
    Input<Vector<unsigned,VectorLayout::ONE_PTR>> state;
    Output<Vector<unsigned,VectorLayout::ONE_PTR>> packet;
    bool compute(){
        U base=0,valid=0;
        for(U w=0;w<Workers;++w) {
            U p=w*Words;
            if(state[p+Energy]>=192 && state[p+Shock]!=1){base=p;valid=1;break;}
        }
        packet[0]=valid;
        for(U j=0;j<24;++j)packet[j+1]=state[base+j];
        return true;
    }
};
class ReceiveMigrant : public Vertex {
public:
    InOut<Vector<unsigned,VectorLayout::ONE_PTR>> state;
    Input<Vector<unsigned,VectorLayout::ONE_PTR>> packet;
    bool compute(){
        if(!packet[0])return true;
        for(U w=0;w<Workers;++w){
            U *s=&state[w*Words];
            if(s[Energy]||s[Reserve]<192)continue;
            for(U j=0;j<24;++j)s[j]=packet[j+1];
            s[Reserve]-=192;s[Energy]=192;
            s[Age]=s[Reg]=s[Receiver]=s[Progress]=s[Shadow]=0;
            ++s[ChallEpoch]; // Role-specific incoming lineage count in K2.
            break;
        }
        return true;
    }
};
#endif
