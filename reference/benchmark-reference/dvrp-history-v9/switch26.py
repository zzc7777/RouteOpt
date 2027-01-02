"""Retrospective switch opportunity. The per-event minimum is not a solver."""
from exchange26 import req, np, f, pr, prior, INNER
import build25
from collections import defaultdict

ARMS=('A','R0b4p4P','R0b4p4T','N0b4p4T_miss1')


def records():
    p=build25.OUT/'training_pairs'/'extend2'
    req(f.sha(p/'plan.json')=='939618fd647e2b1a3ec3d9869ddcc670b6fc233dd58d3d9213d818322bd13235'
        and f.sha(p/'trials.csv')=='7f704afee9c976babee066ad14099acbbb081188dd3148229a22f33825154959',
        'experiment changed')
    s=f.read(p/'plan.json')['states']
    table=defaultdict(dict)
    for r in f.rows(p/'trials.csv'):
        k=r['block']
        req(pr.SPLIT[r['parent']]=='train' and r['input_sha']==s[k]['sha']
            and r['split']==('inner' if r['parent'] in INNER else 'fit') and
            r['arm'] not in table[k], 'unpaired block')
        table[k][r['arm']]=r
    req(len(table)==505 and table.keys()==s.keys(),'missing states')
    for k,v in table.items():
        path=prior.LAB/'inputs'/(pr.checked(k)+'.dat')
        req(f.sha(path)==s[k]['sha'],'input mismatch')
        lines=path.read_text('ascii').splitlines()
        n,e,l=map(int,lines[0].split()[6:9])
        old=lines[2+n+e:2+n+e+l]
        req(len(old)==l and all(len(t.split())==2+int(t.split()[1]) for t in old),'plan length')
        length=max((int(t.split()[1])for t in old),default=0)
        yield v['A']['split'],length,[float(v[j]['score']) for j in ARMS]


def check():
    rows=list(records())
    for group in ('fit','inner'):
        length=np.array([l for g,l,v in rows if g==group])
        x=np.array([v for g,l,v in rows if g==group])
        req(len(x)==(321 if group=='fit' else 184),'unmatched')
        a=x[:,0]
        def cost(t):
            return float(np.where(length>=t,a,x[:,2]).sum())
        if group=='fit':
            _,threshold=min((cost(t),t) for t in range(1,42))
        rule=cost(threshold)
        oracle=x.min(axis=1).sum()
        prior_oracle=x[:,:3].min(axis=1).sum()
        req(oracle<=prior_oracle<=rule+1.e-6,'invalid envelope')
        print(group,len(x),'sums',np.round(x.sum(0),4),'threshold',threshold,'n gated',int((length>=threshold).sum()))
        for name,secs in [('threshold',rule),('nonAI retrospect',prior_oracle),('all retrospect',oracle)]:
            print(name,round(secs,4),round((1-secs/a.sum())*100,2))
        if a.sum()>oracle:print('above threshold, fraction of best saving',
            round((min(*x[:,:3].sum(0),rule)-oracle)/(a.sum()-oracle),4))


if __name__=='__main__':
    check()
