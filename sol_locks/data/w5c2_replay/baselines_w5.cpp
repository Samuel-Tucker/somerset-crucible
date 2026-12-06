// W5-C2 seed-independent shortcut baselines on the W5-C2 sealed bank (same input construction as observe.cpp).
// Run once, after the bank is opened; no access to any trained genome.
#include "environment.hpp"
#include <functional>
#include <sstream>
#include <set>
#include <cstdio>
using Pred=std::function<Byte(int,const Input&)>;
struct Panel{int mask;std::vector<Input> u;std::vector<Byte> y;};
Panel panel(int m,int n,Rng&r,const Gene&t){ // identical draw order to W4-M2 observe.cpp (shuffle stream unused here)
 Panel p{m,{},{}};std::array<int,256> xs;std::iota(xs.begin(),xs.end(),0);std::shuffle(xs.begin(),xs.end(),r);
 for(int i=0;i<n;++i){Input u=dense(r);u.x=xs[i];p.u.push_back(u);p.y.push_back(label(t,m,u));}return p;}
std::vector<Input> basis(){std::vector<Input> v(57);for(int i=0;i<8;++i)v[1+i].x=1<<i;
 for(int i=0;i<48;++i)v[9+i].arg[i/6]=1<<(i%6);return v;}
struct Score{double byte,whole;};
Score score(const std::vector<Panel>&ps,const Gene&t,const Pred&f){
 auto bs=basis();long hit=0,tot=0;int whole=0;
 for(auto&p:ps){bool ok=true;for(auto&u:bs)ok&=f(p.mask,u)==label(t,p.mask,u);
  int h=0;for(size_t n=0;n<p.u.size();++n)h+=f(p.mask,p.u[n])==p.y[n];
  hit+=h;tot+=p.u.size();ok&=h==(int)p.u.size();whole+=ok;}
 return {100.*hit/tot,100.*whole/ps.size()};}
