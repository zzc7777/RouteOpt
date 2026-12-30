"""Recalculate the DP19 paired results from the portable table. Standard library only."""
from pathlib import Path
import csv
import json
import hashlib
import math
from collections import defaultdict

BASE = Path(__file__).resolve().parents[1]
E = BASE/'evidence'


def check(ok, why):
    if not ok:
        raise ValueError(why)


def sha(p):
    return hashlib.sha256(p.read_bytes()).hexdigest()


def read(p):
    return json.loads(p.read_text(encoding='utf-8'))


def same(a, b):
    check(math.isclose(a, b, rel_tol=1.e-8, abs_tol=1.e-9), f'{a} vs {b}')


def stats(name, data, plan):
    arms, n = plan['arms'], plan['passes']
    ix = {(r['block'], r['arm'], int(r['rep'])): r for r in data}
    blocks = {key[0] for key in ix}
    check(len(ix)==len(data)==len(blocks)*len(arms)*n and n in (1,2), 'Unpaired trial: '+name)
    use = set()
    for b in blocks:
        z = ix[b,arms[0],1]
        opts = [float(ix[b,arm,t]['ub']) for arm in arms for t in range(1,n+1)
                if ix[b,arm,t]['status']=='Optimal']
        for p in range(1,n+1):
            ranks = set()
            for a in arms:
                r = ix[b,a,p]
                cert = r['status']=='Optimal'
                check(float(r['t'])>0 and float(r['seconds'])>=0 and
                      (cert or r['status'] in ('TimeLimit','IterationLimit','ResourceLimit','NodeLimit')),
                      name+' status')
                check(r['checked']=='1' or (not cert and float(r['ub'])==-1), name+' route')
                check(r['input_sha']==z['input_sha'] and r['parent']==z['parent']
                      and len(r['input_sha'])==64 and r['arm']==a, name+' input')
                same(float(r['score45']), min(45.,float(r['seconds'])) if cert else 45.)
                if cert:
                    check(abs(float(r['ub'])-float(r['lb']))<1e-5 and
                          abs(float(r['ub'])-opts[0])<1e-5, name+' objective')
                elif opts:
                    check(float(r['ub'])==-1 or float(r['ub'])+1e-5>=opts[0], name+' incumbent')
                ranks.add(int(r['rank']))
                if p == 2:
                    check(int(ix[b,a,1]['rank'])+int(r['rank']) == len(arms)+1, name+' order')
            check(ranks==set(range(1,len(arms)+1)), name+' ranks')
        use.add(z['input_sha'])
    check(len(use)==len(blocks), 'Duplicate input '+name)
    out = dict(split=plan['split'], blocks=len(blocks), parents=len({r['parent'] for r in data}),
               trials=len(data), passes=n, solver=plan['exe'], arms={})
    for a in arms:
        sub = [r for r in data if r['arm']==a]
        agg = {k: math.fsum(float(r[k]) for r in sub)/n for k in (
            'score45','lp','light_s','heavy_s','exact_s','root_it','actions','network_s','offered')}
        agg['early_states'] = sum(int(r['early'])>0 for r in sub)/n
        agg['branched_states'] = sum(int(r['nodes'])>1 for r in sub)/n
        if name=='versions19':
            agg['certified_by_pass']=[sum(z['status']=='Optimal' and int(z['rep'])==i for z in sub)
                                      for i in range(1,n+1)]
        out['arms'][a]=agg
    if 'A' in arms:
        base = out['arms']['A']['score45']
        for a, met in out['arms'].items():
            met['saving_pct']=100*(1-met['score45']/base)
        for a, ctrl in [('FU','FH'),('FQ','FC'),('FM','FC')]:
            if a not in arms or ctrl not in arms:
                continue
            x = out['arms'][a]['score45']
            y = out['arms'][ctrl]['score45']
            out['arms'][a].update(matched=ctrl, vs_matched_pct=100*(1-x/y),
                                  incremental_share=(y-x)/(base-x) if x<base else None)
    return out, use


