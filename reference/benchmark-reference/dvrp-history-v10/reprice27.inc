    // The same graph policy proposes a repair for a quoted master. In the
    // lock control we visit the very same parent queue but replay its initial
    // script instead. A stored initial order can always be repriced normally.
    template<class Prices>
    void respond27(const Prices& prices,int budget){
        using namespace Rewrite27;
        auto& mem=memory;
        ensure(mem.stage==s.stageId&&st.calls>=2,"stale repair memory");
        if(mem.initialSize<0){
            mem.initialSize=int(st.candidates.size());
            for(int h=0;h<mem.initialSize;++h){
                auto& r=st.candidates[h].r;
                mem.distinct.emplace(Key{r.startKey,r.customerSequence},h);
            }
        }
        mem.offers.clear();distinct.swap(mem.distinct);
        const int count=int(mem.saved.size());
        bool manual=response=="manual",locked=response=="lock";
        const double px=prices.customers.at(ids[fresh]);
        double D=1.;
        std::vector<double> pi(n+1);
        for(int v=1;v<=n;++v){
            D=std::max(D,double(d.distances[v][n+1]));
            pi[v]=prices.customers.at(ids[v]);
        }
        struct Decision{
            float priority{};
            std::array<float,4> logits{};
            Span cuts[2];
            int parent{};
        };
        std::vector<Decision> queue(count);
        auto& g=mem.graph;
        std::vector<Y> outputs(mem.hidden.size());
        auto timer=Tick::now();
        for(int h=0;h<count;++h){
            auto& action=queue[h];
            action.parent=h;
            const auto& a=mem.saved[h];int len=int(a.q.size());
            const int k=starts.contains(a.source)?a.source:0;
            double vehicle=k?prices.externalStarts.at(k):0.;
            if(manual){
                double value=vehicle;int prev=0;
                for(int c:a.q){
                    value+=pi[c]-(prev?d.distances[prev][c]:d.sourceDistances.at(k)[c]);
                    prev=c;
                }
                value-=d.distances[prev][n+1];
                action.logits=direct27(a,action.cuts,&pi,value,px);
                action.priority=*std::max_element(action.logits.begin(),action.logits.end());
                continue;
            }
            double sum=0.,diff=0.;
            const int offset=g.offset.at(h);
            for(int j=0;j<len;++j){
                double price=pi[a.q[j]]/D;
                sum+=price;diff+=price-g.x[offset+j][22];
            }
            double left=0.;
            std::array<float,4> score{};
            for(int j=0;j<len;++j){
                const int pos=offset+j;
                const double u=pi[a.q[j]]/D,delta=u-g.x[pos][22];
                double raw[8]={1.,u,px/D,vehicle/D,delta,sum+vehicle/D-g.x[pos][8],
                               left,diff-left-delta};
                left+=delta;
                float fields[8];
                for(int r=0;r<8;++r)fields[r]=float(std::clamp(raw[r],-5.,5.));
                Z temp;
                for(int r=0;r<Width;++r)temp[r]=std::max(0.f,mem.hidden[pos][r]+
                        Model::dot(input+8*r,fields,8));
                Y& out=outputs[pos];
                for(int r=0;r<Outputs;++r){
                    out[r]=model.intercept[r]+Model::dot(model.head+Width*r,temp.data(),Width);
                    ensure(std::isfinite(out[r]),"nonfinite current decision");
                    if(r<4){
                        score[r]+=out[r]/float(len);
                        action.logits[r]+=(locked?mem.initial[pos][r]:out[r])/float(len);
                    }
                }
            }
            const auto* y=(locked?mem.initial.data():outputs.data())+offset;
            for(int t=0;t<2;++t)action.cuts[t]=point(y,len,t);
            for(int op=0;op<4;++op)if(len<2+int(op>=2)-op%2)score[op]=-1.e30f;
            action.priority=*std::max_element(score.begin(),score.end());
        }
        if(!manual){
            st.infer+=sec(timer);
            if(detail&&!outputs.empty())logY.write(reinterpret_cast<const char*>(outputs.data()),
                                            outputs.size()*sizeof(Y));
        }
        // Only open the K most promising old orders. Each gives at most one
        // edit and at most two physical starts, independently of feasibility.
        const int stop=std::min(count,budget);
        std::partial_sort(queue.begin(),queue.begin()+stop,queue.end(),
            [](const auto& a,const auto& b){
                return a.priority!=b.priority?a.priority>b.priority:a.parent<b.parent;
            });
        const int previousSize=int(st.candidates.size());
        for(int h=0;h<stop;++h){
            const auto& action=queue[h];
            std::array<int,4> order{0,1,2,3};
            std::sort(order.begin(),order.end(),[&](int a,int b){
                return action.logits[a]!=action.logits[b]?
                    action.logits[a]>action.logits[b]:a<b;
            });
            int attempt=0;
            for(int op:order)
                if(apply27(mem.saved[action.parent],op,action.cuts[op%2],
                           action.logits[op],++attempt,true))break;
        }
        distinct.swap(mem.distinct);
        st.kept=st.variants=int(st.candidates.size());
        st.offeredOnce.resize(st.kept,0);
        if(detail)for(int i=previousSize;i<st.kept;++i){
            const auto& b=st.candidates[i];
            keptLog<<s.stageId<<','<<b.parent<<','<<b.r.startKey<<','<<routeKey(b.r.customerSequence)
                   <<','<<b.cost<<','<<b.value<<','<<b.fresh<<','<<b.released<<'\n';
        }
        // A script may reproduce an old column or coincide with another
        // proposal. Repricing never gives a column multiple tickets.
        std::vector<unsigned char> seen(st.kept);
        int len=0;
        for(int i:mem.offers)if(!seen[i]){
            seen[i]=1;mem.offers[len++]=i;
        }
        mem.offers.resize(len);
        for(int i=0;i<mem.initialSize;++i)if(!seen[i])mem.offers.push_back(i);
        if(detail)for(int i:mem.offers)logOrders<<st.calls<<','<<i<<'\n';
    }
