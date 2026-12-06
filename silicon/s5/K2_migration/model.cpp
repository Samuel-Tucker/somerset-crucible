#include <cstdint>
#include <poplar/IPUModel.hpp>
#include <iomanip>
#include <iostream>
#include <sstream>
#define S5_MODEL
#include "graph.cpp"
#include "fixture.hpp"
using namespace ref;

int main(int argc,char**argv){
    if(argc!=2)return 2;
    int k=std::stoi(argv[1]);
    auto initial=fixture();
    const U epochs=k==1?20:8;
    IPUModel model("ipu1");model.numIPUs=2;model.tilesPerIPU=Half;auto device=model.createDevice();
    auto exe=build(device.getTarget(),k,"functional.gp",true);
    Engine engine(std::move(exe));engine.load(device);

    static_assert(sizeof(Row)==4*Words,"contiguous row");
    // Explicit flat buffers for the Poplar stream ABI.
    std::vector<U> input(initial.size()*Words),output(input.size());
    for(U i=0;i<initial.size();++i)std::copy(initial[i].begin(),initial[i].end(),input.begin()+i*Words);
    engine.connectStream("upload",input.data(),input.data()+input.size());
    engine.connectStream("dump",output.data(),output.data()+output.size());engine.run(0);
    Colony oracle(initial);
    uint64_t compared=0,diffs=0,drift=0,fnv=0;
    for(U n=0;n<epochs;++n){
        bool wide=n%2==0;oracle.advance(k,wide);engine.run(wide?3:1);engine.run(2);fnv=14695981039346656037ull;
        for(U i=0;i<initial.size();++i){
            auto p=output.data()+i*Words;
            drift+=std::abs((int64_t)p[Energy]+p[Reserve]-4096);
            for(U j=0;j<Words;++j){
                if(p[j]!=oracle.rows[i][j]&&!diffs)std::cerr<<"first diff epoch row word got expected: "<<n<<" "<<i<<" "<<j<<" "<<p[j]<<" "<<oracle.rows[i][j]<<"\n";
                diffs+=p[j]!=oracle.rows[i][j];++compared;
                for(U b=0;b<32;b+=8){fnv^=(p[j]>>b)&255;fnv*=1099511628211ull;}
            }
        }
        if(diffs||drift)break;
    }
    uint64_t immigrants=0,promotions=0,reverts=0,births=0,surviving=0,deaths=0,hits=0,adopted=0,shocks=0,lures=0;
    for(auto &r:oracle.rows){immigrants+=r[ChallEpoch];promotions+=r[Promotions];reverts+=r[Reverts];births+=r[Births];surviving+=bool(r[Energy]);deaths+=r[Deaths];hits+=r[Hits];adopted+=r[Adopted];shocks+=r[Surprises];lures+=r[Lures];}
    std::cout<<"{\"epochs\":"<<epochs<<",\"words_compared\":"<<compared<<",\"state_diffs\":"<<diffs<<",\"sum_abs_energy_drift\":"<<drift<<",\"fnv1a64_le\":\"0x"<<std::hex<<std::setw(16)<<std::setfill('0')<<fnv<<std::dec<<"\",\"transfers\":"<<oracle.transfers<<",\"skips\":"<<oracle.skips<<",\"adoptions\":"<<adopted<<",\"deaths\":"<<deaths<<",\"immigrants\":"<<immigrants<<",\"promotions\":"<<promotions<<",\"reverts\":"<<reverts<<",\"births\":"<<births<<",\"surviving\":"<<surviving<<",\"hits\":"<<hits<<",\"lures\":"<<lures<<",\"surprises\":"<<shocks<<"}\n";
    return !immigrants||diffs||drift||!births||(k==3&&!promotions)||(k==2&&!reverts)||!deaths||!hits||!lures||!shocks||(k==2&&(!adopted||!oracle.skips||!oracle.transfers));
}
