#include <cstdint>
#include <pva/pva.hpp>
#include <iostream>
#include <algorithm>
int main(){auto r=pva::openReport("pva/profile.pop");uint64_t mx=0,non=0,over=0,n=0;for(auto&t:r.compilation().tiles()){auto m=t.memory();mx=std::max(mx,(uint64_t)m.total().includingGaps());non=std::max(non,(uint64_t)m.nonInterleaved().includingGaps());over+=m.overflowed().includingGaps();n++;}std::cout<<"{\"tiles\":"<<n<<",\"max_total_bytes_including_gaps\":"<<mx<<",\"max_noninterleaved_bytes_including_gaps\":"<<non<<",\"overflow_bytes\":"<<over<<",\"source\":\"PVA_compile_report\"}\n";return over?1:0;}
