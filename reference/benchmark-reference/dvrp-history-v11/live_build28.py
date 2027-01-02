"""Experimental kernel for in-pricing repair of historical sequences."""
from common28 import *
import cross_build27
import argparse
LIVE = pr.ROOT/'build/hp28-live-core'
PROGRAM = LIVE/'x/b/Release/dvrp_solve.exe'


def render():
    parts = cross_build27.render()
    def apply(file,src,dst):
        a = parts[file].decode('utf8')
        req(a.count(src)==1,'check root pricing interface '+src)
        parts[file] = a.replace(src,dst).encode('utf8')
    def edit(src,dst):apply('edit25.inc',src,dst)
    parts['live28.inc'] = (HERE/'live28.inc').read_bytes()
    edit('struct State {','''thread_local std::string liveMode28;
thread_local Rewrite27::Model liveNet28;
struct State {
    std::set<Key> known28;''')
    edit('    detail=option("HP_TRACE25")=="1";','''    liveMode28=option("HP_LIVE28");
    if(!liveMode28.empty()){
        ensure((liveMode28=="mask"||liveMode28=="undo"||liveMode28=="dp")&&
               shortlist27&&Rewrite27::policy=="rule"&&mode=="rule"&&!exhausted&&
               (liveMode28=="mask")!=option("HP_LMODEL28").empty(),"bad mask config");
        if(liveMode28=="mask")liveNet28.load(option("HP_LMODEL28"));
    }
    detail=option("HP_TRACE25")=="1";''')
    edit('if(join=="X")file(skipLog','if(join=="X"||!liveMode28.empty())file(skipLog')
    edit('#include "inloop25.inc"','#include "live28.inc"\n#include "inloop25.inc"')
    # Preserve all existing checks at the entrance of inHeuristic. No new
    # pricing calls. The native master checks every admitted column again.
    anchor = '    // Keep ranking from changing LP order within the accepted block.'
    apply('inloop25.inc',anchor,'''    if(!liveMode28.empty())
        Live28::supplement(d,y,cap,have,offered,p);
'''+anchor)
    edit('    const bool rewrite=option("HP_DUMP27")=="1";','''    const bool rewrite=option("HP_DUMP27")=="1";
    const bool replayBank=option("HP_DUMP28")=="1";
    if(replayBank){
        ensure(!rewrite&&mode=="export","training-only bank");
        mode="rule";batch=2;passes=4;shortlist27=true;Rewrite27::policy="rule";
    }''')
    edit('            if(rewrite){','''            if(replayBank){
                e.request27();e.activate();
                const int limit=std::min({int(st.candidates.size()),160,2*d.n()+4});
                for(int i=0;i<limit;++i){
                    const auto& a=st.candidates[i];
                    meta<<cnt<<' '<<a.parent<<' '<<a.r.startKey<<' '
                        <<routeKey(a.r.customerSequence)<<'\\n';
                }
                ++cnt;
                continue;
            }
            if(rewrite){''')
    return parts


def guard(verify=True):
    setup()
    pr.EXE = PROGRAM
    req(LIVE.resolve()==LIVE and PROGRAM.resolve()==PROGRAM,'redirected binary')
    if verify:
        req(f.read(LIVE/'digests.json')==dict(binary=f.sha(PROGRAM),
            **{k:f.digest(v)for k,v in render().items()}),'changed kernel or renderer')


if __name__=='__main__':
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--verify',action='store_true')
    args = ap.parse_args()
    guard(args.verify)
    if not args.verify:
        with f.exclusive(OUT):
            pr.available()
            build25.builder.BASE = LIVE
            build25.builder.build(render(),2)
            guard()
    print('Verified',f.sha(PROGRAM))
