"""Reusable positive-stage and first-stage timings for accepted receipts only."""
from pathlib import Path
import csv,io,json,statistics,math
from summarize20 import rows,check,save
def extract(raw,days):
    out=io.StringIO(newline='')
    writer=csv.writer(out,lineterminator='\n')
    writer.writerow(['parent','repeat','arm','stage','status','known_to_route','outside_starts','seconds','nodes','columns'])
    for d in days:
        k,m,p=d['parent'],d['arm'],int(d['repeat'])
        target=raw/f'p{p}'/k/m
        receipt=json.loads((target/'receipt.json').read_bytes())
        zz=rows(target/receipt['dir']/'stages.csv')
        for z in zz:
            writer.writerow([k,p,m,z['stage'],z['status'],z['n'],z['ext'],round(float(z['seconds']),7),z['nodes'],z['cols']])
    return out.getvalue().encode()
def validate(folder):
    recorded=rows(folder/'events.csv')
    days=rows(folder/'days.csv')
    groups={}
    for z in recorded:
        groups.setdefault((z['parent'],z['arm'],z['repeat']),[]).append(z)
    check(len(groups)==len(days),'events per method')
    for d in days:
        key=d['parent'],d['arm'],d['repeat']
        g=groups[key]
        check([int(z['stage']) for z in g]==list(range(1+int(d['reached']))) and
              all(z['status']=='Optimal' for z in g[:-1]) and g[-1]['status']==d['status'],str(key))
        check(abs(float(g[0]['seconds'])-float(d['t0_s']))<1.e-6 and
              abs(sum(float(z['seconds']) for z in g[1:])-float(d['dyn_s']))<.00001,'event total')
    return groups
def distribution(folder,parents,arm):
    data=validate(folder)
    t=sorted(float(z['seconds']) for (par,m,r),g in data.items() if m==arm and par in parents for z in g[1:])
    if not t:return {}
    n=len(t)
    return dict(count=n,median=statistics.median(t),p95=t[math.ceil(.95*n)-1],longest=t[-1],
                over_one_second=sum(z>1 for z in t),slowest5_pct_time=sum(t[-math.ceil(.05*n):])*100/sum(t))
if __name__=='__main__':
    import sys
    for path in sys.argv[1:]:
        folder=Path(path)
        report=json.loads((folder/'summary.json').read_bytes())
        for arm in report['groups']:
            print(folder.name,arm,distribution(folder,report['common'],arm))