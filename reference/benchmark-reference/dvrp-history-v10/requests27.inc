    // A route is materialized only after its instruction reaches the front
    // of the queue. A parent can be useful both with and without the new job.
    // This operator runs before any new route is scored at actual LP prices.
    void request27(){
        using namespace Rewrite27;
        project();
        if(templates.empty())return;
        Graph g;
        std::vector<Y> response;
        if(mode=="net"||detail)g=graph27();
        if(mode=="net"){
            const auto t=Tick::now();
            response=model.predict(g);
            st.infer+=sec(t);++st.net;
        }
        if(detail){
            write27(visits,graph,s.stageId,g);
            if(!response.empty()){
                std::ofstream out("out27.bin",std::ios::binary);
                out.exceptions(std::ios::failbit|std::ios::badbit);
                out.write(reinterpret_cast<const char*>(response.data()),response.size()*sizeof(Y));
            }
        }
        struct Request {int p,op;Span cut;float logit;};
        std::vector<Request> requests;
        requests.reserve(4*templates.size());
        for(int p=0;p<int(templates.size());++p){
            const auto& a=templates[p];
            const int m=int(a.q.size());
            std::array<float,4> score{};
            Span cuts[2];
            if(mode=="rule")score=direct27(a,cuts);
            else{
                const Y* z=response.data()+g.offset[p];
                for(int i=0;i<m;++i)
                    for(int h=0;h<4;++h)score[h]+=z[i][h]/float(m);
                for(int t=0;t<2;++t)cuts[t]=point(z,m,t);
                if(policy=="fixed")direct27(a,cuts);
            }
            for(int op=0;op<(policy=="whole"?2:4);++op){
                if(m+op%2<2+int(op>=2))continue;
                requests.push_back({p,op,op>=2?cuts[op%2]:Span{},score[op]});
            }
        }
        std::sort(requests.begin(),requests.end(),[](const auto& x,const auto& y){
            if(x.logit!=y.logit)return x.logit>y.logit;
            return std::tie(x.p,x.op)<std::tie(y.p,y.op);
        });
        // The master can receive K seed edits and K per later price.
        // Keep the whole last pair of starts (at most one extra candidate).
        const int k=std::min(160,batch*n+4);
        int pos=0;
        for(const auto& r:requests){
            apply27(templates[r.p],r.op,r.cut,r.logit,++pos);
            if(int(st.candidates.size())>=passes*k)break;
        }
        st.variants=int(st.candidates.size());
    }
