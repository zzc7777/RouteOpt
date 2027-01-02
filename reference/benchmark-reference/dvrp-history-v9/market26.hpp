// All inputs are part of the physical event, preceding plan and preceding
// column pool. No current LP output enters this encoder or the online DP.
#pragma once
#include "order_dp26.hpp"
#include <array>
#include <numeric>

namespace history26 {
constexpr int F=24,E=6,H=16;
using Feature=std::array<float,F>;
using PairFeature=std::array<float,E>;

inline void require26(bool ok,const char* msg){
    if(!ok)throw std::runtime_error(msg);
}

struct Block {
    int start{}; // index into Instance::origin (not an external key)
    Sequence q;
};
struct BasisPrices {
    std::vector<double> credit;
    std::vector<Block> dispatch;
    std::vector<double> gain;
    double unit=1.;
};

// Rows in [0,n) are customers in increasing customer id order; the rest
// are the external starts in increasing key order, excluding the depot.
struct Context {
    Instance d;
    std::vector<Block> plan;
    std::vector<Sequence> orders;
    int n()const{return int(d.stop.size())-1;}
    int m()const{return n()+int(d.origin.size())-1;}
    int external(int s)const{return n()+s-1;}
    void validate()const{
        require26(d.event>0&&d.event<=n()&&n()>=2&&!d.origin.empty()&&
                  !d.origin[0].key&&d.stop[d.event].dual==0.,"current event domain");
        for(int s=1;s<int(d.origin.size());++s)
            require26(d.origin[s-1].key<d.origin[s].key,"unidentified vehicle");
        Sequence count(m());
        for(const auto& r:plan){
            require26(r.start>=0&&r.start<int(d.origin.size())&&(r.start||!r.q.empty()),"invalid old start");
            if(r.start)++count[external(r.start)];
            for(int i:r.q){require26(i>0&&i<=n(),"bad tour id");++count[i-1];}
        }
        ++count[d.event-1];
        require26(std::all_of(count.begin(),count.end(),[](int z){return z==1;}),"invalid old cover");
    }
    double travel(int start,const Sequence& seq)const{
        const auto& u=d.origin[start];
        double now=u.time,c=0.,cap=u.capacity;
        int a=0;
        for(int i:seq){
            const auto& v=d.stop[i];
            double step=a?d.leg[a][i]:u.to[i];
            now=std::max(now+step,v.ready);
            cap-=v.demand;
            if(now>v.due+eps||cap<-eps)return inf;
            c+=step;now+=v.service;a=i;
        }
        const double back=a?d.leg[a][0]:u.to[0];
        return now+back>d.deadline+eps?inf:c+back;
    }
    double insert(int start,const Sequence& seq,int& at)const{
        double best=inf;
        Sequence trial=seq;
        for(int j=0;j<=int(seq.size());++j){
            trial.insert(trial.begin()+j,d.event);
            const double value=travel(start,trial);
            if(value<best-eps){best=value;at=j;}
            trial.erase(trial.begin()+j);
        }
        return best;
    }
    BasisPrices anchor()const{
        BasisPrices b;
        b.credit.resize(m());
        b.dispatch=plan;
        for(int i=1;i<=n();++i){
            b.credit[i-1]=d.stop[i].dual;
            b.unit=std::max(b.unit,d.leg[i][0]);
        }
        for(const auto& s:d.origin)b.unit=std::max(b.unit,s.to[0]);
        int where=-1,slot=-1;
        double add=inf;
        for(int j=0;j<int(plan.size());++j){
            const auto& r=plan[j];
            double cost=travel(r.start,r.q);
            require26(std::isfinite(cost),"infeasible previous plan");
            double left=cost;
            for(int i:r.q)left-=b.credit[i-1];
            if(r.start)b.credit[external(r.start)]=left;
            else for(int i:r.q)b.credit[i-1]+=left/double(r.q.size());
            int pos=-1;
            double delta=insert(r.start,r.q,pos)-cost;
            b.gain.push_back(delta);
            if(delta<add-eps){add=delta;where=j;slot=pos;}
        }
        const double solo=travel(0,{d.event});
        if(solo<add-eps){
            add=solo;b.gain.push_back(add);
            b.dispatch.push_back({0,{d.event}});
        }else{
            require26(where>=0&&slot>=0,"no feasible insertion");
            auto& r=b.dispatch[where];
            r.q.insert(r.q.begin()+slot,d.event);
        }
        b.credit[d.event-1]=add;
        for(const auto& r:b.dispatch){
            double total=r.start?b.credit[external(r.start)]:0.;
            for(int i:r.q)total+=b.credit[i-1];
            require26(std::abs(total-travel(r.start,r.q))<1.e-6,"unbalanced construction");
        }
        return b;
    }
    // Instances are pre-deduplicated by their retained old order.
    // Check only already accepted longer sequences containing the rarest
    // old visit. This removes a contained domain, not a real RMP column.
    Sequence maximal()const{
        Sequence pos(orders.size());
        std::iota(pos.begin(),pos.end(),0);
        std::stable_sort(pos.begin(),pos.end(),[&](int i,int j){return orders[i].size()>orders[j].size();});
        std::vector<Sequence> by(n()+1);
        Sequence keep;
        for(int j:pos){
            const auto& q=orders[j];
            require26(!q.empty(),"empty projection");
            int rare=q.front();
            for(int i:q)if(by[i].size()<by[rare].size())rare=i;
            bool sub=false;
            for(int p:by[rare]){
                const auto& parent=orders[p];
                if(parent.size()==q.size())continue;
                auto k=q.begin();
                for(int u:parent)if(u==*k&&++k==q.end()){sub=true;break;}
                if(sub)break;
            }
            if(sub)continue;
            keep.push_back(j);for(int i:q)by[i].push_back(j);
        }
        std::sort(keep.begin(),keep.end());
        return keep;
    }
};

struct Graph {
    std::vector<Feature> node;
    std::vector<PairFeature> edge;
    std::vector<unsigned char> mask;
    explicit Graph(const Context& a,const BasisPrices& b){
        const auto& d=a.d;
        const int n=a.n(),m=a.m(),fresh=d.event-1;
        const double now=d.origin[0].time,T=std::max(1.,d.deadline-now),
                     D=b.unit,Q=std::max(1.,d.origin[0].capacity),X=b.credit[fresh];
        node.resize(m);edge.resize(m*m);mask.resize(m*m);
        Sequence group(m,-1),pos(m),count(m*m);
        for(const auto& q:a.orders){
            for(int j=0;j<int(q.size());++j){
                const int v=q[j]-1;
                ++count[v*m+v];
                for(int i=0;i<j;++i)++count[(q[i]-1)*m+v];
            }
        }
        // Per-row alternatives in the ordinary singleton/return block.
        std::vector<double> excess(m);
        for(int j=1;j<int(d.origin.size());++j){
            const int e=a.external(j);
            const auto& k=d.origin[j];
            excess[e]=std::max(0.,b.credit[e]-k.to[0]);
            for(int i=1;i<=n;++i){
                const auto& c=d.stop[i];const double t=std::max(c.ready,k.time+k.to[i]);
                if(k.capacity+eps<c.demand||t>c.due+eps||t+c.service+d.leg[i][0]>d.deadline+eps)continue;
                const double s=b.credit[e]+b.credit[i-1]-k.to[i]-d.leg[i][0];
                excess[i-1]=std::max(excess[i-1],s);excess[e]=std::max(excess[e],s);
            }
        }
        std::vector<double> ready(m),latest(m),service(m);
        const double logCount=std::log(double(2+a.orders.size()));
        for(int i=0;i<m;++i){
            const bool ext=i>=n;
            const auto& v=d.stop[ext?0:i+1];
            const auto& u=d.origin[ext?i-n+1:0];
            const double back=ext?u.to[0]:d.leg[i+1][0];
            ready[i]=ext?u.time:v.ready;latest[i]=ext?u.time:v.due;service[i]=ext?0.:v.service;
            auto& z=node[i];
            z[0]=float(b.credit[i]/D);z[1]=float(v.dual/D);
            z[2]=float(i==fresh);z[3]=float(ext);
            z[4]=float(back/D);
            z[5]=float((ext?u.to[d.event]:d.leg[i+1][d.event])/D);
            z[6]=float((ext?u.capacity:v.demand)/Q);
            z[7]=float((ready[i]-now)/T);z[8]=float((latest[i]-now)/T);
            z[9]=float(service[i]/T);
            z[10]=float(((ext?back:back+u.to[i+1])-b.credit[i])/D);
            z[11]=float(excess[i]/D);
            z[12]=float(std::log1p(double(count[i*m+i]))/logCount);
            z[13]=float(n/60.);
            z[14]=float((m-n)/12.);
        }
        for(int j=0;j<int(b.dispatch.size());++j){
            const auto& r=b.dispatch[j];
            const auto& src=d.origin[r.start];
            const bool event=std::find(r.q.begin(),r.q.end(),d.event)!=r.q.end();
            double left=src.capacity;
            for(int i:r.q)left-=d.stop[i].demand;
            const double cost=a.travel(r.start,r.q);
            Sequence ids;
            if(r.start)ids.push_back(a.external(r.start));
            for(int v:r.q)ids.push_back(v-1);
            double pressure=0.;
            for(int h=0;h<int(ids.size());++h){
                const int i=ids[h];
                auto& z=node[i];
                group[i]=j;pos[i]=h;
                z[15]=float(event);z[16]=float(ids.size()/10.);
                z[17]=float(left/Q);z[18]=float(h/double(ids.size()));
                z[19]=std::isfinite(b.gain[j])?float((b.gain[j]-X)/D):2.f;
                // The route in the dispatch already contains x, if chosen.
                // Compute the apparent pressure of dropping this visit,
                // or on an untouched route of replacing this visit with x.
                Sequence child=r.q;
                int start=r.start;
                if(i<n)child.erase(child.begin()+h-int(bool(r.start)));
                else start=0;
                const double minus=a.travel(start,child);
                const double gain=std::isfinite(minus)?cost-minus-b.credit[i]:0.;
                z[20]=float(gain/D);
                double replace=0.;
                if(!event){
                    int at=-1;
                    const double value=a.insert(start,child,at);
                    if(std::isfinite(value))replace=cost+X-value-b.credit[i];
                }
                z[21]=float(replace/D);
                z[22]=float(std::max({0.,gain,replace})/D);
                pressure=std::max(pressure,double(z[22]));
            }
            for(int u:ids)node[u][23]=float(pressure);
        }
        for(int i=0;i<m;++i){
            require26(group[i]>=0,"absent row");
            for(float& v:node[i]){
                require26(std::isfinite(v),"nonfinite feature");
                v=std::clamp(v,-4.f,4.f);
            }
            for(int j=0;j<m;++j){
                const int ij=i*m+j;
                const bool same=group[i]==group[j];
                const int together=count[ij]+(i==j?0:count[j*m+i]);
                if(!(same||together||i==fresh||j==fresh))continue;
                mask[ij]=1;
                auto& z=edge[ij];
                z[0]=float(same);
                z[1]=same?float((pos[j]>pos[i])-(pos[j]<pos[i])):0.f;
                z[2]=float(std::log1p(double(together))/logCount);
                z[3]=float(std::log1p(double(count[ij]))/logCount);
                const double dist=i==j?0.:i<n?(j<n?d.leg[i+1][j+1]:d.origin[j-n+1].to[i+1]):
                                         (j<n?d.origin[i-n+1].to[j+1]:0.);
                z[4]=float(dist/D);
                z[5]=float(std::clamp((ready[i]+service[i]+dist-latest[j])/T,-4.,4.));
            }
        }
    }
};
} // namespace history26
