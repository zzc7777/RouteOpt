"""Offline-only native cost-root repair targets for the pinned training families.

One calls entry per cost-pricing pass in the archived cold root, including
empty calls. Native submissions come from added.bin, not a solver rerun.
Actual_rc is the reduced cost from that call's logged usable row prices, null
if prices are unavailable (e.g. cut rows). 'S' marks a soft-box LP, 'H' an
ordinary LP, '-' an unavailable price in done.json/price_scope. Only a hard
complete pricing call can support closure. Root pricing can continue after
the first closed LP, whose pass count is recorded as support_end[key].

Neither added.bin nor passes.csv had an original signature. Cross-checking
against the three signed traces and pinning these auxiliary bytes now cannot
retroactively authenticate them. A submitted column is not necessarily used
in the LP, uniquely useful, representable by an ordered repair, or evidence
of runtime gains. The filtered support by itself need not cover all rows.
"""
from collections import Counter
from hashlib import sha256
from math import isfinite
from pathlib import Path
import json
import sys

sys.dont_write_bytecode = True
HERE = Path(__file__).resolve().parent
V9 = HERE.parent/'dvrp-history-v9'
sys.path.insert(0, str(V9))
import credit26
import exchange26
from credit26 import training, locate, basis, rowids
from exchange26 import EPS, INNER, req, f, pr, old, prior, projected, np

HOME = HERE.parents[2]/'build/hp27/native'
INNER_AUX = 'b24d81f5e7a3793f3cac11a79993ce39e6295153e16799a588e05f0e35a838e5'


def sources():
    files = [Path(mod.__file__) for mod in
             (credit26, exchange26, old, f, prior, pr, sys.modules[projected.__module__])]
    return {path.name:f.sha(path) for path in [Path(__file__), *files]}


def hash_inputs(items):
    aux = {}
    seal = sha256()
    for info in items:
        _, folder = locate(info)
        key = info[1]
        a, b = (f.sha(folder/file) for file in ('passes.csv', 'added.bin'))
        aux[key] = [a, b]
    for parent, key, *_ in sorted(items, key=lambda row: row[1]):
        if parent in INNER:
            seal.update((key+' '+' '.join(aux[key])+'\n').encode('ascii'))
    req(seal.hexdigest() == INNER_AUX, 'changed auxiliary bytes in the prior 183-state audit')
    return dict(source=sources(), training_sha=f.digest(f.encoded(items)), teacher=prior.PIN,
                auxiliary_sha=f.digest(f.encoded(aux)), auxiliary=aux)


def prices(z, cust, starts):
    def vector(data, expected):
        items = [pair.split('=') for pair in data.split('|') if pair]
        d = {int(k):float(v) for k, v in items}
        req(len(d) == len(items) and d.keys() == expected and all(map(isfinite, d.values())),
            'invalid row prices')
        return d
    if z['valid'] == '0':
        req(not z['y'] and not z['u'], 'prices marked unavailable')
        return None
    req(z['valid'] == '1', 'unknown price flag')
    return vector(z['y'], cust.keys()), vector(z['u'], starts.keys()-{0})


def check_totals(stage, passes, log):
    req(stage['status'] == 'Optimal' and stage['method'] == 'cold', 'wrong teacher')
    req(len(log) == 1+len(passes) and log[0]['late'] == '0' and
        log[0]['valid'] == '1' and log[0]['soft'] == '0', 'initial prices')
    levels = Counter(int(p['level']) for p in passes)
    phase = int(stage['root_phase1'])
    # In this 502-state archive some fits use three or four feasibility LPs.
    gap = tuple(int(stage['root_'+name])-levels[i] for i,name in enumerate(('light','heavy','exact')))
    req(1 <= phase <= 4 and gap == (phase-1,0,0), 'unaccounted phase or pricing levels')
    dt = float(stage['root_price'])-sum(float(p['pricing']) for p in passes)
    req(abs(dt) < 1.e-7 if phase == 1 else 0. <= dt <= float(stage['light_s'])+1.e-7,
        'root pricing time mismatch')
    for i, label in enumerate(('light_s','heavy_s','exact_s')):
        req(sum(float(p['pricing']) for p in passes if int(p['level']) == i)
            <= float(stage[label])+.0001, 'root pricing exceeds all-node total')
    for exact, label in ((True,'xadd'),(False,'hadd')):
        req(sum(int(p['add']) for p in passes if (p['level']=='2') == exact)
            == int(stage[label]), 'stage addition count')


