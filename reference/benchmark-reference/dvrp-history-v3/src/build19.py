"""Build a private replay-only variant. The archived DP18 executable and inputs are never edited."""
from pathlib import Path
import argparse,json,zipfile,os,sys,hashlib
here=Path(__file__).resolve().parent
root=Path(os.environ.get('R18_PROJECT',here.parents[3])).resolve(strict=True)
v2=root/'reference/benchmark-reference/dvrp-history-v2/src'
sys.path.insert(0,str(v2))
import build18 as b
CORE='x/frozen/application/dvrp/src/column_generation/src/root_cg_controller.cpp'
def source(repo):
    path=repo/'output/history-memory-17/study.zip'
    if b.sha(path.read_bytes())!=b.ZIP_SHA:raise ValueError('history-17 archive')
    lines={}
    with zipfile.ZipFile(path) as z:
        for f,h in json.loads(z.read('manifest17.json')).items():
            if not (f.startswith('x/') or ('/' not in f and f.endswith(('.hpp','.inc'))) or f in ['model17/T.bin','LICENSE']):continue
            raw=z.read(f)
            if b.sha(raw)!=h:raise ValueError(f)
            if f=='adaptive11.hpp':raw=b.restore18.render(raw.decode().replace('\r\n','\n')).encode()
            if f=='x/logic.hpp':raw=b.update_logic(raw,True)
            lines[f]=raw
    for f in ['routes18.inc','net18.inc']:
        lines[f]=(v2/f).read_bytes()
    for f,raw in lines.items():
        baseline=repo/'build/hp18r'/f
        if baseline.exists() and baseline.read_bytes()!=raw:raise ValueError('reference differs: '+f)
    return lines
