// RouteOpt DVRP, GPL-3.0. Small, independent mixed Rank-1 checks.
#include "cut_test_support.hpp"
#include "bp_controller.hpp"
#include "lm_src_controller.hpp"
#include "mixed_r1c.hpp"
#include "node_enumeration.hpp"
#include "pool_mip.hpp"
#include <numeric>
#include <set>
#include <tuple>
#include <iostream>
using namespace CutTest;
namespace {
namespace Cuts = RouteOpt::Cuts;
namespace R1 = RouteOpt::Rank1Cuts;
void coefficients() {
    Cuts::CutDefinition c;
    c.family=Cuts::CutFamily::LmSrc;c.customers={1,2};c.rhs=1;
    c.vehicleWeights={{17,1}};
    for(int k:{0,17,42})c.byStart[k].memory=c.customers;
    R1::validate(c,3);
    const std::vector<int> one{1}, gap{3,1}, repeated{1,2,1};
    check(R1::coefficient(c,one,17)==1 && R1::coefficient(c,one,0)==0 &&
          R1::coefficient(c,one,42)==0,"source carry");
    check(R1::coefficient(c,{},17)==0,"direct return");
    check(R1::coefficient(c,gap,17)==0,"gap before first customer");
    check(R1::coefficient(c,repeated,17)==2,"ng visits");
    auto other=c;other.vehicleWeights={{42,1}};
    check(R1::key(c)!=R1::key(other),"vehicle missing from cut identity");
}
Cuts::LmSrcSpec half(int k) {
    Cuts::LmSrcSpec spec;spec.customers={5,3};spec.vehicleWeights={{k,1}};
    for(int start:{0,3,42})spec.byStart[start].memory=spec.customers;
    return spec;
}
void pricing() {
    auto s=sample();
    s.customers.push_back({17,{2,0},1,0,90,0});
    auto data=std::make_shared<const StageData>(s);
    // The first two starts share transitions, but have different initial residues.
    auto a=half(3);a.byStart[42].memory.push_back(8);
    auto b=half(42);b.customers={8,5,3};b.denominator=5;
    b.multipliers={2,1,1};b.vehicleWeights={{3,3},{42,2}};
    for(auto& [key,m]:b.byStart)m.memory=b.customers;
    Cuts::CutId id=1;auto cuts=appendLmSrcCuts(data,{}, {a,b},id);
    check(cuts->definitions[1].rhs==1,"weighted RHS");
    BranchContext ctx{1,BranchStrategy::AggregatedDirectedArc,{}};
    for(bool relaxed:{false,true}) {
        auto ng=relaxed?makeNgState(data,1):nullptr;
        auto routes=universe(s,ctx,ng);
        DVRP_PricingController engine(data,ctx);engine.bindNg(ng);engine.bindCuts(cuts);
        for(auto phase:{RmpPhase::Feasibility,RmpPhase::Cost}) {
            RmpDuals d;d.stageId=s.stageId;d.modelRevision=1;d.context=ctx;d.phase=phase;
            d.ng=ng;d.cuts=cuts;d.stamp={9,ng?ng->revision:0,cuts->revision};
            d.customers={{3,8},{5,11},{8,7},{17,1}};
            d.externalStarts={{3,2},{42,4}};d.cutDuals={{1,-6},{2,-4}};
            std::map<int,double> best;
            for(const auto& r:routes) {
                const double rc=mixedRc(r,d);
                auto [it,added]=best.emplace(r.route.startKey,rc);
                if(!added)it->second=std::min(it->second,rc);
            }
            for(int variant=0;variant<5;++variant) {
                PricingOptions o;o.maxNegativeRoutesPerStart=100;o.balanceBidirectional=false;
                o.backend=variant==0?PricingBackend::PlainLabeling:PricingBackend::BucketGraph;
                if(variant>=2)o.direction=PricingDirection::Bidirectional;
                o.shareBackwardLabels=variant>=3;o.meetingFraction=variant==3?0.:.5;
                o.routeoptSupply=o.frontierJoins=o.bidirectionalBucketBounds=variant>=3;
                if(variant==4)o.splitResource=BidirectionalSplitResource::Capacity;
                const auto result=engine.price(d,o);
                check(result.status==PricingStatus::Complete,result.message);
                check(result.starts.size()==best.size(),"missing pricing certificates");
                for(const auto& k:result.starts)close(k.minimumReducedCost.value(),best.at(k.startKey),"wrong start minimum");
                for(const auto& c:result.candidates) {
                    const auto it=std::find_if(routes.begin(),routes.end(),[&](const auto& r){
                        return r.route.startKey==c.route.startKey && r.route.customerSequence==c.route.customerSequence;});
                    check(it!=routes.end(),"priced outside route universe");
                    close(c.reducedCost,mixedRc(*it,d),"mixed candidate RC");
                }
            }
        }
    }
}
using Base=std::vector<int>;
Cuts::LmSrcSeparationOptions options() {
    Cuts::LmSrcSeparationOptions o;o.perStart=o.mixedR1c=true;
    for(int k:{0,17,42})o.startModes[k]=Cuts::LmMemoryMode::Node;
    return o;
}
void memory() {
    Cuts::CutDefinition c;
    c.family=Cuts::CutFamily::LmSrc;c.customers={1,2};c.rhs=1;c.vehicleWeights={{17,1}};
    const Base forced{3,1},edge{4,1,5,2},self{6,1,6,2},tiny{7,1},empty{};
    const std::vector<Cuts::CutColumnView> support{
        {forced,.3,17},{edge,.4,17},{self,.3,17},{tiny,1e-13,17},{forced,1.,0},{empty,1.,42}};
    auto o=options();Cuts::SeparationWork work;
    check(R1::Mixed::growMemory(c,support,o,work),"memory rejected");
    R1::validate(c,7);
    check(c.byStart.at(17).memory==Base{1,2,3,4,6,7},"forced node, edge, repeated node or tiny column lost");
    check(c.byStart.at(0).memory==c.customers && c.byStart.at(42).memory==c.customers,"cross-start memory leak");
    close(double(R1::unionLhs(c,support,work)),1.+1e-13,"initial numerator in retirement union");
    auto reduced=R1::reduceMemory(c,support,work);
    check(reduced.byStart==c.byStart,"necessary source carry removed");
    o.maxMemory=5;auto copy=c;
    check(!R1::Mixed::growMemory(copy,support,o,work),"memory quota ignored");

    // Enumerate small ng walks, including the prefix before the first selected
    // customer. Check both preservation and that each optional addition matters.
    c.customers={1,2,3};c.multipliers={3,2,1};c.vehicleWeights={{17,2},{42,1}};c.rhs=1;c.denominator=5;
    o.maxMemory=7;std::mt19937 rng(20261223);
    for(int trial=0;trial<64;++trial) {
        c.byStart.clear();
        std::vector<Base> walks(9);
        std::vector<Cuts::CutColumnView> cols;
        for(int j=0;j<9;++j) {
            auto& seq=walks[j];
            for(int i=0;i<7;++i)seq.push_back(1+int(rng()%7));
            cols.push_back({seq,j?0.25:1e-12,j%3==0?0:j%3==1?17:42});
        }
        check(R1::Mixed::growMemory(c,cols,o,work),"weighted graph rejected");
        auto preserves=[&](const auto& cut) {
            for(const auto& col:cols) {
                int sum=col.startKey==17?2:col.startKey==42?1:0;
                for(int i:col.customers)sum+=i<=3?4-i:0;
                if(R1::coefficient(cut,col.customers,col.startKey)!=sum/5)return false;
            }
            return true;
        };
        check(preserves(c),"weighted graph lost a column");
        for(auto& [k,rule]:c.byStart)for(int i:rule.memory)if(i>3) {
            auto trialCut=c;std::erase(trialCut.byStart.at(k).memory,i);
            check(!preserves(trialCut),"redundant graph vertex");
        }
    }
}

void separation() {
    const Base a{1},b{2},pair{1,2},empty{};
    std::vector<Cuts::CutColumnView> columns{{a,.5,17},{b,.5,17},{pair,.5,0},{empty,1.,42}};
    auto o=options();o.maxBaseSize=3;
    Cuts::SeparationWork work;
    auto result=R1::separate(2,columns,{},o,work);
    check(result.status==Cuts::SeparationStatus::Complete && result.candidates.size()==1,result.message);
    auto old=result.candidates.front().definition;old.id=19;
    check(old.customers==pair && old.vehicleWeights==std::map<int,int>{{17,1}},"wrong mixed triangle");
    close(result.candidates.front().violation,.5);
    o.mixedR1c=false;
    check(R1::separate(2,columns,{},o,work).candidates.empty(),"mixed leaked through off switch");
    o.mixedR1c=true;
    const Base between{3,1},third{3};
    columns[0].customers=between;columns.push_back({third,.5,0});
    o.startModes.at(17)=Cuts::LmMemoryMode::Arc;
    std::vector<Cuts::CutDefinition> prior{old};
    result=R1::separate(3,columns,prior,o,work);
    const auto update=std::find_if(result.candidates.begin(),result.candidates.end(),[](const auto& r){return r.definition.id==19;});
    check(update!=result.candidates.end() && update->definition.byStart.at(17).memory==Base{1,2,3} &&
          update->definition.byStart.at(0).memory==pair,"old row did not retain ID and grow one start");
    close(update->violation,.5);
    check(R1::coefficient(old,between,17)==0,"old state mutated");

    // The two shorter mixed triples have zero violation. The five-row odd cycle
    // requires two vehicles and the disconnected customer set {1,2,3}.
    const Base cross{1,3};
    columns={{a,.5,17},{b,.5,17},{b,.5,42},{third,.5,42},{cross,.5,0}};
    o.maxBaseSize=5;o.mixedBeamWidth=1;
    result=R1::separate(3,columns,{},o,work);
    check(result.status==Cuts::SeparationStatus::Complete,result.message);
    check(std::any_of(result.candidates.begin(),result.candidates.end(),[](const auto& r){
        return r.definition.customers.size()==3 && r.definition.vehicleWeights.size()==2 &&
               r.definition.denominator==2 && r.violation==.5;
    }),"two-car odd cycle not found");
    Cuts::SeparationWork interrupted;interrupted.budget.deadline=std::chrono::steady_clock::now();
    auto stopped=R1::separate(3,columns,{},o,interrupted);
    check(stopped.status==Cuts::SeparationStatus::TimeLimit && stopped.candidates.empty(),"incomplete discovery published");
}

void expansion() {
    auto o=options();o.mixedBeamWidth=o.mixedPairsPerStart=1;
    const Base a{1},b{2},other{3},link{4},abc{1,2,4},empty{};
    std::vector<Cuts::CutColumnView> cols{{a,.5,17},{b,.5,17},{abc,.5,0},
                                        {link,.5,0},{other,1,0},{empty,1.,42}};
    Cuts::SeparationWork work;
    auto has=[&](int n,const Base& expected) {
        Cuts::SeparationStatistics stats;
        const auto rows=R1::Mixed::discover(n,cols,o,work,stats);
        check(stats.mixedSeeds==1,"unexpected seed count");
        return std::any_of(rows.begin(),rows.end(),[&](const auto& r){
            return r.definition.customers==expected && r.definition.vehicleWeights.size()==1 && r.violation==.5;
        });
    };
    // All possible extensions have the same score. At width 1, a lower
    // numbered but disconnected customer must lose the target-layer tie.
    check(has(4,abc),"target-layer priority for three customers");
    const Base four{1,2,3,5},tail{3,5};
    cols[2].customers=four;cols[3].customers=tail;cols[4].customers=link;
    check(has(5,four),"target-layer priority for four customers");

    // Nine customers select the aligned production path. Both an ordinary
    // triangle and a mixed one are violated; only one mixed update is allowed.
    const Base pair{1,2},p34{3,4},p35{3,5},p45{4,5},rest{6,7,8,9};
    cols={{a,.5,17},{b,.5,17},{pair,.5,0},{p34,.5,0},{p35,.5,0},{p45,.5,0},
          {rest,1,0},{empty,1.,42}};
    o.routeOptCandidates=true;o.mixedMaxUpdates=1;o.maxStatesPerCustomer=127;
    o.startModes.at(17)=Cuts::LmMemoryMode::Arc;
    std::vector<std::vector<double>> distances(11,std::vector<double>(11));
    for(int i=0;i<11;++i)for(int j=0;j<11;++j)distances[i][j]=std::abs(i-j);
    auto combined=R1::separate(9,cols,{},o,work,&distances);
    check(combined.status==Cuts::SeparationStatus::Complete && combined.statistics.mixedAccepted==1,combined.message);
    check(std::any_of(combined.candidates.begin(),combined.candidates.end(),[](const auto& row){
        return !row.definition.mixed() && row.definition.customers==Base{3,4,5} &&
               row.definition.byStart.at(17).memoryMode==Cuts::LmMemoryMode::Arc;
    }),"ordinary triangle missing from joint selection");
    for(const auto& row:combined.candidates)if(row.definition.mixed())
        check(row.definition.byStart.at(17).memoryMode==Cuts::LmMemoryMode::Node,"mixed rule converted to arc");
    o.mixedOnly=true;
    auto pure=R1::separate(9,cols,{},o,work,&distances);
    check(pure.status==Cuts::SeparationStatus::Complete && pure.candidates.size()==1 &&
          pure.candidates.front().definition.mixed(),"customer row leaked into mixed-only search");
    // Customers 1 and 3 have identical LP support, but serving 3 requires
    // remembering 1, whereas the 1,2 triangle needs only its base. A second
    // independent triangle must keep its own slot even at the same violation.
    {
        const Base a13{1,3},a123{1,2,3},d{4},e{5},de{4,5};
        std::vector<Cuts::CutColumnView> support{{a13,.5,17},{b,.5,17},{a123,.5,0},
                                                {d,.5,42},{e,.5,42},{de,.5,0},{rest,1.,0}};
        auto compact=o;
        compact.maxBaseSize=3;compact.mixedMaxUpdates=8;compact.mixedCompact=true;
        const auto batch=R1::separate(9,support,{},compact,work);
        check(batch.status==Cuts::SeparationStatus::Complete && batch.candidates.size()==2,
              "support duplicates consumed compact quota or distinct triangles were merged");
        std::set<Base> bases;
        for(const auto& candidate:batch.candidates) {
            bases.insert(candidate.definition.customers);
            close(candidate.violation,.5);
        }
        check(bases==std::set<Base>{pair,de},"compact selection ignored memory cost");
        // A once-zero column can distinguish the rows in a later round.
        // Even signed solver noise is included in the projection.
        support.push_back({a,0.,17});
        check(R1::separate(9,support,{},compact,work).candidates.size()==2,"zero column split a group");
        for(double value:{1e-10,-1e-10}) {
            support.back().weight=value;
            const auto distinct=R1::separate(9,support,{},compact,work);
            check(distinct.status==Cuts::SeparationStatus::Complete && distinct.candidates.size()==3,
                  "small nonzero projection lost or stale group reused");
        }
        support.pop_back();
        compact.maxBaseSize=5;
        const auto full=R1::separate(9,support,{},compact,work);
        check(full.status==Cuts::SeparationStatus::Complete && !full.candidates.empty(),full.message);
        std::set<Base> distinct;
        for(const auto& row:full.candidates) {
            Base signature{row.definition.rhs};
            for(const auto& col:support)
                signature.push_back(R1::Mixed::fullCoefficient(row.definition,col.customers,col.startKey));
            check(distinct.insert(signature).second,"duplicate signature in aligned compact selection");
        }
        compact.mixedMaxUpdates=1;
        check(R1::separate(9,support,{},compact,work).candidates.size()==1,"compact update limit ignored");
    }
    // The small-domain branch must also skip ordinary singletons and triples.
    cols.erase(cols.begin()+6);
    pure=R1::separate(5,cols,{},o,work);
    check(pure.status==Cuts::SeparationStatus::Complete && pure.candidates.size()==1 &&
          pure.candidates.front().definition.mixed(),"small mixed-only search leaked a customer row");
    for(const auto& row:combined.candidates)if(!row.definition.mixed()) {
        auto inherited=row.definition;inherited.id=42;
        const auto invalid=R1::separate(9,cols,std::span<const Cuts::CutDefinition>(&inherited,1),o,work,&distances);
        check(invalid.status==Cuts::SeparationStatus::Error,"customer row accepted in mixed-only history");
    }
}

// For four customers all six pairs are retained. Compare the winner of
// every template/base/composition to direct enumeration, including ng repeats.
void matching() {
    using Group=std::tuple<Base,int,Base>;
    const int keys[]{0,17,42,65};
    auto o=options();o.startModes[65]=Cuts::LmMemoryMode::Node;
    o.maxCandidates=1000;
    std::mt19937 rng(20261224);
    std::size_t compared=0,multi=0,weighted=0;
    for(int trial=0;trial<24;++trial) {
        std::vector<Base> seq(8);
        for(int i=1;i<=4;++i) {
            int r=int(rng()%8),s=int(rng()%8);
            if(trial%2==0 && r==s)s=(s+1)%8;
            seq[r].push_back(i);seq[s].push_back(i);
        }
        std::vector<Cuts::CutColumnView> cols;
        for(int r=0;r<8;++r)cols.push_back({seq[r],.5,keys[r/2]});
        std::map<Group,double> expected;
        // The first four bits choose customer rows, the other three vehicle rows.
        for(int mask=1;mask<128;++mask) {
            Base base,vehicles;
            for(int j=0;j<4;++j)if(mask&(1<<j))base.push_back(j+1);
            for(int j=0;j<3;++j)if(mask&(16<<j))vehicles.push_back(keys[j+1]);
            if(base.size()<2 || vehicles.empty())continue;
            for(const auto& plan:R1::defaultPlans(int(base.size()+vehicles.size()))) {
                auto w=plan.multipliers;std::sort(w.begin(),w.end());
                const Group group{base,plan.denominator,w};
                do {
                    double v=-int(std::accumulate(w.begin(),w.end(),0)/plan.denominator);
                    for(auto col:cols) {
                        int sum=0;
                        for(std::size_t i=0;i<base.size();++i)
                            sum+=w[i]*int(std::count(col.customers.begin(),col.customers.end(),base[i]));
                        for(std::size_t i=0;i<vehicles.size();++i)
                            if(col.startKey==vehicles[i])sum+=w[base.size()+i];
                        v+=col.weight*(sum/plan.denominator);
                    }
                    if(v>o.violationTolerance)expected[group]=std::max(expected[group],v);
                } while(std::next_permutation(w.begin(),w.end()));
            }
        }
        Cuts::SeparationWork work;Cuts::SeparationStatistics stats;
        auto rows=R1::Mixed::discover(4,cols,o,work,stats);
        check(rows.size()==expected.size(),"missing or duplicate mixed winner");
        for(auto& row:rows) {
            auto& cut=row.definition;
            Base plan=cut.multipliers.empty()?Base(cut.customers.size(),1):cut.multipliers;
            for(auto [k,w]:cut.vehicleWeights)plan.push_back(w);
            std::sort(plan.begin(),plan.end());
            const Group group{cut.customers,cut.denominator,plan};
            check(expected.contains(group),"unexpected mixed assignment");
            close(row.violation,expected.at(group),"conditional matching differs from enumeration");
            expected.erase(group);
            check(R1::Mixed::growMemory(cut,cols,o,work),"cannot remember mixed winner");
            R1::validate(cut,4);
            double value=-cut.rhs;
            for(auto col:cols)value+=col.weight*R1::coefficient(cut,col.customers,col.startKey);
            close(value,row.violation,"mixed assignment not realized");
            ++compared;if(cut.vehicleWeights.size()>1)++multi;
            if(plan.front()!=plan.back())++weighted;
        }
    }
    check(compared && multi && weighted,"uninformative matching test");
    std::cout<<"compared="<<compared<<" multi="<<multi<<" weighted="<<weighted<<'\n';
}

void matrix() {
    StageSolveSession session(sample());
    auto first=half(3);auto second=half(42);
    Cuts::LmSrcSpec ordinary;ordinary.customers={3,5,8};
    for(int k:{0,3,42})ordinary.byStart[k].memory=ordinary.customers;
    const auto original=session.withLmSrcCuts({first,second,ordinary});
    check(original->definitions.size()==3,"different vehicles collapsed");
    const auto id=original->definitions[0].id;
    RmpOptions opts;
    auto model=session.makeRmp({},opts);
    model->addInitialRoutes();
    const std::vector<StageRoute> routes{{0,{8,3}},{3,{8,3}},{42,{8,3}}};
    model->addRoutes(routes);
    auto inspect=[&](const auto& cuts) {
        const auto raw=model->inspectModel();
        for(const auto& c:cuts->definitions) {
            const auto row=std::find_if(raw.rows.begin(),raw.rows.end(),[&](const auto& r){return r.cutId==c.id;});
            check(row!=raw.rows.end(),"missing master row");
            for(const auto& col:model->columns()) {
                double coefficient=0;
                for(auto [i,w]:raw.columns.at(col.lpColumn).coefficients)if(i==row->lpRow)coefficient=w;
                close(coefficient,oracleCut(col.route,*cuts,c),"RMP matrix mismatch");
            }
        }
    };
    model->updateDomain({},original);inspect(original);
    first.byStart[3].memory.push_back(8);
    auto grown=session.withLmSrcCuts({first},original);
    check(grown->definitions.front().id==id && grown->definitions.size()==3,"memory changed row identity");
    model->updateDomain({},grown);inspect(grown);
    model->addRoutes({{0,{8,5}},{3,{8,5}},{42,{8,5}}});inspect(grown);
    const auto converted=convertLmSrcToArc(session.data(),grown,routes,{},3);
    check(converted->definitions[2].byStart.at(3).memoryMode==Cuts::LmMemoryMode::Arc &&
          converted->definitions[0].byStart==grown->definitions[0].byStart &&
          converted->definitions[1].byStart==grown->definitions[1].byStart,"ordinary conversion changed mixed memory");
    model->updateDomain({},converted);inspect(converted);
    const auto history=convertLmSrcHistoryToArc(session.data(),grown,{routes},{},3);
    check(history->definitions[2].byStart.at(3).memoryMode==Cuts::LmMemoryMode::Arc &&
          history->definitions[0].byStart==grown->definitions[0].byStart,"history conversion changed mixed memory");
    auto bad=std::make_shared<CutState>(*converted);
    std::swap(bad->definitions[0].vehicleWeights,bad->definitions[1].vehicleWeights);
    bool rejected=false;
    try{model->updateDomain({},bad);}catch(const std::exception&){rejected=true;}
    check(rejected,"reassigned vehicle under same CutId");inspect(converted);
    for(int badKey:{0,9}) {
        rejected=false;
        try{session.withLmSrcCuts({half(badKey)});}catch(const std::exception&){rejected=true;}
        check(rejected,"non-external vehicle accepted");
    }
}

void enumeration() {
    auto s=fractional();s.customers.resize(2);
    s.externalStarts={{17,StartKind::External,99,{10,0},11,1}};
    StageSolveSession session(s);const auto& stage=session.data()->stage;
    const auto all=enumerateStage(stage);
    NodeState node;node.context={0,BranchStrategy::AggregatedDirectedArc,{}};
    auto spec=half(17);spec.byStart.erase(3);spec.byStart.erase(42);spec.byStart[17].memory=spec.customers;
    node.cuts=session.withLmSrcCuts({spec});
    std::vector<RmpColumn> columns;std::size_t nonzero=0;
    for(const auto& r:all.routes()) {
        columns.push_back({columns.size(),r.route,r.cost,0});
        nonzero+=(r.route.customerSequence.size()+int(r.route.startKey==17))>=2;
    }
    PoolMipOptions pool;pool.timeLimitSeconds=5;
    auto before=solvePoolMip(stage,node.context,columns,pool,5);
    auto restored=solvePoolMip(stage,node.context,columns,pool,5,node.cuts.get());
    check(before.poolOptimal && restored.poolOptimal && restored.recoveredRows==1 &&
          restored.nonzeros==before.nonzeros+nonzero,"missing vehicle weight in final MIP");
    close(restored.witness.value().routeCost,30);
    RootCgOptions options(PricingBackend::BucketGraph);
    options.ng.enabled=true;options.ng.initialSize=1;
    auto cg=DVRP_NodeSolver{}.solve(session,node,options);
    check(cg.status==RootCgStatus::LpConverged && cg.snapshot && cg.snapshot->bound,cg.message);
    close(cg.snapshot->lp.objective.value(),30);
    check(cg.snapshot->lp.duals->cutDuals.at(node.cuts->definitions.front().id)<-1e-6,"mixed dual inactive");
    for(bool completion:{false,true}) {
        EnumerationOptions o;o.enabled=true;o.ngCompletion=completion;o.maxRelativeGap=1.;
        // Feasible cost 50: direct return plus two depot singletons.
        auto result=enumerateImprovingRoutes(session.data(),cg,50.,o,5.);
        check(result.status==EnumerationStatus::Complete && result.startsCompleted==2,result.message);
        const auto end=solvePoolMip(stage,node.context,result.columns,pool,5,node.cuts.get());
        check(end.poolOptimal && end.witness.has_value(),"enumeration lost all improving covers");
        close(end.witness->routeCost,30);
    }
}

void bpc() {
    auto s=fractional();s.customers.resize(2);
    s.externalStarts={{17,StartKind::External,99,{10,0},11,1}};
    auto all=enumerateStage(s);
    const auto lp=solveFullLp(all);const auto mip=solveFullMip(all);
    close(lp.routeCost.value(),20);close(mip.routeCost.value(),30);
    for(bool inPlace:{false,true})for(bool ng:{false,true}) {
        BpOptions bp(BranchStrategy::AggregatedDirectedArc,PricingBackend::BucketGraph);
        auto& cg=bp.nodeCg;
        cg.cuts.scope=CutScope::EveryNode;cg.cuts.mode=CutMode::LmSrc;
        cg.cuts.routeoptSchedule=true;cg.inPlaceDomainUpdates=inPlace;
        cg.ng.enabled=ng;cg.ng.initialSize=1;
        cg.pricing.direction=PricingDirection::Bidirectional;
        cg.pricing.shareBackwardLabels=true;
        cg.cuts.lm.perStart=true;
        const auto base=DVRP_BpController{}.solve(s,bp);
        check(base.status==BpStatus::Optimal,base.message);
        close(base.nodes.at(0).lpObjective.value(),20);close(base.upperBound.value(),30);
        cg.cuts.lm.mixedR1c=true;
        const auto result=DVRP_BpController{}.solve(s,bp);
        check(result.status==BpStatus::Optimal,result.message);
        check(result.nodes.size()==1 && result.incumbent.has_value(),"mixed cut did not close root");
        close(result.lowerBound.value(),30);close(result.upperBound.value(),30);
        const auto& root=result.nodes.front();
        check(!root.cutRounds.empty() && root.cutRounds.front().discovery.mixedAccepted==1,
              "expected one installed mixed R1C");
        check(std::any_of(root.iterations.begin(),root.iterations.end(),[](const auto& it){
            return it.bound && it.bound->cuts && std::any_of(
                it.bound->cuts->definitions.begin(),it.bound->cuts->definitions.end(),
                [](const auto& c){return c.mixed();});
        }),"no exact pricing certificate with the mixed row");
        check(result.solverResources.modelsCreated==result.solverResources.modelsDestroyed,"solver model leak");
    }
    auto noVehicles=fractional();
    BpOptions bp(BranchStrategy::AggregatedDirectedArc,PricingBackend::BucketGraph);
    bp.nodeCg.cuts.mode=CutMode::LmSrc;bp.nodeCg.cuts.routeoptSchedule=true;
    bp.nodeCg.cuts.lm.perStart=bp.nodeCg.cuts.lm.mixedR1c=true;
    bp.nodeCg.pricing.direction=PricingDirection::Bidirectional;
    auto first=DVRP_BpController{}.solve(noVehicles,bp);
    check(first.status==BpStatus::Optimal,first.message);close(first.upperBound.value(),40);
    const auto& rounds=first.nodes.at(0).cutRounds;
    check(!rounds.empty() && rounds.front().updates==1 && rounds.front().discovery.mixedEvaluations==0 &&
          rounds.front().discovery.mixedAccepted==0,"no-vehicle stage changed the ordinary cut");
    bp.nodeCg.cuts.lm.mixedOnly=true;
    auto pure=DVRP_BpController{}.solve(noVehicles,bp);
    check(pure.status==BpStatus::Optimal && !pure.cutStatistics.newLm,"unexpected fallback to ordinary LM");
    close(pure.upperBound.value(),40);
}
}
int main(int argc,char** argv) {
    try {
        check(argc==2,"expected one case");const std::string name=argv[1];
        if(name=="coefficients")coefficients();
        else if(name=="pricing")pricing();
        else if(name=="memory")memory();
        else if(name=="separation")separation();
        else if(name=="expansion")expansion();
        else if(name=="matching")matching();
        else if(name=="bpc")bpc();
        else if(name=="matrix")matrix();
        else if(name=="enumeration")enumeration();
        else throw std::runtime_error("unknown mixed R1C case");
        std::cout<<"PASS "<<name<<'\n';return 0;
    } catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
