// Called once per disclosure from Engine::generate(), before quoting columns.
// All indexes inside Engine are local. The graph, trace and solver use real IDs.
struct EventSource28 {
    int index, graphIndex;
    Seq order;
    Option base;
};
struct EventInput28 {
    std::vector<EventSource28> rows;
    Routes graph;
};
EventInput28 inputs28() {
    EventInput28 input;
    project();
    for(int i=0;i<int(templates.size());++i){
        auto& a=templates[i];
        Seq q=a.q;
        auto z=probe(q,a.source);
        while(z.start<0&&q.size()>1){
            q.erase(q.begin());z=probe(q,a.source);
        }
        if(z.start<0)continue;
        StageRoute r;r.startKey=z.start;
        for(int j:q)r.customerSequence.push_back(ids.at(j));
        observeAction(st.input28,a.id,r);
        const int g=q.size()>=2?int(input.graph.size()):-1;
        input.rows.push_back({i,g,std::move(q),z});
        if(g>=0)input.graph.push_back(std::move(r));
    }
    st.nsource28=int(input.graph.size());
    return input;
}

void eventRepair28(){
    auto input=inputs28();
    const bool learned=liveMode28=="mask";
    std::vector<int> slot;
    Rewrite27::Graph graph;
    std::vector<Rewrite27::Y> output;
    if(learned&&!input.graph.empty()){
        const auto t=Tick::now();
        slot.reserve(input.graph.size());
        for(const auto& r:input.graph)slot.push_back(EventObs28::virtualGap(d,r,ids.at(fresh)));
        graph=EventObs28::observe(d,input.graph,slot);
        output=liveNet28.predict(graph);
        ++st.net;st.infer+=sec(t);
        if(detail){
            std::ofstream file("mask28.bin",std::ios::binary);
            file.exceptions(std::ios::failbit|std::ios::badbit);
            const int header[]={1,int(output.size())};
            file.write(reinterpret_cast<const char*>(header),sizeof(header));
            file.write(reinterpret_cast<const char*>(graph.x.data()),graph.x.size()*sizeof(Rewrite27::X));
            file.write(reinterpret_cast<const char*>(output.data()),output.size()*sizeof(Rewrite27::Y));
        }
    }
    std::ofstream log;
    if(detail){
        log.open("parents28.csv");log.exceptions(std::ios::failbit|std::ios::badbit);
        log<<"mother,start,old,preferred,kept\n";
    }
    for(const auto& row:input.rows){
        const auto& a=templates[row.index];
        const auto& z=row.base;
        const auto& oldOrder=row.order;
        const int g=row.graphIndex;
        emit(a,oldOrder,z,0.);
        if(starts.size()>1&&g>=0){
            auto other=probe(oldOrder,-1,-1,z.start);
            if(other.start>=0)emit(a,oldOrder,other,other.dist-z.dist);
        }
        // One retained subsequence per real historical source. A one-customer
        // source cannot spare a stop. The virtual x is a context node only.
        Seq q;
        double displaced=0.;
        for(int j=0;j<int(oldOrder.size());++j){
            if(!learned||g<0||output.at(graph.offset.at(g)+j+int(j>=slot.at(g)))[0]>=0.f)
                q.push_back(oldOrder[j]);
            else displaced+=previous.at(oldOrder[j]);
        }
        const bool edited=q.size()!=oldOrder.size();
        st.ncut28+=edited;
        if(detail){
            auto names=[&](const Seq& x){
                Seq body;
                for(int i:x)body.push_back(ids.at(i));
                return body.empty()?std::string("-"):routeKey(body);
            };
            log<<a.id<<','<<z.start<<','<<names(oldOrder)<<','<<a.source<<','<<names(q)<<'\n';
        }
        if(q.empty())continue;
        // Solve the remaining placement problem exactly for the inherited
        // vehicle preference. An edit is unusable if no insertion is feasible.
        Option ins;
        for(int j=0;j<=int(q.size());++j){
            q.insert(q.begin()+j,fresh);
            auto v=probe(q,a.source,j);
            if(v.start>=0&&v.dist<ins.dist)ins=v;
            q.erase(q.begin()+j);
        }
        if(ins.start<0)continue;
        q.insert(q.begin()+ins.gap,fresh);
        auto propose=[&](const Option& v){
            if(v.start<0)return;
            const auto count=st.candidates.size();
            // Price the lost visits at the last known customer dual. This
            // keeps the original deterministic historical queue comparable.
            emit(a,q,v,v.dist-z.dist+displaced);
            if(edited&&st.candidates.size()>count){
                const auto& r=st.candidates.back().r;
                st.known28.emplace(r.startKey,r.customerSequence);
            }
        };
        propose(ins);
        if(starts.size()>1)propose(probe(q,-1,ins.gap,ins.start));
    }
    st.variants=int(st.candidates.size());
}
