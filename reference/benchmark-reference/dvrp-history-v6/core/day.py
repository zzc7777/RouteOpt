"""Chronological validation with each solver following its own disclosed history.
Report completion first. Timing of common complete days is descriptive only.
"""
from protocol import *
import audit20, tempfile
sys.path.insert(0,str(BENCH/'dvrp-history-v5/src'))
from recheck21 import disambiguate, SUFFIX

def design(names,rep,methods,passes,seed):
    fixed=identify(methods)
    for flags in fixed['arms'].values():flags['HP_DAY20']='1'
    cases=case_list(names,rep)
    order=methods[:]
    random.Random(seed).shuffle(order)
    seq=[]
    for j,k in enumerate(names):
        i=j%len(order)
        seq.extend([[k,m] for m in order[i:]+order[:i]])
    tasks=[[r,k,m] for r in range(1,passes+1) for k,m in (seq if r%2 else seq[::-1])]
    return dict(**fixed,cases=cases,seed=seed,replicate=rep,passes=passes,schedule=tasks,
                helpers=[f.sha(Path(audit20.__file__)),f.sha(BENCH/'dvrp-history-v5/src/recheck21.py')],
                runner=f.sha(Path(__file__)))
def verify(place,case,m,flags,outer,code,rows):
    # Reuse the v4 independent route and trajectory audit. Its final technique
    # assertions only know the old model, so check the chain and modes below.
    def audit(where):return audit20.verify(where,case,m,flags,45,outer,code,base=True)
    log=(place/'log.txt').read_bytes()
    adjusted=False
    if SUFFIX in log:
        buf,stage=disambiguate(log,rows,code)
        req(stage==len(rows)-1,'mismatched terminal stage')
        with tempfile.TemporaryDirectory() as tmp:
            t=Path(tmp)
            (t/'log.txt').write_bytes(buf)
            shutil.copyfile(place/'stages.csv',t/'stages.csv')
            result,events=audit(t)
        adjusted=True
    else:
        result,events=audit(place)
    req(len(rows)==len(events),'day log mismatch')
    cold=flags['HP_METHOD']=='cold'
    network=flags.get('HP_MODE18')=='net' or flags.get('HP_LINK22')=='net'
    for i,z in enumerate(rows):
        if i:
            prev=rows[i-1]
            f.close(z['prior_t20'],prev['t'])
            req(int(z['fresh'])==1 and z['prior_n20']==prev['n'] and z['oldpool']==prev['newpool'] and
                 int(z['prior_routes20'])==(0 if cold else len(f.routes(prev))),'mismatched stage handoff')
        if i==0 or cold:
            req(all(float(z[k])==0 for k in ('actions20','network20','early20','oldpool','addH','addD')),'cold history')
            if not i or not flags.get('HP_AFTER19'):req(float(z['later20'])==0,'cold pricing order')
        if not network:req(float(z['network20'])==0,'scorer present')
        elif flags.get('HP_LINK22')=='net':
            if flags.get('HP_DECODE22')=='generate' and int(z['init_cols'])>0 and int(z['fresh'])==1:
                req(float(z['network20'])>0,'v6 graph initialized without an inference record')
        elif int(z['actions20'])>0:req(float(z['network20'])>0,'legacy score absent')
    result.update(net_calls=sum(z['inference_count'] for z in rows),
          graphs=sum(z['graph_count'] for z in rows),net_s=sum(float(z['network20']) for z in rows),
          parsed_terminal_message=int(adjusted))
    return result,events
