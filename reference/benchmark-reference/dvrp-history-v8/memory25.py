"""Read-only diagnostics of prior root LP memory on existing development captures.

    python -B memory25.py new18 active18 half200 half800

Including both *18 panels also checks their paired inputs. Timings are the
original next-stage observations, including stopped attempts, never a speedup.
No initial solve enters the dynamic totals. Only finalized panels are read.
"""
import argparse
from collections import Counter
import csv
import hashlib
import json
import math
from pathlib import Path

PANELS = ('new18', 'active18', 'half200', 'half800')
BASE = Path(__file__).resolve().parents[3] / 'build/hp25/cohorts'
PARENTS = {'c107','r109','rc107','c207','r209','rc207','r107','r207'}
TOL = 1.e-4


def require(ok, why):
    if not ok:
        raise ValueError(why)


def digest(b):
    return hashlib.sha256(b).hexdigest()


def memory(plan, pool, old_n):
    """Sum lambda times customer visits. Every original row has RHS 1.

    If a plan route is missing from the pool, the largest possible weight
    that it can recover is the smallest residual among its rows. The plan
    partitions the customers. Ignoring vehicle rows only weakens the lower
    bound on lost mass that cannot be represented by plan routes.
    """
    left = {i:1. for _,q in plan for i in q}
    require(len(left) == old_n == sum(len(q) for _,q in plan), 'old plan coverage')
    included = set()
    repeated = positive = 0
    for row in pool:
        rc, weight, start, size, *ids = row.split()
        q = tuple(map(int, ids))
        w = float(weight)
        require(len(q) == int(size) and math.isfinite(w) and math.isfinite(float(rc)),
                'malformed historical column')
        route = (int(start),q)
        included.add(route)
        repeated += len(set(q)) < len(q)
        positive += w > 1.e-6
        if w > 0:
            for i in q:
                left[i] -= w
    require(len(included) == len(pool) and all(x >= -TOL for x in left.values()),
            'duplicate or overcovered old rows')
    lost = sum(max(0.,v) for v in left.values())
    optimistic = sum(len(q)*max(0.,min(left[i] for i in q))
                     for k,q in plan if q and (k,q) not in included)
    bound = max(0.,lost-optimistic)
    return Counter(old_rows=old_n, mass=old_n-lost, positive=positive,
                   no_positive=int(old_n>0 and not positive), deficit=int(lost>TOL),
                   beyond_plan=int(bound>TOL), missing_lb=bound, repeated=repeated,
                   saved=len(pool))


def decode(stream, entry, old, now, case_sha):
    header = stream.readline()
    h = header.split()
    require(len(h)==14 and h[-1]=='-1' and int(h[0])==entry['stage']==int(now['stage']),
            'unmasked or misaligned dynamic record')
    n,m,p,k,q,b = map(int,h[6:12])
    require(n==int(now['n']) and m==int(now['ext']) and k==int(old['newpool'])
            and b==int(old['n']) and old['status']=='Optimal', 'wrong prior solve')
    body = [stream.readline() for _ in range(n+m+1+p+k+q+1)]
    require(all(body) and digest((header+''.join(body)).encode('ascii'))==entry['sha'],
            'unverified state payload')
    i = n+m+1
    old_plan = []
    for line in body[i:i+p]:
        key,size,*ids = map(int,line.split())
        require(size==len(ids), 'bad plan length')
        old_plan.append((key,tuple(ids)))
    require(set(map(int,body[-1].split()))=={v for _,r in old_plan for v in r},
            'old customers and plan disagree')
    counts = memory(old_plan,body[i+p:i+p+k],b)
    counts.update(reached=1, nonoptimal=int(now['status']!='Optimal'),
                  over_2000=int(int(old['root_cols'])>2000),
                  bp_s=float(now['bp']), stage_s=float(now['seconds']),
                  exact_s=float(now['exact_s']), root_exact=int(now['root_exact']),
                  productive=int(now['xsup']))
    # Preserve row order, starts including commitments, prior time, executed
    # plan and seen customers. Only pool/price rows and their counts can vary.
    def fingerprint(head, rows):
        return digest((' '.join(head)+'\n'+''.join(rows)).encode('ascii'))
    identity = dict(source=case_sha, current=fingerprint(h[:8],body[:i]),
                    plan=fingerprint(h[8:9],body[i:i+p]), history=fingerprint(h[11:],body[-1:]))
    return identity,counts


