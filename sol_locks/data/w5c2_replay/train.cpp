// W5-C2 trainer. World family and target library are byte-identical to W4-M2 (environment.hpp, pipe.hpp).
// Changes vs W4-M2 (see preregistration_w5c2.md):
//  * mutation-blind credit: sparse probe tuples and dense samples are drawn BEFORE and independently of the
//    proposed tap/bit and are shared by all arms; no probe is aligned with the mutated site;
//  * Red-Queen pacing: clauses unlock one at a time in a per-seed random order on observed mastery, and
//    compositional depth escalates 1 -> 2 -> 3 -> 4 on observed dense mastery of all-mastered worlds.
#include "environment.hpp"
#include "params.hpp"
struct Ledger { // identical to W4-M2
 int bath=65536;std::array<int,32> org{};long long moved=0,checks=0;int maxdrift=0;
 Ledger(){org.fill(256);}
 void pay(int&from,int&to,int n){int a=std::min(from,n);from-=a;to+=a;moved+=a;}
 void step(int i,int score,bool birth){
  pay(org[i],bath,5);pay(bath,org[i],1+score/12);
  if(birth){pay(org[i],bath,org[i]);pay(bath,org[i],256);}
  int sum=std::accumulate(org.begin(),org.end(),bath);
  maxdrift=std::max(maxdrift,std::abs(sum-73728));++checks;require(maxdrift==0,"drift");
 }
};
struct Queen {
 std::array<int,8> order{};int F=1,D=1;            // unlocked clauses order[0..F-1]; frontier order[F-1]; depth cap D
 std::array<double,8> mast{};std::array<int,8> mseen{};std::array<double,5> dema{};std::array<int,5> dseen{};
 std::array<long,5> hist{};std::array<int,9> unlockF{};std::array<int,5> unlockD{};
 explicit Queen(Rng&r){std::iota(order.begin(),order.end(),0);std::shuffle(order.begin(),order.end(),r);}
 int frontier()const{return order[F-1];}
 // Red-Queen focus: while clauses remain locked, the frontier with probability FOCUS_NUM/4; otherwise the visited
 // lineage's weakest unlocked clause, judged only from its observed dense exact-byte outputs (ties at random).
 int focus(Rng&r,const std::array<int,8>&check)const{
  if(F<8&&draw(r,4)<FOCUS_NUM)return frontier();
  int lo=1<<30;std::vector<int> c;for(int n=0;n<F;++n){int v=check[order[n]];if(v<lo){lo=v;c.clear();}if(v==lo)c.push_back(order[n]);}
  return c[draw(r,c.size())];}
 // world containing j plus d-1 clauses drawn from the MASTERED set order[0..F-2] (frontier only via j)
 int world(Rng&r,int j)const{std::vector<int> pool;for(int n=0;n<F-1;++n)if(order[n]!=j)pool.push_back(order[n]);
  int d=1+draw(r,std::min<int>(D,pool.size()+1));std::shuffle(pool.begin(),pool.end(),r);
  int m=1<<j;for(int n=0;n<d-1;++n)m|=1<<pool[n];return m;}
 void observe(int gen,int m,int exactFrontier,int exactDense){
  int c=frontier();mast[c]=.95*mast[c]+.05*exactFrontier/double(NCHECK);++mseen[c];
  int d=bits(m);++hist[d];
  if(!(m>>frontier()&1)){dema[d]=.97*dema[d]+.03*exactDense/double(NDENSE);++dseen[d];}
  if(F<8&&mseen[c]>=64&&mast[c]>MASTER){++F;unlockF[F]=gen;}
  if(D<4&&D+1<=F&&dseen[D]>=64&&dema[D]>DEPTHUP){++D;unlockD[D]=gen;}
 }
};
Input sparse(Rng&r){Input u{};u.x=Byte(r());for(auto&a:u.arg)for(int k=0;k<6;++k)if(draw(r,SPARSE_DEN)==0)a|=1<<k;return u;}
int main(int argc,char**argv){
 require(argc==2,"seed argument required");int seed=std::stoi(argv[1]);Rng r(seed),other(seed+840000),world(seed+1730000);
 Gene truth=target();Pop pop[3];for(auto&g:pop[0])for(auto&v:g)v=Byte(r());
 pop[1]=pop[2]=pop[0];Ledger atp[3];Queen q(world);int births[3]{};
 std::cout<<"# seed "<<seed<<" order";for(int c:q.order)std::cout<<" "<<c;std::cout<<"\n";
 for(int gen=0;gen<=100000;++gen){
  if(gen==0||gen==1000||gen==10000||gen==50000||gen==100000)
   for(int arm=0;arm<3;++arm)for(int i=0;i<32;++i)
    std::cout<<"P "<<gen<<" "<<arm<<" "<<i<<" "<<hexbytes(pop[arm][i].data(),48)<<"\n";
  if(gen>50000&&gen%1000==0)for(int arm:{0,2}){
   std::map<std::pair<int,std::string>,int> counts;for(auto&g:pop[arm])for(int j=0;j<8;++j)
    ++counts[{j,hexbytes(g.data()+6*j,6)}];
   for(auto&kv:counts)std::cout<<"A "<<gen<<" "<<arm<<" "<<kv.first.first<<" "<<kv.first.second<<" "<<kv.second<<"\n";
  }
  if(gen%1000==0){std::cout<<"T "<<gen<<" "<<q.F<<" "<<q.D<<" "<<q.frontier()<<" "<<q.mast[q.frontier()];
   for(int d=1;d<=4;++d)std::cout<<" "<<q.hist[d]<<" "<<q.dema[d];
   for(int a=0;a<3;++a)std::cout<<" "<<births[a]<<" "<<atp[a].checks<<" "<<atp[a].maxdrift<<" "<<atp[a].moved;
   // diagnostic only (never read by selection): mean wrong operand bits per organism vs the environment target, per arm
   for(int a=0;a<3;++a){int w=0;for(auto&g:pop[a])for(int x=0;x<48;++x)w+=bits(g[x]^truth[x]);std::cout<<" "<<w/32.;}
   std::cout<<"\n";
  }
  if(gen==100000)break;
  // 1. environment draws (world, probe tuples, dense samples, mastery check) -- independent of any mutation
  int i=gen%32;std::array<int,8> check{};  // dense depth-1 exact-byte of the visited full-arm parent, per unlocked clause
  for(int n=0;n<q.F;++n){int c=q.order[n];for(int s=0;s<NCHECK;++s){Input v=dense(world);check[c]+=solve(pop[0][i],1<<c,v)==label(truth,1<<c,v);}}
  int j=q.focus(world,check),m=q.world(world,j);
  std::array<Input,NPROBE+NDENSE> u{};for(int n=0;n<NPROBE;++n)u[n]=sparse(world);
  for(int n=NPROBE;n<NPROBE+NDENSE;++n)u[n]=dense(world);
  // 2. mutation proposals: full/static share (k,b); neutral draws its own (sk,sb) for the same focus clause
  int k=draw(r,6),b=draw(r,8),sk=draw(other,6),sb=draw(other,8);
  bool livebirth=false;
  for(int a=0;a<3;++a){
   int mm=a==1?17:m;auto&parent=pop[a][i];Gene child=parent;
   child[6*j+(a==2?sk:k)]^=1<<(a==2?sb:b);
   int fit[2]{},dense2[2]{},exact=0;
   for(int n=0;n<NPROBE+NDENSE;++n){Byte y=label(truth,mm,u[n]);
    for(int p=0;p<2;++p){Byte o=solve(p?child:parent,mm,u[n]);int h=8-bits(o^y);fit[p]+=h;if(n>=NPROBE)dense2[p]+=h;
     if(n>=NPROBE&&p==0)exact+=o==y;}}
   int pr[2]{fit[0]-dense2[0],fit[1]-dense2[1]};
   bool birth=ACCEPT==0?fit[1]>fit[0]:ACCEPT==1?(pr[1]>pr[0]&&dense2[1]>=dense2[0]):pr[1]>pr[0];
   if(a==0){livebirth=birth;q.observe(gen,m,check[q.frontier()],exact);}
   if(a==2)birth=livebirth;
   if(birth){parent=child;++births[a];}
   atp[a].step(i,dense2[birth]*8/NDENSE,birth);
  }
 }
 std::cout<<"U F";for(int f=2;f<=8;++f)std::cout<<" "<<q.unlockF[f];std::cout<<" D";for(int d=2;d<=4;++d)std::cout<<" "<<q.unlockD[d];std::cout<<"\n";
}
