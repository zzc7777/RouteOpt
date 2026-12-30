// Stochastic path covers from a single GAT read. All draws use only the
// current decision state. They supply columns, never a feasible incumbent,
// pricing certificate, lower bound or restriction on the exact oracle.
namespace Sampling22 {
thread_local unsigned seed;
thread_local bool enabled;
struct Stats{
    size_t trials{},joins{},paths{},distinct{},positive{},offered{},members{};
    double seconds{};
};
thread_local Stats st;
struct Link {
    int u,v,id1,id2;
    double value;
};
std::vector<Link> incoming(const Transport& g){
    const int L=g.L;
    auto scores=g.scores;
    if(mode=="rule"){
        // Use two conditional harmonic ranks on exactly the same arcs.
        // Raw frequency scores are ordinal; their units are not log probabilities.
        std::vector<std::vector<int>> from(g.N),to(g.L);
        for(auto& e:g.edges){
            int i=e.u*L+e.v;
            if(e.u)from[e.u].push_back(i);
            if(e.v<=g.n)to[e.v].push_back(i);
        }
        std::fill(scores.begin(),scores.end(),0.);
        auto order=[&](std::vector<int>& row){
            std::sort(row.begin(),row.end(),[&](int l,int r){
                return g.scores[l]==g.scores[r]?l<r:g.scores[l]>g.scores[r];});
            for(size_t j=0;j<row.size();++j)scores[row[j]]-=std::log1p(double(j));
        };
        for(auto& row:from)order(row);
        for(auto& row:to)order(row);
        if(option("HP_DRAWPOWER22")=="2")for(auto& v:scores)v*=2.;
    }
    std::vector<Link> result;result.reserve(g.edges.size());
    for(auto& e:g.edges)if(e.u&&e.v<=g.n)
        result.push_back({e.u,e.v,g.id[e.u],g.id[e.v],scores[e.u*L+e.v]});
    std::sort(result.begin(),result.end(),[](const Link& a,const Link& b){
        return std::tie(a.id1,a.id2)<std::tie(b.id1,b.id2);});
    return result;
}
void build(const StageData& d,const RmpDuals& y,Routes& out){
    auto& g=data;
    ensure(w.part==1&&y.phase==RmpPhase::Cost&&!y.relaxCapacity&&!y.heuristicOnly&&y.branches.empty()&&
           y.cutDuals.empty()&&y.capacityDuals.empty()&&out.empty()&&!st.trials&&g.n==d.n(),
           "22 sampling requires the first real dual");
    auto clock=Tick::now();
    const auto arcs=incoming(g);auto order=arcs;
    std::set<std::pair<int,Seq>> seen;
    std::mt19937 rng(seed);
    const size_t budget=std::min(160,4*g.n+4);
    const bool audit=w.replay&&option("HP_CHECK22")=="1";
    std::ofstream log;
    if(audit){
        log.exceptions(std::ios::badbit|std::ios::failbit);
        log.open("draws22.txt");
        log<<std::setprecision(17)<<"B "<<seed<<' '<<budget<<' '<<arcs.size()<<'\n';
        for(const auto& [i,a]:y.customers)log<<"D "<<i<<' '<<a<<'\n';
        for(const auto& [i,a]:y.externalStarts)log<<"D "<<-i<<' '<<a<<'\n';
    }
    std::vector<int> owner(g.N);
    std::vector<int> active;
    Routes partial(g.N);
    // First draw uses the unperturbed ranking. Then perturb the ordering
    // by independent Gumbel variates, with identical bits across arms.
    for(int trial=0;trial<=g.n&&out.size()<budget;++trial){
        if(trial)for(size_t i=0;i<arcs.size();++i){
            double u=(double(rng())+.5)/4294967296.;
            order[i]=arcs[i];order[i].value-=std::log(-std::log(u));
        }
        std::sort(order.begin(),order.end(),[](const Link& a,const Link& b){
            return a.value==b.value?std::tie(a.id1,a.id2)<std::tie(b.id1,b.id2):a.value>b.value;});
        ++st.trials;
        for(int i=1;i<g.N;++i){
            owner[i]=i;
            auto& p=partial[i];
            p.startKey=i>=g.L?-g.id[i]:0;
            p.customerSequence.clear();
            if(i<=g.n)p.customerSequence.push_back(g.id[i]);
        }
        for(const auto& e:order){
            int a=owner[e.u],b=owner[e.v];
            if(a==b||partial[b].startKey)continue;
            auto& path=partial[a].customerSequence;
            const auto& extra=partial[b].customerSequence;
            if((!path.empty()&&path.back()!=e.id1)||extra.empty()||extra.front()!=e.id2)continue;
            ++g.expanded;
            size_t old=path.size();
            path.insert(path.end(),extra.begin(),extra.end());
            if(!validTrial(d,partial[a])){path.resize(old);continue;}
            ++st.joins;
            for(int key:extra)owner[d.index.at(key)]=a;
        }
        active.clear();
        for(int i=1;i<g.N;++i)if(owner[i]==i){
            const auto& q=partial[i];
            if(!q.customerSequence.empty()&&(q.startKey||q.customerSequence.size()>=2))active.push_back(i);
        }
        std::sort(active.begin(),active.end(),[&](int i,int j){
            auto& a=partial[i];auto& b=partial[j];
            return std::tie(a.startKey,a.customerSequence)<std::tie(b.startKey,b.customerSequence);});
        for(int i:active){
            const auto& q=partial[i];++st.paths;
            if(!seen.emplace(q.startKey,q.customerSequence).second)continue;
            ++st.distinct;++g.generated;
            ensure(validTrial(d,q)&&!hasRepeatedCustomers(q),"22 infeasible cover");
            if(y.ng?!ngRouteAllowed(q,*y.ng,y.context):!routeAllowed(q,y.context))continue;
            double rc=price(d,q,y);
            if(rc>=-tol){++st.positive;continue;}
            if(audit){
                log<<"P "<<trial<<' '<<rc<<' '<<q.startKey;
                for(auto v:q.customerSequence)log<<' '<<v;
                log<<'\n';
            }
            out.push_back(q);
            st.members+=q.customerSequence.size();
            ++g.sent;++st.offered;
            if(out.size()>=budget)break;
        }
        if(audit)log<<"I "<<trial<<' '<<out.size()<<'\n';
    }
    if(audit)log<<"E\n";
    st.seconds=sec(clock);g.search+=st.seconds;
}
} // Sampling22
