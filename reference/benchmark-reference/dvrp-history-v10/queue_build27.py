"""Materialize only the ordered script requests, without changing prior builds."""
from common27 import *
import build27
import argparse

LIST=pr.ROOT/'build/hp27-list-core'
BINARY=LIST/'x/b/Release/dvrp_solve.exe'


def render():
    parts=build27.render()
    parts['requests27.inc']=(HERE/'requests27.inc').read_bytes()
    body=parts['edit25.inc'].decode('utf8')
    def put(a,b):
        nonlocal body
        req(body.count(a)==1,'queue anchor '+a)
        body=body.replace(a,b)
    put('#include "actions27.inc"','#include "actions27.inc"\n#include "requests27.inc"')
    put('thread_local std::string mode;','thread_local std::string mode;\nthread_local bool shortlist27;')
    put('    detail=option("HP_TRACE25")=="1";','''    shortlist27=option("HP_QUEUE27")=="1";
    ensure(!shortlist27||!Rewrite27::policy.empty(),"no edit policy");
    detail=option("HP_TRACE25")=="1";''')
    put('        if(!Rewrite27::policy.empty()){directRewrite27();return;}',
        '''        if(shortlist27){request27();return;}
        if(!Rewrite27::policy.empty()){directRewrite27();return;}''')
    parts['edit25.inc']=body.encode('utf8')
    return parts


def guard(check=True):
    setup()
    req(LIST.resolve()==LIST and BINARY.resolve()==BINARY,'redirected menu build')
    pr.EXE=BINARY
    if check:req(f.read(LIST/'digests.json')==dict(binary=f.sha(BINARY),
        **{k:f.digest(v)for k,v in render().items()}),'changed menu binary or inputs')


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--verify',action='store_true')
    p.add_argument('--check',action='store_true')
    a=p.parse_args()
    guard(a.verify)
    if not a.verify:
        parts=render()
        print('Command queue renderer',len(parts),'files',flush=True)
        if not a.check:
            with f.exclusive(OUT):
                pr.available()
                build25.builder.BASE=LIST
                build25.builder.build(parts,2)
                guard()
    if not a.check:print('Verified binary',f.sha(BINARY))
