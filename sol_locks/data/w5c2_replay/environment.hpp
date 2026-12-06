#pragma once
#include "pipe.hpp"
inline Gene target(){Rng r(0xf7385a21349ULL);Gene t{};for(auto&b:t)b=1+draw(r,255);return t;}
// Independent bit-index implementation of the environment, without solver calls.
inline Byte label(const Gene&t,int m,const Input&u){
 unsigned v=u.x;
 for(int j=0;j<8;++j)if(m>>j&1){
  int a=j,b=(j+1)%8;unsigned va=v>>a&1,vb=v>>b&1;
  v=(v&~((1u<<a)|(1u<<b)))|(va<<b)|(vb<<a);
  for(int k=0;k<6;++k)if(u.arg[j]>>k&1)v^=t[j*6+k];
 }
 return v;
}
