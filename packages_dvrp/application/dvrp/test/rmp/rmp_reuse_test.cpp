/* A10 RMP reuse/cleanup value tests. RouteOpt DVRP, GPL-3.0. */
#include "rmp_controller.hpp"
#include "cut_controller.hpp"
#include "stage_reference.hpp"
#include <algorithm>
#include <cmath>
#include <functional>
#include <iostream>
#include <limits>
#include <map>
#include <stdexcept>

using namespace RouteOpt::Application::DVRP;
using namespace RouteOpt::Application::DVRP::Testing;
namespace {
    void check(bool value,const std::string& why){if(!value)throw std::runtime_error(why);}
    void close(double a,double b,const char* why){check(std::isfinite(a)&&std::isfinite(b)&&std::abs(a-b)<1e-6,why);}
    template<class F> void rejects(F action,const char* why){bool rejected=false;try{action();}catch(const std::exception&){rejected=true;}check(rejected,why);}
    StageProblem stage() {
        StageProblem s;s.stageId=310;s.originStart={0,StartKind::Origin,0,{0,0},0,2};s.returnDepot={{0,0},100};
        s.customers={{1,{10,0},1,0,100,0},{2,{10,0},1,0,100,0},{3,{10,0},1,0,100,0}};
        return s;
    }
    std::vector<StageRoute> routes(const StageProblem& s) {
        const auto all=enumerateStage(s);
        std::vector<StageRoute> out;for(const auto& r:all.routes())out.push_back(r.route);return out;
    }
    RmpOptions dualOptions(){RmpOptions o;o.dualSimplex=true;return o;}
    RmpLpResult optimal(DVRP_RmpController& rmp) {
        auto lp=rmp.solveLp();check(lp.status==RmpLpStatus::OptimalRmp,lp.message);
        check(lp.objective && lp.artificialSum && lp.duals,"optimal result missing values");return lp;
    }
    RmpLpResult cost(DVRP_RmpController& rmp) {
        if(rmp.inspectModel().phase==RmpPhase::Feasibility) {
            const auto feasibility=optimal(rmp);close(*feasibility.artificialSum,0,"test pool must be feasible");rmp.enterCostPhase();
        }
        return optimal(rmp);
    }
    void auditIds(const DVRP_RmpController& rmp) {
        const auto model=rmp.inspectModel();const auto& columns=rmp.columns();
        const auto na=model.columns.size()-columns.size();
        for(std::size_t i=0;i<columns.size();++i) {
            check(columns[i].id==i && columns[i].lpColumn==static_cast<int>(na+i),"compacted real/LP index mismatch");
            check(model.columns[na+i].routeId==i,"inspectModel route identity mismatch");
        }
    }
    void sameMatrix(const RmpModelSnapshot& a,const RmpModelSnapshot& b) {
        check(a.phase==b.phase && a.rows.size()==b.rows.size() && a.columns.size()==b.columns.size(),"matrix shape/phase differs");
        check(a.rhs==b.rhs && a.senses==b.senses,"matrix row data differs");
        for(std::size_t i=0;i<a.columns.size();++i) {
            const auto& x=a.columns[i];const auto& y=b.columns[i];
            check(x.lpColumn==y.lpColumn && x.routeId==y.routeId && x.coefficients==y.coefficients,"matrix coefficient mapping differs");
            check(x.objective==y.objective && x.lower==y.lower && x.upper==y.upper,"matrix objective/bounds differ");
        }
    }
    BranchContext child(BranchStrategy strategy,bool side,std::size_t id=1) {
        BranchContext c{id,strategy,{}};
        if(strategy==BranchStrategy::RyanFoster)c.decisions.emplace_back(RfDecision{{RfElementKind::Customer,1},{RfElementKind::Customer,2},side});
        else c.decisions.emplace_back(ArcDecision{projectArc(0,{ArcEndpointKind::Customer,1},{ArcEndpointKind::Customer,2},strategy),side});
        return normalizeBranches(stage(),c);
    }
    std::vector<StageRoute> allowed(const std::vector<StageRoute>& all,const BranchContext& c,const RmpOptions& o) {
        std::vector<StageRoute> out;for(const auto& r:all)if(o.ng?ngRouteAllowed(r,*o.ng,c):routeAllowed(r,c))out.push_back(r);return out;
    }
    void basis() {
        const auto s=stage();auto data=std::make_shared<const StageData>(s);const auto all=routes(s);auto o=dualOptions();
        DVRP_RmpController source(data,{},o,{});check(!source.captureBasis(),"unsolved model exported basis");source.addRoutes(all);
        const auto lp=cost(source);close(*lp.objective,30,"fractional reference LP");
        const auto reference=solveFullLp(enumerateStage(s));check(reference.status==LpReferenceStatus::Optimal,"full LP oracle");
        close(*lp.objective,*reference.routeCost,"full LP disagreement");
        const auto start=source.captureBasis();check(bool(start),"simplex optimum should have a basis");
        auto reversed=all;std::reverse(reversed.begin(),reversed.end());
        DVRP_RmpController target(data,{},o,{});target.addRoutes(reversed);
        check(target.restoreBasis(*start),"route-key basis permutation rejected");
        check(!target.captureBasis(),"restored start is not a solved LP");
        rejects([&]{target.enterCostPhase();},"basis supplied Phase-I receipt");
        close(*cost(target).objective,*lp.objective,"permuted basis optimum");
        const auto positive=std::find_if(lp.lambda.begin(),lp.lambda.end(),[](double x){return x>0;});
        check(positive!=lp.lambda.end(),"missing positive basic route");
        auto missing=all;missing.erase(missing.begin()+(positive-lp.lambda.begin()));
        DVRP_RmpController reduced(data,{},o,{});reduced.addRoutes(missing);
        const auto before=reduced.inspectModel();check(!reduced.restoreBasis(*start),"lost basic column accepted");
        sameMatrix(before,reduced.inspectModel());check(before.modelRevision==reduced.inspectModel().modelRevision,"refusal mutated revision");
        close(*cost(reduced).objective,30,"cold fallback after lost basic");
        DVRP_RmpController augmented(data,{},o,{});augmented.addRoutes(all);cost(augmented);
        const auto again=augmented.captureBasis();check(bool(again),"second basis capture");
        check(augmented.restoreBasis(*start),"same solved matrix basis rejected");
        rejects([&]{augmented.cleanColumns(lp,0,1);},"foreign result authorized cleanup after basis restore");
        close(*optimal(augmented).objective,30,"Cost basis restore reoptimization");
    }
    void clone() {
        const auto s=stage();auto data=std::make_shared<const StageData>(s);const auto all=routes(s);auto o=dualOptions();
        auto env=std::make_shared<RmpEnvironment>();auto stats=env->statistics();
        const BranchStrategy strategies[]={BranchStrategy::RyanFoster,BranchStrategy::StartDirectedArc,
            BranchStrategy::StartUndirectedEdge,BranchStrategy::AggregatedDirectedArc,BranchStrategy::AggregatedUndirectedEdge};
        for(const auto strategy:strategies) {
            DVRP_RmpController source(data,{0,strategy,{}},o,env);source.addRoutes(all);const auto parent=cost(source);
            const auto before=source.inspectModel();
            for(bool withBasis:{false,true})for(bool side:{false,true}) {
                const auto context=child(strategy,side,side?2:1);bool restored=true;
                auto cloned=source.cloneFor(context,o,&restored,withBasis);check(bool(cloned),"same-layout child not cloned");
                if(!withBasis)check(!restored,"basis copied despite independent off switch");
                const auto snapshot=cloned->inspectModel();check(snapshot.phase==RmpPhase::Feasibility,"clone did not restart Phase-I");
                check(snapshot.stamp.modelGeneration!=before.stamp.modelGeneration,"clone reused model generation");
                check(snapshot.context==context && snapshot.modelRevision>before.modelRevision,"clone identity/revision");
                rejects([&]{cloned->enterCostPhase();},"clone inherited feasibility receipt");
                for(const auto& col:snapshot.columns)if(!col.routeId)check(col.objective==1 && col.lower==0 && col.upper>1e10,"clone artificial bounds/objective");
                else check(col.objective==0,"clone kept Cost route objective");
                DVRP_RmpController cold(data,context,o,env);cold.addRoutes(allowed(all,context,o));
                sameMatrix(snapshot,cold.inspectModel());auditIds(*cloned);
                close(*cost(*cloned).objective,*cost(cold).objective,"cloned/cold child optimum");
                sameMatrix(before,source.inspectModel());close(*optimal(source).objective,*parent.objective,"child changed parent");
            }
            bool restored=false;auto same=source.cloneFor({9,strategy,{}},o,&restored);
            check(same && restored,"compatible complete basis not restored");close(*cost(*same).objective,30,"unfiltered clone optimum");
            auto kept=all;kept.erase(kept.begin()+1);
            std::vector<std::size_t> selected;
            for(std::size_t i=0;i<all.size();++i)if(i!=1)selected.push_back(i);
            auto filtered=source.cloneFor({10,strategy,{}},o,nullptr,false,&selected);
            check(bool(filtered),"ordered child subset not cloned");
            DVRP_RmpController cold(data,{10,strategy,{}},o,env);cold.addRoutes(kept);
            sameMatrix(filtered->inspectModel(),cold.inspectModel());
            std::reverse(selected.begin(),selected.end());
            check(!source.cloneFor({10,strategy,{}},o,nullptr,false,&selected),"reordered seeds silently changed order");
            selected.clear();
            auto empty=source.cloneFor({10,strategy,{}},o,nullptr,false,&selected);
            check(empty && empty->columns().empty(),"empty export restored all parent columns");
            sameMatrix(before,source.inspectModel());
        }
        check(stats->modelsCreated==stats->modelsDestroyed,"clone models leaked");env.reset();
        check(stats->environmentsCreated==stats->environmentsDestroyed,"clone environment leaked");
    }
    void cleanup() {
        const auto s=stage();auto data=std::make_shared<const StageData>(s);const auto all=routes(s);auto o=dualOptions();
        DVRP_RmpController rmp(data,{},o,{});rmp.addRoutes(all);auto lp=cost(rmp);const auto original=rmp.columns();
        double maxRc=0;for(double rc:lp.reducedCosts)maxRc=std::max(maxRc,rc);check(maxRc>1,"fixture has no positive-RC route");
        const auto before=rmp.inspectModel();
        check(rmp.cleanColumns(lp,maxRc+1,all.size())==0,"threshold removed a column");
        check(rmp.cleanColumns(lp,0,0)==0,"zero deletion quota removed column");
        check(rmp.inspectModel().modelRevision==before.modelRevision,"no-op cleanup invalidated result");
        check(rmp.cleanColumns(lp,1e-6,1)==1,"single deletion quota not respected");auditIds(rmp);
        check(!rmp.captureBasis(),"cleanup retained solved-LP authority");
        rejects([&]{rmp.cleanColumns(lp,0,all.size());},"old cleanup snapshot accepted");
        auto after=optimal(rmp);close(*after.objective,*lp.objective,"deleting nonbasic zero changed optimum");
        rmp.cleanColumns(after,1e-6,all.size());auditIds(rmp);after=optimal(rmp);
        std::vector<StageRoute> erased;
        for(std::size_t i=0;i<original.size();++i) {
            const auto& c=original[i];const bool retained=std::any_of(rmp.columns().begin(),rmp.columns().end(),[&](const auto& k){return k.route.startKey==c.route.startKey && k.route.customerSequence==c.route.customerSequence;});
            if(!retained){check(lp.lambda[i]==0 && lp.reducedCosts[i]>1e-6,"deleted support or nonpositive-RC route");erased.push_back(c.route);}
        }
        check(!erased.empty(),"cleanup did no work");const auto kept=rmp.columns().size();
        const auto added=rmp.addRoutes(erased);check(added.size()==erased.size(),"readded route count");
        for(std::size_t i=0;i<added.size();++i)check(added[i]==kept+i,"removed route was not allowed to regenerate");
        const auto duplicates=rmp.addRoutes(erased);check(duplicates==added,"rebuilt dedup map wrong");auditIds(rmp);
        check(rmp.columns().size()==original.size(),"column regeneration lost routes");close(*optimal(rmp).objective,30,"regenerated pool optimum");
    }
    void invalidation() {
        const auto s=stage();auto data=std::make_shared<const StageData>(s);const auto all=routes(s);auto o=dualOptions();
        DVRP_RmpController rmp(data,{},o,{});rmp.addRoutes(all);auto phaseOne=optimal(rmp);
        rejects([&]{rmp.cleanColumns(phaseOne,0,1);},"Phase-I cleanup accepted");
        const auto start=rmp.captureBasis();check(bool(start),"Phase-I basis missing");check(rmp.restoreBasis(*start),"Phase-I restore failed");
        rejects([&]{rmp.enterCostPhase();},"basis restore retained old feasibility receipt");
        const auto lp=cost(rmp);const auto revision=rmp.inspectModel().modelRevision;
        for(double invalid:{-1.,std::numeric_limits<double>::infinity(),std::numeric_limits<double>::quiet_NaN()})
            rejects([&]{rmp.cleanColumns(lp,invalid,1);},"invalid cleanup threshold accepted");
        auto bad=lp;bad.lambda[0]+=1e-12;rejects([&]{rmp.cleanColumns(bad,0,1);},"tampered strict-zero lambda accepted");
        bad=lp;bad.reducedCosts[0]+=1.;rejects([&]{rmp.cleanColumns(bad,0,1);},"tampered reduced costs accepted");
        bad=lp;++bad.modelRevision;rejects([&]{rmp.cleanColumns(bad,0,1);},"wrong revision accepted");
        bad=lp;++bad.stamp.modelGeneration;rejects([&]{rmp.cleanColumns(bad,0,1);},"wrong generation accepted");
        DVRP_RmpController other(data,{},o,{});other.addRoutes(all);const auto foreign=cost(other);
        rejects([&]{rmp.cleanColumns(foreign,0,1);},"same-data foreign model result accepted");
        check(rmp.inspectModel().modelRevision==revision,"rejected cleanup mutated model");close(*optimal(rmp).objective,30,"rejected cleanup corrupted solve");
        DVRP_RmpController unsolved(data,{},o,{});unsolved.addRoutes(all);
        check(!unsolved.cloneFor({},o),"unsolved matrix exported as parent clone");
    }
    void isolation() {
        const auto s=stage();auto data=std::make_shared<const StageData>(s);const auto all=routes(s);auto o=dualOptions();
        const BranchContext context{0,BranchStrategy::StartDirectedArc,{}};
        DVRP_RmpController plain(data,context,o,{});plain.addRoutes(all);cost(plain);const auto start=plain.captureBasis();check(bool(start),"plain basis");
        auto foreign=std::make_shared<const StageData>(s);DVRP_RmpController other(foreign,context,o,{});other.addRoutes(all);
        check(!other.restoreBasis(*start),"same IDs across distinct StageData accepted");
        DVRP_RmpController rf(data,{0,BranchStrategy::RyanFoster,{}},o,{});rf.addRoutes(all);
        check(!rf.restoreBasis(*start) && !plain.cloneFor({0,BranchStrategy::RyanFoster,{}},o),"branch strategy mismatch accepted");
        auto ng=makeNgState(data,2);auto ngOptions=o;ngOptions.ng=ng;
        DVRP_RmpController n(data,context,ngOptions,{});n.addRoutes(all);cost(n);const auto nb=n.captureBasis();check(bool(nb),"ng basis");
        auto anotherNg=std::make_shared<NgState>(*ng);auto changed=ngOptions;changed.ng=anotherNg;
        check(!n.cloneFor(context,changed),"different ng snapshot cloned");
        DVRP_RmpController nn(data,context,changed,{});nn.addRoutes(all);check(!nn.restoreBasis(*nb),"different ng snapshot basis restored");
        const auto positive=child(context.strategy,true);check(!n.cloneFor(positive,ngOptions),"ng new equality cloned as same layout");
        DVRP_RmpController positiveModel(data,positive,ngOptions,{});positiveModel.addRoutes(all);
        check(!positiveModel.restoreBasis(*nb),"new branch row accepted old basis layout");
        RouteOpt::Cuts::CutId next=1;auto cuts=appendRccCuts(data,{},{{1,2}},next);auto cutOptions=o;cutOptions.cuts=cuts;
        DVRP_RmpController c(data,context,cutOptions,{});c.addRoutes(all);cost(c);const auto cb=c.captureBasis();check(bool(cb),"cut basis");
        auto cutCopy=std::make_shared<CutState>(*cuts);changed=cutOptions;changed.cuts=cutCopy;
        DVRP_RmpController cc(data,context,changed,{});cc.addRoutes(all);
        check(!cc.restoreBasis(*cb) && !c.cloneFor(context,changed),"different cut snapshot reused");
        auto left=plain.cloneFor(child(context.strategy,false),o);check(bool(left),"left clone");cost(*left);const auto leftBasis=left->captureBasis();check(bool(leftBasis),"left basis");
        auto right=plain.cloneFor(child(context.strategy,true,2),o);check(bool(right),"right clone");
        check(!right->restoreBasis(*leftBasis),"sibling restriction treated as ancestor");
        check(!left->cloneFor(context,o),"ancestor model allowed relaxation through clone");
        close(*cost(*right).objective,40,"sibling refusal changed right model");
    }
    void reopt() {
        const auto s=stage();auto data=std::make_shared<const StageData>(s);const auto all=routes(s);
        auto env=std::make_shared<RmpEnvironment>();auto stats=env->statistics();
        {
            DVRP_RmpController automatic(data,{},RmpOptions{},env),dual(data,{},dualOptions(),env);
            automatic.addRoutes(all);dual.addRoutes(all);close(*cost(automatic).objective,30,"automatic LP");close(*cost(dual).objective,30,"dual LP");
            std::size_t iterations=0;
            for(int k=0;k<8;++k) {
                const auto a=optimal(automatic),b=optimal(dual);close(*a.objective,*b.objective,"shared environment method contamination");
                iterations+=a.dataStatistics.simplexIterations+b.dataStatistics.simplexIterations;
            }
            for(int k=0;k<12;++k) {bool restored=false;auto copy=dual.cloneFor({},k%2?dualOptions():RmpOptions{},&restored,k%3!=0);
                check(bool(copy),"repeated model clone");close(*cost(*copy).objective,30,"clone reoptimization");}
            rejects([&]{dual.cloneFor({},RmpOptions{-1});},"invalid clone time accepted");
            close(*optimal(dual).objective,30,"bad clone damaged parent");
            std::cout<<"observed repeated optimum simplex iterations="<<iterations<<'\n';
        }
        check(stats->modelsCreated==stats->modelsDestroyed,"reoptimization model leak");env.reset();
        check(stats->environmentsCreated==stats->environmentsDestroyed,"reoptimization environment leak");
    }
    void domain() {
        auto s=stage();auto data=std::make_shared<const StageData>(s);
        auto env=std::make_shared<RmpEnvironment>();auto resources=env->statistics();
        RouteOpt::Cuts::CutId nextId=1;
        RouteOpt::Cuts::LmSrcSpec spec;spec.customers={1,2,3};spec.memory={1,2,3};
        const auto cuts=appendLmSrcCuts(data,{}, {spec},nextId);
        for(bool ngEnabled:{false,true}) {
            RmpOptions o;if(ngEnabled)o.ng=makeNgState(data,1);
            DVRP_RmpController warm(data,{},o,env);
            // Only pair columns: adding the 3SRC makes this restricted pool
            // infeasible, even though the elementary FULL problem is feasible.
            warm.addRoutes({{0,{1,2}},{0,{1,3}},{0,{2,3}}});
            close(*cost(warm).objective,30,"pre-cut fractional LP");
            const auto old=warm.solveLp();const auto models=resources->modelsCreated;
            warm.setSoftBox(*old.duals,1,.1);
            warm.updateDomain(o.ng,cuts);
            check(resources->modelsCreated==models,"domain update rebuilt native model");
            auto phaseOne=optimal(warm);
            check(phaseOne.phase==RmpPhase::Feasibility && *phaseOne.artificialSum>1e-6,"restricted infeasibility did not reopen Phase-I");
            rejects([&]{warm.enterCostPhase();},"positive artificial authorized Cost phase");
            warm.addInitialRoutes();const auto updated=cost(warm);
            check(updated.stamp!=old.stamp && updated.modelRevision>old.modelRevision && !updated.softBoxActive,"stale domain evidence/softbox");
            close(*updated.objective,40,"3SRC hand LP");auditIds(warm);
            auto checkpoint=warm.checkpoint();
            const std::vector<StageRoute> support{{0,{1,2}},{0,{1,3}},{0,{2,3}}};
            auto arc=convertLmSrcToArc(data,cuts,support);
            warm.updateDomain(o.ng,arc);close(*cost(warm).objective,40,"arc conversion changed hand LP");
            auto coldOptions=o;coldOptions.cuts=arc;
            DVRP_RmpController cold(data,{},coldOptions,env);cold.addRoutes(routes(s));
            close(*cost(cold).objective,*cost(warm).objective,"in-place/cold mismatch");
            close(*cost(*checkpoint).objective,40,"checkpoint did not preserve cut model");
            check(checkpoint->inspectModel().stamp!=old.stamp,"checkpoint reused a solved stamp");
            warm.updateDomain(o.ng,{});warm.addRoutes(routes(s));close(*cost(warm).objective,30,"cut retirement left stale coefficients");
            warm.updateDomain(o.ng,cuts);close(*cost(warm).objective,40,"cut reinsertion/LP row remap");auditIds(warm);
            auto foreign=std::make_shared<const StageData>(s);auto foreignCuts=appendLmSrcCuts(foreign,{}, {spec},nextId);
            rejects([&]{warm.updateDomain(o.ng,foreignCuts);},"same stage ID accepted foreign cut data");
            close(*cost(warm).objective,40,"rejected domain update damaged model");
        }
        check(resources->modelsCreated==resources->modelsDestroyed,"domain/checkpoint model leak");
    }
}
int main(int argc,char** argv) {
    const std::vector<std::pair<std::string,std::function<void()>>> cases={{"basis",basis},{"clone",clone},
        {"cleanup",cleanup},{"invalidation",invalidation},{"isolation",isolation},{"reopt",reopt},{"domain",domain}};
    try {bool ran=false;for(const auto& [name,run]:cases)if(argc==1 || name==argv[1]){run();ran=true;std::cout<<"PASS rmp_reuse "<<name<<'\n';}
        check(ran,"unknown test case");return 0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
