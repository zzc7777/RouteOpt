"""Shared paths and preflight for the isolated direct-edit experiments."""
import os
import sys
from pathlib import Path

sys.dont_write_bytecode=True
for name in ('MKL_NUM_THREADS','OMP_NUM_THREADS','OPENBLAS_NUM_THREADS'):
    os.environ[name]='1'
os.environ.setdefault('CUBLAS_WORKSPACE_CONFIG',':4096:8')
HERE=Path(__file__).resolve().parent
V9=HERE.parent/'dvrp-history-v9'
V8=HERE.parent/'dvrp-history-v8'
sys.path[:0]=[str(V8),str(V9)]
import build25
from build25 import f,pr
from exchange26 import INNER,REPEAT
req=pr.req
OUT=pr.ROOT/'build/hp27'
BASE=pr.ROOT/'build/hp27-core'
EXE=BASE/'x/b/Release/dvrp_solve.exe'
F,H,D=36,16,8
HEADER=f'REWRITE27 {F} {H} {D}'


def setup():
    req(OUT.resolve()==OUT and BASE.resolve()==BASE and EXE.resolve()==EXE,'redirected build')
    OUT.mkdir(parents=True,exist_ok=True)
    pr.WORK=OUT
    pr.EXE=EXE
    if os.name=='nt':pr.psutil.Process().nice(pr.psutil.BELOW_NORMAL_PRIORITY_CLASS)
    req(f.digest((pr.V1/'parents.csv').read_bytes().replace(b'\r\n',b'\n'))==
        f.read(pr.V1/'protocol.json')['sha256_lf']['parents.csv'],'changed split')


def storage(sub,name):
    p=OUT/sub/pr.checked(name)
    req(p.resolve()==p,'redirected experiment')
    return p


def hashes(files):
    return {str(name):f.sha(HERE/name) for name in files}
