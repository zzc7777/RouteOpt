"""Freeze the admission experiment. The old pool contains no new visit."""
from common28 import *
import direct_build28
import argparse
DIRECT = pr.ROOT/'build/hp28-arrival-core'
PROGRAM = DIRECT/'x/b/Release/dvrp_solve.exe'


def render():
    parts=direct_build28.render()
    parts['live28.inc']=(HERE/'arrival28.inc').read_bytes()
    def edit(a,b):
        s=parts['edit25.inc'].decode('utf8')
        req(s.count(a)==1,'anchor '+a)
        parts['edit25.inc']=s.replace(a,b).encode('utf8')
    edit('liveMode28=="mask"||liveMode28=="undo"||liveMode28=="dp"',
         'liveMode28=="mask"||liveMode28=="insert"')
    # End the common repair before the insertion loop. Both available
    # vehicles remain eligible. The new visit is owned by the editor.
    edit('            Option ins;\n            for(int i=0;i<=int(q.size());++i){',
         '''            if(!liveMode28.empty())continue;
            Option ins;
            for(int i=0;i<=int(q.size());++i){''')
    edit('''        int derived=0;
        Live28::supplement(d,y,cap,have,derived,send);
        for(const auto& a:st.candidates){
            if(int(send.size())>=cap)break;
            const auto& r=a.r;
            const double rc=price(d,r,y);
            if(rc<-tol&&!have.contains({r.startKey,r.customerSequence}))submit(r,rc);
        }''','''        Live28::offer(d,y,cap,have,send,submit);''')
    edit('mode="rule";batch=4;passes=4;twin=true;shortlist27=false;',
         'mode="rule";batch=4;passes=4;twin=true;liveMode28="insert";shortlist27=false;')
    return parts


def guard(verify=True):
    setup()
    pr.EXE = PROGRAM
    req(DIRECT.resolve()==DIRECT and PROGRAM.resolve()==PROGRAM,'redirected program')
    if verify:
        req(f.read(DIRECT/'digests.json')==dict(binary=f.sha(PROGRAM),
            **{k:f.digest(v)for k,v in render().items()}),'changed rendering or program')


if __name__=='__main__':
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--verify',action='store_true')
    args=ap.parse_args()
    guard(args.verify)
    if not args.verify:
        with f.exclusive(OUT):
            pr.available()
            build25.builder.BASE=DIRECT
            build25.builder.build(render(),2)
            guard()
    print('Verified',f.sha(PROGRAM))
