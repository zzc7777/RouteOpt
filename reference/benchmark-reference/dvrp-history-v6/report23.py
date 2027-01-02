"""Matched fixed-state summaries. Never pool these timings with other binaries."""
import math
from collections import defaultdict
from capacity23 import check, f

LABEL = {
    'A':'原始求解器', 'RM1':'两级限图 · 匹配规则 K', 'BEAM':'强历史规则束搜索',
    'RH1':'恢复 HEAVY · 匹配规则 K', 'RHALL':'恢复 HEAVY · 匹配规则原样入模',
    'M1':'① 两级限图 · K', 'M2':'两级限图 · 2K', 'M4':'两级限图 · 4K',
    'MALL':'③ 两级限图 · 原样入模',
    'H1':'② 恢复 HEAVY · K', 'H2':'恢复 HEAVY · 2K','H4':'恢复 HEAVY · 4K',
    'HALL':'④ 恢复 HEAVY · 原样入模', 'HRC':'恢复 HEAVY · 仅按检验数选 K'}
PAIRS = [('H'+k,'M'+k,'仅恢复 HEAVY') for k in ('1','2','4','ALL')] + [
    ('H2','H1','恢复 HEAVY 后加倍'), ('H4','H1','恢复 HEAVY 后四倍'),
    ('M2','M1','两级限图下加倍'), ('M4','M1','两级限图下四倍'),
    ('H1','HRC','同 K 比较网络排序与检验数排序'),
    ('H1','RH1','② 相对同预算规则'), ('HALL','RHALL','④ 相对同流程规则'),
    ('M1','RM1','① 相对同预算规则'), ('HALL','H1','恢复原样入模'),
    ('MALL','M1','恢复原样入模')]


def progress(folder, row):
    """Cost phase only. Additions before first exact exclude the initial seed."""
    logs=f.rows(folder/'passes.csv')
    first=next((i for i,q in enumerate(logs) if q['level']=='2'),len(logs))
    pre=logs[:first]
    out=dict(pre_light=sum(int(t['add']) for t in pre if t['level']=='0'),
             pre_heavy=sum(int(t['add']) for t in pre if t['level']=='1'),
             first_positive=int(logs[first]['add'])>0 if first<len(logs) else None,
             root_exact_positive=sum(1 for t in logs if t['level']=='2' and int(t['add'])),
             first_lp=None, closed_lp=None, closing_calls=None, closing_s=None)
    if first==len(logs) or row['status']!='Optimal':return out
    calls=0
    sec=0.
    for t in logs[first:]:
        if t['level']!='2':continue
        if t['initial']!='1' or any(t[k]!='0' for k in ('soft','stab','relax')):break
        value=float(t['objective'])
        if not math.isfinite(value) or value<0:break
        if not calls:out['first_lp']=value
        calls+=1
        sec+=float(t['pricing'])
        if t['closed']=='1':
            check(not int(t['add']),'unexpected negative column in a certified closure')
            out.update(closed_lp=value,closing_calls=calls,closing_s=sec)
            break
        if not int(t['add']):break
    return out


def common_lp(batch):
    vals=[r['closed_lp'] for r in batch]
    return (all(v is not None for v in vals) and max(vals)-min(vals)<=.0002 and
            all(r['first_lp']>=r['closed_lp']-.0002 for r in batch))


def pct(a,b):
    return '—' if not b else f'{100*a/b:.2f}%'


