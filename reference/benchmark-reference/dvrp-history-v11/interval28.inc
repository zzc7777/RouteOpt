// Included inside the isolated v8 Engine. All decisions here precede
// apply27. An interval is a mask in one projected historical sequence.
// The four instruction priorities are exactly the nonlearning control's.
    std::array<float,4> modify28(const Mother& a,Rewrite27::Span* cut,
                 const Rewrite27::Y* y,double scale)const{
        const auto& q=a.q;
        const int len=int(q.size()),start=starts.contains(a.source)?a.source:0;
        const auto& v=d.sourceDistances.at(start);
        const auto& edge=d.distances;
        const double solo=d.sourceDistances.at(0)[fresh]+edge[fresh][n+1];
        const double base=-a.rc+20.*a.wt+.01*std::log1p(a.freq);
        std::array<float,4> prior{float(base),-1.e30f,-1.e30f,-1.e30f};
        double best[2]={-1.e100,-1.e100};
        auto at=[&](int i,int j){return i?edge[i][j]:v[j];};
        for(int i=0;i<=len;++i){
            const int l=i?q[i-1]:0,r=i<len?q[i]:n+1;
            const double extra=at(l,fresh)+edge[fresh][r]-at(l,r);
            prior[1]=std::max(prior[1],float(base+solo-extra));
            double paid=0.,cost=0.,adjust[2]{};
            for(int j=i;j<len&&j-i+1<len;++j){
                const int u=q[j],end=j+1<len?q[j+1]:n+1;
                paid+=previous[u];cost+=at(j>i?q[j-1]:l,u);
                for(int b=0;b<2;++b){
                    if(len-j+i-1+b<2)continue;
                    const int h=b*4;
                    adjust[b]+=y[j][h];
                    const double connect=b?at(l,fresh)+edge[fresh][end]-solo:at(l,end);
                    const float before=float(base+cost+edge[u][end]-connect-paid);
                    prior[2+b]=std::max(prior[2+b],before);
                    const double delta=adjust[b]+double(y[i][h+1])+y[j][h+2]
                                      +double(y[i][h+3])*y[j][h+3];
                    const double merit=double(before)+scale*delta;
                    ensure(std::isfinite(merit),"invalid edit score");
                    if(merit>best[b]){
                        best[b]=merit;
                        cut[b]={i,j,before};
                    }
                }
            }
        }
        return prior;
    }
