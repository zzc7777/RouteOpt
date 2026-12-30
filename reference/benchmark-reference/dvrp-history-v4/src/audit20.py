"""Independent chronological verification of day logs, adapted from full18.recorded."""
from pathlib import Path
import sys,re,json,collections,math,argparse,statistics
from run20 import f,jobdir,root,flags as source_flags
from full18 import require,close,distance,visit
def parse(log):
    lines=collections.defaultdict(list)
    with log.open('rt',encoding='utf-8',errors='replace') as fp:
        for line in fp:
            kind=line.split(' ',1)[0]
            if kind in {'CONFIG','RUN','STAGE','SOLVE','START','ADVANCE','ROUTE','SUMMARY','WALL'}:
                lines[kind].append(dict(re.findall(r'\b(\w+)=(\S+)',line)))
    return lines
def verify(place,case,arm,flags,limit,outer,exitcode,base=False):
    cap,points,times=f.instance(Path(case['file']))
    depot=(*points[0][:2],points[0][4])
    log=parse(place/'log.txt')
    zs=f.rows(place/'stages.csv')
    end,=log['SUMMARY']
    run,=log['RUN']
    config,=log['CONFIG']
    wall,=log['WALL']
    complete=int(end['complete']=='true')
    require(config['solver']=='"CPLEX"' and config['profile']=='"aligned"' and
            run['search_cutoff']=='NA' and float(run['stage_seconds'])==limit,'profile')
    require(0<len(zs)<=len(times) and len(zs)==int(end['solve_calls'])==len(log['STAGE'])==len(log['SOLVE'])
            and (not complete or len(zs)==len(times)) and len(log['ADVANCE'])==len(zs)-1+complete,'truncated day')
    stops={3:['Infeasible'],4:['TimeLimit'],5:['NodeLimit','ResourceLimit','IterationLimit']}
    require((complete and exitcode==0 and end['status']=='Completed' and zs[-1]['status']=='Optimal') or
            (not complete and zs[-1]['status']==end['bp_status'] and end['bp_status'] in stops.get(exitcode,[])), 'exit')
    require(math.isfinite(outer) and 0<=float(end['seconds'])<=float(wall['seconds'])+1.e-4<=outer+.005,'outer clock')
    starts_log,ordered=collections.defaultdict(list),collections.defaultdict(list)
    for row in log['START']:starts_log[int(row['stage'])].append(row)
    for row in log['ROUTE']:
        i=int(row['stage'])
        require(0<=i<len(zs) and (row['executed']=='true')==(zs[i]['status']=='Optimal'),'execution')
        if row['executed']=='true':ordered[i].append((int(row['start']),tuple(json.loads(row['customers']))))
    require(set(starts_log)==set(range(len(zs))),'missing starts')
    plans,previously,seen={},set(),set()
    states=[]
    cumulative=0.
    for i,z in enumerate(zs):
        t=times[i]
        starts,prefix,done,busy,fixed={0:(*depot[:2],t,cap)},{},set(),set(),0.
        locations={0:0}
        for k,path in plans.items():
            for length,(j,arrival,finish,left) in enumerate(path,1):
                if not j:
                    fixed+=max(arrival-t,0.)
                    break
                same=abs(finish-t)<=8*sys.float_info.epsilon*max(t,finish,1.)
                if finish<t or same:
                    done.add(j)
                    if j in previously or not same:continue
                    finish=t
                else:busy.add(j)
                prefix[k]=length
                locations[k]=j
                starts[k]=(*points[j][:2],finish,left)
                fixed+=max(arrival-t,0.)
                break
        require(previously<=done and not done & busy,'invalid event order')
        previously=done
        cust={j:v[:6] for j,v in points.items() if j and v[-1]<=t and j not in done|busy}
        stage=log['STAGE'][i]
        solve=log['SOLVE'][i]
        require(int(stage['id'])==i==int(solve['stage']) and solve['status']==z['status']
                and (solve['executed']=='true')==(z['status']=='Optimal') and
                sorted(json.loads(stage['customers']))==sorted(cust) and int(stage['external_starts'])==len(starts)-1,
                f'wrong input/acceptance at {i}')
        close(t,stage['time'])
        close(fixed,stage['fixed_cost'])
        if i+1<len(times):close(times[i+1],stage['next_event'])
        else:require(stage['next_event']=='NA','hidden extra event')
        require(sorted(int(v['key']) for v in starts_log[i])==sorted(starts),'origins')
        for v in starts_log[i]:
            k=int(v['key'])
            require(locations[k]==int(v['customer']),'commitment')
            for fld,q in zip(('x','y','time','remaining_capacity'),starts[k]):close(v[fld],q)
        state=i,t,fixed,cust,starts,depot
        method=flags['HP_METHOD']
        require(z['chosen']==(method if i else 'cold') and int(z['fresh'])==(len(set(cust)-seen) if i else 0)
                and (i==len(zs)-1 or z['status']=='Optimal'),f'bad prior at {i}')
        f.inspect(z,state,method,{})
        states.append((f.digest(f.encoded([i,sorted(cust),[(k,locations[k],*[round(x,7) for x in starts[k]])
                      for k in sorted(starts)]])),z))
        if not base:
            if i:
                prev=zs[i-1]
                close(z['prior_t20'],prev['t'])
                require(z['oldpool']==prev['newpool'] and z['prior_n20']==prev['n'] and
                        int(z['prior_routes20'])==(0 if arm=='A' else len(f.routes(prev))),'history chain')
            if i==0 or arm=='A':
                require(all(float(z[k])==0 for k in ('actions20','network20','early20','later20','oldpool','addH','addD')),'cold parity')
            if flags.get('HP_MODE18')!='net':require(float(z['network20'])==0,'network contamination')
            elif int(z['actions20'])>0:require(float(z['network20'])>0,'no score for candidates')
        seen=set(cust)
        if z['status']=='Optimal':
            require(sorted(ordered[i])==f.routes(z),'unverified dispatch')
            for k,seq in ordered[i]:
                _,path=visit(starts[k],seq,cust,depot)
                if k:plans[k]=plans[k][:prefix[k]]+path
                else:plans[len(plans)+1]=path
            advance=log['ADVANCE'][i]
            require(int(advance['stage'])==i and advance['operation']==('event' if i+1<len(times) else 'finish'),'advance')
            close(advance['from'],t)
            if i+1<len(times):close(advance['to'],times[i+1])
            cumulative+=float(advance['distance'])
            close(advance['cumulative'],cumulative)
        else:require(not ordered[i],'dispatch after stop')
    close(end['actual_distance'],cumulative)
    if complete:
        served=[j for path in plans.values() for j,*_ in path if j]
        require(sorted(served)==list(range(1,101)) and int(end['served'])==100 and
                all(path[-1][0]==0 for path in plans.values()),'coverage/return')
        travel=0.
        for path in plans.values():
            pos=points[0]
            for j,*_ in path:
                travel+=distance(pos,points[j])
                pos=points[j]
        close(end['actual_distance'],travel)
    pos=zs[1:]
    def total(k):return sum(float(z[k]) for z in pos)
    def count(k):return sum(float(z[k])>0 for z in pos)
    dyn=total('seconds')
    initial=float(zs[0]['seconds'])
    require(initial+dyn<=float(end['seconds'])+1.e-4,'stage sum exceeds simulation')
    rec=dict(parent=case['parent'],arm=arm,initial_n=int(zs[0]['n']),positive_planned=len(times)-1,reached=len(pos),
             positive_optimal=sum(z['status']=='Optimal' for z in pos),status=zs[-1]['status'],complete=complete,
             served=int(end['served']),distance=round(cumulative,6) if complete else '',
             vehicles=int(end['vehicles']) if complete else '',t0_s=initial,dyn_s=dyn,total_s=initial+dyn,
             sim_s=float(end['seconds']),outer_s=outer,
             largest_positive_s=max([float(z['seconds']) for z in pos],default=0.),
             largest_at=max(range(1,len(zs)),key=lambda i:float(zs[i]['seconds']),default=''),
             max_n=max(int(z['n']) for z in zs),nodes=int(total('nodes')),cg_iterations=int(total('it')),
             lp_s=total('lp'),heuristic_s=total('light_s')+total('heavy_s'),exact_s=total('exact_s'),
             exact_calls=int(total('exact')),history_cols=int(total('addH')+total('addD')),old_pools=count('oldpool'))
    if not base:
        rec.update(network_calls=count('network20'),network_s=total('network20'),
                   input_sequences=count('actions20'),early=int(total('early20')),later=int(total('later20')))
    return rec,states
