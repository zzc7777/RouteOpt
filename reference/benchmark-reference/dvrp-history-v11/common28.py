"""Shared paths for the structured edit study. No production or old output writes."""
from pathlib import Path
import sys
import os

sys.dont_write_bytecode = True
HERE = Path(__file__).resolve().parent
V10 = HERE.parent/'dvrp-history-v10'
sys.path.insert(0, str(V10))
import common27 as legacy
from common27 import build25, pr, f, req, INNER, F, H, D

OUT = pr.ROOT/'build/hp28'
DIR = pr.ROOT/'build/hp28-core'
BINARY = DIR/'x/b/Release/dvrp_solve.exe'


def setup():
    req(all(t.resolve() == t for t in (OUT,DIR,BINARY)), 'redirected output')
    OUT.mkdir(parents=True,exist_ok=True)
    pr.WORK = OUT
    pr.EXE = BINARY
    if os.name == 'nt':
        pr.psutil.Process().nice(pr.psutil.BELOW_NORMAL_PRIORITY_CLASS)
    req(f.digest((pr.V1/'parents.csv').read_bytes().replace(b'\r\n',b'\n')) ==
        f.read(pr.V1/'protocol.json')['sha256_lf']['parents.csv'], 'changed split')


def storage(sub, name):
    p = OUT/sub/pr.checked(name)
    req(p.resolve() == p, 'redirected archive')
    return p


def source(files):
    return {name:f.sha(HERE/name) for name in files}


def check_model(name):
    p = storage('models', name)
    t = f.read(p/'fit.json')
    req(t['name'] == name and t['file'] == f.sha(p/'policy.txt') and
        t['source'] == source(t['source']) and
        t['targets'] == f.sha(storage('targets',t['data'])/'done.json') and
        set(t['inner']) == INNER and not set(t['fit']) & INNER and
        all(pr.SPLIT[a] == 'train' for a in t['fit'] + t['inner']) and len(t['fit']) == 17,
        'model provenance')
    return p/'policy.txt'
