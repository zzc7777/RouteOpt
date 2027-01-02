// Greedy selection conditional on this event's feasible plan.
// Each column is a vector of covered customers and its optional vehicle row.
// The inverse update is only a scoring device. No basis, bound or proof is
// supplied to the master. The original column order survives future reprices.
std::vector<int> span25(const StageData& d,const Routes& base,int cap,
                        const std::set<Key>& seen){
    std::vector<int> pool;pool.reserve(6*cap);
    for(int j=0;j<int(st.candidates.size())&&int(pool.size())<6*cap;++j){
        const auto& r=st.candidates[j].r;
        if(!seen.contains({r.startKey,r.customerSequence}))pool.push_back(j);
    }
    const int n=int(pool.size());
    if(n<=cap)return pool;
    std::map<int,int> extra;
    int dim=d.n();
    for(const auto& s:d.stage.externalStarts)extra.emplace(s.startKey,dim++);
    auto rows=[&](const StageRoute& r){
        std::vector<int> v;v.reserve(r.customerSequence.size()+1);
        if(r.startKey)v.push_back(extra.at(r.startKey));
        for(int id:r.customerSequence)v.push_back(d.index.at(id)-1);
        return v;
    };
    // Since the feasible starting plan partitions all rows, its column vectors
    // are disjoint. Hence the inverse of I + sum aa' is available by blocks.
    std::vector<double> inv(dim*dim),step(dim),value(n);
    std::vector<unsigned char> covered(dim);
    for(int j=0;j<dim;++j)inv[j*dim+j]=1.;
    for(const auto& r:base){
        const auto support=rows(r);
        const double w=1./(support.size()+1.);
        for(int i:support){
            ensure(!covered[i],"initial plan overlap");covered[i]=1;
            for(int j:support)inv[i*dim+j]-=w;
        }
    }
    ensure(std::all_of(covered.begin(),covered.end(),[](auto v){return v!=0;}),"incomplete plan");
    std::vector<std::vector<int>> ix;ix.reserve(n);
    for(int j=0;j<n;++j){
        ix.push_back(rows(st.candidates[pool[j]].r));
        double y=1.;
        for(int a:ix.back())for(int b:ix.back())y+=inv[dim*a+b];
        value[j]=y;
    }
    // rank is one-based among as-yet unseen edits. Monotone decreasing
    // leverage gives lazy upper bounds. Use smallest rank on a tie.
    struct Item { double bound; int id,iteration; };
    auto less=[](const Item& a,const Item& b){
        return a.bound==b.bound?a.id>b.id:a.bound<b.bound;
    };
    std::vector<Item> heap;heap.reserve(n);
    auto item=[&](int i,int h){return Item{std::floor(1.e9*value[i]*value[i]/(i+1.)+.5),i,h};};
    for(int i=0;i<n;++i)heap.push_back(item(i,0));
    std::make_heap(heap.begin(),heap.end(),less);
    std::vector<int> selected;selected.reserve(cap);
    for(int h=0;h<cap;){
        std::pop_heap(heap.begin(),heap.end(),less);
        auto top=heap.back();heap.pop_back();
        const int j=top.id;
        if(top.iteration!=h){
            double y=1.;
            for(int a:ix[j])for(int b:ix[j])y+=inv[dim*a+b];
            ensure(y>=1.-1.e-8 && y<=value[j]+1.e-8,"invalid incremental row coverage");
            value[j]=y;heap.push_back(item(j,h));std::push_heap(heap.begin(),heap.end(),less);
            continue;
        }
        selected.push_back(pool[j]);++h;
        if(h==cap)break;
        std::fill(step.begin(),step.end(),0.);
        for(int a:ix[j]){
            auto row=inv.data()+a*dim;
            for(int b=0;b<dim;++b)step[b]+=row[b];
        }
        const double w=1./value[j];
        for(int a=0;a<dim;++a)if(step[a]!=0.){
            auto row=inv.data()+a*dim;
            const double v=step[a]*w;
            for(int b=0;b<dim;++b)row[b]-=v*step[b];
        }
    }
    return selected;
}

// Keep the highest-priority independent changes relative to the repaired
// partition. This is only a decoder; it never installs a solver basis.
std::vector<int> independent25(const StageData& d,const Routes& base,int cap,
                               const std::set<Key>& seen){
    std::vector<int> pool;
    for(int j=0;j<int(st.candidates.size())&&int(pool.size())<4*cap;++j){
        const auto& r=st.candidates[j].r;
        if(!seen.contains({r.startKey,r.customerSequence}))pool.push_back(j);
    }
    if(int(pool.size())<=cap)return pool;
    std::map<int,int> extra;
    int dim=d.n();
    for(const auto& s:d.stage.externalStarts)extra.emplace(s.startKey,dim++);
    auto indices=[&](const StageRoute& r){
        std::vector<int> v;
        if(r.startKey)v.push_back(extra.at(r.startKey));
        for(int id:r.customerSequence)v.push_back(d.index.at(id)-1);
        return v;
    };
    std::vector<std::vector<int>> part;
    std::vector<unsigned char> taken(dim);
    for(const auto& r:base){
        part.push_back(indices(r));
        for(int i:part.back()){ensure(!taken.at(i),"overlap in plan");taken[i]=1;}
    }
    ensure(std::all_of(taken.begin(),taken.end(),[](auto v){return v!=0;}),"missing initial row");
    const int limit=std::min(cap,dim-int(part.size()));
    std::vector<std::vector<double>> basis;
    std::vector<double> v(dim);
    std::vector<unsigned char> picked(pool.size());
    std::vector<int> order;
    for(int j=0;j<int(pool.size())&&int(basis.size())<limit;++j){
        std::fill(v.begin(),v.end(),0.);
        for(int i:indices(st.candidates[pool[j]].r))v.at(i)=1.;
        for(auto& z:part){
            double total=0.;for(int t:z)total+=v[t];
            if(!total)continue;
            const double avg=total/z.size();
            for(int t:z)v[t]-=avg;
        }
        // Reorthogonalize once to avoid accepting dependent modifications
        // due to roundoff when the dimension is nearly exhausted.
        for(int h=0;h<2;++h){
            for(auto& z:basis){
                double dot=0.;for(int t=0;t<dim;++t)dot+=z[t]*v[t];
                if(dot!=0.)for(int t=0;t<dim;++t)v[t]-=dot*z[t];
            }
        }
        double norm2=0.;for(double x:v)norm2+=x*x;
        if(norm2<=1.e-9)continue;
        const double factor=1./std::sqrt(norm2);
        for(auto& x:v)x*=factor;
        basis.push_back(v);
        picked[j]=1;order.push_back(pool[j]);
    }
    for(int j=0;int(order.size())<cap;++j)if(!picked[j])order.push_back(pool[j]);
    return order;
}