def compute():
    groups = defaultdict(list)
    with (E/'trials.csv').open(encoding='utf-8',newline='') as stream:
        for row in csv.DictReader(stream):
            groups[row['panel']].append(row)
    meta = read(E/'panels.json')
    check(set(groups)==set(meta),'Missing panel')
    results, states = {}, {}
    train = set(read(BASE/'src/ancestor19.txt.json')['fit_parents'])
    dev = {r['parent'] for g in groups.values() for r in g if r['split']=='val'}
    pilot = set(read(BASE/'src/hold19.json'))
    check(not (train & dev or dev & pilot or train & pilot), 'Parent overlap')
    check(sha(BASE/'src/ancestor19.txt')==read(BASE/'src/ancestor19.txt.json')['sha256'], 'Model')
    check(read(E/'families.json')['teachers']==read(BASE/'src/ancestor19.txt.json')['manifest_sha'],
          'Training manifest')
    for name, group in groups.items():
        results[name], states[name] = stats(name, group, meta[name])
        check(all(z['split']==meta[name]['split'] for z in group), 'Wrong partition')
        if name in ('fresh','supplement'):
            published=read(E/name/'summary.json')
            check(set(x['parent'] for x in group)==pilot and len(states[name])==18, 'Pilot parents')
            check(len(group)==published['positive_trial_count'] and published['lock']==meta[name]['lock'],
                  'Receipt summary')
            for a, item in results[name]['arms'].items():
                same(item['score45'], published['score45_s'][a])
                same(item['saving_pct'], published['saving_pct'][a])
            m=results[name]['arms'][published['candidate']]
            same(m['incremental_share'], published['incremental_share'])
            same(m['vs_matched_pct'], published['candidate_vs_rule_pct'])
    check(states['fresh']==states['supplement'], 'Not identical post-hoc inputs')
    check(len({meta[k]['exe'] for k in ('familydev','bridge19','fresh','supplement')})==1,'Different binaries')
    check(len(states['familydev'])==18 and len(groups['familydev'])==216, 'Missing paired development data')
    check(len(states['bridge19'])==27 and len(groups['bridge19'])==432 and
          states['bridge19'].isdisjoint(states['familydev']), 'DP18 control replication')
    check(len(read(E/'parity19.json'))==5 and max(x['max_error'] for x in read(E/'parity19.json'))<2e-5,
          'Network parity')
    from maskstats19 import measure
    features=measure(groups, states, meta)
    for name, metrics in features.items():
        results[name]['feature_effect']=metrics
    for x in ('ancestor19','without19'):
        meta=read(BASE/('src/'+x+'.txt.json'))
        model=BASE/('src/'+x+'.txt')
        check(meta['sha256']==sha(model),'Weights changed '+x)
        if x=='ancestor19':
            ref=meta
            check(meta['mask_columns']==[],'Full model')
        else:
            check(meta['mask_columns']==list(range(9))+[34,35,36],'Feature ablation')
            check(all(meta[k]==ref[k] for k in ref if k not in
                      ('sha256','mask_columns','wall_seconds','history','train','internal')), 'Training conditions')
        scales=list(map(float,model.read_text().split()[43:84]))
        check([j for j,v in enumerate(scales) if not v]==meta['mask_columns'],'Mask not enforced')
    return results


def main():
    for name, digest in read(BASE/'files.json').items():
        path=(BASE/name).resolve()
        check(BASE in path.parents and sha(path)==digest,'Changed or missing: '+name)
    r=compute()
    if (BASE.parent/'dvrp-history-v2/evidence/paired.csv').is_file():
        from diagnose19 import report
        check(report(BASE)==read(E/'diagnostics19.json'), 'Diagnostics differ')
        print('DP18 overlap', read(E/'diagnostics19.json')['dp18_common'])
    else:
        print('DP18 evidence not found alongside V3. Cross-version check skipped.')
    check(r==read(E/'summary19.json'), 'Recalculation differs from record')
    print(sum(v['trials'] for v in r.values()), 'rows in',len(r),'panels. Do not pool different panels.')
    for name in ('familydev','bridge19','fresh','supplement','versions19'):
        print(name, 'trials',r[name]['trials'])
        for arm, control, candidate in [('primary','FH','FU'),('secondary','FC','FQ')]:
            x=r[name]['arms']
            if candidate in x and control in x:
                m=x[candidate]
                part=m['incremental_share']
                share='n/a' if part is None else ('%.2f%%' % (100*part))
                print('  %s %s: %.2f%%, %s: %.2f%%, share: %s' % (
                    arm,candidate,m['saving_pct'],control,x[control]['saving_pct'],share))
    for k in ('mask19a','mask19b','versions19'):
        effect=r[k]['feature_effect']
        print(k,'feature gains vs masked, FU/FX %.2f%%, FM/FQ %.2f%%' % (
            effect['sequences']['gain_over_masked_pct'],effect['concrete_actions']['gain_over_masked_pct']))
    print('Portable arithmetic and hashes verified. Full proof and route verification requires raw receipts.')


if __name__=='__main__':
    main()
