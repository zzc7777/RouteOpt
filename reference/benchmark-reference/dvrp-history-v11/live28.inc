// A graph node is a visit in one still traceable inherited route. The
// candidate order is fixed before seeing these prices. No proposal sorting.
namespace Live28 {
using namespace Rewrite27;
using Local=std::array<float,12>;

Graph observation(const StageData& d,const RmpDuals& y,int kmax){
    Graph g;g.n=d.n();
    const int x=*w.fresh.begin(),sink=g.n+1;
    const auto& edge=d.distances;
    double radius=1.;
    for(int i=1;i<sink;++i)radius=std::max(radius,double(edge[i][sink]));
    for(int p=0;p<kmax;++p){
        const auto& a=st.candidates[p];
        const auto& q=a.r.customerSequence;
        const int m=int(q.size()),k=a.r.startKey;
        const auto& leg=d.sourceDistances.at(k);
        const double vehicle=k?y.externalStarts.at(k):0.;
        double margin=vehicle-a.cost;
        for(int id:q)margin+=y.customers.at(id);
        std::vector<Local> feature(m+2);
        for(int i=0;i<m;++i){
            const int id=q[i],u=d.index.at(id),l=i?d.index.at(q[i-1]):0;
            const int r=i+1<m?d.index.at(q[i+1]):sink;
            const double in=l?edge[l][u]:leg[u],out=edge[u][r];
            const double bypass=in+out-(l?edge[l][r]:leg[r]);
            const double dual=y.customers.at(id),old=id==x?0.:w.past.dual.at(id);
            const double raw[]={dual,old,dual-old,bypass,dual-bypass,in,out,
                id==x?radius:0.,y.customers.at(x),vehicle,margin,edge[u][d.index.at(x)]};
            for(int j=0;j<12;++j)feature[i+1][j]=float(std::clamp(raw[j]/radius,-5.,5.));
            g.order.push_back(p);g.customer.push_back(u);
        }
        for(int i=0;i<m;++i){
            X& z=g.x.emplace_back();
            for(int t=0;t<3;++t)
                std::copy(feature[i+t].begin(),feature[i+t].end(),z.begin()+12*t);
        }
        g.offset.push_back(int(g.x.size()));
    }
    return g;
}

// Nonlearning control. With one immutable source, take a cheap increasing
// subsequence in the current price metric. Always recheck resources below.
Seq cheapest(const StageData& d,const RmpDuals& y,const StageRoute& a){
    const auto& q=a.customerSequence;
    const auto& leg=d.sourceDistances.at(a.startKey);
    const int m=int(q.size());
    std::vector<double> cost(m);
    std::vector<int> prev(m,-1),index(m);
    double best=1.e100;
    int end=-1;
    for(int j=0;j<m;++j){
        const int u=index[j]=d.index.at(q[j]);
        const double pi=y.customers.at(q[j]);
        cost[j]=leg[u]-pi;
        for(int i=0;i<j;++i){
            const double alt=cost[i]+d.distances[index[i]][u]-pi;
            if(alt<cost[j]-1.e-8){cost[j]=alt;prev[j]=i;}
        }
        const double total=cost[j]+d.distances[u][d.n()+1];
        if(total<best-1.e-8){best=total;end=j;}
    }
    Seq seq;
    for(int u=end;u>=0;u=prev[u])seq.push_back(q[u]);
    std::reverse(seq.begin(),seq.end());
    return seq;
}

void supplement(const StageData& d,const RmpDuals& y,int cap,
                std::set<Key>& have,int& offered,PricingResult& p){
    const int kmax=std::min(cap,int(st.candidates.size()));
    if(!kmax||offered>=cap)return;
    Graph graph;
    std::vector<Y> logits;
    if(liveMode28=="mask"){
        auto t=Tick::now();
        graph=observation(d,y,kmax);
        logits=liveNet28.predict(graph);
        ++st.net;st.infer+=sec(t);
        if(detail){
            std::ofstream file("mask28.bin",std::ios::binary|std::ios::app);
            file.exceptions(std::ios::failbit|std::ios::badbit);
            const int header[]={st.calls,int(logits.size())};
            file.write(reinterpret_cast<const char*>(header),sizeof(header));
            file.write(reinterpret_cast<const char*>(graph.x.data()),graph.x.size()*sizeof(X));
            file.write(reinterpret_cast<const char*>(logits.data()),logits.size()*sizeof(Y));
        }
    }
    if(st.known28.empty())for(const auto& a:st.candidates)
        st.known28.emplace(a.r.startKey,a.r.customerSequence);
    for(const auto& c:p.candidates)have.emplace(c.route.startKey,c.route.customerSequence);
    const Completion charge{d,*w.fresh.begin()};
    for(int rank=0;rank<kmax&&offered<cap;++rank){
        const auto& a=st.candidates[rank].r;
        const auto& q=a.customerSequence;
        if(q.size()<3)continue;
        StageRoute route;
        const int k=route.startKey=a.startKey;
        auto& keep=route.customerSequence;
        if(liveMode28=="dp")keep=cheapest(d,y,a);
        else{
            for(int j=0;j<int(q.size());++j){
                const bool retain=liveMode28=="undo"?q[j]!=*w.fresh.begin():
                    logits[graph.offset[rank]+j][0]>=0.f;
                if(retain)keep.push_back(q[j]);
            }
        }
        if(keep.size()<2||keep.size()>=q.size())continue;
        double paid=0.;
        for(int id:keep)paid+=y.customers.at(id);
        const double vehicle=k?y.externalStarts.at(k):0.;
        const double cost=charge.distance(route),rc=cost-paid-vehicle;
        if(rc>=-tol||!validTrial(d,route)||have.contains({k,keep})||
           !st.known28.emplace(k,keep).second)continue;
        if(detail){
            skipLog<<d.stage.stageId<<','<<st.calls<<','<<k<<','<<routeKey(keep)<<','<<rank<<'\n';
            offerLog<<d.stage.stageId<<','<<st.calls<<','<<k<<','<<routeKey(keep)
                    <<','<<rc<<','<<vehicle<<',';
            bool first=true;
            for(int id:keep){
                if(!first)offerLog<<'|';
                first=false;offerLog<<y.customers.at(id);
            }
            offerLog<<'\n';
        }
        p.candidates.push_back({route,cost,rc});
        ++offered;++st.derived;
    }
}
} // namespace Live28
