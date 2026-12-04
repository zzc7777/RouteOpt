/* RouteOpt DVRP, GPL-3.0. Reference: original CVRP pricing/include/
 * arc_elimination.hpp, preprocess_arc_elimination.hpp, pricing_functors.hpp.
 * Unlike the original bidirectional exact-label concatenation, these bounds use
 * a finite-visit time-bucket relaxation. Capacity, ng memory and branch
 * obligations are relaxed; numeric customer/branch/RCC prices are retained.
 * Nonnegative lm-SRC carries are omitted. No shared graph is changed and no
 * restricted-domain result is itself a full-domain pricing certificate. */
#include "safe_arc_filter.hpp"
#include <algorithm>
#include <cmath>
#include <new>

namespace RouteOpt::Application::DVRP::PricingDetail {
    namespace {
        struct Abandon {};
        double finite(double x) { if(!std::isfinite(x))throw Abandon{};return x; }
        double down(double x) { return finite(std::nextafter(finite(x),-INF)); }
        double up(double x) { return finite(std::nextafter(finite(x),INF)); }
        double add(double a,double b) { return down(finite(a)+finite(b)); }
        double subtract(double a,double b) { return down(finite(a)-finite(b)); }
        double multiply(double a,double b) { return down(finite(a)*finite(b)); }
        double upperAdd(double a,double b) { return up(finite(a)+finite(b)); }
        std::size_t product(std::size_t a,std::size_t b) {
            if(b && a>std::numeric_limits<std::size_t>::max()/b)throw Abandon{};
            return a*b;
        }
        struct Meter {
            const Budget& budget;
            std::size_t limit{}, used{};
            void take(std::size_t amount=1) {
                if(amount!=1 || (used&255)==0)budget.check();
                if(amount>limit-used)throw Abandon{};
                used+=amount;
            }
        };
        struct Account {
            PricingStatistics& stats;
            const Meter& meter;
            Clock::time_point began{Clock::now()};
            ~Account() {
                stats.safeArcWork+=meter.used;
                stats.safeArcSeconds+=std::chrono::duration<double>(Clock::now()-began).count();
            }
        };
        struct StartBounds {
            int key{};
            std::vector<double> arcs;
        };
    }

    const StartArcFilter* SafeArcFilters::find(int key) const {
        const auto it=std::find_if(starts.begin(),starts.end(),[&](const auto& s){return s.startKey==key;});
        return it==starts.end()?nullptr:&*it;
    }
    std::optional<double> StartArcFilter::departure(int from,int to,double time,
                                                   const BucketGraph& graph,bool jump) const {
        if(from==0 || to==customers+1)return time; // Never filter source or return arcs.
        if(from<1 || from>customers || to<1 || to>customers || !std::isfinite(time)
            || graph.customers!=customers || graph.lower.size()!=bucketCount)
            throw std::invalid_argument("safe arc filter/graph mismatch");
        const auto b=graph.bin(time);
        const auto at=(b*customers+from-1)*customers+to-1;
        const int next=nextBins.at(at);
        if(next==static_cast<int>(b))return time;
        if(next<0 || !jump)return {};
        if(next<static_cast<int>(b) || static_cast<std::size_t>(next)>=bucketCount)
            throw std::invalid_argument("invalid safe arc jump bin");
        return graph.lower.at(static_cast<std::size_t>(next));
    }

