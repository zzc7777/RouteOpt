"""Audit, outside the clock, every ordered witness in the small trace panel."""
from exchange26 import f,pr,np,req,checker
from credit26 import old_duals,ordinary,baseline,rowids
from family26 import current,validate
from exporter26 import verify as check_encoder,frame,encode
from learn26 import net_numpy
from bank26 import candidates,select
from pathlib import Path
from collections import Counter
import test25
import run25


def inspect_one(path,folder,t,params):
    req(not f.rows(folder/'trim26.csv'),'truncated repair in diagnostic')
    columns=f.rows(folder/'variants25.csv')
    scores=f.rows(folder/'values26.csv')
    req(not f.rows(folder/'offered25.csv'),'extra price pass')
    fields=path.read_text('ascii').splitlines()[0].split()
    if int(fields[6])<2 or not int(fields[9]):
        req(not scores and not columns and not int(t['net'])and not int(t['calls'])
            and not (folder/'initial25.txt').exists(),'unexpected action on first customer')
        return dict(retained=0,with_x=0,prior_extra=0,max_error=0.)
    req(int(t['seed_base'])>0 and int(t['calls'])==1,'missing initial solution')
    parts=current(path)
    plan,x,starts,cust,depot,raw,seq,orders,opts=parts
    ids=rowids(starts,cust)
    cost=checker(starts,cust,depot)
    last=old_duals(path)
    b,dispatch=baseline(parts,cost,last)
    arr=np.asarray([b[i]for i in ids])
    cat=params['HP_FAMILY26']
    maximum=0.
    budget=min(160,2*len(cust)+4)
    selected=[]
    if cat=='plan':
        req(not scores and not columns,'unexpected selection')
    else:
        req(int(t['variants'])==len(orders) and int(t['parents'])==len(raw),'maximal count mismatch')
        req([int(v['row'])for v in scores]==ids and all(v['stage']==t['stage']for v in scores),
            'output row identity')
        v=np.asarray([float(r['value']) for r in scores])
        ref=np.asarray([float(r['reference']) for r in scores])
        req(np.isfinite(v).all()and np.max(abs(ref-arr))<=1.e-6,'inconsistent baseline')
        idx={q:j for j,q in enumerate(raw)}
        u,X,E,M=encode([frame(parts,last)],[(arr,[idx[q] for q in orders])])[0]
        req(all(abs(u-float(r['unit']))<=1.e-6 for r in scores),'price scale')
        if cat=='ref':
            req(np.array_equal(ref,v),'unexpected model')
        else:
            y=net_numpy(Path(params['HP_MODEL26']))(X,E,M)
            maximum=float(np.max(abs((v-ref)/u-y*(.9 if cat=='guide' else 1.))))
            req(maximum<5.e-5,'wrong model output '+str(maximum))
        # Recompute each selected score from the deployed price, without
        # projecting through Python floats or the model a second time.
        val=dict(zip(ids,v,strict=True))
        src=list(raw)
        keep=set(orders)
        for z in columns:
            q=tuple(map(int,z['seq'].split('.')));k=int(z['start'])
            j=int(z['mother'])
            req(0<=j<len(src) and src[j]in keep,'bad parent index')
            retain=tuple(v for v in q if v!=x)
            it=iter(src[j])
            req(len(set(q))==len(q)>=2 and retain and all(i in it for i in retain),'not an ordered repair')
            req(k in starts and int(z['fresh'])==int(x in q),'unexpected vehicle or event')
            f.close(f.visit(starts[k],q,cust,depot)[0],z['cost'])
            f.close(cost(k,q)-sum(val[i]for i in q)-val.get(-k,0.),z['value'],2.e-6)
            selected.append((k,q))
        # Same standalone decoder already compared with exhaustive search.
        # Sort the actual keys exactly as in the solver to break ties.
        ordered=plan,x,dict(sorted(starts.items())),dict(sorted(cust.items())),depot,raw,seq,orders,opts
        pool,=candidates(ordered,cost,ids,[v])
        expected=select(pool,ordinary(starts,cust,cost,plan+dispatch),cost,budget)
        req(selected==expected,'different order repair or selection: '+str([r for r in selected if r not in expected][:2]))
    req(len(set(selected))==len(selected)==int(t['kept'])==int(t['seed_extra'])<=budget,
        'different number of accepted orders')
    before=[r for r in plan if len(r[1])>=2 and r not in dispatch]
    allroutes=dispatch+selected+before
    supplied=[tuple(map(int,row.split())) for row in (folder/'initial25.txt').read_text('ascii').splitlines()]
    req(len(set(allroutes))==len(allroutes) and len(dispatch)==int(t['seed_base'])
        and [(k,*q)for k,q in allroutes]==supplied,'startup differs from verified routes')
    test25.basis_trace(folder,t,supplied[:len(dispatch)+len(selected)],columns,starts,cust,depot)
    return dict(retained=len(selected),with_x=sum(x in q for k,q in selected),
                prior_extra=len(before),max_error=maximum)