def tables(data,smoke=False):
    # data contains complete groups only. Trial records are re-read on resume.
    by=defaultdict(list)
    for q in data:by[q['arm']].append(q)
    check(set(by)==set(LABEL),'missing method from summary')
    keys=[q['block'] for q in by['A']]
    check(len(keys)==len(set(keys)) and all([q['block'] for q in group]==keys for group in by.values()),
          'inconsistent matched comparisons')
    lines=['# 100 客户开发验证 · HEAVY 与每批入模数量','',
           ('仅用于验证开关与日志，不作性能结论。' if smoke else
            f'已配齐 {len(keys):,} / 2,846 个固定状态。计划使用 6 个已接触的验证母本，r12–r16。'
            '未到达的 154 个状态未补零。此表不含初始阶段、训练、进程启动或连续全天结果。'),
           '未证优一律计 45 秒。节时 = 1 − 同组计分秒之和 / 同组 A 计分秒之和。'
           '优先检查证优数、目标一致性及相对 A 丢失的证优，再比较耗时。',
           '各模块列为实测秒，未证优罚时、其余开销等不分摊到模块。','',
           '|组|方案|完整阶段秒|对 A 节时|证优|相对 A 失去 / 新增证优|LIGHT 秒|HEAVY 秒|LP 秒|EXACT 秒|EXACT 次数|',
           '|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|']
    def total(rows,key):return math.fsum(r[key] for r in rows)
    def solved(r):return r['status']=='Optimal'
    stats={}
    for m in LABEL:
        rows=by[m]
        stats[m]={k:total(rows,k) for k in ('score','light_s','heavy_s','exact_s','lp','exact')}
        z=stats[m]
        loss=sum(solved(a) and not solved(b) for a,b in zip(by['A'],rows))
        gain=sum(solved(b) and not solved(a) for a,b in zip(by['A'],rows))
        b=stats['A']['score']
        lines.append(f"|{m}|{LABEL[m]}|{z['score']:.3f}|{pct(b-z['score'],b)}|{sum(map(solved,rows))}|"
                     f"{loss} / {gain}|{z['light_s']:.2f}|{z['heavy_s']:.2f}|{z['lp']:.2f}|"
                     f"{z['exact_s']:.2f}|{int(z['exact'])}|")
    lines+=['','## 同状态直接对比','',
            '各项均为参照减候选，正数代表候选省时。参数筛查结束后再固定方法做独立验证。','',
            '|候选 / 参照|比较内容|完整阶段节省秒|对参照节时|HEAVY 节省秒|LP 节省秒|EXACT 节省秒|',
            '|---|---|---:|---:|---:|---:|---:|']
    for new,old,note in PAIRS:
        d={k:stats[old][k]-stats[new][k] for k in stats[new]}
        lines.append(f"|{new} / {old}|{note}|{d['score']:+.3f}|{pct(d['score'],stats[old]['score'])}|"
                     f"{d['heavy_s']:+.2f}|{d['lp']:+.2f}|{d['exact_s']:+.2f}|")
    lines+=['','## 同流程规则与网络','',
            '学习份额为（匹配规则秒 − AI 秒）/（A 秒 − AI 秒），仅在相对 A 净节省时展示。'
            '这是这套对照下的差额占比，会受不同模块相互影响。2K、4K 只筛查参数，不估算其学习份额。','',
            '|方案 / 匹配规则|网络多省秒|占总节省|','|---|---:|---:|']
    for ai,rule in [('M1','RM1'),('H1','RH1'),('HALL','RHALL')]:
        saved=stats['A']['score']-stats[ai]['score']
        gain=stats[rule]['score']-stats[ai]['score']
        lines.append(f"|{ai} / {rule}|{gain:+.3f}|{pct(gain,max(0.,saved))}|")
    lines+=['','## 入模与后续工作','',
            'K = max(16, 2 × 当前待规划客户数)。各起点最佳负列必留。'
            '入模计数覆盖全部符合筛选条件的精确定价返回批次，包括小批原样通过。'
            '提交比例按列数总和相除。不同方法的后续批次会变化，同列跨轮可能重复。A 没有经过筛选接口。'
            '根节点加列数与全树候选数分列。',
            '', '|组|AI 或规则预供|首次 EXACT 前 LIGHT 加列|首次 EXACT 前 HEAVY 加列|根节点 EXACT 加列|合格批次|实际缩减批次|返回列|提交列|提交比例|千列以上批次提交比例|',
            '|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|']
    for m in LABEL:
        rows=by[m]
        a=[str(int(total(rows,k))) for k in ('addH','pre_light','pre_heavy','xadd')]
        b=[str(int(total(rows,k))) for k in ('eligible','trimmed','offered','passed')]
        if m=='A':b=['—']*4
        lines.append('|'+m+'|'+'|'.join(a+b+[pct(total(rows,v), total(rows,k)) for v,k in
                                   [('passed','offered'),('large_out','large_in')]])+'|')
    matched=sum(r['common_lp'] for r in by['A'])
    lines+=['','## 初始根 LP 诊断','',
            f'仅 {matched} 组满足全部方法证优、程序明确确认首次根 LP 闭合且闭合值一致。'
            '差距按首次 EXACT 前受限主问题值之和减去首次闭合值之和，再除以后者。'
            '这里只衡量初始根 LP 的剩余改善空间，不表示整阶段最优性差距。','',
            '|组|剩余差距|至首次闭合 EXACT 次数|至首次闭合 EXACT 秒|','|---|---:|---:|---:|']
    for m in LABEL:
        g=[r for r in by[m] if r['common_lp']]
        end=total(g,'closed_lp')
        lines.append(f"|{m}|{pct(total(g,'first_lp')-end,end)}|{int(total(g,'closing_calls'))}|{total(g,'closing_s'):.3f}|")
    lines+=['','## 各母本及各披露版本的节时率','',
            '|分组|状态数|'+'|'.join(LABEL)+'|','|---|---:|'+'---:|'*len(LABEL)]
    for field in ('parent','rep'):
        for key in sorted({q[field] for q in by['A']}):
            sample={m:[q for q in by[m] if q[field]==key] for m in LABEL}
            b=total(sample['A'],'score')
            lines.append(f"|{field} {key}|{len(sample['A'])}|"+'|'.join(pct(b-total(g,'score'),b) for g in sample.values())+'|')
    return '\n'.join(lines)+'\n'
