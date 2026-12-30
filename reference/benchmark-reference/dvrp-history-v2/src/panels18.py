"""Lock a DP18 pilot. Older named arms are intentionally local to the saved plans."""
from pilot18 import *
def settings():
    return dict(HP_K18='160',HP_GRAPH18='3',HP_ANCHOR18='2',HP_NOVEL18='1',HP_PASSES18='3',HP_REPAIR18='1',HP_LAZY18='1',HP_RELEASE18='1')
def fixed(full=False):
    def entry(name):
        if name in ('M','V','R'):
            f='neutral18.txt' if name=='V' else 'path18.txt'
            p=flags('R' if name=='R' else 'M',home/f)
            p.update(settings())
            if full and 'HP_MODEL18' in p:p['HP_MODEL18']=f
            return p
        if full and name=='A':return {}
        return flags(name)
    return {n:entry(n) for n in ('A','G','R','M','V')}
def once(path,data):
    if path.exists():assert read(path)==data,path
    else:dump(path,data)
def plan():
    reserve={a:read(home/(a+'18.json')) for a in ('more','hard','anchors')}
    states=[q for g in reserve.values() for q in g]
    assert len(states)==len(set(states))==27 and not set(states).intersection(read(home/'mini18.json'))
    once(home/'check18.json',states)
    lab.mkdir(parents=True,exist_ok=True)
    arms=fixed();arms['J']=dict(arms['M'],HP_RELEASE18='0')
    once(lab/'checkarms.json',arms)
    once(lab/'pre18.json',dict(groups=reserve,weights={f:digest(home/f) for f in ['path18.txt','neutral18.txt']},exe=digest(exe),arms=read(lab/'checkarms.json'),reps=2,seed=181229,metric='all positive-time paired fixed states, mean of two capped 45s, sum across states, fraction vs R when A>M, G separate'))
def configuration():
    once(home/'arms18.json',dict(exe='../../../../build/hp18r/x/b/Release/dvrp_solve.exe',
                artifacts=['build18.py','restore18.py','routes18.inc','net18.inc','fit18.py','label18.py','trace18.py','path18.txt.json','neutral18.txt.json','panels18.py','scope18.md','reserve18.py','reserve18.json','prepare18.py','xtw18.json','../run_full.ps1'],
                candidate='V',rule='R',arms=fixed(True)))
if __name__=='__main__':
    if sys.argv[1:] == ['pilot']:plan()
    elif sys.argv[1:] == ['config']:configuration()
    else:raise SystemExit('use pilot or config')

