// W5-C2 observer. Adapted from W4-M2 observe.cpp. Differences: training support = all masks of popcount 1-4
// (162 worlds, matching the depth-1..4 curriculum), label-shuffle null uses a derangement (no fixed points),
// support-panel exact-byte by depth is logged for every epoch/arm (S lines).
#include "environment.hpp"
#include <set>
#include <sstream>
using Epoch=std::array<Pop,3>;
using Family=std::array<Epoch,5>;
const std::array<int,5> epochs{0,1000,10000,50000,100000};
Family load(int seed){
 Family p{};std::ifstream f("train_"+std::to_string(seed)+".txt");std::string line;
 std::set<std::array<int,3>> ids;bool done=false;while(std::getline(f,line)){if(line.rfind("U ",0)==0)done=true;
  if(line.rfind("P ",0)==0){
  std::istringstream s(line.substr(2));int gen,a,i;std::string h;s>>gen>>a>>i>>h;
  auto e=std::find(epochs.begin(),epochs.end(),gen)-epochs.begin();
  require(e<5&&a>=0&&a<3&&i>=0&&i<32&&ids.insert({int(e),a,i}).second,"snapshot key");
  p[e][a][i]=decode(h);
 }}require(ids.size()==480&&done,"incomplete cohort");return p;
}
std::vector<Input> basis(){std::vector<Input> v(57);
 for(int i=0;i<8;++i)v[1+i].x=1<<i;
 for(int i=0;i<48;++i)v[9+i].arg[i/6]=1<<(i%6);
 return v;
}
std::string fingerprint(const Gene&g,int m,const std::vector<Input>&bs,bool oracle){
 std::string s;for(auto&u:bs)s+=char(oracle?label(g,m,u):solve(g,m,u));return s;
}
struct Panel{int mask;std::vector<Input> u;std::vector<Byte> y;std::vector<int> shuffled;};
Panel panel(int m,int n,Rng&r,Rng&sr,const Gene&t){
 Panel p{m,{},{},{}};std::array<int,256> xs;std::iota(xs.begin(),xs.end(),0);std::shuffle(xs.begin(),xs.end(),r);
 for(int i=0;i<n;++i){Input u=dense(r);u.x=xs[i];p.u.push_back(u);p.y.push_back(label(t,m,u));}
 std::vector<int> ord(n);std::iota(ord.begin(),ord.end(),0);std::shuffle(ord.begin(),ord.end(),sr);
 p.shuffled.assign(n,0);for(int k=0;k<n;++k)p.shuffled[ord[k]]=ord[(k+1)%n]; // single n-cycle: derangement
 for(int k=0;k<n;++k)require(p.shuffled[k]!=k,"derangement");
 return p;
}
void arena(const Family&f,const std::vector<Panel>&ps,const char*tag="E",int mindepth=1){
 int watch[4][4][3]{};for(auto&p:ps)if(bits(p.mask)>=mindepth)for(int i=0;i<32;++i){int wins[4]{};
  for(int e=0;e<4;++e)for(int n=0;n<64;++n)wins[e]+=solve(f[1+e][0][i],p.mask,p.u[n])==p.y[n];
  for(int a=0;a<4;++a)for(int b=0;b<a;++b)++watch[a][b][wins[a]==wins[b]?1:wins[a]>wins[b]?0:2];
 }for(int a=0;a<4;++a)for(int b=0;b<a;++b)std::cout<<tag<<" "<<a<<" "<<b<<" "<<watch[a][b][0]<<" "<<watch[a][b][1]<<" "<<watch[a][b][2]<<"\n";
}
void support(const Family&f,const std::vector<Panel>&ps){
 for(int e=0;e<5;++e)for(int a=0;a<3;++a){long hit[5]{},tot[5]{};
  for(auto&p:ps){int d=bits(p.mask);for(auto&g:f[e][a])for(int n=0;n<64;++n){hit[d]+=solve(g,p.mask,p.u[n])==p.y[n];++tot[d];}}
  std::cout<<"S "<<e<<" "<<a;for(int d=1;d<=4;++d)std::cout<<" "<<hit[d]<<" "<<tot[d];std::cout<<"\n";}
}
void knockout(const Family&f,const std::vector<Panel>&ps){
 for(int a=0;a<3;++a)for(int i=0;i<32;++i){const Gene&g=f[4][a][i];std::array<int,48> global{};int localSum=0,panels=0;
  for(auto&p:ps)if(bits(p.mask)==4){std::array<int,48> delta{};std::vector<Byte> base;
   for(int n=0;n<64;++n)base.push_back(solve(g,p.mask,p.u[n])^p.y[n]);
   for(int j=0;j<8;++j)if(p.mask>>j&1)for(int k=0;k<6;++k){int ix=j*6+k;
    Byte mutation=g[ix];for(int l=j+1;l<8;++l)if(p.mask>>l&1)mutation=wires.p[l][mutation];
    for(int n=0;n<64;++n)if(p.u[n].arg[j]>>k&1)delta[ix]+=bits(base[n]^mutation)-bits(base[n]);
    // Directly replay deletion on a rotating nontrivial item in each panel.
    int n=(ix+i)%64;Gene ko=g;ko[ix]=0;
    require((solve(ko,p.mask,p.u[n])^p.y[n])==(base[n]^((p.u[n].arg[j]>>k&1)?mutation:0)),"knockout equivalence");
    global[ix]+=delta[ix];localSum+=delta[ix]>0;
   }++panels;
  }std::cout<<"K "<<a<<" "<<i<<" "<<localSum<<" "<<panels;for(int d:global)std::cout<<" "<<d;std::cout<<"\n";
 }
}
int main(int argc,char**argv){
 require(argc==3,"seed bank");int seed=std::stoi(argv[1]);Family f=load(seed);Gene t=target();auto bs=basis();
 std::ifstream bank(argv[2]);uint64_t br,sr;bank>>br>>sr;Rng rr(br),rs(sr),ar(453920),as(19727);int m;
 std::vector<Panel> sealed,train;std::set<int> bankmask;std::set<std::string> bankfn,trainfn;
 for(int w:masks(1,4)){train.push_back(panel(w,64,ar,as,t));trainfn.insert(fingerprint(t,w,bs,true));}
 while(bank>>m){require(m>=1&&m<=255&&bits(m)>=5&&bankmask.insert(m).second,"held mask");auto sig=fingerprint(t,m,bs,true);
  require(!trainfn.count(sig)&&bankfn.insert(sig).second,"semantic collision");require(sig==fingerprint(t,m,bs,false),"oracle mismatch");
  sealed.push_back(panel(m,256,rr,rs,t));}
 require(sealed.size()==64&&trainfn.size()==train.size()&&train.size()==162,"bank count");
 int nc=0;for(int a=0;a<8;++a)for(int b=a+1;b<8;++b){bool different=false;
  for(const auto&u:bs){auto ab=stage(t,1<<b,u.arg,stage(t,1<<a,u.arg,u.x,0,8),0,8);
   auto ba=stage(t,1<<a,u.arg,stage(t,1<<b,u.arg,u.x,0,8),0,8);different|=ab!=ba;}nc+=different;
 }require(nc>0,"commuting family");std::cout<<"V "<<trainfn.size()<<" "<<bankfn.size()<<" "<<nc<<"\n";
 arena(f,train);arena(f,train,"E24",2);support(f,train);knockout(f,train); // E24: secondary, W4-M2-like depth 2-4 support (not a gate)
 for(int e=0;e<5;++e)for(int a=0;a<3;++a)for(auto&p:sealed){
  int hit=0,shuf=0,whole=0,sw=0;auto truth=fingerprint(t,p.mask,bs,true);
  for(auto&g:f[e][a]){whole+=fingerprint(g,p.mask,bs,false)==truth;
   for(int n=0;n<256;++n){Byte y=solve(g,p.mask,p.u[n]);hit+=y==p.y[n];shuf+=y==p.y[p.shuffled[n]];
    if(e==4&&a==0)sw+=solve(g,p.mask&-p.mask,p.u[n])==p.y[n];}
  }std::cout<<"H "<<e<<" "<<a<<" "<<p.mask<<" "<<hit<<" "<<shuf<<" "<<whole<<" "<<sw<<"\n";
 }
}
