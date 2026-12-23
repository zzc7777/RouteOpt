// Oracle for the three compositions in compare.py. Input uses the compressed
// customer row classes, output stores each maximum in binary64, native endian.
#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <vector>
using namespace std;
struct Plan {int div,rhs; vector<array<int,5>> perm;};
int main(int argc,char**argv){
 if(argc!=3)return 1;
 ifstream in(argv[1]); ofstream out(argv[2],ios::binary);
 in.exceptions(ios::badbit|ios::failbit);out.exceptions(ios::badbit|ios::failbit);
 int instances;in>>instances;
 for(int idx=0;idx<instances;++idx){
  int u,n,k;in>>u>>n>>k;
  vector<double> x(n);vector<int> key(n);
  for(auto&v:x)in>>v;
  for(auto&v:key)in>>v;
  vector<vector<int>> a(u,vector<int>(n));
  for(auto&r:a)for(auto&v:r)in>>v;
  for(int c:{3,4}){
   int m,nq;in>>m>>nq;
   vector<Plan> plans(nq);
   for(auto&plan:plans){
    int sz;in>>plan.div>>plan.rhs>>sz;plan.perm.resize(sz);
    for(auto&p:plan.perm)for(int&i:p)in>>i;
   }
   vector<double> ga(k+1),gb(k+1);
   for(int t=0;t<m;++t){
    int i,j,h,l=0; in>>i>>j>>h;if(c==4)in>>l;
    const int *ai=a[i].data(),*aj=a[j].data(),*ah=a[h].data(),*al=a[l].data();
    for(const auto&plan:plans){
     double best=-1000;
     for(const auto&p:plan.perm){
      const int Q=plan.div,w=p[c],v=(c==3?p[4]:0);
      const bool two=c==3 && v!=0;
      fill(ga.begin(),ga.end(),0.0);
      if(two)fill(gb.begin(),gb.end(),0.0);
      double val=0;
      for(int r=0;r<n;++r){
       int z=ai[r]*p[0]+aj[r]*p[1]+ah[r]*p[2]+(c==4?al[r]*p[3]:0);
       if(!z)continue;
       val+=(z/Q)*x[r];
       int rem=z%Q;
       if(rem+w>=Q)ga[key[r]]+=x[r];
       if(two&&rem+v>=Q)gb[key[r]]+=x[r];
      }
      // Vehicle indices 1..k, depot index 0 never eligible.
      int arg=1;
      for(int b=2;b<=k;b++)if(ga[b]>ga[arg])arg=b;
      double gain=ga[arg];
      if(two){
       double sa=0,sb=0;
       for(int b=1;b<=k;b++)if(b!=arg){sa=max(sa,ga[b]);sb=max(sb,gb[b]);}
       gain=max(ga[arg]+sb,gb[arg]+sa);
      }
      best=max(best,val+gain-plan.rhs);
     }
     out.write(reinterpret_cast<const char*>(&best),sizeof(best));
    }
   }
  }
 }
 return 0;
}
