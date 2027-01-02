"""Read the small timing record with Python alone; never launches a solver."""
from pathlib import Path
from hashlib import sha256
import csv
import json
import argparse
from math import isfinite


ROOT=Path(__file__).resolve().parent
DATA=ROOT/'timings27.json'
CASES=('pilot16','alt16','pricing16','menu16','swap16')


def require(cond):
    if not cond:raise ValueError('inconsistent timing evidence')


def local(names):
    """Export data only after the corresponding drivers finish --verify."""
    out={'unit':'100 ns','scope':'Solomon development fixed positive r16; all optimal',
         'inputs':{},'batches':{}}
    for name in names:
        home=ROOT.parents[2]/'build/hp27/runs'/name
        plan=json.loads((home/'plan.json').read_bytes())
        require(plan['development_only']and plan['positive_stages']and
                plan['passes']==2 and not plan['trace']and plan['kind']=='fixed')
        tab=home/'trials.csv'
        with tab.open(encoding='utf-8-sig')as h:raw=list(csv.DictReader(h))
        keys=sorted(set(r['block']for r in raw))
        require(len(keys)==12 and set(keys)==set(plan['states']))
        arms=list(dict.fromkeys(r['arm']for r in raw))
        require(set(arms)==set(plan['arms']) and 'A'in arms)
        table={}
        for row in raw:
            k=row['block'];score=float(row['score'])
            require(row['status']=='Optimal'and float(row['lb'])<=float(row['ub'])+1.e-4
                    and isfinite(score)and score>=0 and
                    abs(score-float(row['bp'])-float(row['copy']))<1.e-7)
            desc=[int(row['n']),row['input_sha'],round(float(row['ub']),4)]
            require(desc==out['inputs'].setdefault(k,desc))
            ix=(row['arm'],int(row['pass_id']),k)
            unit=round(score*1.e7)
            require(abs(unit*1.e-7-score)<1.e-9 and ix not in table)
            table[ix]=unit
        require(len(table)==len(arms)*2*len(keys))
        out['batches'][name]={'trials_sha256':sha256(tab.read_bytes()).hexdigest(),
          'plan_sha256':sha256((home/'plan.json').read_bytes()).hexdigest(),
          'times':{a:[[table[a,i,k] for k in keys]for i in (1,2)] for a in arms}}
    require(len(out['inputs'])==12)
    out['order']=sorted(out['inputs'])
    return out


def show(obj):
    require(obj['order']==sorted(obj['inputs'])and len(obj['order'])==12 and obj['unit']=='100 ns')
    n=0
    print('Development only. Seconds sum over events, mean of two opposite passes.')
    for tag,b in obj['batches'].items():
        series=b['times']
        a1,a2=map(sum,series['A'])
        print(tag,'method  seconds   save_A    pass_1   pass_2')
        for m,p in series.items():
            require(len(p)==2 and all(len(row)==12 and all(type(x)==int and x>=0 for x in row)for row in p))
            t,u=map(sum,p)
            print(f'  {m:12} {(t+u)/2.e7:8.5f} {1-(t+u)/(a1+a2):8.2%} {1-t/a1:8.2%} {1-u/a2:8.2%}')
            n+=24
    print('Attempts',n,'unique fixed inputs',len(obj['order']))


if __name__=='__main__':
    cli=argparse.ArgumentParser(description=__doc__)
    g=cli.add_mutually_exclusive_group()
    g.add_argument('--check-local',action='store_true')
    g.add_argument('--export',action='store_true')
    a=cli.parse_args()
    if a.export:
        print(json.dumps(local(CASES),ensure_ascii=False,separators=(',',':')))
    else:
        record=json.loads(DATA.read_bytes())
        if a.check_local:require(record==local(CASES))
        show(record)
