#include <pva/pva.hpp>
#include <algorithm>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <numeric>
template<class V> long long peak(const V &v){return v.empty()?-1:(long long)*std::max_element(v.begin(),v.end());}
template<class V> unsigned long long sum(const V &v){return std::accumulate(v.begin(),v.end(),0ull);}
int main(int argc,char**argv){
 if(argc!=2)return 2;
 auto report=pva::openReport(argv[1]);auto comp=report.compilation();
 std::ofstream tiles("tiles.csv"),steps("exchange.csv");
 tiles<<"tile,total_including_gaps,overflow,stack,vertex_code,shared_code,control_code,internal_exchange_code,global_exchange_code,host_exchange_code,variable,vertex_instance,vertex_field,message,global_message\n";
 unsigned t=0;
 for(auto &tile:comp.tiles()){
    auto m=tile.memory();
    tiles<<t++<<","<<m.total().includingGaps()<<","<<m.overflowed().includingGaps();
    for(auto category:{m.category().stack(),m.category().vertexCode(),m.category().sharedCodeStorage(),m.category().controlCode(),m.category().internalExchangeCode(),m.category().globalExchangeCode(),m.category().hostExchangeCode(),m.category().variable(),m.category().vertexInstanceState(),m.category().vertexFieldData(),m.category().message(),m.category().globalMessage()})tiles<<","<<category.total();
    tiles<<"\n";
 }
 steps<<"id,type,name,peak_estimated_cycles,sent_bytes_sum,received_bytes_sum,peak_exchange_cycles,peak_sync_cycles\n";
 unsigned i=0;
 for(auto p:comp.programs()){
    auto g=std::dynamic_pointer_cast<pva::GlobalExchangeProgram>(p);
    auto d=std::dynamic_pointer_cast<pva::DoExchangeProgram>(p);
    if(g||d){
        steps<<i<<","<<(g?"global":"internal")<<","<<std::quoted(p->name())<<",";
        if(g)steps<<peak(g->estimatedCyclesByTile())<<","<<sum(g->bytesSentByTile())<<","<<sum(g->bytesReceivedByTile())<<","<<peak(g->exchangeCyclesByTile())<<","<<peak(g->syncCyclesByTile());
        if(d)steps<<peak(d->estimatedCyclesByTile())<<","<<sum(d->bytesSentByTile())<<","<<sum(d->bytesReceivedByTile())<<",-1,-1";
        steps<<"\n";
    }
    i++;
 }
 return !(tiles.good()&&steps.good()&&t==2432);
}
