"""Small, paired development panels for the blocked-insertion editor."""
from common28 import *
from types import FunctionType
import argparse
import blocked_build28 as build
import event_run28 as base
import timed_run28


def configure(a):
    # Same source, held-out controls and unaltered timing code as event_run.
    parent=FunctionType(base.configure.__code__,dict(vars(base),build=build))
    driver,lib,dependencies=parent(a)
    def inputs():
        h=dependencies()
        paths=['blocked_build28.py','blocked_data28.py','blocked_run28.py','blocked_witness28.py']
        h.update({str(HERE/p):f.sha(HERE/p)for p in paths})
        return h
    return driver,lib,inputs


def run(a):
    req(a.kernel=='blocked' and 'edit'in a.methods and 'insert'in a.methods,'conditional controls')
    if a.kind=='trace':
        req(set(a.methods)=={'A','insert','edit','history'},'need the original history method on traces')
    fn=timed_run28.run
    FunctionType(fn.__code__,dict(vars(timed_run28),configure=configure,identity=base.identity))(a)


if __name__=='__main__':
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument('name')
    cli.add_argument('--model',default='blocked1')
    cli.add_argument('--methods',nargs='+')
    cli.add_argument('--rep',type=int,choices=range(12,17),default=16)
    cli.add_argument('--kind',choices=['trace','fixed'],default='fixed')
    cli.add_argument('--count',type=int,default=2)
    cli.add_argument('--pack',type=int,default=6)
    cli.add_argument('--verify',action='store_true')
    a=cli.parse_args()
    a.kernel='blocked'
    if not a.methods:a.methods=['A','history','insert','edit'] if a.kind=='trace' else ['A','insert','edit']
    a.passes=1 if a.kind=='trace'else 2
    run(a)
