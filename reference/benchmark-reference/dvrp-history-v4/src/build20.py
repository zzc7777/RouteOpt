"""Autonomous, opt-in execution of immutable round-19 arms. Only writes build/hp20."""
import os,sys,json,argparse
from pathlib import Path
root=Path(os.environ.get('R18_PROJECT',Path(__file__).resolve().parents[4])).resolve()
v3=root/'reference/benchmark-reference/dvrp-history-v3/src'
sys.path.insert(0,str(v3))
import build19 as b
dst=root/'build/hp20'
def render():
    files=b.patches(b.source(root))
    manifest={f:b.b.sha(data) for f,data in files.items()}
    old=root/'build/hp19/digests.json'
    if old.exists() and json.loads(old.read_bytes())!=manifest:
        raise ValueError('not the archived 19 kernel')
    def replace(key,a,z,n=1):
        s=files[key].decode().replace('\r\n','\n')
        if s.count(a)!=n:raise ValueError((key,a,s.count(a)))
        files[key]=s.replace(a,z).encode()
    s='shift19.inc'
    replace(s,'w.replay&&option("HP_TEACH").empty()','(w.replay||option("HP_DAY20")=="1")&&option("HP_TEACH").empty()',2)
    # No post-cut reordering in the first solve. A positive event has >=1 fresh customer.
    replace(s,'return after&&post.proved','return after&&!w.fresh.empty()&&post.proved')
    k='x/logic.hpp'
    replace(k,'    D6::init();Early9::init();','''    ensure(option("HP_DAY20").empty() ||
        (option("HP_DAY20")=="1" && option("HP_REPLAY").empty() &&
         option("HP_TEACH").empty() && option("HP_CAPTURE").empty() &&
         option("HP_DETAIL18").empty()),"20 autonomous day only");
    D6::init();Early9::init();''')
    replace(k,'d6_edgecode\\n','d6_edgecode,prior_t20,prior_n20,prior_routes20,actions20,rounds20,network20,early20,later20\\n')
    replace(k,'    auto& z=w.z;auto st=Tick::now();','''    const auto priorTime20=w.past.time;
    const auto priorCount20=w.past.seen.size(), priorRoutes20=w.past.plan.size();
    auto& z=w.z;auto st=Tick::now();''')
    replace(k,'<<D6::info()',"""<<D6::info()
     <<','<<priorTime20<<','<<priorCount20<<','<<priorRoutes20
     <<','<<Rebuild18::mem.candidates<<','<<Rebuild18::mem.rounds<<','<<Rebuild18::mem.neural
     <<','<<Shift19::t.tries<<','<<Shift19::post.calls""")
    if {key for key in files if manifest[key]!=b.b.sha(files[key])}!={s,k}:raise ValueError('unexpected change')
    return files
def install(files):
    marker=dst/'base20.sha'
    if dst.parent!=root/'build' or dst.resolve()!=dst or (dst.exists() and
        (not marker.is_file() or marker.read_text()!=b.b.ZIP_SHA)):raise ValueError('foreign directory')
    b.b.put(marker,b.b.ZIP_SHA.encode())
    for f,data in files.items():
        if dst not in (dst/f).resolve().parents:raise ValueError(f)
        b.b.put(dst/f,data)
if __name__=='__main__':
    ap=argparse.ArgumentParser()
    ap.add_argument('--jobs',type=int,choices=(1,2,3,4),default=2)
    ap.add_argument('--check-source',action='store_true')
    args=ap.parse_args()
    files=render()
    print('Source checks passed',len(files),flush=True)
    if not args.check_source:
        install(files)
        b.b.build(dst,os.environ.get('CPLEX_ROOT','D:/Applications/Development Tools/CPLEX_Studio221/cplex'),args.jobs)
        b.b.put(dst/'digests.json',json.dumps({f:b.b.sha(data) for f,data in files.items()},indent=2).encode())