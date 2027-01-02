// Isolated diagnostic. This is a starting point, never a proof.
// The complete incumbent covers every row exactly once. Complete its basis
// by trying existing real columns in priority order, then native singletons.
// Binary elimination is exact: a determinant nonzero mod 2 is odd over Z
// and therefore nonzero over R. We may skip real-independent columns. If
// no full certificate is found, submit nothing and keep the same master.
std::vector<std::size_t> DVRP_RmpController::startFromPlan25(
        const std::vector<StageRoute>& order,std::size_t active,bool useEdits) {
    auto& p=*impl_;
    p.requireUsable();
    const auto m=p.rows.size();
    if(!active||active>m||order.size()<active||m!=p.artificialRows.size()||
       p.phase!=RmpPhase::Feasibility||p.recentOptimal||p.options.relaxCapacity||
       !p.softColumns.empty()||p.columnRows.size()!=p.columns.size())return {};
    for(std::size_t i=0;i<m;++i){
        const auto& row=p.rows[i];
        if((row.kind!=RmpRowKind::Customer&&row.kind!=RmpRowKind::ExternalStart)||
           row.sense!='E'||row.rhs!=1.||row.lpRow!=int(i))return {};
    }
    std::vector<int> rowStatus(m,SolverAtLower),colStatus(m+p.columns.size(),SolverAtLower);
    std::vector<std::size_t> ids;
    ids.reserve(m);
    const std::size_t words=(m+63)/64;
    std::vector<unsigned long long> pivots(m*words),v(words);
    std::vector<unsigned char> have(m),covered(m);
    auto accept=[&](std::size_t id,bool plan){
        const auto& col=p.columns.at(id);
        input(col.id==id && col.lpColumn==int(m+id),"basis column index");
        if(colStatus[m+id]==SolverBasic)return false;
        std::fill(v.begin(),v.end(),0);
        for(int r:p.columnRows.at(id)){
            input(r>=0 && r<int(m),"invalid row index");
            const auto bit=1ULL<<(r%64);
            input(!(v.at(r/64)&bit),"nonbinary initial repair");
            v[r/64]|=bit;
            if(plan){
                input(!covered.at(r),"overlapping plan in basis");
                covered[r]=1;
            }
        }
        for(std::size_t j=0;j<m;++j){
            if(!(v[j/64]&(1ULL<<(j%64))))continue;
            auto pivot=pivots.data()+j*words;
            if(have[j]){
                for(std::size_t k=j/64;k<words;++k)v[k]^=pivot[k];
                continue;
            }
            std::copy(v.begin(),v.end(),pivot);
            have[j]=1;
            colStatus[m+id]=SolverBasic;
            ids.push_back(id);
            return true;
        }
        return false;
    };
    for(std::size_t i=0;i<(useEdits?order.size():active)&&ids.size()<m;++i){
        const auto& r=order[i];
        auto id=p.columnIds.at(Impl::RouteKey{r.startKey,r.customerSequence});
        const bool took=accept(id,i<active);
        input(took||i>=active,"dependent repaired plan");
    }
    input(std::all_of(covered.begin(),covered.end(),[](auto x){return x==1;}),"incomplete plan");
    for(const auto& c:p.columns){
        if(ids.size()==m)break;
        if(c.route.customerSequence.size()<=1)accept(c.id,false);
    }
    if(ids.size()!=m)return {};
    // Actual initial point: plan columns one; every other variable zero.
    // No model bound, objective, row, or feasibility check is changed.
    p.invalidateResult();
    try {
        checked(p.owner.solver.setBasis(colStatus.data(),rowStatus.data()),"set ordered repair start");
    }catch(...){p.usable=false;throw;}
    return ids;
}