def extract(info, counts, support_only):
    parent, key, sig, x, _ = info
    path, folder = locate(info)
    _, fresh, starts, cust, depot = projected(path)
    stage, = f.rows(folder/'stages.csv')
    req(fresh == x and int(stage['n']) == len(cust) and int(stage['ext'])+1 == len(starts)
        and int(stage['fresh']) == 1 and int(stage['stage']) == int(key.split('_')[-1]),
        'physical input mismatch')
    passes = f.rows(folder/'passes.csv')
    log = f.rows(folder/'prices.csv')
    check_totals(stage, passes, log)
    prices(log[0], cust, starts)
    hard = {j-1:(y,u) for j,y,u in old.prices(folder/'prices.csv')}
    keys = rowids(starts,cust)
    _, _, _, target, routes, weights = basis(folder,starts,cust,depot,keys)
    end, bound, size = (folder/'target17.txt').read_text('ascii').splitlines()[0].split()
    req(float(bound) == target and int(size) >= len(routes), 'target header')
    support = [[k,q,w] for (k,q),w in zip(routes,weights,strict=True)
               if len(q)>=2 and len(set(q))==len(q)]
    required = {(k,q) for k,q,_ in support}
    raw = np.frombuffer((folder/'added.bin').read_bytes(), dtype='<i4')
    pos = prev = stop = 0
    calls, kinds = [], []
    for i, (v,z) in enumerate(zip(passes,log[1:],strict=True)):
        it, level, n = (int(v[k]) for k in ('iter','level','add'))
        req(it>prev and 0<=level<=2 and n>=0 and z['late']=='1' and
            z['exact']==str(int(level==2)) and z['soft']==v['soft'] in ('0','1')
            and v['relax']==v['stab']=='0' and 0.<=float(v['pricing'])<float('inf'),
            'unaligned pricing record '+str(i))
        prev = it
        dual = prices(z,cust,starts)
        kind = '-' if dual is None else ('S' if z['soft']=='1' else 'H')
        kinds.append(kind)
        req((i in hard) == (level==2 and kind=='H') and (i not in hard or dual==hard[i]),
            'different hard exact price')
        if it == int(end):
            req(i in hard and not n, 'missing closure')
            if required:
                # A few multi-customer columns are in the signed LP but
                # absent from the cost passes. Extra feasibility LIGHT
                # passes can account for them, but their origin is unproved.
                base = credit26.ordinary(starts,cust,credit26.checker(starts,cust,depot),[])
                surplus = int(size)-len(base)-sum(int(r['add']) for r in passes[:i+1])
                req(int(stage['root_phase1'])>1 and surplus>=len(required),
                    'unexplained support without a cost submission')
                counts['support_only'] += len(required)
                support_only[key] = dict(routes=sorted(required), surplus=surplus,
                                         phase_light=int(stage['root_phase1'])-1)
            y,u = dual
            req(abs(sum(y.values())+sum(u.values())-target)<2.e-4 and
                all(abs(f.visit(starts[k],q,cust,depot)[0]-u.get(k,0.)-sum(y[t] for t in q))<2.e-4
                    for k,q in routes), 'support at recorded closure')
            stop = i+1
        selected = []
        counts['calls_'+kind] += 1
        counts['added_'+kind] += n
        if i in hard:
            counts['hard_exact'] += 1
            counts['productive'] += int(n>0)
            counts['hard_exact_added'] += n
        for _ in range(n):
            req(pos+4<=raw.size and int(raw[pos])==it and int(raw[pos+1])==level,
                'out-of-sync int32 record '+str(pos))
            k, length = int(raw[pos+2]),int(raw[pos+3])
            pos += 4
            req(k in starts and 0<=length<=raw.size-pos, 'invalid start or sequence length')
            q = tuple(raw[pos:pos+length].tolist())
            pos += length
            req(all(t in cust for t in q), 'unknown customer')
            cost = f.visit(starts[k],q,cust,depot)[0]
            req(isfinite(cost) and abs(round(cost,1)-cost)<1.e-7, 'physical route cost')
            rc = None
            if dual is not None:
                y,u = dual
                rc = cost-sum(y[t] for t in q)-u.get(k,0.)
                req(isfinite(rc) and rc<-EPS+1.e-6, 'unexpected RC '+str((it, level, kind, k, q, rc)))
            if len(q)!=len(set(q)):
                counts['repeat'] += 1
            elif len(q)<2:
                counts['short'] += 1
            else:
                required.discard((k,q))
                counts['kept_'+kind] += 1
                counts['level_'+str(level)] += 1
                if i in hard:counts['hard_exact_kept'] += 1
                selected.append([k,q,round(cost,1),rc])
        calls.append([level,selected])
    req(pos==raw.size and 0<stop<=len(calls), 'unread bytes or absent closure')
    counts.update(states=1, positive=len(routes), support=len(support),
                  feasibility_extra=int(stage['root_phase1'])-1)
    return dict(parent=parent,key=key,sig=sig,x=x,inner=parent in INNER,calls=calls,support=support), ''.join(kinds),stop

