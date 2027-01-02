"""Freeze matched builds after including the duplicate set in the BP lifetime.

The earlier kernels retain their signatures for reproducing the diagnostics.
This wrapper does not change the selected routes or any pricing decision.
"""
from common28 import *
import argparse
import live_build28, direct_build28, arrival_build28

KERNELS = {'live':live_build28,'direct':direct_build28,'arrival':arrival_build28}


def paths(key):
    req(key in KERNELS,'unknown pricing experiment')
    directory = pr.ROOT/('build/hp28-clock-'+key)
    exe = directory/'x/b/Release/dvrp_solve.exe'
    req(directory.resolve()==directory and exe.resolve()==exe,'unexpected build path')
    return directory,exe


def render(key):
    parts=KERNELS[key].render()
    def edit(a,b):
        s=parts['edit25.inc'].decode('utf8')
        req(s.count(a)==1,'clock check '+a)
        parts['edit25.inc']=s.replace(a,b).encode('utf8')
    edit('    decltype(st.candidates){}.swap(st.candidates);',
         '''    decltype(st.known28){}.swap(st.known28);
    decltype(st.candidates){}.swap(st.candidates);''')
    edit('ensure(!st.candidates.capacity()','ensure(st.known28.empty()&&!st.candidates.capacity()')
    edit('    std::set<Key> known28;', '    ActionTag bank28{};\n    std::set<Key> known28;')
    edit('starter_tag,quote_tag"', 'starter_tag,quote_tag,bank28"')
    edit("<<a.starterTag<<','<<a.quoteTag","<<a.starterTag<<','<<a.quoteTag<<','<<a.bank28")
    edit('            st.kept=int(lib.size());',
         '''            st.kept=int(lib.size());
            for(const auto& b:lib)observeAction(st.bank28,b.parent,b.r);''')
    return parts


def guard(key,verify=True):
    setup()
    path,exe=paths(key)
    pr.EXE=exe
    if verify:
        req(f.read(path/'digests.json')==dict(binary=f.sha(exe),
            **{k:f.digest(v)for k,v in render(key).items()}),'unverified timed build')


if __name__=='__main__':
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument('key',choices=KERNELS)
    cli.add_argument('--verify',action='store_true')
    a=cli.parse_args()
    directory,exe=paths(a.key)
    guard(a.key,a.verify)
    if not a.verify:
        with f.exclusive(OUT):
            pr.available()
            build25.builder.BASE=directory
            build25.builder.build(render(a.key),2)
            guard(a.key)
    print('Verified',a.key,f.sha(exe))
