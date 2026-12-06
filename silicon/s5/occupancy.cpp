#include "fixture.hpp"
#include <iostream>
using namespace ref;
int main(int argc,char**argv){
    U fee=argc>1?std::stoul(argv[1]):2u, seed=argc>2?std::stoul(argv[2]):20261206u;
    std::cout<<"kernel,generation,alive,live_stage_executions,scheduled_worker_stages,deaths,births\n";
    for(int k=1;k<=3;k++){
        Colony colony(fixture(fee,seed));uint64_t executed=0;
        U stride=k==1?1:16;
        for(U g=stride;g<=128;g+=stride){
            colony.advance(k);unsigned alive=0;uint64_t deaths=0,births=0;
            for(const auto &a:colony.rows){executed+=a[Live];alive+=bool(a[Energy]);deaths+=a[Deaths];births+=a[Births];}
            if(g%16==0)std::cout<<k<<","<<g<<","<<alive<<","<<executed<<","<<uint64_t(g)*8*Tiles*Workers<<","<<deaths<<","<<births<<"\n";
        }
    }
}
