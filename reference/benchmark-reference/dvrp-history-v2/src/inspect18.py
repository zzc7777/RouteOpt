"""Real C++/torch parity and on-demand expansion. Training inputs only for parity."""
from pilot18 import *
import pilot18
from panels18 import fixed
def fast():
    pilot18.exe=repo/'build/hp18r/x/b/Release/dvrp_solve.exe'
def runcheck(label):
    fast()
    seeds=read(home/'probe18.json')
    assert all(states()[s]['group']=='train' for s in seeds)
    keys=[seeds[j] for j in [0,3,8,10,12]]
    arms=fixed()
    eager=dict(arms['M'],HP_TRACE='trace.csv',HP_DETAIL18='1',HP_LAZY18='0',HP_RELEASE18='0')
    lazy=dict(eager,HP_LAZY18='1')
    pilot18.launch(label,keys,{'eager':eager,'defer':lazy})
def check(label):
    import numpy as np
    import torch
    from fit18 import RouteAttention,Group,pack,read_routes
    root=lab/'runs'/label
    model=RouteAttention.decode((home/'path18.txt').read_bytes())
    verified=[]
    for key in read(root/'plan.json')['sources']:
        a,b=(root/key/name for name in ('eager','defer'))
        for f in ['features.txt','logits.txt','trace.csv']:
            assert digest(a/f)==digest(b/f),(key,f)
        r,x=read_routes((a/'features.txt').read_bytes())
        g=Group.make('predict','',x,np.zeros(len(x)),np.zeros(len(x)),1.,r)
        with torch.no_grad():out=model(pack([g],'cpu')).numpy()
        peak=float(np.max(np.abs(out-np.loadtxt(a/'logits.txt'))))
        assert peak<1.e-4,(key,peak)
        paths=[i for i in rows(a/'trace.csv') if int(i['pass'])>0]
        assert paths and all(float(i['rc'])<0. for i in paths)
        s,t=rows(a/'stages.csv')[0],rows(b/'stages.csv')[0]
        assert all(s[k]==t[k] for k in ['addH','addD','status','ub'])
        verified.append(dict(block=key,actions=len(x),proposals=len(paths),score_max_error=peak,columns_sha=digest(a/'trace.csv'),eager_s=float(s['offer']),deferred_s=float(t['offer'])))
    dump(root/'verified.json',verified);print(len(verified),sum(v['actions']for v in verified),sum(v['proposals']for v in verified),max(v['score_max_error']for v in verified),sum(v['eager_s'] for v in verified),sum(v['deferred_s'] for v in verified))
def impact(label):
    fast();arms=fixed()
    pick=read(home/'stress18.json')
    pilot18.launch(label,pick,{'A':arms['A'],'M':dict(arms['M'],HP_LAZY18='1',HP_RELEASE18='1'),'J':dict(arms['M'],HP_LAZY18='1',HP_RELEASE18='0')},seed=181522)
if __name__=='__main__':{'audit':runcheck,'check':check,'impact':impact}[sys.argv[1]](sys.argv[2])

