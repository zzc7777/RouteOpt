"""Autonomous development audit of the frozen blocked repair.
Each solver sees its own realized history. No recorded future trajectory is used.
"""
import argparse
from types import SimpleNamespace

from common28 import HERE, OUT, f, pr, req, storage
import delta_run28 as delta
import run25 as prior

NAMES = ('c107', 'r109', 'rc107')
METHODS = ('A', 'insert', 'mix')
MODEL = '2b1612b2e65651f84d7bb65ffde98966f9c849f4665f949d9858da159fdb9442'
BINARY = 'ab36924a6dbc7dae8e485fd2db343e8e463df6ac0516ac6883141cf279c2f183'


def config():
    _, controls, original = delta.configure(SimpleNamespace(kind='day',model='blocked1',
                                                          methods=[*METHODS,'edit']))
    arms = {m:dict(controls[m],HP_DAY20='1') for m in METHODS}

    def fingerprint():
        h = original()
        req(h[str(pr.EXE)] == BINARY and h[arms['mix']['HP_LMODEL28']] == MODEL,
            'changed algorithm, specify a new experiment')
        files = [HERE/'day28.py', HERE.parent/'dvrp-history-v5/src/recheck21.py']
        h.update({str(p):f.sha(p) for p in files})
        return h
    return arms, fingerprint


def details(home, plan, verify):
    # Report dynamic simulator time separately from strict BP + handoff.
    # The existing continuous audit has validated each trajectory and receipt.
    audit, rows = [], []
    for p,k,order in plan['schedule']:
        for m in order:
            trial = home/f'p{p}'/k/m
            folder = trial/f.read(trial/'receipt.json')['folder']
            stages = f.rows(folder/'stages.csv')
            actions = f.rows(folder/'edits25.csv') if m!='A' else [None]*len(stages)
            req(len(stages)==len(actions) and int(stages[0]['stage'])==0,'missing startup')
            for j,(z,t) in enumerate(zip(stages,actions,strict=True)):
                req(int(z['stage'])==j,'nonsequential events')
                if t:
                    new, changed, skipped, cut, invoked = (
                        int(t[tag]) for tag in ('novel28','changed28','skip28','ncut28','net'))
                    req(0<=skipped<=cut and 0<=changed<=new<=2*(cut-skipped)
                        and (not (new or changed or invoked) or (j>0 and m=='mix')),
                        'unexpected graph activity')
                else:
                    new=changed=skipped=cut=invoked=0
                rows.append(dict(parent=k,arm=m,stage=j,n=int(z['n']),status=z['status'],
                    time=float(z['seconds']),bp=float(z['bp']),copy=float(z['copy']),
                    network=invoked,novel=new,submitted=changed))
            current = rows[-len(stages):]
            dyn = current[1:]
            def strict(group):
                return sum(r['bp']+r['copy'] for r in group)
            audit.append(dict(parent=k,arm=m,positive=len(dyn),strict_s=strict(dyn),
                strict_total_s=strict(current),calls=sum(r['network'] for r in dyn),
                created=sum(r['novel'] for r in dyn),sent=sum(r['submitted'] for r in dyn),
                affected=sum(r['submitted']>0 for r in dyn)))
    results=f.rows(home/'days.csv')
    req(len(results)==len(audit) and len(rows)==len(f.rows(home/'events.csv')),'incomplete logs')
    for t,r in zip(results,audit,strict=True):
        req((t['parent'],t['arm'],int(t['reached']),int(t['net_calls']))==
            (r['parent'],r['arm'],r['positive'],r['calls']),'mismatched day')
    f.publish(home/'event_times.csv',f.table(rows),verify)
    f.publish(home/'handoff.csv',f.table(audit),verify)
    summary=f.read(home/'summary.json')
    common=summary['A']['common']
    if common:
        print('Common complete trajectories',common,flush=True)
        for m in METHODS:
            q=[t for t in audit if t['arm']==m and t['parent'] in common]
            print(m,'positive BP + handoff',sum(t['strict_s'] for t in q),
                  'including initial',sum(t['strict_total_s'] for t in q),
                  'novel admitted',sum(t['sent'] for t in q),flush=True)


def run(args):
    arms, fingerprint = config()
    root=storage('runs',args.name)
    root.mkdir(parents=True,exist_ok=True)
    with f.exclusive(OUT), f.exclusive(root):
        cases=pr.case_list(list(NAMES),12)
        req(all(c['planned']==100 for c in cases.values()),'unexpected day')
        schedule=[[1,k,list(METHODS[i:]+METHODS[:i])]for i,k in enumerate(NAMES)]
        spec=dict(kind='day',kernel='delta',trace=False,rep=12,passes=1,arms=arms,
                  cases=cases,schedule=schedule,development_only=True,limit=45,hashes=fingerprint())
        prior.archive(spec['hashes'],args.verify)
        f.publish(root/'plan.json',f.encoded(spec),args.verify)
        print('Development only, one pass, own history.', schedule,flush=True)
        if args.plan:return
        prior.prior.continuous(root,spec,args.verify)
        details(root,spec,args.verify)
        req(fingerprint()==spec['hashes'],'changed methods while running')


if __name__=='__main__':
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument('name')
    cli.add_argument('--plan',action='store_true')
    cli.add_argument('--verify',action='store_true')
    run(cli.parse_args())
