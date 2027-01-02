"""Round 24. Build only the frozen solver, with one guarded root pricing hook."""
from pathlib import Path
import sys, os, argparse, hashlib, json
HERE=Path(__file__).resolve().parent
CORE=HERE.parent/'dvrp-history-v6/core'
sys.path.insert(0,str(CORE))
import builder
import protocol as pr
f=pr.f
BASE=pr.ROOT/'build/hp24-core'
OUT=pr.ROOT/'build/hp24'
EXE=BASE/'x/b/Release/dvrp_solve.exe'
def render():
    files=builder.build20.render()
    sha={k:pr.up.sha(v) for k,v in files.items()}
    pr.req(hashlib.sha256(json.dumps(sha,sort_keys=True).encode()).hexdigest()==
           'e39f672756bdc49c1416df3504e482694a4501afec884140b2cfc85cb9565e9b','pinned stage sources')
    def edit(path,old,new):
        text=files[path].decode().replace('\r\n','\n')
        pr.req(text.count(old)==1,'anchor '+path+' '+old)
        files[path]=text.replace(old,new).encode()
    files['repair.inc']=(HERE/'repair.inc').read_bytes()
    edit('x/ports.hpp','extern thread_local bool root;',
         '''extern thread_local bool root;
namespace Repair24 {
bool initialize(const StageData&,DVRP_RmpController&);
bool offer(const StageData&,DVRP_RmpController&,const RmpLpResult&);
}''')
    k='x/logic.hpp'
    edit(k,'void init(){\n    ensure(option("HP_DAY20")', '''#include "../repair.inc"
void init(){
    ensure(option("HP_DAY20")''')
    edit(k,'    Shift19::init();','    Shift19::init();\n    Repair24::init();')
    edit(k,'void begin(const StageProblem& s){','void begin(const StageProblem& s){\n    Repair24::reset();')
    edit(k,'    Rebuild18::report(s);','    Repair24::report(s);\n    Rebuild18::report(s);')
    edit(k,'int replay(const BpOptions& opt){','''int replay(const BpOptions& opt){
    if(Repair24::mode=="dump")return Repair24::dump();''')
    k='x/frozen/application/dvrp/src/column_generation/src/root_cg_controller.cpp'
    edit(k,'                if (o.addInitialRoutes) { model->addInitialRoutes(true); remaining(); }',
        '''                if(o.addInitialRoutes){
                    bool seeded=false;
                    if(MemoryExperiment::root&&result.rootNode&&mode==DVRP_NodeSolver::Mode::Full&&
                       !cloned&&model->columns().empty()&&(!result.cuts||result.cuts->definitions.empty()))
                        seeded=MemoryExperiment::Repair24::initialize(*result.data,*model);
                    if(!seeded)model->addInitialRoutes(true);
                    remaining();
                }''')
    a='                bool early19=ready19&&MemoryExperiment::Shift19::decide(*result.data,lp);'
    edit(k,a,'''                if(ready19 && MemoryExperiment::Repair24::offer(*result.data,rmp,lp)){
                    log.columnsAfter=rmp.columns().size();log.addedColumns=log.columnsAfter-log.columnsBefore;
                    poolSchedule.newColumns+=log.addedColumns;
                    remember(log);log.action="validated repair, no closure";log.elapsedSeconds=elapsed();remaining();continue;
                }
'''+a)
    return files

def guard(check=True):
    pr.req(OUT.resolve()==OUT and BASE.resolve()==BASE,'unexpected redirected directory')
    OUT.mkdir(parents=True,exist_ok=True)
    pr.WORK=OUT
    pr.EXE=EXE
    if os.name=='nt':pr.psutil.Process().nice(pr.psutil.BELOW_NORMAL_PRIORITY_CLASS)
    pr.req(f.digest((pr.V1/'parents.csv').read_bytes().replace(b'\r\n',b'\n'))==
           f.read(pr.V1/'protocol.json')['sha256_lf']['parents.csv'],'parent file')
    if check:
        pr.req(f.read(BASE/'digests.json')==dict(binary=f.sha(EXE),**{k:f.digest(v) for k,v in render().items()}),
               'source changed, rebuild')
if __name__=='__main__':
    parser=argparse.ArgumentParser()
    parser.add_argument('--check',action='store_true')
    a=parser.parse_args()
    guard(False)
    files=render()
    print('Verified frozen stage kernel',flush=True)
    if not a.check:
        builder.BASE=BASE
        builder.build(files,2)
        guard()