def patches(files):
    def sub(k,old,new):
        s=files[k].decode().replace('\r\n','\n')
        if s.count(old)!=1:raise ValueError((k,old,s.count(old)))
        files[k]=s.replace(old,new).encode()
    p='x/ports.hpp';l='x/logic.hpp';r=CORE
    sub(p,'extern thread_local bool root;','''extern thread_local bool root;
namespace Shift19 {
    bool decide(const StageData&,const RmpLpResult&);
    void observe(const RootCgIteration&,std::size_t);
    void close();
}''')
    sub(l,'#include "../routes18.inc"','#include "../routes18.inc"\n#include "../shift19.inc"')
    sub(l,'    Rebuild18::init();','    Rebuild18::init();\n    Shift19::init();')
    sub(l,'    Rebuild18::reset();','    Rebuild18::reset();\n    Shift19::reset();')
    sub(l,'    Rebuild18::report(s);','    Rebuild18::report(s);\n    Shift19::report(s);')
    sub(l,'    Rebuild18::unmask();','    Rebuild18::unmask();\n    Shift19::close();')
    old='''                if(MemoryExperiment::root && lp.phase==RmpPhase::Cost &&
                   MemoryExperiment::supply(*result.data,rmp,lp,false,level==PricingLevel::Exact)){'''
    sub(r,old,'''                // DP19: only the first untouched, true-dual cost problem. No shortcut
                // in a branch, a cut round, during Phase I, a probe or an ng experiment.
                const bool early19=MemoryExperiment::root && mode==DVRP_NodeSolver::Mode::Full &&
                    workReason==RootPricingWork::Initial && !cutRepricing && !ngProgress.saved &&
                    o.useHeuristicPricing && !box.initialized && level==PricingLevel::Light &&
                    !lp.softBoxActive && !lp.relaxCapacity && !cutAwaitingValidation &&
                    lp.phase==RmpPhase::Cost && lp.artificialSum && *lp.artificialSum<=TOLERANCE &&
                    lp.duals && !lp.duals->heuristicOnly && lp.duals->branches.empty() &&
                    lp.duals->capacityDuals.empty() && lp.duals->cutDuals.empty() &&
                    MemoryExperiment::Shift19::decide(*result.data,lp);
                if(early19)level=PricingLevel::Exact;
                if(!early19 && MemoryExperiment::root && lp.phase==RmpPhase::Cost &&
                   MemoryExperiment::supply(*result.data,rmp,lp,false,level==PricingLevel::Exact)){''')
    old='if(lp.phase==RmpPhase::Cost && o.softBox && o.useHeuristicPricing && !box.initialized) {'
    sub(r,old,old.replace('if(','if(!early19 && '))
    for old in ['if(MemoryExperiment::root && level==PricingLevel::Exact && mode==DVRP_NodeSolver::Mode::Full &&',
                '''if(MemoryExperiment::root && lp.phase==RmpPhase::Cost &&
                   MemoryExperiment::supply(*result.data,rmp,lp,true,level==PricingLevel::Exact)){''']:
        sub(r,old,old.replace('if(','if(!early19 && '))
    old='                auto bound=RootCgDetail::boundFromValidatedPricing(s,lp,p);'
    sub(r,old,old+'\n                if(early19)MemoryExperiment::Shift19::observe(log,p.candidates.size());')
    old='                    // Only a complete EXACT call with actual new model columns'
    sub(r,old,'                    if(early19)resetLevel();\n'+old)
    sub(p,'namespace Shift19 {','''namespace Shift19 {
    bool later();
    void seen(std::size_t);
    void noteLater(const RootCgIteration&,std::size_t,bool);''')
    sub(r,'            auto rebuild=[&](const std::vector<StageRoute>* keep,RootCgIteration& log) {','''            int rounds19=0;
            auto rebuild=[&](const std::vector<StageRoute>* keep,RootCgIteration& log) {
                rounds19=0;''')
    sub(r,'                if(early19)level=PricingLevel::Exact;', '''                // A changed row or branch may inherit a useful route pool. Never inject a
                // route here. Only try the unmodified pricing oracle before the softbox.
                const bool post19=!early19 && mode==DVRP_NodeSolver::Mode::Full &&
                    !ngProgress.saved && !afterRetirement && !cutAwaitingValidation &&
                    !box.initialized && level==PricingLevel::Light && o.useHeuristicPricing &&
                    !lp.softBoxActive && !lp.relaxCapacity &&
                    lp.phase==RmpPhase::Cost && lp.artificialSum && *lp.artificialSum<=TOLERANCE &&
                    lp.duals && !lp.duals->heuristicOnly && rounds19<3 &&
                    ((!MemoryExperiment::root && workReason==RootPricingWork::Initial) ||
                     workReason==RootPricingWork::CutRank1 || workReason==RootPricingWork::CutRcc ||
                     workReason==RootPricingWork::CutArc) && MemoryExperiment::Shift19::later();
                if(early19||post19)level=PricingLevel::Exact;''')
    if files[r].count(b'if(!early19 && ')!=4:raise ValueError('safety guards')
    files[r]=files[r].replace(b'if(!early19 && ',b'if(!early19 && !post19 && ')
    sub(r,'                if(early19)MemoryExperiment::Shift19::observe(log,p.candidates.size());','''                if(MemoryExperiment::root&&lp.phase==RmpPhase::Cost&&workReason==RootPricingWork::Initial)
                    MemoryExperiment::Shift19::seen(p.candidates.size());
                if(early19)MemoryExperiment::Shift19::observe(log,p.candidates.size());
                if(post19){
                    MemoryExperiment::Shift19::noteLater(log,p.candidates.size(),rounds19==0);
                    ++rounds19;
                    if(p.candidates.size()>=250)rounds19=3;
                }''')
    sub(r,'                    if(early19)resetLevel();','                    if(early19||post19)resetLevel();')
    # DP19C nominee: represent each projected sequence once. Learn before expanding.
    k='routes18.inc'
    sub(k,'thread_local bool detailed,repair,releaseAfterRootLP,deferred;', 
          'thread_local bool detailed,repair,releaseAfterRootLP,deferred,ancestor;')
    sub(k,'    repair=option("HP_REPAIR18")=="1";','''    repair=option("HP_REPAIR18")=="1";
    ancestor=option("HP_ANCESTOR19")=="1";
    ensure(!ancestor||draw==1,"19 one representative per sequence");
    ensure(!ancestor||mode=="export"||repair,"19 requires expansion");''')
    sub(k,'        for(int pos=-1;pos<=len;++pos){','''        for(int pos=-1;pos<=len;++pos){
            if(ancestor&&pos>=0)break;''')
    sub(k,'                mem.choices.push_back(std::move(act));','''                if(ancestor){
                    // Only a proximity estimate, no route variant constructed.
                    double near=1.e100,far=0.,overlap=0.;
                    for(int u:base){
                        near=std::min(near,dx[u][fresh]);
                        far=std::max(far,dx[u][fresh]);
                        overlap+=std::max(0.,std::min(due[u],due[fresh])-std::max({open[u],open[fresh],s.currentTime}));
                    }
                    x[11]=float(near);x[12]=float(far);x[13]=float(overlap/(len*horizon));
                }
                mem.choices.push_back(std::move(act));''')
    sub(k,'    while(!heap.empty()&&int(send.size())<budget){','''    const int seeds=ancestor?std::min(budget,2*d.n()):budget;
    while(!heap.empty()&&int(send.size())<seeds){''')
    sub(p,'    bool later();','    bool later();\n    bool mayRetry();')
    sub(r,'const bool early19=MemoryExperiment::root','const bool ready19=MemoryExperiment::root')
    sub(r,'''lp.duals->capacityDuals.empty() && lp.duals->cutDuals.empty() &&
                    MemoryExperiment::Shift19::decide(*result.data,lp);''','''lp.duals->capacityDuals.empty() && lp.duals->cutDuals.empty();
                bool early19=ready19&&MemoryExperiment::Shift19::decide(*result.data,lp);''')
    point='                if(!early19 && !post19 && lp.phase==RmpPhase::Cost && o.softBox'
    sub(r,point,'''                if(!early19 && !post19 && ready19 && MemoryExperiment::Shift19::mayRetry()
                   && MemoryExperiment::Shift19::decide(*result.data,lp)){
                    early19=true;level=PricingLevel::Exact;
                }
'''+point)
    files['shift19.inc']=(here/'shift19.inc').read_bytes()
    return files
def install(dst):
    if dst.parent!=root/'build' or dst.name!='hp19' or dst.resolve()!=dst:raise ValueError(dst)
    marker=dst/'base19.sha'
    if dst.exists() and (not marker.is_file() or marker.read_text()!=b.ZIP_SHA):raise ValueError('unowned directory')
    files=patches(source(root))
    b.put(marker,b.ZIP_SHA.encode())
    for f,data in files.items():
        if dst not in (dst/f).resolve().parents:raise ValueError(f)
        b.put(dst/f,data,True)
    return files
if __name__=='__main__':
    arg=argparse.ArgumentParser()
    arg.add_argument('--jobs',type=int,default=3)
    arg.add_argument('--prepare',action='store_true')
    a=arg.parse_args()
    dst=root/'build/hp19'
    files=install(dst)
    if not a.prepare:
        b.build(dst,os.environ.get('CPLEX_ROOT','D:/Applications/Development Tools/CPLEX_Studio221/cplex'),a.jobs)
        (dst/'digests.json').write_text(json.dumps({f:b.sha(c) for f,c in files.items()},indent=2))
