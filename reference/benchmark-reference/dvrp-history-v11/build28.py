"""Frozen CPLEX/MSVC kernel plus one structured old-order repair policy."""
from common28 import *
import cross_build27
import argparse


def render():
    parts = cross_build27.render()
    def apply(file,s,t):
        a = parts[file].decode('utf8')
        req(a.count(s)==1,'unexpected frozen source: '+s)
        parts[file] = a.replace(s,t).encode('utf8')
    parts['interval28.inc'] = (HERE/'interval28.inc').read_bytes()
    apply('edit25.inc','#include "requests27.inc"',
          '#include "interval28.inc"\n#include "requests27.inc"')
    apply('requests27.inc','        std::vector<Request> requests;', '''        const auto editor=option("HP_INTERVAL28");
        double scale=0.;
        if(!editor.empty()){
            ensure(!pointers&&mode=="net"&&policy=="direct"&&
                   (editor=="edit"||editor=="zero"),"invalid structured edit mode");
            double radius=1.;
            for(int j=1;j<=n;++j)radius=std::max(radius,double(d.distances[j][n+1]));
            if(editor!="zero")scale=.1*radius;
        }
        std::vector<Request> requests;''')
    apply('requests27.inc','            if(mode=="rule")score=direct27(a,cuts);',
            '''            if(!editor.empty())score=modify28(a,cuts,response.data()+g.offset[p],scale);
            else if(mode=="rule")score=direct27(a,cuts);''')
    return parts


def guard(verify=True):
    setup()
    if verify:
        req(f.read(DIR/'digests.json')==dict(binary=f.sha(BINARY),
            **{k:f.digest(v)for k,v in render().items()}),'changed sources or binary')


if __name__=='__main__':
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--verify',action='store_true')
    args = ap.parse_args()
    guard(args.verify)
    if not args.verify:
        with f.exclusive(OUT):
            pr.available()
            build25.builder.BASE = DIR
            build25.builder.build(render(),2)
            guard()
    print('Verified',f.sha(BINARY))
