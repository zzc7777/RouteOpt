"""Fixed, descriptive comparisons. No solver or ranking at deployment."""
from collections import defaultdict
from pathlib import Path
import math
import csv
import json


def read_rows(path):
    with path.open(encoding='utf-8-sig',newline='') as f:
        return list(csv.DictReader(f))


def details(rows, attrs):
    by_state=defaultdict(lambda: defaultdict(float))
    parents={}
    for z in rows:
        k=z['block']
        parents[k]=z['parent']
        for m in ('score45','root','nodes','root_it','lp','exact_s','network_s'):
            by_state[k][(z['arm'],m)] += float(z[m])/2
    arms=attrs['arms']
    states=sorted(by_state)
    def tot(a, group=states, metric='score45'):
        return math.fsum(by_state[k][(a,metric)] for k in group)
    base=tot('A')
    def by_group(group):
        out={}
        for a in arms:
            out[a] = dict(seconds=tot(a,group), saving_pct=100*(1-tot(a,group)/tot('A',group)),
                          root=tot(a,group,'root'), beyond_root=tot(a,group)-tot(a,group,'root'),
                          nodes=tot(a,group,'nodes'), lp=tot(a,group,'lp'),
                          exact=tot(a,group,'exact_s'), network=tot(a,group,'network_s'))
        return out
    by_parent={p:by_group([k for k in states if parents[k]==p]) for p in sorted(set(parents.values()))}
    active=[k for k in states if by_state[k]['A','nodes']>1]
    out=dict(all=by_group(states), by_parent=by_parent, branched_by_A=len(active))
    for name, keys in [('branched',[k for k in states if k in active]),
                       ('root_only',[k for k in states if k not in active])]:
        if keys:
            out[name]=by_group(keys)
    if 'FG' in arms and 'FU' in arms and 'FQ' in arms:
        keys=('A','FG','FU','FQ')
        # This deliberately uses the observed answers, after averaging both passes.
        # A retrospective lower cost among these four cannot justify a deployed policy.
        clairvoyant=math.fsum(min(by_state[k][a,'score45'] for a in keys) for k in states)
        out['hindsight_only']=dict(choices=list(keys), seconds=clairvoyant, saving_pct=100*(1-clairvoyant/base),
                                   extra_points_over_FG=100*(tot('FG')-clairvoyant)/base)
    if 'FU' in arms:
        out['FU_faster_than_A_count']=sum(by_state[k]['FU','score45']<by_state[k]['A','score45'] for k in states)
        out['FU_leave_one_parent_out_pct']={p:100*(1-(tot('FU')-scores['FU']['seconds'])/
                                                (base-scores['A']['seconds'])) for p,scores in by_parent.items()}
    return out


def report(base, old=None):
    e=base/'evidence'
    data=read_rows(e/'trials.csv')
    panels=json.loads((e/'panels.json').read_bytes())
    report={}
    for q in ('familydev','bridge19','fresh','supplement'):
        sub=[z for z in data if z['panel']==q]
        report[q]=details(sub,panels[q])
    old=old or base.parent/'dvrp-history-v2/evidence/paired.csv'
    if not old.exists():
        raise FileNotFoundError('Keep this package alongside the DP18 evidence')
    def key(r):
        return r['block'], r['arm'], r['rep']
    original={key(z):z for z in read_rows(old) if z['panel']=='finaldev' and z['arm'] in ('A','G','V')}
    now={key(z):z for z in data if z['panel']=='bridge19' and z['arm'] in ('A','G','V')}
    if len(original)!=162 or original.keys()!=now.keys():
        raise ValueError('Incomplete DP18 overlap')
    diff={field:sum(float(v[field])!=float(now[k][field]) for k,v in original.items())
          for field in ('n','ub','nodes','root_it','root_exact','addH','addD','simplex')}
    diff['input']=sum(v['sha']!=now[k]['input_sha'] for k,v in original.items())
    report['dp18_common']=dict(count=len(now), mismatches=diff)
    return report


if __name__=='__main__':
    print(json.dumps(report(Path(__file__).resolve().parents[1]),indent=2))
