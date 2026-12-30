"""Separate run to verify that the replay solver and Torch receive the same route families."""
from build19 import root,v2,here
from pathlib import Path
import argparse,json
def create():
    from run19 import p,flags,psutil,panels
    psutil.Process().nice(psutil.BELOW_NORMAL_PRIORITY_CLASS)
    keys=['c201_r01_30','c201_r01_65','rc101_r01_40','rc101_r01_60','r205_r01_80']
    assert set(keys)<=set(panels()['train'])
    p.launch('scores19',keys,{'FU':dict(flags('FU'),HP_DETAIL18='1')},1,191229)
def check(src):
    import fit18 as t
    import numpy as np
    weights=(here/'ancestor19.txt').read_bytes()
    model=t.RouteAttention.decode(weights)
    out=[]
    for path in sorted((src/'runs/scores19').glob('*/FU/features.txt')):
        k=path.parent.parent.name
        assert path.read_bytes()==(src/'runs/ancestor'/k/'E/features.txt').read_bytes()
        q,x=t.read_routes(path.read_bytes())
        assert len(q)>0
        a=t.Group.make(k,'train',x,np.zeros(len(x)),np.zeros(len(x)),1.,q)
        with t.torch.no_grad(): pred=model(t.pack([a],'cpu')).numpy()
        got=np.loadtxt(path.with_name('logits.txt'),ndmin=1)
        e=float(np.max(np.abs(got-pred)))
        assert e<2e-5
        out.append(dict(block=k,rows=len(q),max_error=e))
    assert len(out)==5
    (src/'parity19.json').write_text(json.dumps(out,indent=1));print(out)
if __name__=='__main__':
    ap=argparse.ArgumentParser()
    ap.add_argument('--check',type=Path)
    args=ap.parse_args()
    if not args.check:create()
    else:check(args.check)
