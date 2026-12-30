"""Coverage-first summaries. Closed waves and partial waves use different headings."""
from collections import defaultdict,Counter
from statistics import mean,median
from pathlib import Path
import math
import core21 as c
f=c.f
def pct(b,t):
    return 100*(1-t/b) if b>0 else None
def display(s,n=2):
    return '—' if s is None else f'{s:.{n}f}'
def comparison(rows,passes,arms):
    grouped=defaultdict(dict)
    for z in rows:
        k=z['parent'];m=z['arm'];run=int(z['repeat'])
        if m in arms and run<=passes:
            f.require((run,m) not in grouped[k],'duplicate trajectory')
            grouped[k][run,m]=z
    paired=[k for k,x in grouped.items() if len(x)==passes*len(arms)]
    good=sorted(k for k in paired if all(int(z['complete']) for z in grouped[k].values()))
    def avg(k,m,key):
        return mean(float(grouped[k][t,m][key]) for t in range(1,passes+1))
    sizes={m:sum(all(int(grouped[k][t,m]['complete']) for t in range(1,passes+1)) for k in paired) for m in arms}
    secs={m:{a:sum(avg(k,m,field) for k in good) for a,field in [('wall','outer_s'),('dynamic','dyn_s'),
            ('initial','t0_s'),('distance','distance')]} for m in arms}
    a,h,u=(secs[k]['dynamic'] for k in ('A','FH','FU'))
    omitted=[]
    if len(good)>1:
        for k in good:omitted.append((k,pct(a-avg(k,'A','dyn_s'),u-avg(k,'FU','dyn_s'))))
    return dict(paired=len(paired),paired_names=sorted(paired),common=good,completion=sizes,passes=passes,seconds=secs,
        save_dynamic_pct=pct(a,u),save_wall_pct=pct(secs['A']['wall'],secs['FU']['wall']),
        vs_rule_pct=pct(h,u),vs_strong_pct=pct(secs['FG']['dynamic'],u) if 'FG' in arms else None,
        increment_share_pct=100*(h-u)/(a-u) if a>u else None,
        faster_than_A=sum(avg(k,'A','dyn_s')>avg(k,'FU','dyn_s') for k in good),
        faster_than_FH=sum(avg(k,'FH','dyn_s')>avg(k,'FU','dyn_s') for k in good),
        distances_differ=sum(abs(avg(k,'A','distance')-avg(k,'FU','distance'))>1.e-5 for k in good),
        leave_one_out_pct=omitted,
        median_FU_wall=median([avg(k,'FU','outer_s') for k in good]) if good else None)
def replay_summary(rows,passes,arms):
    groups=defaultdict(dict)
    for z in rows:
        if int(z['repeat'])>passes:continue
        key=(z['parent'],z['stage'])
        i=int(z['repeat']),z['arm']
        f.require(i not in groups[key],'repeated state')
        groups[key][i]=z
    full={k:u for k,u in groups.items() if len(u)==passes*len(arms)}
    score=defaultdict(float)
    by_parent=defaultdict(lambda:defaultdict(float))
    solved=Counter()
    unproved=[]
    same=0
    for key,runs in full.items():
        f.require(len({z['input_sha'] for z in runs.values()})==1,'different snapshot')
        status={m:all(runs[r,m]['status']=='Optimal' for r in range(1,passes+1)) for m in arms}
        same+=int(all(status.values()))
        for m in arms:
            v=mean(float(runs[r,m]['score45']) for r in range(1,passes+1))
            score[m]+=v
            by_parent[key[0]][m]+=v
            solved[m]+=int(status[m])
            if status['A'] and not status[m]:unproved.append([*key,m])
    a,h,u=score['A'],score['FH'],score['FU']
    return dict(states=len(full),all_optimal=same,seconds=dict(score),solved=dict(solved),loss_vs_A=unproved,
                vs_A_pct=pct(a,u),vs_FH_pct=pct(h,u),vs_FG_pct=pct(score['FG'],u),
                vs_FX_pct=pct(score['FX'],u),share_pct=(100*(h-u)/(a-u) if a>u else None),
                parents={k:dict(t) for k,t in by_parent.items()})
