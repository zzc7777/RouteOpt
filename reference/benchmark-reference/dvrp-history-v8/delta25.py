"""How much of a new root LP is already present after a dynamic event?

Read-only diagnostics on the 183 rankable inner training examples. No solver.
Usage: python -B delta25.py [support1 banknet] [--budget 1]
The default candidate budget is min(160,n+4), above the shared projected
plan and ordinary singleton/empty routes. The online shortlist is formed
before any target file is read. All support comparisons are retrospective.
"""
import argparse
from collections import Counter, defaultdict
import os
import sys
from pathlib import Path

if __name__=='__main__':
    sys.dont_write_bytecode = True
    for key in ('OMP_NUM_THREADS', 'MKL_NUM_THREADS', 'OPENBLAS_NUM_THREADS', 'NUMEXPR_NUM_THREADS'):
        os.environ[key] = '1'

from build25 import OUT, f, pr
from test25 import projected

req = pr.req
EPS = 1.e-6


def rows(route):
    """Use negative keys for external vehicle rows. Depot supply is unbounded."""
    k, q = route
    return set(q) | ({-k} if k else set())


def multi(route):
    q = route[1]
    return len(q) >= 2 and len(set(q)) == len(q)


def inherited(path):
    """Feasible multi-stop plan + old positive-LP projections, no current labels.

    Each key is (vehicle, tuple_of_current_physical_customer_ids). This list
    is a prior, not a statement that these columns stay active. No inference,
    target lookup, LP, SciPy or Torch is called from this function.
    """
    plan, _, _, active, *_ = prior_snapshot(Path(path))
    return set(active) | {r for r in plan if multi(r)}


def prior_snapshot(path):
    plan, fresh, starts, cust, depot = projected(path)
    records = path.read_text('ascii').splitlines()
    h = records[0].split()
    n, m, p, size, dual_n, _ = map(int, h[6:12])
    j = n+m+2
    req(h[-1] == '-1' and len(records) == j+p+size+dual_n+1, 'unmasked or malformed input')
    at = {int(v[1]): int(v[0]) for v in map(str.split, records[n+2:j])}
    active, dropped = Counter(), Counter()
    for line in records[j+p:j+p+size]:
        _, w, k, length, *ids = line.split()
        if float(w) <= EPS:
            continue
        q = tuple(map(int, ids))
        req(fresh not in q and len(q)==int(length), 'event appeared in old support')
        # Apply the same prefix commitment mapping as the direct edit generator.
        start = int(k)
        for i in q:
            if i in cust:
                break
            start = at.get(i, start)
        seq = tuple(i for i in q if i in cust)
        if len(seq) < 2:
            dropped['singleton_or_empty'] += 1
            continue
        if len(set(seq)) != len(seq):
            dropped['ng_projection'] += 1
            continue
        if start not in starts:
            dropped['missing_start'] += 1
            continue
        try:
            f.visit(starts[start],seq,cust,depot)
        except ValueError:
            dropped['infeasible'] += 1
            continue
        active[start,seq] += float(w)
    req(all(0 < w <= 1.+1.e-4 for w in active.values()), 'old coverage')
    plan = tuple(plan)
    owner = {}
    for i,r in enumerate(plan):
        f.visit(starts[r[0]],r[1],cust,depot)
        for v in rows(r):
            req(v not in owner, 'plan does not partition old rows')
            owner[v] = i
    req(set(owner)==(set(cust)-{fresh})|{-k for k in starts if k}, 'incomplete projected plan')
    return plan, fresh, owner, active, dropped, starts, cust, depot


def read_target(key, hashes, starts, cust, depot):
    import rankcheck25 as rank
    home = rank.prior.LAB/'teach'/pr.checked(key)
    record = f.read(home/'record.json')
    target = home/record['folder']/'target17.txt'
    req(record['split']=='train' and record['block']==key and target.resolve()==target and
        target.parent.parent==home and f.sha(target)==hashes['target17.txt'], 'unverified teacher')
    log = target.parent/'stages.csv'
    req(log.resolve()==log and f.sha(log)==hashes['stages.csv'],'unverified stage log')
    stage, = f.rows(log)
    req(stage['chosen']=='cold' and int(stage['n'])==len(cust),'not the cold trajectory')
    support, counts = Counter(), Counter()
    data = target.read_text('ascii').splitlines()
    value = 0.
    for line in data[1:]:
        w, k, *ids = line.split()
        q = tuple(map(int,ids))
        s, w = int(k), float(w)
        req(EPS < w <= 1.+EPS and s in starts and set(q)<=cust.keys(), 'invalid target')
        value += w*f.visit(starts[s],q,cust,depot)[0]
        support[s,q] += w
        for row in q:
            counts[row] += w
        if s:
            counts[-s] += w
    req(set(counts)==set(cust)|{-s for s in starts if s}
        and all(abs(w-1.)<1.e-4 for w in counts.values()), 'teacher coverage')
    req(abs(value-float(data[0].split()[1]))<2.e-4, 'teacher objective')
    return support, stage