def summarize_days(data,protocol):
    by=defaultdict(dict)
    for r in data:by[r['parent']][int(r['pass_id']),r['arm']]=r
    methods=list(protocol['arms']);total=protocol['passes']
    def rows(k,m):return [by[k][p,m] for p in range(1,total+1)]
    def ok(k,m):return all(q['complete'] for q in rows(k,m))
    common=[k for k in by if all(ok(k,m) for m in methods)]
    def aggregate(m,field):return sum(mean(float(r[field]) for r in rows(k,m)) for k in common)
    out={}
    for m in methods:
        z=dict(attempted=len(by),complete=sum(ok(k,m) for k in by),common=common,
               network_calls_all=sum(q['net_calls'] for k in by for q in rows(k,m)),
               graph_count_all=sum(q['graphs'] for k in by for q in rows(k,m)),
               lost_vs_A=[k for k in by if ok(k,'A') and not ok(k,m)],
               gained_vs_A=[k for k in by if not ok(k,'A') and ok(k,m)])
        for key in ('dyn_s','t0_s','total_s','outer_s','distance','net_s','nodes','lp_s','exact_s','heuristic_s'):
            z[key]=aggregate(m,key) if common else None
            base=aggregate('A',key)
            if base and base>0:z['saving_'+key]=100*(1-z[key]/base)
        out[m]=z
    return out

def execute(tag,spec,checking):
    home=WORK/'days'/checked(tag)
    home.mkdir(parents=True,exist_ok=True)
    with f.exclusive(WORK),f.exclusive(home):
        f.publish(home/'plan.json',f.encoded(spec),checking)
        sig=f.sha(home/'plan.json')
        days=[];stages=[];answers={};initial={}
        for r,k,m in spec['schedule']:
            item=spec['cases'][k]
            path=Path(item['file'])
            req(SPLIT[k]=='val' and f.sha(path)==item['sha'],'input changed')
            flags=spec['arms'][m]
            d=home/('p'+str(r))/k/m
            if not checking and not (d/'receipt.json').is_file():available()
            folder,rows,o=trial(d,[r,k,m],sig,path,flags,'day',checking)
            z,states=verify(folder,item,m,flags,o['outer'],o['code'],rows)
            days.append(dict(pass_id=r,rep=item['replicate'],**z))
            for j,(key,rec) in enumerate(states):
                if j==0:req(initial.setdefault(k,key)==key,'mismatched initial state')
                if rec['status']=='Optimal':f.close(rec['ub'],answers.setdefault((k,key),rec['ub']))
                stages.append(dict(pass_id=r,rep=item['replicate'],parent=k,arm=m,state_signature=key,**rec))
            if not checking:
                write(home/'progress.csv',f.table(days))
                print(k,m,z['status'],z['reached'],round(z['dyn_s'],3),round(z['outer_s'],3),z['net_calls'],flush=True)
        totals=summarize_days(days,spec)
        for n,raw in [('days.csv',f.table(days)),('events.csv',f.table(stages)),('summary.json',f.encoded(totals))]:
            f.publish(home/n,raw,checking)
        print('verified',tag,'days',len(days),'stages',len(stages),'common',totals['A']['common'])
        for m,t in totals.items():
            print(m,t['complete'],'dynamic seconds',t['dyn_s'],'save dyn%',t.get('saving_dyn_s'),'outer%',t.get('saving_outer_s'),'lost',t['lost_vs_A'])
if __name__=='__main__':
    cli=argparse.ArgumentParser()
    cli.add_argument('name')
    cli.add_argument('--parents',default=','.join(MAIN))
    cli.add_argument('--replicate',type=int,default=9)
    cli.add_argument('--passes',type=int,default=1,choices=(1,2))
    cli.add_argument('--methods',nargs='+',choices=list(arms()),default=DEFAULT)
    cli.add_argument('--seed',type=int,default=122916)
    opts=cli.add_mutually_exclusive_group()
    opts.add_argument('--verify',action='store_true')
    opts.add_argument('--resume',action='store_true')
    a=cli.parse_args()
    guard()
    if a.verify or a.resume:
        spec=f.read(WORK/'days'/checked(a.name)/'plan.json')
        req(spec==design(list(spec['cases']),spec['replicate'],list(spec['arms']),spec['passes'],spec['seed']),
               'different plan')
    else:
        spec=design(a.parents.split(','),a.replicate,a.methods,a.passes,a.seed)
    execute(a.name,spec,a.verify)
