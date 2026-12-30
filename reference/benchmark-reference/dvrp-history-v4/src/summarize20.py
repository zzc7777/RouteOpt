"""Summarize autonomous runs. A stopped day never contributes as a short success."""
from pathlib import Path
import argparse,json,statistics,math,csv,collections
from statistics import mean,median
def check(x,why):
    if not x:raise ValueError(why)
def rows(p):
    with p.open(encoding='utf-8-sig',newline='') as f:return list(csv.DictReader(f))
def save(p,data):
    if p.exists():check(p.read_bytes()==data,p)
    else:p.write_bytes(data)
def ratio(t,t0):return round(100*(1-t/t0),4) if t0>0 else None
def compute(items):
    data=collections.defaultdict(lambda:collections.defaultdict(list))
    arms=list(dict.fromkeys(row['arm'] for row in items))
    refs={}
    for row in items:
        key=(row['parent'],row['arm'],int(row['repeat']))
        check(key not in refs,'duplicate run')
        refs[key]=row
        planned,solved=int(row['positive_planned']),int(row['positive_optimal'])
        check(0<=solved<=int(row['reached'])<=planned and
              int(row['complete'])==int(row['status']=='Optimal' and planned==solved and int(row['served'])==100),
              'incorrect day completion')
        check(math.isclose(float(row['total_s']),float(row['dyn_s'])+float(row['t0_s']),abs_tol=1e-7) and
              0<=float(row['total_s'])<=float(row['outer_s'])+.0001 and
              bool(str(row['distance']))==bool(int(row['complete'])),'day clock or mileage')
        data[key[0]][key[1]].append(row)
    check(len(data)>0 and all(set(r)==set(arms) for r in data.values()),'unbalanced methods')
    counts={tuple(sorted(int(d['repeat']) for d in batch)) for a in data.values() for batch in a.values()}
    check(len(counts)==1,'uneven passes')
    repeats=counts.pop()
    check(repeats==tuple(range(1,len(repeats)+1)),'bad replications')
    good=[p for p,d in data.items() if all(int(z['complete']) for v in d.values() for z in v)]
    def avg(p,m,k):return mean(float(x[k]) for x in data[p][m])
    def total(m,k):return sum(avg(p,m,k) for p in good)
    result={'parents':list(data),'repeats':len(repeats),'common':good,'groups':{},'matched':{}}
    for m in arms:
        runs=[z for d in data.values() for z in d[m]]
        batch=[avg(p,m,'outer_s') for p in good]
        group=dict(complete_runs=sum(int(z['complete']) for z in runs),runs=len(runs),
                   completed_all_repetitions=[p for p,d in data.items() if all(int(z['complete']) for z in d[m])],
                   stopped=[[z['parent'],int(z['repeat']),int(z['reached']),z['status'],float(z['outer_s'])]
                             for z in runs if not int(z['complete'])],
                   sum_all_wall_attempts_s=sum(float(z['outer_s']) for z in runs))
        result['groups'][m]=group
        if not good:continue
        group.update(median_common_wall_s=median(batch),min_common_wall_s=min(batch),max_common_wall_s=max(batch))
        for k in ['t0_s','dyn_s','total_s','outer_s','distance','positive_optimal','lp_s','heuristic_s','exact_s',
                  'nodes','cg_iterations','network_s','history_cols']:
            group['common_'+k]=total(m,k)
        if 'A' in arms:
            for k in ['dyn_s','total_s','outer_s']:
                group['vs_A_pct_'+k]=ratio(total(m,k),total('A',k))
            group['common_faster_wall_days']=sum(avg(p,m,'outer_s')<avg(p,'A','outer_s') for p in good)
            group['common_different_mileage']=sum(abs(avg(p,m,'distance')-avg(p,'A','distance'))>.0001 for p in good)
    for candidate,rule in [('FU','FH'),('FQ','FC'),('FM','FC')]:
        if not good or not {candidate,rule}.issubset(arms):continue
        comp=dict(wall_saved_pct=ratio(total(candidate,'outer_s'),total(rule,'outer_s')),
                  dynamic_saved_pct=ratio(total(candidate,'dyn_s'),total(rule,'dyn_s')),
                  dynamic_faster_days=sum(avg(p,candidate,'dyn_s')<avg(p,rule,'dyn_s') for p in good))
        if 'A' in arms:
            saved=total('A','dyn_s')-total(candidate,'dyn_s')
            delta=total(rule,'dyn_s')-total(candidate,'dyn_s')
            comp.update(dynamic_net_seconds=delta,dynamic_share_pct=round(100*delta/saved,4) if saved>0 else None)
        result['matched'][candidate+'_'+rule]=comp
    return result
def report(p,check_only=False):
    records=rows(p/'days.csv')
    result=compute(records)
    if check_only:
        check(result==json.loads((p/'summary.json').read_text(encoding='utf8')),str(p)+' summary mismatch')
    else:
        save(p/'summary.json',(json.dumps(result,indent=2,ensure_ascii=False,allow_nan=False)+'\n').encode())
    print(p.name,len(records),'runs, common complete',len(result['common']),'/',len(result['parents']))
    print('arm  complete  t0_s   dynamic_s    wall_s    median_wall_s    saved_dyn_pct    saved_wall_pct')
    for m,d in result['groups'].items():
        print(m,str(d['complete_runs'])+'/'+str(d['runs']),*[
            round(d[k],4) if d.get(k)!=None else '-' for k in ['common_t0_s','common_dyn_s','common_outer_s',
            'median_common_wall_s','vs_A_pct_dyn_s','vs_A_pct_outer_s']])
    for k,d in result['matched'].items():print(k,d)
if __name__=='__main__':
    p=argparse.ArgumentParser()
    p.add_argument('folder',type=Path,nargs='+')
    p.add_argument('--check',action='store_true')
    args=p.parse_args()
    for folder in args.folder:report(folder,args.check)
