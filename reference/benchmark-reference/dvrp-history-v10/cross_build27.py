"""Isolate one complete-pricing handoff and cross the two decision heads.

Both handoff settings eventually run the original complete pricer. The
explicit historical shortcut is disabled in all new heuristic-only arms.
"""
from common27 import *
import queue_build27 as base
import argparse
DIR=pr.ROOT/'build/hp27-cross-core'
BINARY=DIR/'x/b/Release/dvrp_solve.exe'


def render():
    parts=base.render()
    def apply(k,a,b):
        s=parts[k].decode('utf8')
        req(s.count(a)==1,'crossed decoder anchor '+a)
        parts[k]=s.replace(a,b).encode('utf8')
    apply('edit25.inc','exhausted&&option("HP_HANDOFF25")=="O"&&',
          '(option("HP_HANDOFF25").empty()||(exhausted&&option("HP_HANDOFF25")=="O"))&&')
    apply('requests27.inc','        std::vector<Request> requests;', '''        const bool pointers=option("HP_ENDPOINT27")=="1";
        ensure(!pointers||(mode=="net"&&policy=="direct"),"crossed neural endpoints");
        std::vector<Request> requests;''')
    apply('requests27.inc','                if(policy=="fixed")direct27(a,cuts);',
          '''                if(policy=="fixed")direct27(a,cuts);
                // Same per-instruction priorities as the hand policy.
                // The network alone chooses the removed customers.
                if(pointers){
                    Span scratch[2];
                    score=direct27(a,scratch);
                }''')
    return parts


def guard(check=True):
    setup()
    req(DIR.resolve()==DIR and BINARY.resolve()==BINARY,'redirected cross build')
    pr.EXE=BINARY
    if check:req(f.read(DIR/'digests.json')==dict(binary=f.sha(BINARY),
        **{k:f.digest(v)for k,v in render().items()}),'changed cross build')


if __name__=='__main__':
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument('--verify',action='store_true')
    a=cli.parse_args()
    guard(a.verify)
    if not a.verify:
        with f.exclusive(OUT):
            pr.available()
            build25.builder.BASE=DIR
            build25.builder.build(render(),2)
            guard()
    print('Verified',f.sha(BINARY))