    std::optional<SafeArcFilters> buildSafeArcFilters(
        const PreparedStage& data,const RmpDuals& duals,const RoundCosts& costs,
        const Budget& budget,PricingStatistics& stats,const BucketGraph& graph,
        double upperBound,std::size_t maxWork) {
        Meter meter{budget,maxWork};Account account{stats,meter};
        try {
            budget.check();meter.take();
            if(duals.phase!=RmpPhase::Cost || duals.heuristicOnly
                || data.context.strategy==BranchStrategy::RyanFoster
                || !std::isfinite(upperBound) || upperBound<0)throw Abandon{};
            const int n=data.n(),sink=n+1;
            const auto bins=graph.lower.size();
            if(graph.customers!=n || (n && !bins)
                || bins>static_cast<std::size_t>(std::numeric_limits<int>::max()))throw Abandon{};
            for(std::size_t b=0;b<bins;++b) {
                meter.take();finite(graph.lower[b]);
                if(graph.lower[b]<0 || (b && graph.lower[b]<=graph.lower[b-1]))throw Abandon{};
            }
            if(bins && graph.lower.front()!=0)throw Abandon{};
            const std::size_t vertices=product(bins,static_cast<std::size_t>(n));
            const std::size_t arcCount=product(vertices,static_cast<std::size_t>(n));
            const std::size_t tableCount=product(vertices,static_cast<std::size_t>(n)+1);
            const std::size_t rowCount=static_cast<std::size_t>(n)+data.stage.externalStarts.size()+duals.branches.size();
            // Each start necessarily visits every suffix-layer cell and its n
            // successors, even if all routes are infeasible. If this lower bound
            // on work already exceeds the entire soft quota, do not spend the
            // quota constructing a batch that can never be published. This is
            // budget admission only, not a new route/bound approximation.
            if(n>1) {
                const auto mandatory=product(product(vertices,static_cast<std::size_t>(n-1)),
                                             static_cast<std::size_t>(n)+1);
                if(product(mandatory,data.stage.externalStarts.size()+1)>maxWork)throw Abandon{};
            }
            SafeArcFilters result;
            double scale=upperAdd(1,std::abs(upperBound));
            auto addDual=[&](double y) {
                meter.take();result.dualObjective=add(result.dualObjective,y);
                scale=upperAdd(scale,std::abs(finite(y)));
            };
            for(const auto& [id,y]:duals.customers)addDual(y);
            for(const auto& [key,y]:duals.externalStarts)addDual(y);
            for(const auto& [arc,y]:duals.branches)addDual(y);
            if(data.cuts)for(const auto& cut:data.cuts->definitions) {
                const double y=finite(duals.cutDuals.at(cut.id));
                // This sign is needed both for dropping lm costs and the
                // nonnegative slack term in the integer conditional bound.
                if(y>0 || (cut.family!=Cuts::CutFamily::Rcc && cut.family!=Cuts::CutFamily::LmSrc))throw Abandon{};
                addDual(multiply(static_cast<double>(cut.rhs),y));
                scale=upperAdd(scale,std::abs(y));
            }
            const double deadline=up(data.stage.returnDepot.deadline+TOLERANCE);
            auto vertex=[&](int i,std::size_t b){return b*static_cast<std::size_t>(n)+i-1;};
            auto arcIndex=[&](int i,int j,std::size_t b){return vertex(i,b)*static_cast<std::size_t>(n)+j-1;};
            auto endpoint=[&](int i) {
                return i==0?ArcEndpoint{ArcEndpointKind::Source,0}:
                    i==sink?ArcEndpoint{ArcEndpointKind::Return,0}:
                    ArcEndpoint{ArcEndpointKind::Customer,data.stage.customers.at(i-1).id};
            };
            auto optimisticTime=[&](double departure,double length,int j)->std::optional<double> {
                const auto& c=data.stage.customers.at(j-1);
                // All real resources are nonnegative. Clamping to departure
                // prevents nextafter(x+0,-inf) spuriously entering the prior bin.
                const double begin=std::max({departure,add(departure,length),c.readyTime});
                const double completion=std::max(begin,add(begin,c.serviceTime));
                if(begin>up(c.dueDate+TOLERANCE) || completion>deadline)return {};
                return completion;
            };
            std::vector<const StartSpec*> starts{&data.stage.originStart};
            for(const auto& start:data.stage.externalStarts)starts.push_back(&start);
            std::vector<StartBounds> bounds;bounds.reserve(starts.size());
            result.starts.reserve(starts.size());
            // delta starts at zero: it must be nonpositive even when every
            // feasible route has positive reduced cost. Empty external routes
            // are included below, but an empty origin route is forbidden.
            result.minimumReducedCost=0;
            for(const auto* start:starts) {
                meter.take();
                const auto stride=static_cast<std::size_t>(n)+2;
                const auto matrixSize=product(stride,stride);
                meter.take(matrixSize);
                std::vector<double> rc(matrixSize,INF);
                const auto& source=data.shared->sourceDistances.at(start->startKey);
                auto distance=[&](int i,int j){return finite(i==0?source.at(j):data.distances.at(i).at(j));};
                for(int i=0;i<=n;++i)for(int j=1;j<=sink;++j) {
                    meter.take();
                    if(i==j)continue;
                    double value=distance(i,j);
                    if(j<=n)value=subtract(value,costs.customers.at(j));
                    if(!duals.branches.empty()) {
                        const auto key=projectArc(start->startKey,endpoint(i),endpoint(j),data.context.strategy);
                        if(const auto it=duals.branches.find(key);it!=duals.branches.end())value=subtract(value,it->second);
                    }
                    if(j<=n && !costs.rcc.empty())
                        value=subtract(value,costs.rcc.at(static_cast<std::size_t>(i)*costs.stride+j));
                    rc[static_cast<std::size_t>(i)*stride+j]=value;
                    scale=std::max(scale,std::abs(value));
                }
                const double seed=start->kind==StartKind::External?-finite(duals.externalStarts.at(start->startKey)):0;
                scale=std::max(scale,std::abs(seed));
                if(start->kind==StartKind::External && add(start->startTime,distance(0,sink))<=deadline)
                    result.minimumReducedCost=std::min(result.minimumReducedCost,add(seed,rc[sink]));
                if(!n) {
                    bounds.push_back({start->startKey,{}});
                    continue;
                }
                meter.take(arcCount);
                std::vector<int> target(arcCount,-1);
                for(std::size_t b=0;b<bins;++b)for(int i=1;i<=n;++i)for(int j=1;j<=n;++j) {
                    meter.take();if(i==j)continue;
                    if(const auto time=optimisticTime(graph.lower[b],distance(i,j),j))
                        target[arcIndex(i,j,b)]=static_cast<int>(graph.bin(*time));
                }
                meter.take(tableCount);
                std::vector<double> prefix(tableCount,INF);
                meter.take(tableCount);
                std::vector<double> suffix(tableCount,INF);
                auto p=[&](int visits,int i,std::size_t b)->double& {return prefix[static_cast<std::size_t>(visits)*vertices+vertex(i,b)];};
                auto s=[&](int visits,int i,std::size_t b)->double& {return suffix[static_cast<std::size_t>(visits)*vertices+vertex(i,b)];};
                // suffix[r,i,b] excludes i's customer dual: it visits at most
                // r ADDITIONAL customers and then returns. Layer r=0 is return.
                for(std::size_t b=0;b<bins;++b)for(int i=1;i<=n;++i) {
                    meter.take();
                    if(add(graph.lower[b],distance(i,sink))<=deadline)s(0,i,b)=rc[static_cast<std::size_t>(i)*stride+sink];
                }
                for(int r=0;r<n;++r) {
                    if(r)for(std::size_t b=0;b<bins;++b)for(int i=1;i<=n;++i) {
                        meter.take();s(r,i,b)=s(r-1,i,b);
                        for(int j=1;j<=n;++j) {
                            meter.take();const int next=target[arcIndex(i,j,b)];
                            if(next<0 || s(r-1,j,static_cast<std::size_t>(next))==INF)continue;
                            s(r,i,b)=std::min(s(r,i,b),add(rc[static_cast<std::size_t>(i)*stride+j],s(r-1,j,static_cast<std::size_t>(next))));
                        }
                    }
                    // Waiting stays at i and consumes no customer visit.
                    for(std::size_t b=bins;b>1;) {
                        --b;for(int i=1;i<=n;++i) {meter.take();s(r,i,b-1)=std::min(s(r,i,b-1),s(r,i,b));}
                    }
                }
                for(int j=1;j<=n;++j) {
                    meter.take();
                    if(const auto time=optimisticTime(start->startTime,distance(0,j),j)) {
                        const auto b=graph.bin(*time);const double value=add(seed,rc[j]);
                        p(1,j,b)=std::min(p(1,j,b),value);
                        if(s(n-1,j,b)!=INF)result.minimumReducedCost=std::min(result.minimumReducedCost,add(value,s(n-1,j,b)));
                    }
                }
                for(int t=1;t<n;++t) {
                    // Prefixes have exactly t visits, including endpoint i.
                    // Lower-bin arrivals can wait to all subsequent bins.
                    for(std::size_t b=1;b<bins;++b)for(int i=1;i<=n;++i) {
                        meter.take();p(t,i,b)=std::min(p(t,i,b),p(t,i,b-1));
                    }
                    for(std::size_t b=0;b<bins;++b)for(int i=1;i<=n;++i) {
                        meter.take();if(p(t,i,b)==INF)continue;
                        for(int j=1;j<=n;++j) {
                            meter.take();const int next=target[arcIndex(i,j,b)];if(next<0)continue;
                            const double value=add(p(t,i,b),rc[static_cast<std::size_t>(i)*stride+j]);
                            auto& dest=p(t+1,j,static_cast<std::size_t>(next));dest=std::min(dest,value);
                        }
                    }
                }
                meter.take(arcCount);StartBounds bound{start->startKey,std::vector<double>(arcCount,INF)};
                for(std::size_t b=0;b<bins;++b)for(int i=1;i<=n;++i)for(int j=1;j<=n;++j) {
                    meter.take();if(i==j)continue;
                    const auto a=arcIndex(i,j,b);const int next=target[a];if(next<0)continue;
                    for(int t=1;t<n;++t) {
                        meter.take();const double front=p(t,i,b),back=s(n-t-1,j,static_cast<std::size_t>(next));
                        if(front==INF || back==INF)continue;
                        bound.arcs[a]=std::min(bound.arcs[a],add(add(front,rc[static_cast<std::size_t>(i)*stride+j]),back));
                    }
                }
                bounds.push_back(std::move(bound));
            }
            // Every allowed route has <=n customer visits and every selected
            // route covers >=1 RHS-one row; hence q<=m. For a selected route r,
            // c(x)>=D+rc(r)+(m-1)*delta (cut slack contributes nonnegatively).
            scale=upperAdd(scale,std::abs(result.dualObjective));
            scale=upperAdd(scale,std::abs(result.minimumReducedCost));
            const double magnitude=finite(256*std::numeric_limits<double>::epsilon()
                *(static_cast<double>(n)+2)*(static_cast<double>(rowCount)+duals.cutDuals.size()+2)*scale);
            result.roundingGuard=up(std::max(TOLERANCE,magnitude));
            const double threshold=upperAdd(upperBound,result.roundingGuard);
            const double correction=rowCount?multiply(static_cast<double>(rowCount-1),result.minimumReducedCost):0;
            for(auto& bound:bounds) {
                StartArcFilter filter;filter.startKey=bound.key;filter.customers=n;filter.bucketCount=bins;
                meter.take(arcCount);filter.nextBins.assign(arcCount,-1);
                for(int i=1;i<=n;++i)for(int j=1;j<=n;++j) {
                    int next=-1;
                    for(std::size_t b=bins;b>0;) {
                        --b;meter.take();const auto a=arcIndex(i,j,b);const double lower=bound.arcs[a];
                        // +INF is ONLY an unreachable-DP sentinel, not overflow.
                        // All arithmetic which could overflow has already failed.
                        const bool remove=i!=j && (lower==INF || add(add(result.dualObjective,lower),correction)>threshold);
                        if(remove) {
                            ++filter.removed;filter.deletedMinimum=std::min(filter.deletedMinimum,lower);
                        } else next=static_cast<int>(b);
                        filter.nextBins[a]=next;
                    }
                }
                result.removed+=filter.removed;result.starts.push_back(std::move(filter));
            }
            budget.check();result.work=meter.used;
            result.seconds=std::chrono::duration<double>(Clock::now()-account.began).count();
            stats.safeArcsRemoved+=result.removed;
            return result;
        }catch(const Abandon&) { ++stats.safeArcSoftStops;return {}; }
        catch(const std::bad_alloc&) { ++stats.safeArcSoftStops;return {}; }
        catch(const std::length_error&) { ++stats.safeArcSoftStops;return {}; }
    }
}