def read(name):
    require(name in PANELS,'closed development list')
    home = BASE/name
    require(home.resolve()==home and (home/'states.json').is_file(), 'need finalized panel '+name)
    raw = (home/'capture.json').read_bytes()
    cases = json.loads(raw)['cases']
    expected = PARENTS if name.endswith('18') else {
        'hg_'+prefix+'_'+name[4]+'_3' for prefix in ('c1','c2','r1','r2','rc1','rc2')}
    require(bool(cases) and set(cases)<=expected,'unexpected development parents')
    states = json.loads((home/'states.json').read_bytes())['states']
    require(all(v['split']=='val' and v['parent'] in cases for v in states.values()),
            'development records only')
    events = {}
    schedule = {}
    init_fail = 0
    for parent,case in cases.items():
        base = home/'source'/parent
        receipt = json.loads((base/'receipt.json').read_bytes())
        require(receipt['key']==[parent,case['sha']] and receipt['hash']==digest(raw),
                'case and capture disagree')
        folder = base/receipt['folder']
        require(folder.resolve().parent==base,'redirected receipt')
        for file in ('states.dat','stages.csv'):
            require(digest((folder/file).read_bytes())==receipt['raw'][file], 'changed '+file)
        with (folder/'stages.csv').open(encoding='utf-8-sig',newline='') as f:
            rows = list(csv.DictReader(f))
        schedule[parent] = int(case['planned'])
        require(0<len(rows)<=schedule[parent]+1 and
                all(int(z['stage'])==j and z['chosen']=='cold' for j,z in enumerate(rows)),
                'not a contiguous cold recording')
        init_fail += rows[0]['status']!='Optimal'
        with (folder/'states.dat').open(encoding='ascii') as stream:
            for j,(old,now) in enumerate(zip(rows,rows[1:]),1):
                entry = states[f's_{name}_{parent}_{j}']
                require(entry['parent']==parent and entry['stage']==j,'index mismatch')
                events[parent,j] = decode(stream,entry,old,now,case['sha'])
            require(not stream.read(),'unmatched trailing event')
    require(len(events)==len(states),'unmatched manifest states')
    return dict(schedule=schedule,events=events,init_fail=init_fail)


def aggregate(panel, keys=None):
    data = panel['events']
    groups = {'<=2000':Counter(),'>2000':Counter(),'all':Counter()}
    for key in data if keys is None else sorted(keys):
        counts = data[key][1]
        groups['>2000' if counts['over_2000'] else '<=2000'].update(counts)
        groups['all'].update(counts)
    return groups


def compare(left, right):
    a,b = left['events'],right['events']
    same,changed = set(),{}
    for key in sorted(a.keys() & b.keys()):
        x,y = a[key][0],b[key][0]
        reasons = [part for part in x if x[part]!=y[part]]
        if not reasons:
            same.add(key)
        else:
            changed[key] = reasons
    return same,changed


def report(label,panel,keys=None):
    planned = sum(panel['schedule'].values())
    n = len(panel['events'])
    print(label,'planned',planned,'reached',n,'unreached',planned-n,
          'initial_failures',panel['init_fail'],'included',n if keys is None else len(keys))
    def ratio(a,b):
        return f'{a/b:.2%}' if b else 'NA'
    for name,r in aggregate(panel,keys).items():
        print(f"  {name} n={r['reached']} nonoptimal={r['nonoptimal']} "
              f"kept_mass={r['mass']:.5f}/{r['old_rows']} ({ratio(r['mass'],r['old_rows'])}) "
              f"positive_cols={r['positive']} empty_support={r['no_positive']} "
              f"deficit={r['deficit']} beyond_plan={r['beyond_plan']} missing_lb={r['missing_lb']:.5f} "
              f"repeated={r['repeated']}/{r['saved']} ({ratio(r['repeated'],r['saved'])}) "
              f"BP={r['bp_s']:.6f}s stage={r['stage_s']:.6f}s EXACT={r['exact_s']:.6f}s "
              f"productive_root={r['productive']}/{r['root_exact']}")


def main(names):
    panels = {k:read(k) for k in names}
    print('Prior root column count, retained LP customer mass, current dynamic times including stopped attempts.')
    print('beyond_plan counts states whose missing mass lower bound exceeds 1e-4.')
    for name,panel in panels.items():
        report(name,panel)
    if {'new18','active18'} <= panels.keys():
        a,b = panels['new18'],panels['active18']
        same,changed = compare(a,b)
        x,y = a['events'].keys(),b['events'].keys()
        print('Matched by parent and stage. Equal physical and plan inputs',len(same),
              'of overlap',len(x & y),'changed',len(changed),
              'new18_only',len(x-y),'active18_only',len(y-x))
        reasons = Counter(reason for parts in changed.values() for reason in parts)
        if reasons:
            print('Changed fields (can overlap)',dict(reasons))
        for name in ('new18','active18'):
            report(name+' matched',panels[name],same)


if __name__=='__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('panels', nargs='*', help=' '.join(PANELS))
    args = parser.parse_args()
    if not set(args.panels)<=set(PANELS):
        parser.error('development panel names only')
    main(args.panels or ['new18'])
