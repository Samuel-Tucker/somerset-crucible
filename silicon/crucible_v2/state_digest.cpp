#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "world_abi.h"
int main(int argc,char **argv) {
    if(argc!=4) return 2;
    FILE *cfg=fopen(argv[1],"rb"), *in=fopen(argv[2],"rb");
    if(!cfg||!in) return 3;
    bdvp8_cfg cf;
    if(fread(&cf,sizeof(cf),1,cfg)!=1 || fgetc(cfg)!=EOF) return 4;
    uint32_t gen=static_cast<uint32_t>(strtoul(argv[3],nullptr,10));
    uint64_t h=bdvp8_fnv_u32(BDVP8_FNV_OFFSET,BDVP8_SPEC_VERSION), energy=0;
    uint32_t cfgWords[abi::cfg]; memcpy(cfgWords,&cf,sizeof(cf));
    for(auto word:cfgWords) h=bdvp8_fnv_u32(h,word);
    h=bdvp8_fnv_u32(h,gen);
    uint32_t drift=0;
    for(unsigned t=0;t<BDVP8_N_TILES;++t) {
        bdvp8_tile tile; uint32_t tail[3];
        if(fread(&tile,sizeof(tile),1,in)!=1 || fread(tail,sizeof(tail),1,in)!=1 || tail[0]!=gen) return 5;
        h=bdvp8_digest_tile(h,&tile); energy+=tile.reservoir;
        for(unsigned w=0;w<6;++w) energy+=tile.energy[w];
        if(tail[1]>drift) drift=tail[1];
        if(tail[2]>drift) drift=tail[2];
    }
    if(fgetc(in)!=EOF || ferror(in)) return 6;
    printf("%016llx %llu %u\n",(unsigned long long)h,(unsigned long long)energy,drift);
}

