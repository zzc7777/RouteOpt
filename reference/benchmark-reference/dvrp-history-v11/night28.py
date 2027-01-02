"""Time-budgeted extension of validate28. No change to the pinned fixed protocol.

One serial solver. Fixed pairs first, then complete trajectories. A time limit
inside a trajectory remains a failure. The overnight clock can only prevent
the next process from starting. A command never restarts a receipted process.
"""
import argparse
from collections import defaultdict
from datetime import datetime
import json
import math
from pathlib import Path
import sys
import time

import validate28 as fixed

ARMS = fixed.ARMS
PARENTS = ('c107','r209','rc107','c207','r109','rc207','r107','r207')
HALF = ('r107','r207')
PANELS = (fixed.REPS, (*range(17,21), *range(1,12)))
BUDGET = 10*3600
MARGIN = 300
FULL = fixed.OUT/'runs'/fixed.FULL
NIGHT = fixed.OUT/'runs/night28'
need = fixed.need


def agenda():
    """Six rotating mothers plus two representative half-disclosure checks."""
    groups = []
    r=0
    for panel in PANELS:
        for j in range(len(panel)):
            for pos in range(6):
                i = (pos+r) % 6
                rep = panel[(j+2*i) % len(panel)]
                lead = (r+i) % 3
                step = -1 if r%2 else 1
                order = tuple(ARMS[(lead+step*k)%3] for k in range(3))
                groups.append((PARENTS[i],rep,order))
            if r==0:
                # Both static 50-customer starts are identical across versions
                # of their own mother. Never repeat a pre-disclosure timeout 20x.
                groups.extend([(HALF[0],12,ARMS[::-1]),(HALF[1],12,ARMS[1:]+ARMS[:1])])
            r+=1
    need(len(groups)==len({(p,k) for p,k,_ in groups})==122,'母本与披露版本不完整')
    return groups


class Pause(Exception):
    pass


class Window:
    def __init__(self, requests, seconds=BUDGET):
        self.path = requests
        self.marker = self.size()
        self.deadline = time.monotonic()+seconds
        self.end = time.time()+seconds

    def size(self):
        return self.path.stat().st_size if self.path.is_file() else 0

    def check(self):
        if self.size()!=self.marker:
            raise Pause('收到暂停请求')
        if min(self.deadline-time.monotonic(),self.end-time.time())<=MARGIN:
            raise Pause('剩余预算不足五分钟')


def stats(rows):
    """Do not count a missing peer as an algorithm failure or a short day as fast."""
    groups = defaultdict(dict)
    for r in rows:
        g = groups[r['case']]
        need(r['arm'] in ARMS and r['arm'] not in g,'重复或未知方法')
        g[r['arm']] = r
    paired = [g for g in groups.values() if len(g)==3]
    good = [g for g in paired if all(int(g[m]['complete']) for m in ARMS)]
    out = dict(runs=len(rows),paired=len(paired),common=len(good),arms={})
    for m in ARMS:
        def total(key):
            return math.fsum(float(g[m][key]) for g in good)
        t = dict(complete=sum(int(g[m]['complete']) for g in paired),
                 lost=sum(int(g[m]['complete'])<int(g['A']['complete']) for g in paired),
                 gained=sum(int(g[m]['complete'])>int(g['A']['complete']) for g in paired))
        for k in ('dyn_s','total_s','distance'):
            den=math.fsum(float(g['A'][k]) for g in good)
            t[k]=total(k) if good else None
            t['saving_'+k]=1-t[k]/den if den else None
        out['arms'][m]=t
    return out


def summary(rows):
    return dict(all=stats(rows),
                matched=stats([r for r in rows if r['parent'] in fixed.ORDER and int(r['rep']) in fixed.REPS]),
                full_disclosure=stats([r for r in rows if r['parent'] not in HALF]),
                half_disclosure=stats([r for r in rows if r['parent'] in HALF]),
                by_parent={p:stats([r for r in rows if r['parent']==p]) for p in PARENTS})


def show(home):
    if not (home/'plan.json').is_file():
        return
    plan=json.loads((home/'plan.json').read_bytes())
    n=len(plan['groups'])
    rows=fixed.read_csv(home/'days.csv') if (home/'days.csv').exists() else []
    result=stats(rows)
    print(f'连续求解已核验 {len(rows)}/{3*n} 条，三方法配齐 {result["paired"]}/{n} 组，'
          f'共同走完 {result["common"]} 组。尚未配齐的组不计入比较。')
    if result['paired']:
        for m,t in result['arms'].items():
            extra=''
            if t['saving_dyn_s'] is not None:
                extra=(f'  共同完成组动态 {t["dyn_s"]:.2f} s，节时 {t["saving_dyn_s"]:.2%}，'
                       f'实际里程 {t["distance"]:.1f}')
            print(f'{fixed.LABEL[m]}  完成 {t["complete"]}/{result["paired"]} 组{extra}')
    print('连续实验目录',home)
    if (home/'run.log').is_file():
        logs=(home/'run.log').read_text(encoding='utf-8',errors='replace').splitlines()
        if logs:print('最近记录',logs[-1])