def persist(out,plan,days,records,tests,errors,why):
    for name,zs in [('days',days),('record',records),('replay',tests),('exceptions',errors)]:
        if zs:c.write(out/(name+'.csv'),f.table(zs))
    summary=dict(protocol=21,updated=c.pretty(),state=why,trajectories=len(days),errors=len(errors),panels={})
    doc=['# 百客户动态求解夜间实验','',f"更新时间 {summary['updated']} · {why}",'',
         'A 关闭历史复用，FH 用规则选序列，FU 用网络选序列，FG 为强历史规则。只在四组全程证优并返场的同一批轨迹上加总时间。单阶段限 45 秒，提前停止另计。','',
         '## 连续求解','',
         '| 组别 | 遍次 | 四组已测 / 计划 | 四组共同完成 | 各组完成 A / FH / FU / FG | A 动态秒 | FH 动态秒 | FU 动态秒 | FG 动态秒 | FU 对 A 节时 | FU 对 FH 节时 | FU 对 FG 节时 |',
         '|---|---|---:|---:|---|---:|---:|---:|---:|---:|---:|---:|']
    for lab,cases in plan['panels'].items():
        z=[t for t in days if t['panel']==lab]
        if not z:continue
        unit=dict(planned=len(cases),attempts=len(z),stops=sum(1-int(t['complete']) for t in z))
        summary['panels'][lab]=unit
        for n in (1,2):
            if not any(int(t['repeat'])==n for t in z):continue
            v=comparison(z,n,c.ARMS)
            v['closed']=v['paired']==len(cases)
            unit['first' if n==1 else 'paired']=v
            if n==2:unit['second']=comparison([dict(t,repeat=1) for t in z if int(t['repeat'])==2],1,c.ARMS)
            mode=('首遍' if n==1 else '两遍均值')+('' if v['closed'] else '，未齐')
            values=' | '.join(display(v['seconds'][m]['dynamic'] if v['common'] else None) for m in c.ARMS)
            rel=' | '.join(display(v[k])+'%' if v[k]!=None else '—' for k in ('save_dynamic_pct','vs_rule_pct','vs_strong_pct'))
            counts=' / '.join(str(v['completion'][m]) for m in c.ARMS)
            doc.append(f"| {lab} | {mode} | {v['paired']} / {len(cases)} | {len(v['common'])} | {counts} | {values} | {rel} |")
    doc+=['','prior 为已接触的 24 个历史测试母本，dev 为 8 个开发母本，末两位为披露编号。未齐行只覆盖已经测齐的对子。初始求解、实际进程耗时和距离见 days.csv。重复披露不增加独立母本数。','']
    if records:
        reached=sum(int(d['reached']) for d in records)
        nvalid=sum(int(d['complete']) for d in records)
        doc.extend(['## 固定状态回放','',f'基准录制 {len(records)} / 24，完整录制 {nvalid} 条，实际到达 {reached} 个正时刻。FX 为保留历史候选、屏蔽显式历史数值特征后重训的网络。相同输入上未证优计 45 秒，未到达的状态不补零。',''])
        stats={}
        for p in (1,2):
            if not any(int(z['repeat'])==p for z in tests):continue
            report=replay_summary(tests,p,plan['replay'])
            report['closed']=len(records)==24 and report['states']==reached
            stats[str(p)]=report
            doc.append(('首遍' if p==1 else '两遍均值')+f"已测齐 {report['states']} / {reached} 个状态，全部方法均证优 {report['all_optimal']} 个。FU 相对 A、FH、FG、FX 的节时依次为 "+
                '、'.join(display(report[k])+'%' if report[k]!=None else '—' for k in ['vs_A_pct','vs_FH_pct','vs_FG_pct','vs_FX_pct'])+'。')
            doc.append('')
        summary['fixed']=dict(recordings=len(records),reached=reached,complete=nvalid,results=stats)
    doc+=['## 核验边界','',f'已核验 {len(days)} 次独立全天运行，异常 {len(errors)} 次。全程停机、未证优和异常不视为成功。阶段时钟含交接，进程时钟含启动与仿真。实验为历史数据稳健性检验，未开启 GH400/600 的正式预留集。']
    if errors:doc+=['','存在未通过核验的记录，详见 exceptions.csv。受影响组的结果只能用于诊断。']
    c.dump(out/'summary.json',summary)
    c.write(out/'summary.md','\n'.join(doc)+'\n')
    return summary
