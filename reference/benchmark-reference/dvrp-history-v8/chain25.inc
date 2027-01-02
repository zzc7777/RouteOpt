// Included inside Edit25::Completion. Only the complete solution is proposed.
// Keep the ranked edits intact. Replacing a route reopens all its old rows
// (customers and external vehicle), so a second replacement can close the gap.
void chain(const Routes& /*sent*/,Routes& proposal){
    if(!project())return;
    Routes direct=base;
    if(insert(direct,fresh))examine(direct,proposal,0);

    constexpr int roots=24,depth=5,width=3,perRow=48;
    using Rows=std::bitset<256>; // Entire 100-customer stage, including the vehicles.
    const int n=d.n(),m=int(d.stage.externalStarts.size());
    if(st.candidates.empty()||n+m>int(Rows{}.size()))return;
    auto local=[&](int id){return d.index.at(id)-1;};
    std::map<int,int> vehicle;
    for(int i=0;i<m;++i)vehicle.emplace(d.stage.externalStarts[i].startKey,n+i);
    auto rows=[&](const StageRoute& r){
        Rows b;
        if(r.startKey)b.set(vehicle.at(r.startKey));
        for(int id:r.customerSequence)b.set(local(id));
        return b;
    };
    Rows customers;
    for(int i=0;i<n;++i)customers.set(i);
    std::vector<Rows> owner(n+m);
    std::vector<Rows> oldRows;
    std::vector<double> oldCost;
    for(auto& r:base){
        auto b=rows(r);
        if(r.startKey)owner[vehicle.at(r.startKey)]=b;
        for(int id:r.customerSequence)owner[local(id)]=b;
        oldRows.push_back(b);oldCost.push_back(distance(r));
    }
    struct Option {const StageRoute* r;Rows hit,open;double cost;};
    std::vector<Option> lib;
    lib.reserve(st.candidates.size()+n*(m+1));
    auto put=[&](const StageRoute& r,double cost){
        Rows hit,open;
        auto touch=[&](int i){hit.set(i);open|=owner[i];};
        if(r.startKey)touch(vehicle.at(r.startKey));
        for(int id:r.customerSequence)touch(local(id));
        lib.push_back({&r,hit,open,cost});
        return int(lib.size())-1;
    };
    // The anchor ID is the one-based rank in variants25.csv, including edits
    // that were not negative at the first LP and hence were not submitted.
    std::vector<std::pair<int,int>> anchors;
    std::vector<Seq> ranked(n),single(n);
    for(int i=0;i<int(st.candidates.size());++i){
        auto& e=st.candidates[i];
        if(e.fresh){
            if(int(anchors.size())<roots&&e.r.customerSequence.size()>1)
                anchors.emplace_back(put(e.r,e.cost),i+1);
            continue;
        }
        int j=-1;
        for(int id:e.r.customerSequence){
            auto& group=ranked[local(id)];
            if(int(group.size())>=perRow)continue;
            if(j<0)j=put(e.r,e.cost);
            group.push_back(j);
        }
    }
    if(anchors.empty())return;

    // Singleton moves may either finish the repair or displace another old
    // customer. Rank them by the extra distance relative to returning empty.
    Routes simple;
    simple.reserve(n*(m+1));
    std::vector<double> back(n+m);
    for(auto [k,i]:vehicle){
        StageRoute empty{k,{}};
        back[i]=validTrial(d,empty)?distance(empty):std::numeric_limits<double>::infinity();
    }
    auto increment=[&](int j){
        int k=lib[j].r->startKey;
        return lib[j].cost-(k?back[vehicle.at(k)]:0.);
    };
    for(auto& c:d.stage.customers)if(c.id!=fresh){
        auto& group=single[local(c.id)];
        auto add=[&](int k){
            StageRoute r{k,{c.id}};
            if(!validTrial(d,r))return;
            simple.push_back(std::move(r));
            group.push_back(put(simple.back(),distance(simple.back())));
        };
        add(0);
        for(auto& v:vehicle)add(v.first);
        std::stable_sort(group.begin(),group.end(),[&](int a,int b){return increment(a)<increment(b);});
    }
    for(auto [anchor,serial]:anchors){
        std::array<int,depth> path{},best{};
        Rows covered;
        int length=0;
        double minimum=std::numeric_limits<double>::infinity();
        auto extend=[&](auto&& self,int j,int level,Rows used,Rows open,double cost)->void{
            auto& e=lib[j];
            if((used&e.hit).any())return;
            path[level++]=j;
            used|=e.hit;open|=e.open;cost+=e.cost;
            Rows gap=open&customers&~used;
            if(gap.none()){
                for(int i=0;i<int(base.size());++i){
                    auto& r=base[i];
                    if(!(oldRows[i]&used).any())cost+=oldCost[i];
                    else if(r.startKey&&!used.test(vehicle.at(r.startKey)))cost+=back[vehicle.at(r.startKey)];
                }
                if(cost<minimum-1.e-8){minimum=cost;best=path;length=level;covered=used;}
                return;
            }
            if(level==depth)return;
            int i=0;
            while(!gap.test(i))++i; // Earliest exposed customer in stage order.
            int number=0;
            for(int k:ranked[i])if(!(lib[k].hit&used).any()){
                self(self,k,level,used,open,cost);
                if(++number==width)break;
            }
            bool seen[2]{};
            for(int k:single[i])if(!(lib[k].hit&used).any()){
                const bool displaces=(lib[k].open&customers&~open).any();
                if(seen[displaces])continue;
                seen[displaces]=true;
                self(self,k,level,used,open,cost);
                if(seen[0]&&seen[1])break;
            }
        };
        extend(extend,anchor,0,Rows{},Rows{},0.);
        if(!length)continue;
        Routes work;
        for(auto& r:base){
            if(!(rows(r)&covered).any())work.push_back(r);
            else if(r.startKey&&!covered.test(vehicle.at(r.startKey)))work.push_back({r.startKey,{}});
        }
        for(int i=0;i<length;++i)work.push_back(*lib[best[i]].r);
        examine(work,proposal,serial);
    }
}