def configuration(home,base,smoke,verify,pr,f,run25,night_day):
    import day28
    import direct_run28
    fields,method=run25.E,run25.method_check
    try:
        flags,signature=day28.config()
    finally:
        # delta.configure extends the CSV schema and compiles an in-memory
        # validator. Start the fixed run with the two original definitions.
        run25.E,run25.method_check=fields,method
    need(pr is night_day.pr and pr.WORK==fixed.OUT and home.resolve()==home and
         base.resolve()==base,'研究目录或运行环境不一致')
    raw=f.read(base/'plan.json')
    need(raw['arms']=={m:{k:z for k,z in a.items() if k!='HP_DAY20'} for m,a in flags.items()}
         and raw['development_only'] and raw['smoke']==smoke and raw['passes']==2 and raw['limit']==45
         and len(raw['states'])==(6 if smoke else 2846),'回放方法或清单不符')
    groups=agenda() if not smoke else [('c107',12,ARMS),('c207',12,ARMS[::-1])]
    cases={}
    by_rep=defaultdict(list)
    for p,r,_ in groups:by_rep[r].append(p)
    mothers={}
    for r,parents in by_rep.items():
        for p,case in pr.case_list(parents,r).items():
            need(pr.SPLIT[p]=='val' and case['planned']==(50 if p in HALF else 100)
                 and mothers.setdefault(p,case['static_id'])==case['static_id'],'开发分组错误')
            cases[f'{p}_r{r:02d}']=case
    need(len(set(mothers.values()))==len(mothers),'重复母本')
    hashes=signature()
    for file in [__file__,fixed.__file__,night_day.__file__,night_day.day.__file__,
                 night_day.day.audit20.__file__,pr.__file__,f.__file__,direct_run28.__file__]:
        q=Path(file).resolve()
        hashes[str(q)]=f.sha(q)
    spec=dict(development_only=True,kind='day',limit=45,smoke=smoke,arms=flags,cases=cases,
              groups=[[f'{p}_r{r:02d}',list(order)] for p,r,order in groups],hashes=hashes,
              fixed_plan=f.sha(base/'plan.json'),seconds=BUDGET,margin=MARGIN)
    run25.archive(hashes,verify)
    f.publish(home/'plan.json',f.encoded(spec),verify)
    return spec


def one(dest,tag,case,m,arm,signature,verify,night_day,f,objectives):
    from direct_run28 import audit_activity
    p=case['parent']
    need(f.sha(Path(case['file']))==case['sha'],'输入文件发生改变')
    rec,events=night_day.day_run(dest,[case['replicate'],p,m],signature,case,arm,verify)
    folder=dest/f.read(dest/'receipt.json')['folder']
    edits=audit_activity(folder,arm,[z for _,z in events])
    need(len(events)==int(rec['reached'])+1 and int(rec['initial_n'])==100-case['planned'],
         '轨迹长度或初始顾客数错误')
    proof=[]
    for j,((state,z),t) in enumerate(zip(events,edits,strict=True)):
        need(j==int(z['stage']) and (j or state==objectives.setdefault('initial',state)),'初始或时序不符')
        if z['status']=='Optimal':
            f.close(z['ub'],objectives.setdefault(state,z['ub']))
        new,added,net,skipped,blocked=(int(t[k]) if t else 0
            for k in ('novel28','changed28','net','skip28','ncut28'))
        need(0<=skipped<=blocked and 0<=added<=new<=2*(blocked-skipped) and
             (not (net or new or added) or (j and m=='mix')),'神经修改计数错误')
        proof.append(dict(stage=j,state=state,status=z['status'],bp=z['bp'],copy=z['copy'],
                          called=net,new=new,added=added,infer=float(t['infer']) if t else 0.))
    positive=proof[1:]
    f.close(rec['dyn_s'],math.fsum(float(t['bp'])+float(t['copy']) for t in positive))
    rec.update(case=tag,net_calls=sum(e['called'] for e in positive),net_s=math.fsum(e['infer']for e in positive),
               novel=sum(e['new']for e in positive),sent=sum(e['added']for e in positive),
               affected=sum(e['added']>0 for e in positive))
    f.publish(dest/'evidence.csv',f.table(proof),verify)
    return rec