def reach(plan, fresh, owner, support):
    """Alternating old plan and new support. This is a diagnostic oracle only."""
    incident = defaultdict(set)
    for r in support:
        for v in rows(r):
            if v != fresh:
                incident[owner[v]].add(r)
    todo = {r for r in support if fresh in r[1]}
    seen, shell = {}, {}
    depth = 0
    while todo:
        for r in todo:
            seen[r] = depth
        touched = {owner[v] for r in todo for v in rows(r) if v != fresh} - shell.keys()
        shell.update({i:depth+1 for i in touched})
        todo = {r for i in touched for r in incident[i]}-seen.keys()
        depth += 1
    changed = {i for i,r in enumerate(plan) if support.get(r,0.) < 1.-1.e-5}
    return changed, shell, seen


def shortlists(edits, x, fresh, owner, plan, active, predictors, budget):
    """Simulated matching budgets, all features from before root optimization."""
    import numpy as np
    fixed = set(plan)
    usable = [j for j,r in enumerate(edits) if r not in fixed]
    limit = min(budget, len(usable))
    fresh_ids = {j for j in usable if fresh in edits[j][1]}
    affected = [{owner[v] for v in rows(r) if v!=fresh} for r in edits]
    out = {}
    for name, predict in predictors.items():
        score = predict(x,edits)
        req(np.isfinite(score).all() and len(score)==len(edits), 'nonfinite score')
        order = sorted(usable,key=lambda j:(-score[j],edits[j]))
        first = next((j for j in order if j in fresh_ids),None)
        # A single predicted insertion proposes a set of plan routes to reopen.
        zone = affected[first] if first is not None else set()
        anchor = [j for j in order if edits[j] in active]
        rest = [j for j in order if edits[j] not in active]
        # Local-first still lets the full solver change any part of the plan.
        local = [j for j in rest if j in fresh_ids or affected[j]&zone]
        other = [j for j in rest if j not in fresh_ids and not affected[j]&zone]
        top = [j for j in rest if j in fresh_ids or affected[j]<=zone]
        outside = [j for j in rest if j not in fresh_ids and not affected[j]<=zone]
        variants = {'free':order, 'support':anchor+rest, 'touch':anchor+local+other,
                    'inside':anchor+top+outside}
        for policy, queue in variants.items():
            take = {edits[j] for j in queue[:limit]}
            req(len(take)==limit and not take&fixed,'unequal budget')
            out[name,policy] = take, zone
    return out


def inspect(plan, fresh, owner, active, support, available, stat, hist):
    fixed = {r for r in plan if multi(r)}
    target = {r for r in support if multi(r)}
    keep = target & fixed
    extra = target & (set(active)-fixed)
    delta = target-fixed-active.keys()
    changed, shell, seen = reach(plan, fresh, owner, support)
    hist[len(changed)] += 1
    changed_nonempty = {i for i in changed if plan[i][1]}
    stat.update(states=1,plan=len(plan),plan_multi=len(fixed),plan_changes=len(changed),
                changed_nonempty=len(changed_nonempty),changed_at_new=len({i for i in changed if shell.get(i)==1}),
                changed_connected=len(changed&shell.keys()),at_most_two=int(len(changed)<=2),
                wholly_connected=int(changed<=shell.keys()),
                old_active=len(active),active_and_plan=len(fixed&active.keys()),
                active_and_new=len(target&active.keys()),target=len(target),
                retained_plan=len(keep),extra_active=len(extra),extra_available=len(extra&available),
                delta=len(delta),reachable=len(delta&available),empty_delta=int(not delta),
                reachable_all=int(delta<=available),outside=int(bool(delta-available)),
                repeated_targets=sum(len(q)!=len(set(q)) for _,q in support),
                active_alone=len(active.keys()-fixed),
                active_and_new_mass=sum(min(active[r],support[r]) for r in target&active.keys()),
                target_lambda=sum(support[r] for r in target),
                target_rows=sum(len(r[1])*support[r] for r in target),
                retained_rows=sum(len(r[1])*support[r] for r in keep|extra))
    for r in delta:
        subtype = 'event' if fresh in r[1] else 'partner'
        stat[subtype] += 1
        stat[subtype+'_available'] += int(r in available)
        stat[subtype+'_connected'] += int(r in seen)
        stat[subtype+'_within_one'] += int(seen.get(r,99)<=1)
        if subtype=='event':
            z = (r[0], tuple(i for i in r[1] if i!=fresh))
            stat['event_backbone_plan'] += int(z in plan)
            stat['event_backbone_active'] += int(z in active)
            stat['event_backbone_either'] += int(z in plan or z in active)
    return target-fixed, delta, changed