def remove(path,channel):
    lines=path.read_text('ascii').splitlines()
    h=lines[0].split()
    n,m,p,k,q=map(int,h[6:11])
    req(k>0 and q>0,'need history for suppression test')
    i=n+m+p+2
    if channel=='pool':
        del lines[i:i+k]
        h[9]='0'
    elif channel=='duals':
        del lines[i+k:i+k+q]
        h[10]='0'
    else:raise ValueError(channel)
    lines[0]=' '.join(h)
    return ('\n'.join(lines)+'\n').encode('ascii')


def replay(home,plan,verify):
    check_encoder();validate()
    req(plan['passes']==1,'trace needs one pass')
    summary=[];sig=f.sha(home/'plan.json')
    for i,(p,keys,methods)in enumerate(plan['schedule']):
        key,=keys
        path,state=pr.snapshot(key,plan['states'][key])
        refs={}
        for m in methods:
            env=plan['arms'][m]
            if not verify:pr.available()
            parent=home/'witness'/key/m
            d,rows,receipt=pr.trial(parent,[key,m],sig,path,env,'replay',verify)
            t,=run25.method_check(d,env,rows)
            z,=rows
            f.inspect(z,state,env['HP_METHOD'],refs)
            req(z['status']=='Optimal','unproven witness')
            if 'HP_FAMILY26' in env:
                res=inspect_one(path,d,t,env)
                summary.append(dict(key=key,arm=m,objective=float(z['ub']),**res))
            elif t:test25.audit(path,d,t)
        if not i:
            m=next(j for j in methods if 'HP_FAMILY26' in plan['arms'][j]
                   and plan['arms'][j]['HP_EDIT25']=='net')
            env=plan['arms'][m]
            for fault in ('pool','duals'):
                sub=home/'fallback'/fault
                f.publish(sub/'input.dat',remove(path,fault),verify)
                if not verify:pr.available()
                d,rows,r=pr.trial(sub/'trial',[key,m,fault],sig,sub/'input.dat',env,'replay',verify)
                t,=run25.method_check(d,env,rows)
                z,=rows
                f.inspect(z,state,env['HP_METHOD'],refs)
                req(z['status']=='Optimal' and not any(int(t[k])for k in ('net','calls','seed_base','offered'))
                    and not f.rows(d/'values26.csv')and not f.rows(d/'variants25.csv')
                    and not (d/'initial25.txt').exists(),'missing-history fallback')
        print('checked',key,flush=True)
    f.publish(home/'witness.csv',f.table(summary),verify)
    print('Verified edits',sum(r['retained']for r in summary),'with event',sum(r['with_x']for r in summary),
          'maximum scaled model difference',max(t['max_error']for t in summary),'fallback pool/duals OK')
