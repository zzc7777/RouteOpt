// Inserted in Engine, with access to an immutable StageData and projected
// historical orders. All indices here are internal until converted by ids.
    Rewrite27::Graph graph27()const{
        Rewrite27::Graph g;
        g.n=n;
        std::size_t size=0;
        for(const auto& a:templates)size+=a.q.size();
        g.x.reserve(size);g.order.reserve(size);g.customer.reserve(size);
        const auto& x=s.customers[fresh-1];
        double D=1.;
        for(int j=1;j<=n;++j)D=std::max(D,double(d.distances[j][n+1]));
        const auto& dist=d.distances;
        for(const auto& a:templates){
            const int k=starts.contains(a.source)?a.source:0;
            const auto& origin=*starts.at(k);
            const auto& legs=d.sourceDistances.at(k);
            int prev=0;
            double length=0.,payment=0.,load=0.,close=1.e30;
            const int len=int(a.q.size());
            for(int c:a.q){
                length+=prev?dist[prev][c]:legs[c];prev=c;
                load+=s.customers[c-1].demand;
                payment+=previous[c];close=std::min(close,double(dist[c][fresh]));
            }
            length+=dist[prev][n+1];
            double t=origin.startTime;
            for(int h=0;h<len;++h){
                const int c=a.q[h],l=h?a.q[h-1]:0,r=h+1<len?a.q[h+1]:n+1;
                const auto& u=s.customers[c-1];
                const double in=l?dist[l][c]:legs[c],out=dist[c][r],jump=l?dist[l][r]:legs[r];
                const double toX=l?dist[l][fresh]:legs[fresh],xTo=dist[fresh][r];
                const double bypass=in+out-jump;
                t+=in;
                g.order.push_back(int(g.offset.size())-1);g.customer.push_back(c);
                auto& v=g.x.emplace_back();
                int j=0;
                auto put=[&](double num){
                    ensure(std::isfinite(num)&&j<Rewrite27::Inputs,"bad parent feature");
                    v[j++]=float(std::clamp(num,-5.,5.));
                };
                put(a.planned);put(a.wt);put(a.rc<=tol);put(a.rc/D);
                put(std::log1p(a.freq)/4.);put(k!=0);put(len/10.);
                put((a.originalSize-len)/10.);put(length/D);put((payment-length)/D);
                put((origin.remainingCapacity-load)/cap);put(close/D);
                put(x.demand/cap);put((x.readyTime-s.currentTime)/horizon);
                put((x.dueDate-s.currentTime)/horizon);put((s.currentTime-old.time)/horizon);
                put(n/60.);put(s.externalStarts.size()/12.);
                put(h==0);put(h==len-1);put(double(h)/len);put(u.demand/cap);
                put(previous[c]/D);put(in/D);put(out/D);put(bypass/D);
                put((bypass-previous[c])/D);put(dist[c][fresh]/D);
                put((toX+dist[fresh][c]-in)/D);put((dist[c][fresh]+xTo-out)/D);
                put((toX+xTo-in-out+previous[c])/D);
                put((u.dueDate-t)/horizon);put((u.readyTime-t)/horizon);
                put((x.dueDate-(t-in+toX))/horizon);
                put(l?std::log1p(frequency[l*L+c])/6.:0.);
                put(r<=n?std::log1p(frequency[c*L+r])/6.:0.);
                ensure(j==Rewrite27::Inputs,"incomplete parent feature");
                t=std::max(t,double(u.readyTime))+u.serviceTime;
            }
            g.offset.push_back(int(g.x.size()));
        }
        return g;
    }
    void write27(std::ostream& meta,std::ostream& bin,int state,const Rewrite27::Graph& g)const{
        for(const auto& a:templates){
            meta<<state<<' '<<a.id<<' '<<a.source;
            for(int j:a.q)meta<<' '<<ids.at(j);
            meta<<'\n';
        }
        static_assert(sizeof(Rewrite27::X)==sizeof(float)*Rewrite27::Inputs);
        if(!g.x.empty())bin.write(reinterpret_cast<const char*>(g.x.data()),sizeof(Rewrite27::X)*g.x.size());
    }
    // Nonlearned control. For each possible contiguous deletion use the
    // travel saved less the old shadow value of all visits foregone.
    // The new request is compared with its ordinary depot round trip.
    std::array<float,4> direct27(const Mother& a,Rewrite27::Span* cut)const{
        const auto& q=a.q;
        const int len=int(q.size()),start=starts.contains(a.source)?a.source:0;
        const auto& v=d.sourceDistances.at(start);
        const auto& edge=d.distances;
        const double solo=d.sourceDistances.at(0)[fresh]+edge[fresh][n+1];
        const double base=-a.rc+20.*a.wt+.01*std::log1p(a.freq);
        std::array<float,4> rank{float(base),-1.e30f,-1.e30f,-1.e30f};
        auto at=[&](int i,int j){return i?edge[i][j]:v[j];};
        for(int i=0;i<=len;++i){
            const int l=i?q[i-1]:0,r=i<len?q[i]:n+1;
            const double extra=at(l,fresh)+edge[fresh][r]-at(l,r);
            rank[1]=std::max(rank[1],float(base+solo-extra));
            double paid=0.,cost=0.;
            for(int j=i;j<len&&j-i+1<len;++j){
                const int u=q[j],end=j+1<len?q[j+1]:n+1;
                paid+=previous[u];cost+=at(j>i?q[j-1]:l,u);
                for(int x=0;x<2;++x){
                    if(len-j+i-1+x<2)continue;
                    const double connect=x?at(l,fresh)+edge[fresh][end]-solo:at(l,end);
                    const float value=float(base+cost+edge[u][end]-connect-paid);
                    if(value>rank[2+x]){cut[x]={i,j,value};rank[2+x]=value;}
                }
            }
        }
        return rank;
    }
    // Realize a selected action, first choosing one legal source (retaining
    // the inherited source whenever it works), then a different source.
    // For this fixed vehicle and coverage no pricier gap can improve the
    // reduced cost of the uncut, unbranched root. No prediction enters LP.
    bool apply27(const Mother& a,int op,const Rewrite27::Span& cut,float value,int attempt){
        Seq q=a.q;
        const int x=op%2;
        if(op>=2){
            if(cut.i<0)return false;
            ensure(cut.i<=cut.j&&cut.j<int(q.size()),"invalid edit boundaries");
            q.erase(q.begin()+cut.i,q.begin()+cut.j+1);
        }
        if(q.empty()||int(q.size())+x<2)return false;
        Option first,second;
        auto prefer=[&](const Option& u,const Option& z){
            if(u.start<0)return false;
            if(z.start<0)return true;
            const bool oldU=u.start==a.source,oldZ=z.start==a.source;
            if(oldU!=oldZ)return oldU;
            return std::tie(u.dist,u.start,u.gap)<std::tie(z.dist,z.start,z.gap);
        };
        auto offer=[&](const Option& u){
            if(u.start<0)return;
            if(first.start==u.start){
                if(prefer(u,first))first=u;
            }else if(prefer(u,first)){
                second=first;first=u;
            }else if(prefer(u,second))second=u;
        };
        if(x){
            // Inspect only gaps in the chosen retained order. For a given
            // gap all legal starts share the same internal length, so the
            // best two starts suffice for the best two distinct vehicles.
            for(int j=0;j<=int(q.size());++j){
                q.insert(q.begin()+j,fresh);
                const auto u=probe(q,a.source,j);offer(u);
                if(u.start>=0&&starts.size()>1)offer(probe(q,-1,j,u.start));
                q.erase(q.begin()+j);
            }
        }else{
            first=probe(q,a.source);
            if(first.start>=0&&starts.size()>1)second=probe(q,-1,-1,first.start);
        }
        if(first.start<0)return false;
        for(const auto& u:{first,second}){
            if(u.start<0)continue;
            Edit b;b.parent=a.id;b.fresh=x!=0;b.cost=u.dist;b.value=value;
            b.r.startKey=u.start;
            for(int j=0;j<=int(q.size());++j){
                if(j==u.gap)b.r.customerSequence.push_back(ids[fresh]);
                if(j<int(q.size()))b.r.customerSequence.push_back(ids[q[j]]);
            }
            auto& pool=st.candidates;
            auto [pos,added]=distinct.emplace(Key{b.r.startKey,b.r.customerSequence},int(pool.size()));
            if(detail){
                Rewrite27::edits<<a.id<<','<<op<<','<<(op>=2?cut.i:-1)<<','<<(op>=2?cut.j:-1)
                    <<','<<u.start<<','<<u.gap<<','<<routeKey(b.r.customerSequence)<<','
                    <<value<<','<<attempt<<'\n';
            }
            if(added)pool.push_back(std::move(b));
            else if(value>pool[pos->second].value)pool[pos->second]=std::move(b);
        }
        return true;
    }
    void directRewrite27(){
        project();
        if(templates.empty())return;
        using namespace Rewrite27;
        std::vector<Y> output;
        Graph g;
        if(mode=="net"||detail){
            g=graph27();
            if(mode=="net"){
                auto t=Tick::now();
                output=model.predict(g);
                st.infer+=sec(t);++st.net;
            }
            if(detail){
                write27(visits,graph,s.stageId,g);
                if(!output.empty()){
                    std::ofstream y("out27.bin",std::ios::binary);
                    y.exceptions(std::ios::badbit|std::ios::failbit);
                    y.write(reinterpret_cast<const char*>(output.data()),output.size()*sizeof(Y));
                }
            }
        }
        for(int p=0;p<int(templates.size());++p){
            const auto& a=templates[p];const int m=int(a.q.size());
            Span cuts[2];
            std::array<float,4> rank{};
            if(mode=="rule")rank=direct27(a,cuts);
            else{
                const Y* values=output.data()+g.offset[p];
                for(int j=0;j<m;++j)for(int h=0;h<4;++h)rank[h]+=values[j][h]/float(m);
                for(int x=0;x<2;++x)cuts[x]=point(values,m,x);
                if(policy=="fixed")direct27(a,cuts);
            }
            std::array<int,4> order{0,1,2,3};
            std::sort(order.begin(),order.end(),[&](int i,int j){
                return rank[i]!=rank[j]?rank[i]>rank[j]:i<j;
            });
            int attempt=0;
            for(int op:order){
                if(policy=="whole"&&op>=2)continue;
                if(apply27(a,op,cuts[op%2],rank[op],++attempt))break;
            }
        }
        st.variants=int(st.candidates.size());
    }