def paths():
    rows, done = HOME/'rows.jsonl', HOME/'done.json'
    req(all(p.resolve()==p for p in (HOME,rows,done)), 'redirected output')
    return rows,done


def generate():
    rows,done = paths()
    if done.exists():
        print('Already extracted, verified states',sum(1 for _ in load()))
        return
    items = training()
    receipt = hash_inputs(items)
    counts = {'fit':Counter(), 'inner':Counter()}
    scope,stop,support_only = {},{},{}
    data = bytearray()
    for i,info in enumerate(items,1):
        try:
            row,scope[info[1]],stop[info[1]] = extract(info,counts['inner' if info[0] in INNER else 'fit'],support_only)
        except Exception as exc:
            raise ValueError('native trace check failed for '+info[1]) from exc
        data.extend(json.dumps(row,allow_nan=False,separators=(',',':')).encode('utf8')+b'\n')
        if i%100==0:print(i,'of',len(items),flush=True)
    fit,inner = counts['fit'],counts['inner']
    req(fit['states']==319 and inner['states']==183 and inner['hard_exact']==1100 and
        inner['productive']==907 and inner['hard_exact_added']==81005 and
        inner['hard_exact_kept']==58226,'different archived population')
    req(receipt==hash_inputs(training()),'changed source during generation')
    receipt.update(schema=1,sha=f.digest(data),counts=counts,price_scope=scope,support_end=stop,support_only=support_only,
                   note='Auxiliary passes.csv and added.bin are pinned retrospectively, not signed in the old archive. '
                        'H and S are usable ordinary and soft-box LP prices. Unavailable prices use - and null RC. '
                        'support_end is the number of calls through the recorded uncut LP closure. '
                        'support_only tracks positive LP routes without a preceding cost submission, possibly from phase I.')
    f.publish(rows,bytes(data))
    f.publish(done,f.encoded(receipt))
    print('Published',rows,receipt['sha'],counts)


def load():
    """Stream the 502 rows in credit26.training order after provenance verification."""
    rows,done = paths()
    items = training()
    receipt = f.read(done)
    req(receipt['schema']==1 and all(receipt[k]==v for k,v in hash_inputs(items).items()),
        'changed teacher, auxiliary evidence or extractor')
    digest = sha256()
    with rows.open('rb') as src:
        for block in iter(lambda:src.read(1<<20),b''):digest.update(block)
        req(digest.hexdigest()==receipt['sha'],'changed rows')
        src.seek(0)
        for line,(parent,key,sig,x,_) in zip(src,items,strict=True):
            row = json.loads(line)
            req((row['parent'],row['key'],row['sig'],row['x'],row['inner'])==
                (parent,key,sig,x,parent in INNER) and len(row['calls'])==len(receipt['price_scope'][key])
                and 0<receipt['support_end'][key]<=len(row['calls']), 'wrong training row')
            yield row


if __name__=='__main__':
    if sys.argv[1:]==['--verify']:
        print('Verified states',sum(1 for _ in load()))
    elif len(sys.argv)==1:
        generate()
    else:
        raise SystemExit('usage: native27.py [--verify]')
