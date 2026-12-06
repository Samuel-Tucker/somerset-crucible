#pragma once
#include <array>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <map>
#include <numeric>
#include <random>
#include <stdexcept>
#include <vector>
using Byte=uint8_t;
using Rng=std::mt19937_64;
using Gene=std::array<Byte,48>;
using Pop=std::array<Gene,32>;
struct Input {Byte x; std::array<Byte,8> arg;};
inline int bits(unsigned x){return __builtin_popcount(x);}
inline void require(bool ok,const char*msg){if(!ok)throw std::runtime_error(msg);}
inline int draw(Rng&r,int n){return std::uniform_int_distribution<int>(0,n-1)(r);}
inline Input dense(Rng&r){Input u{};u.x=Byte(r());for(auto&a:u.arg)a=r()&63;return u;}
struct Wiring {
 std::array<std::array<Byte,256>,8> p{};
 Wiring(){for(int j=0;j<8;++j)for(int x=0;x<256;++x){
  int a=j,b=(j+1)%8;
  int d=((x>>a)^(x>>b))&1;
  p[j][x]=x^(d<<a)^(d<<b);
 }}
};
inline const Wiring wires;
inline Byte stage(const Gene&g,int mask,const std::array<Byte,8>&args,Byte x,int lo,int hi){
 for(int j=lo;j<hi;++j)if(mask&(1<<j)){
  x=wires.p[j][x]; unsigned active=args[j];
  while(active){int k=__builtin_ctz(active);x^=g[6*j+k];active&=active-1;}
 }
 return x;
}
inline Byte solve(const Gene&g,int mask,const Input&u){
 Byte chirp=stage(g,mask,u.arg,u.x,0,4);
 return stage(g,mask,u.arg,chirp,4,8);
}
inline std::string hexbytes(const Byte*p,int n){
 const char*s="0123456789abcdef";std::string out;
 for(int i=0;i<n;++i){out+=s[p[i]>>4];out+=s[p[i]&15];}return out;
}
inline Gene decode(const std::string&s){require(s.size()==96,"invalid genome");Gene g{};for(int i=0;i<48;++i)g[i]=std::stoul(s.substr(2*i,2),nullptr,16);return g;}
inline std::vector<int> masks(int lo,int hi){std::vector<int> v;for(int m=1;m<256;++m)if(bits(m)>=lo&&bits(m)<=hi)v.push_back(m);return v;}

