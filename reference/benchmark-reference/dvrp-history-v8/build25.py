"""Isolated dynamic column-edit pricing. Reuses the frozen pre-graph stage solver."""
from pathlib import Path
import argparse, hashlib, json, os, sys
HERE=Path(__file__).resolve().parent
sys.path.insert(0,str(HERE.parent/'dvrp-history-v6/core'))
import builder
import protocol as pr
f=pr.f
BASE=pr.ROOT/'build/hp25-core'
OUT=pr.ROOT/'build/hp25'
EXE=BASE/'x/b/Release/dvrp_solve.exe'
REQ=pr.req

def render():
    files=builder.build20.render()
    hashes={k:pr.up.sha(v) for k,v in files.items()}
    REQ(hashlib.sha256(json.dumps(hashes,sort_keys=True).encode()).hexdigest()==
        'e39f672756bdc49c1416df3504e482694a4501afec884140b2cfc85cb9565e9b','frozen kernel')
    def change(k,a,b):
        t=files[k].decode('utf8').replace('\r\n','\n')
        REQ(t.count(a)==1,'anchor '+k+' '+a)
        files[k]=t.replace(a,b).encode('utf8')
    for path in ('edit25.inc','policy25.inc','join25.inc','chain25.inc','subsequence25.inc','span25.inc','transfer25.inc','inloop25.inc'):
        files[path]=(HERE/path).read_bytes()
    k='x/logic.hpp'
    change(k,'#include "ports.hpp"','#include "ports.hpp"\n#include <bitset>')
    change(k,'void init(){\n    ensure(option("HP_DAY20")','''#include "../edit25.inc"
void init(){
    ensure(option("HP_DAY20")''')
    change(k,'    Shift19::init();','    Shift19::init();\n    Edit25::init();')
    change(k,'void begin(const StageProblem& s){','void begin(const StageProblem& s){\n    Edit25::begin();')
    change(k,'    Rebuild18::report(s);','    Edit25::report(s);\n    Rebuild18::report(s);')
    # Prioritize genuinely active old columns within the 2,000-slot budget.
    # This scan and the usual packing run in the BP meter. The RMP is unchanged.
    change(k,'    for(size_t i=n>2000?n-2000:0;i<n;++i){','''    constexpr size_t cap25=2000;
    std::vector<unsigned char> kept25;
    if(n>cap25 && w.configured=="record"){
        kept25.resize(n);
        size_t used=0;
        for(int tier=0;tier<3&&used<cap25;++tier){
            for(size_t j=n;j>0&&used<cap25;){
                const size_t i=--j;
                if(v.columns[i].route.customerSequence.empty())continue;
                const bool active=i<v.lp.lambda.size()&&v.lp.lambda[i]>1.e-7;
                const bool tight=i<v.lp.reducedCosts.size()&&v.lp.reducedCosts[i]<=1.e-5;
                if(tier!=(active?0:(tight?1:2)))continue;
                kept25[i]=1;++used;
            }
        }
    }
    for(size_t i=kept25.empty()&&n>cap25?n-cap25:0;i<n;++i){
        if(!kept25.empty()&&!kept25[i])continue;''')
    # Replay can group several independently recorded current states to reduce process
    # overhead. Each iteration restores its own masked history and clears live state.
    change(k,'int replay(const BpOptions& opt){','''int replay(const BpOptions& opt){
    if(Edit25::mode=="export")return Edit25::dump();
    int expected25=std::stoi(option("HP_PACK25","1"));''')
    change(k,'ref==-1.&&cnt==0&&s.stageId>0','ref==-1.&&cnt<expected25&&s.stageId>0')
    change(k,'in.eof()&&cnt,"invalid replay"','in.eof()&&cnt>0&&cnt==expected25,"invalid replay"')
    change('x/ports.hpp','extern thread_local bool root;','''extern thread_local bool root;
namespace Edit25 {
extern thread_local int inLoop;
void finishStage() noexcept;
bool inHeuristic(const StageData&,const DVRP_RmpController&,const RmpLpResult&,PricingResult&);
bool offer(const StageData&,DVRP_RmpController&,const RmpLpResult&,std::vector<StageRoute>&,bool=false);
void accepted(double,bool);
bool fallback(const StageData&,const DVRP_RmpController&,const RmpLpResult&);
void measured(std::size_t);
bool childFallback();
void childMeasured(std::size_t);
std::size_t releaseEdits(DVRP_RmpController&,const RmpLpResult&);
bool atChild(const StageData&,DVRP_RmpController&,const RmpLpResult&,
             double (*)(const StageProblem&,const RmpDuals&,const PricedRoute&,bool));
struct PricingScope {
    bool active{};
    PricingScope(bool resume);
    ~PricingScope();
    PricingScope(const PricingScope&)=delete;
    PricingScope& operator=(const PricingScope&)=delete;
};
bool initialize(const StageData&,DVRP_RmpController&,bool,bool&);
bool readyToStart25(const RmpLpResult&,bool);
const unsigned char* source(int,PricingLevel);
}''')
    app='x/frozen/application/dvrp/src/'
    # Do not roll cleanup of the per-state repair pool into the next BP,
    # or drop it entirely for the final item of an independent replay pack.
    change(app+'branch_and_price/src/bp_controller.cpp',
           '    if(resources)result.solverResources=*resources;\n    result.seconds=elapsed();',
           '    if(resources)result.solverResources=*resources;\n'
           '    MemoryExperiment::Edit25::finishStage();\n    result.seconds=elapsed();')
    # Install only real, verified initial columns on the one cold root.
    hdr=app+'node/include/rmp_controller.hpp'
    src=app+'node/src/rmp_controller.cpp'
    mark='        RmpLpResult solveLp();'
    change(hdr,mark,'''        std::vector<std::size_t> startFromPlan25(
            const std::vector<StageRoute>&,std::size_t,bool);
'''+mark)
    mark='    std::shared_ptr<const RmpBasisSnapshot> DVRP_RmpController::captureBasis() const {'
    change(src,mark,(HERE/'basis25.inc').read_text('utf8')+'\n\n'+mark)
    p=app+'column_generation/src/root_cg_controller.cpp'
    change(p,'            bool cloned=false;', '            bool cloned=false, warm25=false;')
    mark='                    log.action="enter cost phase"; rmp.enterCostPhase();\n                    resetLevel();'
    change(p,mark,mark+'''
                    if(warm25){
                        if(MemoryExperiment::Edit25::readyToStart25(lp,o.routeoptSchedule))
                            costMethod=RmpLpMethod::Primal;
                        warm25=false;
                    }''')
    change(p,'                if (o.addInitialRoutes) { model->addInitialRoutes(true); remaining(); }',
           '''                if(o.addInitialRoutes){
                    bool seeded25=false;
                    if(MemoryExperiment::root&&result.rootNode&&mode==DVRP_NodeSolver::Mode::Full&&
                       o.useHeuristicPricing && !cloned&&model->columns().empty()&&
                       (!result.cuts||result.cuts->definitions.empty()))
                        seeded25=MemoryExperiment::Edit25::initialize(*result.data,*model,
                                           !node||!node->basis,warm25);
                    if(!seeded25)model->addInitialRoutes(true);
                    remaining();
                }''')
    # Narrow the existing guarded cleanup to a tail, only for the edit experiment.
    # The old three-argument invocations operate on the whole master verbatim.
    change(app+'node/include/rmp_controller.hpp','double minReducedCost,std::size_t maxRemove);',
           'double minReducedCost,std::size_t maxRemove,std::size_t protect25=0);')
    change(app+'node/src/rmp_controller.cpp','double minReducedCost,std::size_t maxRemove) {',
           'double minReducedCost,std::size_t maxRemove,std::size_t protect25) {')
    change(app+'node/src/rmp_controller.cpp','if(deleted.size()<maxRemove && x[i]==0.',
           'if(i>=protect25 && deleted.size()<maxRemove && x[i]==0.')
    change(p,'std::size_t costSolves=0,cleanupPasses=0;',
           'std::size_t costSolves=0,cleanupPasses=0; bool queriedEdits25=false;')
    anchor='                bool early19=ready19&&MemoryExperiment::Shift19::decide(*result.data,lp);'
    change(p,anchor,'''                std::vector<StageRoute> completion25;
                const bool sent25=ready19 && MemoryExperiment::Edit25::offer(*result.data,rmp,lp,completion25);
                if(!completion25.empty()){
                    auto witness25=validateIntegerRoutes(s,result.context,completion25);
                    const bool better25=!result.incumbent||witness25.routeCost<result.incumbent->routeCost;
                    MemoryExperiment::Edit25::accepted(witness25.routeCost,better25);
                    if(better25){
                        result.incumbent=std::move(witness25);
                        if(!result.firstIntegerSeconds)result.firstIntegerSeconds=elapsed();
                        shared->publishIncumbent(*result.incumbent,result.data.get());
                    }
                    remaining();
                }
                if(sent25){
                    log.columnsAfter=rmp.columns().size();log.addedColumns=log.columnsAfter-log.columnsBefore;
                    poolSchedule.newColumns+=log.addedColumns;
                    remember(log);log.action="prior column edit, no proof";log.elapsedSeconds=elapsed();remaining();continue;
                }
                if(ready19){
                    const auto cleanStart25=Clock::now();
                    const auto removed25=MemoryExperiment::Edit25::releaseEdits(rmp,lp);
                    if(removed25){
                        result.lpReuse.cleanupSeconds+=std::chrono::duration<double>(Clock::now()-cleanStart25).count();
                        ++result.lpReuse.cleanupCalls;result.lpReuse.removedColumns+=removed25;
                        log.removedColumns=removed25;
                        result.snapshot.reset();resetRegistration();result.status=RootCgStatus::Error;
                        if(!o.routeoptColumnLifecycle)remember(log);
                        costMethod=RmpLpMethod::Primal;
                        log.columnsAfter=rmp.columns().size();
                        log.action="release inactive prior edits; reoptimize";log.elapsedSeconds=elapsed();
                        remaining();continue;
                    }
                }
                bool earlyChild25=false;
                if(!queriedEdits25&&node&&!result.rootNode&&!MemoryExperiment::root&&
                   mode==DVRP_NodeSolver::Mode::Full&&workReason==RootPricingWork::Initial&&
                   !cutRepricing&&!ngProgress.saved&&!afterRetirement&&!cutAwaitingValidation&&
                   o.useHeuristicPricing&&!box.initialized&&level==PricingLevel::Light&&
                   !lp.softBoxActive&&!lp.relaxCapacity&&lp.phase==RmpPhase::Cost&&
                   lp.artificialSum&&*lp.artificialSum<=TOLERANCE&&lp.duals&&!lp.duals->heuristicOnly){
                    queriedEdits25=true;
                    if(MemoryExperiment::Edit25::atChild(*result.data,rmp,lp,
                        [](const StageProblem& problem,const RmpDuals& y,const PricedRoute& r,bool strict){
                            if(!(y.ng?ngRouteAllowed(r.route,*y.ng,y.context):routeAllowed(r.route,y.context)))
                                return 0.;
                            return validateWitness(problem,y,r,strict);
                        })){
                        log.columnsAfter=rmp.columns().size();log.addedColumns=log.columnsAfter-log.columnsBefore;
                        poolSchedule.newColumns+=log.addedColumns;
                        remember(log);log.action="price remaining prior edits at current child, no proof";
                        log.elapsedSeconds=elapsed();remaining();continue;
                    }
                    earlyChild25=MemoryExperiment::Edit25::childFallback();
                }
                const bool early25=ready19&&MemoryExperiment::Edit25::fallback(*result.data,rmp,lp);
                bool early19=early25||earlyChild25||(ready19&&MemoryExperiment::Shift19::decide(*result.data,lp));''')
    change(p,'if(early19)MemoryExperiment::Shift19::observe(log,p.candidates.size());',
             '''if(earlyChild25)MemoryExperiment::Edit25::childMeasured(p.candidates.size());
                if(early19&&!early25&&!earlyChild25)MemoryExperiment::Shift19::observe(log,p.candidates.size());
                if(early25)MemoryExperiment::Edit25::measured(p.candidates.size());''')
    anchor='                auto po=o.pricing; po.timeLimitSeconds=std::min(po.timeLimitSeconds,remaining());'
    change(p,anchor,'''                if(MemoryExperiment::root && mode==DVRP_NodeSolver::Mode::Full &&
                   level==PricingLevel::Exact && !cutRepricing && !ngProgress.saved &&
                   !afterRetirement && !cutAwaitingValidation && !lp.softBoxActive &&
                   lp.phase==RmpPhase::Cost && lp.artificialSum && *lp.artificialSum<=TOLERANCE &&
                   lp.duals && !lp.duals->heuristicOnly && !lp.relaxCapacity &&
                   lp.duals->branches.empty() && lp.duals->cutDuals.empty() && lp.duals->capacityDuals.empty() &&
                   MemoryExperiment::Edit25::offer(*result.data,rmp,lp,completion25,true)){
                    log.columnsAfter=rmp.columns().size();log.addedColumns=log.columnsAfter-log.columnsBefore;
                    poolSchedule.newColumns+=log.addedColumns;
                    remember(log);log.action="reprice repaired columns, no proof";log.elapsedSeconds=elapsed();
                    remaining();continue;
                }
'''+anchor)
    # Use one immutable route library at ordinary full nodes only.
    # Reset the scope even if a pricing call throws. No effect on probes.
    change(p,'const auto p=pricing.price(searchDual?*searchDual:*lp.duals,po);',
           '''const auto p=[&](){
                    MemoryExperiment::Edit25::PricingScope scope25(
                        mode==DVRP_NodeSolver::Mode::Full && !MemoryExperiment::root &&
                        level!=PricingLevel::Exact && lp.phase==RmpPhase::Cost && !lp.relaxCapacity);
                    const int inLoop25=MemoryExperiment::Edit25::inLoop;
                    const bool inline25=inLoop25 && MemoryExperiment::root &&
                        mode==DVRP_NodeSolver::Mode::Full && workReason==RootPricingWork::Initial &&
                        !cutRepricing && !ngProgress.saved && !afterRetirement && !cutAwaitingValidation &&
                        level!=PricingLevel::Exact && o.useHeuristicPricing &&
                        lp.phase==RmpPhase::Cost && lp.artificialSum && *lp.artificialSum<=TOLERANCE &&
                        !lp.relaxCapacity && lp.duals && !lp.duals->heuristicOnly &&
                        lp.duals->branches.empty() && lp.duals->cutDuals.empty() &&
                        lp.duals->capacityDuals.empty() && (!searchDual || !searchDual->heuristicOnly);
                    if(!inline25)return pricing.price(searchDual?*searchDual:*lp.duals,po);
                    const auto now25=Clock::now();
                    if(inLoop25==1){
                        PricingResult out;
                        out.stageId=lp.stageId;out.phase=lp.phase;out.modelRevision=lp.modelRevision;
                        out.context=lp.context;out.cuts=lp.cuts;out.stamp=lp.stamp;
                        out.backend=po.backend;out.level=level;
                        out.direction=effectivePricingDirection(lp.phase,po);
                        out.status=PricingStatus::HeuristicFinished;
                        if(MemoryExperiment::Edit25::inHeuristic(*result.data,rmp,lp,out)){
                            out.seconds=std::chrono::duration<double>(Clock::now()-now25).count();
                            return out;
                        }
                        po.timeLimitSeconds=std::min(po.timeLimitSeconds,remaining());
                    }
                    auto out=pricing.price(searchDual?*searchDual:*lp.duals,po);
                    if(inLoop25==2 && (out.status==PricingStatus::HeuristicFinished ||
                                       out.status==PricingStatus::HeuristicLimit))
                        MemoryExperiment::Edit25::inHeuristic(*result.data,rmp,lp,out);
                    out.seconds=std::chrono::duration<double>(Clock::now()-now25).count();
                    return out;
                }();''')
    change(app+'pricing/include/pricing_internal.hpp','        const unsigned char* memoryMask{};',
           '        const unsigned char* memoryMask{};\n        const unsigned char* routeStart25{};')
    p=app+'pricing/src/labeling_common.cpp'
    a='            memoryMask=MemoryExperiment::graph(p.stage,b.options.level);'
    change(p,a,a+'''
        if(memoryMask&&b.options.level!=PricingLevel::Exact)
            routeStart25=MemoryExperiment::Edit25::source(k.startKey,b.options.level);''')
    a='        if(to<=data.n() && bannedCustomers.test(to))return false;'
    change(p,a,'''        if(routeStart25&&!from&&!routeStart25[to])return false;
'''+a)
    change(p,'#include <tuple>','#include <tuple>\n#include <cstdio>\n#include <limits>')
    change(p,'        require(near(cost,expectedCost) && near(rc,expectedRc),"recovered cost/rc mismatch");',r'''        // A zero-centred heuristic soft box can have simultaneous +1e9
        // and -1e9 terms. Only on a failed check, independently accumulate
        // all signed terms with Neumaier compensation. Never relax EXACT.
        bool priceMatches=near(rc,expectedRc);
        if(!priceMatches && near(cost,expectedCost) && budget.options.level!=PricingLevel::Exact &&
           std::isfinite(expectedRc) && weight==1.) {
            double sum=0.,correction=0.,absolute=0.,low=0.,high=0.;
            auto add=[&](double v) {
                const double t=sum+v;
                correction+=std::abs(sum)>=std::abs(v)?(sum-t)+v:(v-t)+sum;
                sum=t;absolute+=std::abs(v);low=std::min(low,v);high=std::max(high,v);
            };
            add(cost);
            for(int id:witness.route.customerSequence)add(-customerDual(data.index.at(id)));
            if(start.kind==StartKind::External)add(-duals.externalStarts.at(start.startKey));
            if(data.ng && !duals.branches.empty())for(const auto& a:routeBranchArcs(witness.route,data.context.strategy))
                if(auto it=duals.branches.find(a);it!=duals.branches.end())add(-it->second);
            if(data.cuts)for(auto [i,v]:evaluateCuts(*data.cuts,witness.route))add(-v*duals.cutDuals.at(i));
            const double center=sum+correction;
            const double bound=std::min(1.e-6,4.*std::numeric_limits<double>::epsilon()*absolute);
            priceMatches=low<=-1.e8 && high>=1.e8 && std::isfinite(center) &&
                std::abs(rc-center)<=bound && std::abs(expectedRc-center)<=bound &&
                std::abs(center-RC_TOLERANCE)>bound && (rc<RC_TOLERANCE)==(expectedRc<RC_TOLERANCE);
            if(priceMatches)std::fprintf(stderr,"HEURISTIC_RC_RECHECK stage=%d original=%.17g path=%.17g sum=%.17g\n",
                int(data.stage.stageId),rc,expectedRc,center);
        }
        require(near(cost,expectedCost) && priceMatches,"recovered cost/rc mismatch");''')
    return files

def guard(check=True):
    REQ(OUT.resolve()==OUT and BASE.resolve()==BASE,'redirected build')
    OUT.mkdir(parents=True,exist_ok=True)
    pr.WORK=OUT
    pr.EXE=EXE
    if os.name=='nt':pr.psutil.Process().nice(pr.psutil.BELOW_NORMAL_PRIORITY_CLASS)
    REQ(f.digest((pr.V1/'parents.csv').read_bytes().replace(b'\r\n',b'\n'))==
        f.read(pr.V1/'protocol.json')['sha256_lf']['parents.csv'],'parent map changed')
    if check:
        REQ(f.read(BASE/'digests.json')==dict(binary=f.sha(EXE),**{k:f.digest(v) for k,v in render().items()}),
            'source changed, rebuild before starting a new batch')
if __name__=='__main__':
    cli=argparse.ArgumentParser()
    cli.add_argument('--check',action='store_true')
    args=cli.parse_args()
    guard(False)
    files=render()
    print('Base kernel and insertion points verified',flush=True)
    if not args.check:
        builder.BASE=BASE
        builder.build(files,2)
        guard()
