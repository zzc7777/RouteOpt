// Return repaired routes as ordinary heuristic candidates. The original
// validator, LP insertion and stabilization code consumes the result. No
// master is changed here. The caller prohibits exact and perturbed search
// prices. A SoftBox LP can generate candidates but never a certificate.
bool inHeuristic(const StageData& d,const DVRP_RmpController& rmp,const RmpLpResult& lp,
                 PricingResult& p){
    const bool poolFirst=inLoop==1;
    if(!inLoop||mode.empty()||!d.stage.stageId||w.fresh.size()!=1||w.past.pool.empty()||
       st.calls>=passes||(!seed.empty()&&!st.seedBase))return false;
    ensure(root&&p.level!=PricingLevel::Exact&&!p.heuristicOnly&&p.starts.empty()&&
           lp.phase==RmpPhase::Cost&&lp.duals&&!lp.duals->heuristicOnly&&
           !lp.relaxCapacity&&lp.duals->branches.empty()&&lp.duals->cutDuals.empty()&&
           lp.duals->capacityDuals.empty()&&p.stageId==lp.stageId&&p.stamp==lp.stamp&&
           p.modelRevision==lp.modelRevision&&p.context==lp.context&&p.cuts==lp.cuts,
           "not an ordinary initial heuristic price");
    auto& z=w.z;
    auto t=Tick::now();
    if(!st.calls){
        z.initialCols=rmp.columns().size();z.firstVal=*lp.objective;
        Engine e(d,w.past,d.index.at(*w.fresh.begin()));e.generate();e.activate();
        z.generatedH=st.kept;z.build+=sec(t);
        t=Tick::now();
    }
    if(st.offeredOnce.empty())st.offeredOnce.assign(st.candidates.size(),0);
    ++st.calls;++st.heurRounds;
    st.boxRounds+=lp.softBoxActive;
    z.lastVal=*lp.objective;
    auto& y=*lp.duals;
    const int cap=std::min(160,batch*d.n()+4);
    const int native=int(p.candidates.size());
    ensure(!poolFirst||native==0,"native first mismatch");
    std::set<Key> have;
    for(auto& c:p.candidates)have.emplace(c.route.startKey,c.route.customerSequence);
    for(auto& c:rmp.columns())have.emplace(c.route.startKey,c.route.customerSequence);
    int offered=0;
    if(detail){
        for(auto& [id,v]:y.customers)
            loopPrice<<d.stage.stageId<<','<<st.calls<<','<<id<<','<<v<<'\n';
        for(auto& [k,v]:y.externalStarts)
            loopPrice<<d.stage.stageId<<','<<st.calls<<','<<-k<<','<<v<<'\n';
        for(const auto& c:p.candidates)
            alongside<<d.stage.stageId<<','<<st.calls<<','<<c.route.startKey<<','
                     <<routeKey(c.route.customerSequence)<<'\n';
    }
    const Completion charge{d,*w.fresh.begin()};
    for(std::size_t i=0;i<st.candidates.size()&&offered<cap;++i){
        if(st.offeredOnce[i])continue;
        const auto& r=st.candidates[i].r;
        const int k=r.startKey;
        const auto& seq=r.customerSequence;
        // Match the native witness validator's summation order.
        double sum=0.;
        for(int id:seq)sum+=y.customers.at(id);
        const double vehicle=k?y.externalStarts.at(k):0.;
        if(st.candidates[i].cost-sum-vehicle>=-tol)continue;
        if(have.contains({k,seq}))continue;
        double cost=charge.distance(r);
        const double rc=cost-sum-vehicle;
        if(rc>=-tol)continue;
        ensure(validTrial(d,r),"invalid heuristic repair");
        if(detail){
            offerLog<<d.stage.stageId<<','<<st.calls<<','<<k<<','<<routeKey(seq)
                    <<','<<rc<<','<<vehicle<<',';
            bool first=true;
            for(int id:seq){
                if(!first)offerLog<<'|';first=false;offerLog<<y.customers.at(id);
            }
            offerLog<<'\n';
        }
        p.candidates.push_back({r,cost,rc});
        st.offeredOnce[i]=1;++offered;
    }
    // Keep ranking from changing LP order within the accepted block.
    std::sort(p.candidates.begin()+native,p.candidates.end(),[](const auto& a,const auto& b){
        return std::tie(a.route.startKey,a.route.customerSequence)<
               std::tie(b.route.startKey,b.route.customerSequence);
    });
    if(detail)loopLog<<d.stage.stageId<<','<<st.calls<<','<<(p.level==PricingLevel::Light?0:1)
                     <<','<<lp.softBoxActive<<','<<native<<','<<offered<<'\n';
    for(std::size_t j=native;j<p.candidates.size();++j)
        observeAction(st.quoteTag,st.calls,p.candidates[j].route);
    st.bundleOffers+=offered;
    st.parallelCalls+=native>0&&offered>0;
    st.offered+=offered;z.addedH+=offered;z.calls+=offered>0;
    z.add+=sec(t);
    return offered!=0;
}
