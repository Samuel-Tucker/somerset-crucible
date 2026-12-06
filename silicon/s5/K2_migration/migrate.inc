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