def run(out,partial=False,produce=True):
    plan=f.read(out/'plan.json')
    days=[]
    evidence=collections.defaultdict(dict)
    require(len(plan['schedule'])==len(set(map(tuple,plan['schedule']))),'duplicate jobs')
    require(plan['panel'] in {'dev','examples','pilot'} and plan['args']==
            ['--profile','aligned','--resource-mode','full','--stage-seconds',str(plan['limit'])],'unexpected panel or arguments')
    flags=source_flags()
    for arm,env in plan['arms'].items():
        orig=dict(env)
        if 'HP_MODEL18' in orig:
            require(f.sha(flags[arm]['HP_MODEL18'])==plan['files'][orig['HP_MODEL18']],'model mismatch')
            orig['HP_MODEL18']=flags[arm]['HP_MODEL18']
        require(orig==flags[arm],'arm mismatch')
    for k,m,r in plan['schedule']:
        target=jobdir(out,k,m,r)
        if partial and not (target/'receipt.json').exists():continue
        rec=f.read(target/'receipt.json')
        case=plan['cases'][k]
        place=target/rec['dir']
        require(k.isidentifier() and isinstance(r,int) and 1<=r<=4 and m in plan['arms'],'unknown job')
        path=out/'inputs'/(k+'_d100_r01.txt') if plan['panel']=='pilot' else root/f.EVENT/(k+'_r%02d.txt'%plan['rep'])
        require(re.fullmatch('[0-9a-f]{12}',rec['dir']) and rec['key']==[k,m,r] and
                rec['input']==case['sha']==f.sha(path) and rec['args']==[plan['exe'],case['file'],*plan['args']]
                and set(rec['files'])=={'log.txt','stages.csv'} and
                all(f.sha(place/p)==h for p,h in rec['files'].items()),'receipt '+str(target))
        day,states=verify(place,dict(case,file=str(path)),m,plan['arms'][m],plan['limit'],rec['outer'],rec['exit'])
        day.update(repeat=r,**rec['host'])
        evidence[k,r][m]=states
        days.append(day)
    comparisons=[]
    for (k,r),arms in evidence.items():
        refs={}
        for name,states in arms.items():
            for sig,z in states:
                if z['status']=='Optimal':
                    close(z['ub'],refs.setdefault(sig,z['ub']),.0002)
            for ref in ('A',{'FU':'FH','FQ':'FC','FM':'FC'}.get(name)):
                if ref not in arms or name==ref:continue
                same=plans=changed=shared=0
                first=divergence=cost=seq_ref=seq_other=None
                for (sig,z),(a,u) in zip(states,arms[ref]):
                    if sig==a:
                        same+=1
                        if z['status']==u['status']=='Optimal':
                            shared+=1
                            if f.routes(z)!=f.routes(u):
                                plans+=1
                                if divergence is None:
                                    divergence=int(z['stage'])
                                    cost=round(float(z['ub']),6)
                                    seq_ref=sorted(set(f.routes(u))-set(f.routes(z)))
                                    seq_other=sorted(set(f.routes(z))-set(f.routes(u)))
                    else:
                        changed+=1
                        if first is None:first=int(z['stage'])
                comparisons.append(dict(parent=k,repeat=r,reference=ref,method=name,common_inputs=same,shared_optima=shared,
                    distinct_plans_on_common=plans,different_inputs=changed,first_different_input=first,
                    first_tied_route_change=divergence,tied_cost=cost,ref_routes=seq_ref,other_routes=seq_other))
    if produce and not partial:
        f.publish(out/'days.csv',f.table(days))
        if comparisons:f.publish(out/'input_overlap.csv',f.table(comparisons))
    return days,comparisons
if __name__=='__main__':
    ap=argparse.ArgumentParser()
    ap.add_argument('out',type=Path)
    ap.add_argument('--partial',action='store_true')
    a=ap.parse_args()
    days,cs=run(a.out.resolve(),a.partial)
    print('verified',len(days),'complete',sum(z['complete'] for z in days))
    for d in days:
        print(d['repeat'],d['parent'],d['arm'],d['status'],d['reached'],
              'dyn',round(d['dyn_s'],3),'wall',round(d['outer_s'],3),'distance',d['distance'],
              'calls',d['network_calls'],'mem',d['peak_sample_mb'])