def evaluate(models, rate):
    import bankteach25 as bank
    import rankcheck25 as rank
    fit, _ = rank.load('grow2')
    bank._check_manifest(fit['manifest'])
    predictors = {'rule':lambda x,edits:rank.rule(x)}
    for name in models:
        req(name not in predictors and Path(name).name==name,'duplicate or invalid model')
        info,predictors[name] = rank.load(name)
        bank._check_manifest(info['manifest'])
    home, = [p.parent for p in (OUT/'actions').glob('*/dump.json') if f.read(p)==fit['manifest']]
    examples = f.read(home/'examples.json')
    totals, dropped, hist = Counter(), Counter(), Counter()
    groups = defaultdict(Counter)
    by_parent, ranking = defaultdict(Counter), defaultdict(Counter)
    for i,key,inner,_,starts,cust,depot,edits,x in bank._states(inner=True):
        parent,example_key,sig,event,hashes = examples[i]
        req(parent in rank.INNER and inner and pr.SPLIT[parent]=='train' and key==example_key,'training split')
        path = rank.prior.LAB/'inputs'/(pr.checked(key)+'.dat')
        req(f.sha(path)==sig, 'training state changed')
        plan,fresh,owner,active,drops,ss,cc,dd = prior_snapshot(path)
        req(fresh==event and (ss,cc,dd)==(starts,cust,depot),'snapshot mismatch')
        budget = min(160,rate*len(cust)+4)
        chosen = shortlists(edits,x,fresh,owner,plan,active,predictors,budget)
        # No teacher or terminal dual in any candidate or ranking decision.
        support, stage = read_target(key,hashes,starts,cust,depot)
        stats = Counter()
        available = set(edits)
        missing, delta, changed = inspect(plan,fresh,owner,active,support,available,stats,hist)
        stats.update(available_missing=len(available&missing),
                     available_missing_states=int(bool(available&missing)),
                     partial_changes=int(bool(changed)),
                     triggered_states=int(bool(stats['event'])), partner_states=int(bool(stats['partner'])),
                     multi_class=int(bool(stats['partner']) and bool(stats['event'])),
                     event_mass=sum(support[r] for r in delta if fresh in r[1]),
                     partner_mass=sum(support[r] for r in delta if fresh not in r[1]),
                     event_hit_mass=sum(support[r] for r in delta&available if fresh in r[1]),
                     partner_hit_mass=sum(support[r] for r in delta&available if fresh not in r[1]),
                     observed_s=float(stage['bp']),observed_exact_s=float(stage['exact_s']),
                     observed_root_add=int(stage['xsup']))
        groups['up_to_two' if len(changed)<=2 else 'three_or_more'].update(stats)
        totals.update(stats)
        dropped.update(drops)
        by_parent[parent].update(stats)
        for (name,policy),(take,zone) in chosen.items():
            sc = ranking[name,policy]
            sc.update(picks=len(take), covered=len(take&missing), delta_hit=len(take&delta),
                      partner_hit=sum(fresh not in r[1] for r in take&delta),
                      possible_all=int(bool(missing&available) and (missing&available)<=take),
                      predicted=len(zone),correct=len(zone&changed),
                      complete_affected=int(bool(changed) and changed<=zone))
    req(totals['states']==183 and by_parent.keys()==rank.INNER, 'inner training count')
    req(totals['target']==totals['retained_plan']+totals['extra_active']+totals['delta'],'partition')
    req(sum(hist.values())==totals['states'],'histogram')
    return totals, dropped, hist, by_parent, ranking, groups


def display(results):
    t, d, hist, parents, ranking, groups = results
    print('183 inner TRAIN snapshots. A particular recorded optimum, not mandatory routes.')
    print('Observed original training costs only. No new timings, speedups or causal claims.')
    for k,v in t.items():
        print(k,round(v,5))
    print('Prior positive rows dropped before projection',dict(d))
    print('Changed plan-route histogram, including empty external returns',dict(sorted(hist.items())))
    keys = 'states plan_changes at_most_two target retained_plan extra_active delta event partner reachable'.split()
    print('parent',*keys)
    for name,v in sorted(parents.items()):
        print(name,*[v[k] for k in keys])
    fields = 'states delta event partner partner_available reachable observed_s observed_exact_s observed_root_add'.split()
    print('plan change group', *fields)
    for name,v in sorted(groups.items()):
        print(name,*[round(v[k],4) for k in fields])
    print('model policy selected covered_new beyond_plan_and_positive partner all_available_hit',
          'predicted_scope correct_scope all_affected_hit')
    for (name,policy),v in ranking.items():
        print(name,policy,v['picks'],v['covered'],v['delta_hit'],v['partner_hit'],v['possible_all'],
              v['predicted'],v['correct'],v['complete_affected'])


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('models',nargs='*',default=['support1'])
    parser.add_argument('--budget',type=int,choices=range(1,9),default=1)
    opt=parser.parse_args()
    if os.name=='nt':
        pr.psutil.Process().nice(pr.psutil.BELOW_NORMAL_PRIORITY_CLASS)
    display(evaluate(opt.models,opt.budget))