def run(mode,smoke=False,seconds=BUDGET):
    base=fixed.OUT/'runs'/fixed.SMOKE if smoke else FULL
    home=fixed.OUT/'runs/nightpair28' if smoke else NIGHT
    if mode=='status':
        fixed.status(base)
        show(home)
        return
    verify=mode=='night-verify'
    plan_only=mode=='night-plan'
    watch=Window(base/'requests.txt',seconds)
    from common28 import pr,f
    import run25
    sys.path.insert(0,str(fixed.HERE.parent/'dvrp-history-v6'))
    import night_day
    pr.WORK=fixed.OUT
    need(mode in ('night','night-plan','night-verify','smoke-pause') and
         (mode!='smoke-pause' or smoke),'未知的运行模式')
    need(base.resolve()==base and home.resolve()==home,'意外的输出位置')
    need((base/'plan.json').is_file(),'请先执行 run-ai28.cmd plan 锁定固定回放。')
    if verify:need((home/'plan.json').is_file(),'未锁定夜间计划')
    home.mkdir(parents=True,exist_ok=True)

    def log(text):
        line=datetime.now().strftime('[%Y-%m-%d %H:%M:%S] ')+text
        print(line,flush=True)
        with (home/'run.log').open('a',encoding='utf-8')as out:
            print(line,file=out)

    before,available,fields,validator=pr.interrupted,pr.available,run25.E,run25.method_check
    def check():
        before()
        watch.check()
    def ready():
        while True:
            check()
            try:
                return available()
            except RuntimeError as error:
                if not str(error).startswith('Host busy.'):raise
                log('主机仍在忙，继续等待。等待占用本次预算。')

    with f.exclusive(home):
        try:
            if not (verify or plan_only):
                pr.interrupted,pr.available=check,ready
                log('本次夜间预算至 '+datetime.fromtimestamp(watch.end).strftime('%Y-%m-%d %H:%M:%S')+
                    '。剩余不足五分钟不再开新任务。另开 CMD 用 run-ai28.cmd status 或 stop。')
                check()
            with f.exclusive(fixed.OUT):
                spec=configuration(home,base,smoke,verify,pr,f,run25,night_day)
            n=len(spec['groups'])
            log(f'仅限开发验证。先做双遍固定回放，再做至多 {n} 组连续轨迹，各三种方法。')
            if plan_only:
                fixed.run(base,'plan')
                log('计划和程序核对完成，没有启动求解器。')
                return
            if verify and not (base/'breakdown.csv').exists():
                need(not (home/'days.csv').exists(),'已有连续记录但缺少主回放')
                log('固定回放尚未完成。计划已核验，未核验未配齐的固定回放。')
                return
            if not verify:check()
            log('核查固定回放，已有完整回执会复用。')
            fixed.run(base,'verify' if verify or (base/'breakdown.csv').is_file() else 'run')
            if not verify:check()
            need((base/'breakdown.csv').is_file(),'固定回放未正常收齐')
            with f.exclusive(fixed.OUT):
                need(f.sha(base/'plan.json')==spec['fixed_plan'],'固定清单已改变')
                signature=f.sha(home/'plan.json')
                rows=[]
                gap=False
                log('开始复核连续轨迹。' if verify else '开始连续求解。每种方法独立从时刻零推进。')
                for index,(tag,order) in enumerate(spec['groups'],1):
                    objectives={}
                    for m in order:
                        dest=home/'p1'/tag/m
                        exists=(dest/'receipt.json').is_file()
                        if verify and not exists:
                            gap=True
                            continue
                        need(not gap,'已有回执并非连续前缀')
                        if not verify:check()
                        if not exists:
                            ready()
                            check()
                            log(f'第 {index}/{n} 组 {tag} {fixed.LABEL[m]} 开始')
                        rec=one(dest,tag,spec['cases'][tag],m,spec['arms'][m],signature,verify,
                                night_day,f,objectives)
                        rows.append(rec)
                        if not exists:
                            pr.write(home/'days.csv',f.table(rows))
                            pr.write(home/'summary.json',f.encoded(summary(rows)))
                            log(f'{len(rows)}/{3*n} {tag} {m} {rec["status"]}，'
                                f'到达 {rec["reached"]}/{rec["positive_planned"]}，'
                                f'动态 {rec["dyn_s"]:.3f} 秒')
                            if mode=='smoke-pause':raise Pause('接续测试暂停')
                if rows:
                    for filename,data in [('days.csv',f.table(rows)),('summary.json',f.encoded(summary(rows)))]:
                        if verify:f.publish(home/filename,data,True)
                        else:pr.write(home/filename,data)
                need(all(f.sha(Path(k))==sha for k,sha in spec['hashes'].items()),'实验期间程序发生变化')
                log(f'已核验 {len(rows)}/{3*n} 条连续记录。'+('其余尚未启动。' if gap else '全部计划已结束。'))
            show(home)
        except Pause as why:
            log(f'{why}。已完成的回执保留，继续时执行 run-ai28.cmd night。')
            show(home)
        except Exception as error:
            log(f'核查或运行中断。{error}')
            raise
        finally:
            pr.interrupted,pr.available=before,available
            run25.E,run25.method_check=fields,validator


if __name__=='__main__':
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument('action',choices=['night','night-plan','status','night-verify','smoke-pause'],type=str.lower)
    cli.add_argument('--smoke',action='store_true',help='only the isolated two-case restart test')
    args=cli.parse_args()
    run(args.action,args.smoke)