// ---- least squares (ridge) via Cholesky, features built from (mask,input)
struct Linear{int F;bool inter;std::vector<double> w; // F x 8
 std::vector<double> feat(int m,const Input&u)const{std::vector<double> f;f.push_back(1);
  std::vector<double> base;for(int i=0;i<8;++i)base.push_back(u.x>>i&1);
  for(int j=0;j<8;++j)for(int k=0;k<6;++k)base.push_back(u.arg[j]>>k&1);
  for(double v:base)f.push_back(v);for(int j=0;j<8;++j)f.push_back(m>>j&1);
  if(inter)for(int j=0;j<8;++j)for(double v:base)f.push_back((m>>j&1)*v);return f;}
 void fit(const std::vector<std::pair<int,Input>>&xs,const std::vector<Byte>&ys){
  F=feat(0,Input{}).size();std::vector<double> A(F*F,0),B(F*8,0);
  for(size_t s=0;s<xs.size();++s){auto f=feat(xs[s].first,xs[s].second);
   for(int a=0;a<F;++a)if(f[a]!=0){for(int b=0;b<F;++b)A[a*F+b]+=f[a]*f[b];for(int o=0;o<8;++o)B[a*8+o]+=f[a]*(ys[s]>>o&1);}}
  for(int a=0;a<F;++a)A[a*F+a]+=1e-3;
  for(int j=0;j<F;++j){double s=A[j*F+j];for(int k=0;k<j;++k)s-=A[j*F+k]*A[j*F+k];A[j*F+j]=std::sqrt(s);
   for(int i=j+1;i<F;++i){double v=A[i*F+j];for(int k=0;k<j;++k)v-=A[i*F+k]*A[j*F+k];A[i*F+j]=v/A[j*F+j];}}
  w.assign(F*8,0);for(int o=0;o<8;++o){std::vector<double> z(F);
   for(int i=0;i<F;++i){double v=B[i*8+o];for(int k=0;k<i;++k)v-=A[i*F+k]*z[k];z[i]=v/A[i*F+i];}
   for(int i=F-1;i>=0;--i){double v=z[i];for(int k=i+1;k<F;++k)v-=A[k*F+i]*w[k*8+o];w[i*8+o]=v/A[i*F+i];}}}
 Byte operator()(int m,const Input&u)const{auto f=feat(m,u);Byte y=0;
  for(int o=0;o<8;++o){double s=0;for(int a=0;a<F;++a)s+=f[a]*w[a*8+o];y|=(s>.5)<<o;}return y;}
};
int main(){
 Gene t=target();std::ifstream bank("sealed.bank");uint64_t br,sr;bank>>br>>sr;Rng rr(br);int m;std::vector<Panel> sealed;
 while(bank>>m)sealed.push_back(panel(m,256,rr,t));require(sealed.size()==64,"bank");
 std::vector<std::pair<std::string,Score>> out;auto add=[&](std::string n,Score s){out.push_back({n,s});
  std::fprintf(stderr,"%-58s byte %8.4f%%  whole %8.4f%%\n",n.c_str(),s.byte,s.whole);};
 // 1. Naive static predictors
 Gene zero{};add("wiring_only_zero_operands",score(sealed,t,[&](int mm,const Input&u){return solve(zero,mm,u);}));
 add("identity_y_equals_x",score(sealed,t,[](int,const Input&u){return u.x;}));
 add("public_permutation_of_x_only",score(sealed,t,[&](int mm,const Input&u){Input v=u;v.arg.fill(0);return solve(zero,mm,v);}));
 // 2. Cheating constant upper bound: best single byte per sealed world chosen with sealed labels
 {long hit=0,tot=0;for(auto&p:sealed){std::array<int,256> c{};for(Byte y:p.y)++c[y];hit+=*std::max_element(c.begin(),c.end());tot+=256;}
  add("ORACLE_best_constant_per_world_uses_sealed_labels",{100.*hit/tot,0.});}
 // 3. Lookup: perfect memorisation of training-support worlds, applied to nearest trained world
 add("lookup_nearest_trained_world_true_oracle",score(sealed,t,[&](int mm,const Input&u){int s=0,c=0;
  for(int j=0;j<8&&c<4;++j)if(mm>>j&1){s|=1<<j;++c;}return label(t,s,u);}));
 {long hit=0,tot=0;for(auto&p:sealed){int best=0;for(int s:masks(4,4))if((s&p.mask)==s){int h=0;
   for(int n=0;n<256;++n)h+=label(t,s,p.u[n])==p.y[n];best=std::max(best,h);}hit+=best;tot+=256;}
  add("ORACLE_best_trained_submask_lookup_uses_sealed_labels",{100.*hit/tot,0.});}
 // 4. Best-linear regressors fitted on training-support worlds (masks of popcount 1-4) with oracle labels
 {Rng r(777);std::vector<std::pair<int,Input>> xs;std::vector<Byte> ys;for(int w:masks(1,4))for(int n=0;n<512;++n){Input u=dense(r);xs.push_back({w,u});ys.push_back(label(t,w,u));}
  for(bool inter:{false,true}){Linear L;L.inter=inter;L.fit(xs,ys);
   // in-sample sanity
   long h=0;for(size_t s=0;s<xs.size();++s)h+=L(xs[s].first,xs[s].second)==ys[s];
   std::fprintf(stderr,"  linear inter=%d train exact %.4f%%\n",inter,100.*h/xs.size());
   add(inter?"best_linear_ridge_mask_interactions_513":"best_linear_ridge_65",score(sealed,t,L));}}
 // 5. Analytic, grammar-aware identification from training-support oracle queries (no evolution)
 {Gene g{};int queries=0;for(int j=0;j<8;++j){int other=(j+3)%8,mm=(1<<j)|(1<<other);
   for(int k=0;k<6;++k){Input a{},b{};b.arg[j]=1<<k;Byte d=label(t,mm,a)^label(t,mm,b);queries+=2;
    // undo transport through later clauses (inverse permutations, applied last-first); transpositions are involutions
    for(int l=7;l>j;--l)if(mm>>l&1)d=wires.p[l][d];g[6*j+k]=d;}}
  require(g==t,"identification");std::fprintf(stderr,"  analytic identification used %d oracle queries on depth-2 training worlds\n",queries);
  add("ANALYTIC_grammar_identification_from_training_worlds",score(sealed,t,[&](int mm,const Input&u){return solve(g,mm,u);}));}
 std::printf("{\n");for(size_t i=0;i<out.size();++i)std::printf(" \"%s\": {\"exact_byte_pct\": %.6f, \"whole_map_pct\": %.6f}%s\n",
  out[i].first.c_str(),out[i].second.byte,out[i].second.whole,i+1<out.size()?",":"");std::printf("}\n");
}
