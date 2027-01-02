// Conditional editing of an ordered historical route with a single optional
// visit. No new request is present in the source library. Each invocation
// reads one live, uncut root price. Final feasibility never uses network data.
namespace Live28 {
using namespace Rewrite27;
using Local=std::array<float,12>;

// Use the smallest geometric detour only to place the observation of x.
// No feasible child or permutation of the old order is enumerated here.
int virtualGap(const StageData& d,const StageRoute& r,int event){
    const auto& q=r.customerSequence;
    const auto& leg=d.sourceDistances.at(r.startKey);
    const auto& edge=d.distances;
    const int x=d.index.at(event),m=int(q.size());
    int gap=0;
    double best=1.e100;
    for(int j=0;j<=m;++j){
        const int a=j?d.index.at(q[j-1]):0,b=j<m?d.index.at(q[j]):d.n()+1;
        const double cost=(a?edge[a][x]:leg[x])+edge[x][b]-(a?edge[a][b]:leg[b]);
        if(cost<best-1.e-8){best=cost;gap=j;}
    }
    return gap;
}

Graph observe(const StageData& d,const RmpDuals& y,int limit,const std::vector<int>& slot){
    const auto& s=d.stage;
    const auto& edge=d.distances;
    const int x=*w.fresh.begin(),event=d.index.at(x);
    Graph g;g.n=d.n();
    const int sink=g.n+1;
    std::map<int,const StartSpec*> car;
    car.emplace(0,&s.originStart);
    for(const auto& a:s.externalStarts)car.emplace(a.startKey,&a);
    const double Q=std::max(1.,s.originStart.remainingCapacity);
    double D=1.;
    for(int j=1;j<sink;++j)D=std::max(D,double(edge[j][sink]));
    std::vector<Local> rows;
    for(int p=0;p<limit;++p){
        const auto& r=st.candidates[p].r;
        const auto& old=r.customerSequence;
        const int m=int(old.size())+1,k=r.startKey,gap=slot[p];
        auto id=[&](int j){return j==gap?x:old[j-int(j>gap)];};
        const auto& origin=*car.at(k);
        const auto& leg=d.sourceDistances.at(k);
        double time=origin.startTime,load=0.,margin=k?y.externalStarts.at(k):0.;
        int last=0;
        for(int j=0;j<m;++j){
            const int c=id(j),u=d.index.at(c);
            margin+=y.customers.at(c)-(last?edge[last][u]:leg[u]);
            load+=s.customers[u-1].demand;
            last=u;
        }
        margin-=edge[last][sink];
        rows.assign(m+2,Local{});
        for(int j=0;j<m;++j){
            const int c=id(j),u=d.index.at(c);
            const int l=j?d.index.at(id(j-1)):0,t=j+1<m?d.index.at(id(j+1)):sink;
            const auto& stop=s.customers[u-1];
            const double in=l?edge[l][u]:leg[u],out=edge[u][t];
            const double saved=in+out-(l?edge[l][t]:leg[t]);
            const double pi=y.customers.at(c),previous=c==x?0.:w.past.dual.at(c);
            time+=in;
            const double z[]={pi/D,previous/D,(pi-saved)/D,in/D,out/D,double(c==x),
                edge[u][event]/D,(stop.dueDate-time)/D,(stop.readyTime-time)/D,
                (origin.remainingCapacity-load)/Q,stop.demand/Q,margin/D};
            for(int i=0;i<12;++i)rows[j+1][i]=float(std::clamp(z[i],-5.,5.));
            time=std::max(time,stop.readyTime)+stop.serviceTime;
            g.order.push_back(p);g.customer.push_back(u);
        }
        for(int j=0;j<m;++j){
            X& z=g.x.emplace_back();
            for(int i=0;i<3;++i)std::copy(rows[j+i].begin(),rows[j+i].end(),z.begin()+12*i);
        }
        g.offset.push_back(int(g.x.size()));
    }
    return g;
}

// Fixed retained order and vehicle. All feasible placements have the
// same coverage and vehicle prices. Choose the cheapest feasible gap.
bool insertEvent(const StageData& d,StageRoute& r,int x){
    const auto& leg=d.sourceDistances.at(r.startKey);
    const auto& edge=d.distances;
    const int e=d.index.at(x);
    auto& q=r.customerSequence;
    int gap=-1;
    double best=1.e100;
    for(int j=0;j<=int(q.size());++j){
        const int a=j?d.index.at(q[j-1]):0,b=j<int(q.size())?d.index.at(q[j]):d.n()+1;
        const double inc=(a?edge[a][e]:leg[e])+edge[e][b]-(a?edge[a][b]:leg[b]);
        if(inc>=best-1.e-8)continue;
        q.insert(q.begin()+j,x);
        if(validTrial(d,r)){best=inc;gap=j;}
        q.erase(q.begin()+j);
    }
    if(gap<0)return false;
    q.insert(q.begin()+gap,x);
    return true;
}

template<class Submit>
void offer(const StageData& d,const RmpDuals& y,int cap,std::set<Key>& have,
           Routes& send,Submit submit){
    const int limit=std::min(cap,int(st.candidates.size()));
    if(!limit)return;
    const int event=*w.fresh.begin();
    const bool net=liveMode28=="mask";
    Graph graph;
    std::vector<Y> output;
    std::vector<int> slot;
    if(net){
        auto t=Tick::now();
        slot.reserve(limit);
        for(int p=0;p<limit;++p)slot.push_back(virtualGap(d,st.candidates[p].r,event));
        graph=observe(d,y,limit,slot);
        output=liveNet28.predict(graph);
        ++st.net;st.infer+=sec(t);
        if(detail){
            std::ofstream file("mask28.bin",std::ios::binary|std::ios::app);
            file.exceptions(std::ios::failbit|std::ios::badbit);
            const int header[]={st.calls,int(output.size())};
            file.write(reinterpret_cast<const char*>(header),sizeof(header));
            file.write(reinterpret_cast<const char*>(graph.x.data()),graph.x.size()*sizeof(X));
            file.write(reinterpret_cast<const char*>(output.data()),output.size()*sizeof(Y));
        }
    }
    if(st.known28.empty())for(const auto& a:st.candidates)
        st.known28.emplace(a.r.startKey,a.r.customerSequence);
    auto sendOld=[&](const StageRoute& a){
        if(int(send.size())>=cap)return;
        const double rc=price(d,a,y);
        if(rc<-tol&&have.emplace(a.startKey,a.customerSequence).second)submit(a,rc);
    };
    for(int rank=0;rank<limit&&int(send.size())<cap;++rank){
        const auto& a=st.candidates[rank].r;
        StageRoute r;
        const int k=r.startKey=a.startKey;
        auto& q=r.customerSequence;
        bool take=true;
        if(net){
            const int start=graph.offset[rank],gap=slot[rank];
            take=output[start+gap][0]>=0.f;
            for(int j=0;j<int(a.customerSequence.size());++j)
                if(output[start+j+int(j>=gap)][0]>=0.f)q.push_back(a.customerSequence[j]);
        }else q=a.customerSequence;
        if(!q.empty()&&q.size()+int(take)>=2&&(take||q.size()<a.customerSequence.size())&&
           (!take||insertEvent(d,r,event))&&validTrial(d,r)){
            const double rc=price(d,r,y);
            if(rc<-tol&&!have.contains({k,q})&&st.known28.emplace(k,q).second){
                if(detail)skipLog<<d.stage.stageId<<','<<st.calls<<','<<k<<','<<routeKey(q)
                                 <<','<<rank<<'\n';
                have.emplace(k,q);
                submit(r,rc);
                ++st.derived;
            }
        }
        sendOld(a);
    }
    for(int p=limit;p<int(st.candidates.size())&&int(send.size())<cap;++p)
        sendOld(st.candidates[p].r);
}
} // namespace Live28
