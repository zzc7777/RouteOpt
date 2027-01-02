"""Pair the 300 cold physical states of the three development days, once each.

Input order interleaves all three mothers and periods. Only archived input
files are passed to the solver. No target, upper bound or later event follows
the input. This panel overlaps 18 states of the shorter r12 screen.
"""
from common28 import OUT, HERE, req, f, pr, storage
from types import SimpleNamespace
import argparse
import run25
import delta_run28 as delta
from day28 import NAMES, METHODS, MODEL, BINARY

REFERENCE=OUT/'runs/flow12'
EVIDENCE={'events.csv':'1aa9c4404b0826da4da38cadeeb5576338835f8911f5e12fb0e4769131d4e80f',
          'plan.json':'5b0f1823b4baded999ebaaf3504a97c221330da7534e9accc150be09cd0b5642'}


def panel(verify):
    req(all(f.sha(REFERENCE/k)==v for k,v in EVIDENCE.items()),'changed autonomous evidence')
    ref=f.read(REFERENCE/'plan.json')
    req(ref['cases']==pr.case_list(list(NAMES),12),'different day')
    logged={(r['parent'],int(r['stage'])):r for r in f.rows(REFERENCE/'events.csv')
            if r['arm']=='A' and int(r['stage'])>0}
    pr.MAIN=NAMES
    states=run25.prior.panel(12,0,False,verify)
    req(len(states)==len(logged)==300,'not all 300 states available')
    by={}
    for k,s in states.items():
        p,(i,t,cost,cust,starts,_)=pr.snapshot(k,s)
        u=s['parent'],i
        req(u not in by and u in logged,'unexpected or duplicate state')
        event=logged[u]
        f.close(event['t'],t)
        f.close(float(event['total'])-float(event['ub']),cost)
        raw=p.read_text('ascii').splitlines()
        idx=1+len(cust)
        loc={int(j):int(where)for j,where,*_ in (l.split()for l in raw[idx:idx+len(starts)])}
        h=f.digest(f.encoded([i,sorted(cust),[(j,loc[j],*[round(v,7) for v in starts[j]])
                                         for j in sorted(starts)]]))
        req(h==event['state_signature'] and event['status']=='Optimal','physical path differs '+k)
        by[u]=k
    # Each pack consists of three mothers at four separate times. The
    # method in first position rotates, without inspecting elapsed times.
    packs=[]
    for j in range(25):
        order=METHODS[j%3:]+METHODS[:j%3]
        keys=[by[NAMES[(r+j+b)%3],1+j+25*b] for b in range(4)for r in range(3)]
        packs.append([1,keys,list(order)])
    req(sorted(k for _,g,_ in packs for k in g)==sorted(states),'invalid matched schedule')
    return states,packs


def audit(home,spec,driver):
    for j,(p,g,order) in enumerate(spec['schedule']):
        for arm in order:
            batch=home/f'p{p}'/f'b{j}'/arm
            folder=batch/f.read(batch/'receipt.json')['folder']
            driver.audit_activity(folder,spec['arms'][arm],f.rows(folder/'stages.csv'))
    data={}
    for r in f.rows(home/'trials.csv'):
        data.setdefault(r['block'],{})[r['arm']]=r
    req(len(data)==300 and all(set(rs)==set(METHODS)for rs in data.values()),'unmatched events')
    for key,rs in data.items():
        if not all(z['status']=='Optimal'for z in rs.values()):
            continue  # failed solves stay in the original penalized totals
        ref,net=rs['insert'],rs['mix']
        req(all(r['input_sha']==spec['states'][key]['sha']for r in rs.values()),'changed input')
        req(all(ref[j]==net[j]for j in ('input28','nsource28','starter_tag','seed_extra','seed_base'))
            and int(net['kept'])==int(ref['kept'])+int(net['novel28'])
            and 0<=int(net['changed28'])<=int(net['novel28']),'different historical source')
        if not int(net['changed28']):
            req(ref['quote_tag']==net['quote_tag'] and (int(net['novel28']) or ref['bank28']==net['bank28'])
                and all(ref[j]==net[j] for j in ('signature','root_it','nodes','simplex','exact')),
                'unexplained change in the absence of a new quote: '+key)
    print('Stages with a new edit',sum(int(r['mix']['changed28'])>0 for r in data.values()),flush=True)


def main(a):
    driver,flags,anchor=delta.configure(SimpleNamespace(model='blocked1',kind='fixed',
                                                      methods=[*METHODS,'edit']))
    controls={m:flags[m] for m in METHODS}
    def fingerprint():
        h=anchor()
        req(h[str(pr.EXE)]==BINARY and h[controls['mix']['HP_LMODEL28']]==MODEL,'different method')
        for p in [HERE/'matched28.py',HERE/'day28.py']:
            h[str(p)]=f.sha(p)
        return h
    home=storage('runs',a.name)
    home.mkdir(parents=True,exist_ok=True)
    with f.exclusive(OUT),f.exclusive(home):
        states,schedule=panel(a.verify)
        spec=dict(kind='fixed',kernel='delta',rep=12,passes=1,arms=controls,trace=False,
                  development_only=True,positive_stages=True,limit=45,cold_flow=EVIDENCE,
                  states=states,schedule=schedule,hashes=fingerprint())
        run25.archive(spec['hashes'],a.verify)
        f.publish(home/'plan.json',f.encoded(spec),a.verify)
        print('Matched 300 development events. One pass only.',flush=True)
        if a.plan:return
        run25.fixed(home,spec,a.verify)
        audit(home,spec,driver)
        req(fingerprint()==spec['hashes'],'changed run manifest')


if __name__=='__main__':
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument('name')
    cli.add_argument('--plan',action='store_true')
    cli.add_argument('--verify',action='store_true')
    main(cli.parse_args())
