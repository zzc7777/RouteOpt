// A compact working set of negative columns. The original complete result
// is validated, used for all bounds and never mutated. Every start keeps its
// actual minimum witness. This helper is called only on productive batches.
namespace Admission22 {
thread_local bool enabled,rows,audit;
thread_local std::ofstream checks;
struct Status {
    size_t batches{},before{},after{},witness{},extra{};
    double seconds{};
    std::vector<double> loss;
};
thread_local Status status;
void init(){
    const auto policy=option("HP_PACK22");
    enabled=!policy.empty();
    if(!enabled)return;
    rows=option("HP_POST22")=="rows";
    ensure(!Arc22::mode.empty()&&option("HP_PACKWHEN22")=="full"&&policy=="prob"&&
        (rows||option("HP_POST22").empty()),"only verified exact batches");
    audit=option("HP_CHECK22")=="1";
    if(audit){
        ensure(w.replay,"single-state diagnostics only");
        checks.exceptions(std::ios::badbit|std::ios::failbit);
        checks.open("admitted22.txt");
        checks<<std::setprecision(17);
    }
}
void ranks(){
    if(!status.loss.empty())return;
    const auto& g=Arc22::data;
    std::vector<std::vector<int>> from(g.N),to(g.L);
    for(const auto& e:g.edges){from[e.u].push_back(e.u*g.L+e.v);to[e.v].push_back(e.u*g.L+e.v);}
    status.loss.assign(g.N*g.L,0.);
    auto order=[&](std::vector<int>& ids){
        std::sort(ids.begin(),ids.end(),[&](int a,int b){
            return g.scores[a]==g.scores[b]?a<b:g.scores[a]>g.scores[b];
        });
        if(ids.empty())return;
        const bool network=Arc22::mode=="net";
        const auto penalty=[&](size_t i){
            if(network)return g.scores[ids.front()]-g.scores[ids[i]];
            // Harmonic weights convert a deterministic ordering into a
            // conditional distribution without any training.
            return std::log1p(double(i));
        };
        double total=0.;
        for(size_t i=0;i<ids.size();++i)total+=std::exp(-penalty(i));
        const double shift=std::log(total);
        for(size_t i=0;i<ids.size();++i)status.loss[ids[i]]+=penalty(i)+shift;
    };
    for(int i=1;i<g.N;++i)order(from[i]);
    for(int i=1;i<=g.n;++i)order(to[i]);
}
double loss(const StageData& d,const StageRoute& r){
    if(r.customerSequence.empty())return 0.;
    const auto& g=Arc22::data;
    int u=0;
    if(r.startKey){
        auto it=std::find(g.id.begin()+g.L,g.id.end(),-r.startKey);
        ensure(it!=g.id.end(),"22 unknown origin");
        u=int(it-g.id.begin());
    }
    double val=0;
    for(int k:r.customerSequence){
        int v=d.index.at(k);val+=status.loss[u*g.L+v];u=v;
    }
    return (val+status.loss[u*g.L+g.n+1])/(1.+r.customerSequence.size());
}
void select(const StageData& d,const PricingResult& full,bool repricing,
            std::vector<PricedRoute>& out){
    if(!Arc22::data.n||w.fresh.size()!=1)return;
    const auto& batch=full.candidates;
    const size_t cap=std::max(16,2*d.n());
    if(batch.size()<=cap)return;
    const auto t=Tick::now();
    ensure(d.n()==Arc22::data.n&&d.stage.stageId==mask.stage,"22 stale column scoring");
    ranks();
    std::map<int,size_t> best;
    std::map<int,const PricedRoute*> witnesses;
    for(const auto& start:full.starts)if(start.bestRoute)witnesses[start.startKey]=&*start.bestRoute;
    std::vector<std::pair<double,size_t>> priority;priority.reserve(batch.size());
    for(size_t i=0;i<batch.size();++i){
        const auto& c=batch[i];const int k=c.route.startKey;
        const auto& w0=*witnesses.at(k);
        if(w0.route.customerSequence==c.route.customerSequence&&w0.reducedCost==c.reducedCost)best[k]=i;
        const double cost=loss(d,c.route);
        ensure(std::isfinite(cost)&&c.reducedCost<0,"22 invalid column score");
        priority.emplace_back(cost-std::log(-c.reducedCost),i);
    }
    std::vector<unsigned char> take(batch.size());
    for(const auto& [k,i]:best)take[i]=1;
    for(const auto& c:batch)ensure(best.contains(c.route.startKey),"22 exact witness omitted");
    std::sort(priority.begin(),priority.end());
    size_t size=best.size();
    for(auto [v,i]:priority){
        if(size>=cap)break;
        if(!take[i]){take[i]=1;++size;}
    }
    if(audit){
        checks<<"B "<<1<<' '<<batch.size()<<' '<<size<<' '<<cap<<'\n';
        for(size_t i=0;i<batch.size();++i){
            const auto& c=batch[i];
            checks<<int(take[i])<<' '<<int(best.at(c.route.startKey)==i)<<' '<<c.reducedCost
                  <<' '<<loss(d,c.route)<<' '<<c.route.startKey;
            for(int v:c.route.customerSequence)checks<<' '<<v;
            checks<<'\n';
        }
    }
    out.reserve(size);
    for(size_t i=0;i<batch.size();++i)if(take[i])out.push_back(batch[i]);
    ensure(!out.empty()&&out.size()==size&&!best.empty(),"22 empty admission");
    ++status.batches;status.before+=batch.size();status.after+=out.size();
    status.witness+=best.size();
    if(repricing)status.extra+=batch.size();
    status.seconds+=sec(t);
}

} // Admission22

// Report actual work after the stage clock has stopped, including when
// there was no eligible initial LP. Do not follow expired StageData pointers.
void report22(const StageProblem& s){
    if(Arc22::mode.empty())return;
    if(Admission22::audit){Admission22::checks<<"E\n";Admission22::checks.close();}
    const auto& g=Arc22::data;
    const auto& t=Arc22::Sampling22::st;
    const auto& h=Admission22::status;
    const bool first=w.replay||s.stageId==0;
    std::ofstream out("actions.csv",first?std::ios::trunc:std::ios::app);
    out.exceptions(std::ios::badbit|std::ios::failbit);
    if(first)
        out<<"stage,graphs,arcs,net_calls,encode,infer,search,extensions,generated,sent,accepted,"
             "draws,joins,paths,unique,packets,priced,submitted,witnesses,selection,"
             "masked,source_use,light_applied,heavy_applied,extra_eligible\n";
    out<<s.stageId<<','<<g.graphs<<','<<g.edges.size()<<','<<g.calls<<','<<std::setprecision(17)
       <<g.encode<<','<<g.infer<<','<<g.search<<','<<g.expanded<<','<<g.generated<<','<<g.sent<<','
       <<w.z.addedH<<','<<t.trials<<','<<t.joins<<','<<t.paths<<','<<t.distinct<<','<<h.batches<<','
       <<h.before<<','<<h.after<<','<<h.witness<<','<<h.seconds<<','
       <<int(Arc22::noHistory)<<','<<Arc22::Gate22::nCall<<','<<light22<<','<<heavy22<<','<<h.extra<<'\n';
}
