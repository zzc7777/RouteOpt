"""Replay only the five known development replicas, never sealed inputs.
The default and status views need just Python and do not start the solver.
"""
from pathlib import Path
from datetime import datetime
from collections import defaultdict
from types import SimpleNamespace
import argparse
import csv
import hashlib
import json
import math
import sys

HERE = Path(__file__).resolve().parent
OUT = HERE.parents[2]/'build/hp28'
FULL, SMOKE = 'expand28', 'mini28'
ARMS = ('A', 'insert', 'mix')
LABEL = dict(A='原始求解器', insert='普通历史插入', mix='图网络保序修复')
ORDER = ('c107','r109','rc107','c207','r209','rc207')
REPS = (12,13,14,15,16)


def need(ok,msg):
    if not ok:
        raise ValueError(msg)


def stamp(s):
    print(datetime.now().strftime('[%Y-%m-%d %H:%M:%S]'),s,flush=True)


def evidence():
    import journeys28, summary28
    z=json.loads((HERE/'timings28.json').read_bytes())
    summary28.validate(z)
    d=json.loads(journeys28.ARCHIVE.read_bytes())
    need(d['scope']==journeys28.SCOPE,'wrong daily scope')
    q=d['parents']
    model=HERE/'models/blocked1'
    expected=json.loads((model/'fit.json').read_bytes())['file']
    # With a default Git checkout text files may use CRLF on Windows.
    raw=(model/'policy.txt').read_bytes().replace(b'\r\n',b'\n')
    need(hashlib.sha256(raw).hexdigest()==expected,'权重文件已变动')
    print('第 28 轮 | 百客户开发数据 | 正时刻累计求解秒数 | 未运行新实验')
    print('同一行按整组总时间相除。各行有重复输入，不能加总。')
    def show(group,values):
        print(group)
        for a in ARMS:
            print(f'  {LABEL[a]}  {values[a]:.4f} s    相对 A 节时 {1-values[a]/values["A"]:.2%}')
    def screen(names):
        return {a:sum(sum(row) for b in names for row in z['batches'][b]['times'][a])/2.e7 for a in ARMS}
    show('Solomon | 6 个母本，108 个固定状态，正反两遍',screen(['d16','d13','d14','d15','d12']))
    for k,title in [('fixed','相同的冷启动状态与历史'),('day','各自推进，后续车辆状态可分化')]:
        show('Solomon r12 | 3 个母本，300 个正时刻，一遍 | '+title,
             {a:sum(sum(p[a][k]) for p in q.values())/journeys28.FACT for a in ARMS})
    show('GH | 12 个派生母本，96 个固定状态',screen(['tgh']))
    show('NDS valid | 8 个母本，计划 24，实际 21 个固定状态',screen(['tnds']))
    print('所有节时包含主问题、启发式、精确定价、分支、网络推理和历史交接。')
    print('需要扩大开发验证时运行 run-ai28.cmd plan 和 run-ai28.cmd run。')


def read_csv(p):
    with p.open(encoding='utf-8-sig',newline='') as stream:
        return list(csv.DictReader(stream))


def status(home):
    plan=home/'plan.json'
    if not plan.is_file():
        print('尚未创建扩大验证计划。默认命令只读已有摘要。')
        return
    spec=json.loads(plan.read_bytes())
    done=(home/'breakdown.csv').is_file()
    p=home/('trials.csv' if done else 'progress.csv')
    rows=read_csv(p) if p.exists() else []
    count=defaultdict(list)
    for r in rows:
        count[r['block']].append(r)
    paired=[v for v in count.values() if len(v)==6 and
            {(t['arm'],t['pass_id']) for t in v}=={(a,j) for a in ARMS for j in ('1','2')}]
    title='两遍均已结束' if done else '尚未全部完成，仅统计已配齐两遍的输入'
    print(f'{title}。{len(paired)}/{len(spec["states"])} 个输入，已登记 {len(rows)} 次求解。')
    if paired:
        sums={a:math.fsum(float(t['score']) for g in paired for t in g if t['arm']==a)/2 for a in ARMS}
        for a in ARMS:
            ok=sum(t['status']=='Optimal' for g in paired for t in g if t['arm']==a)
            print(f'{LABEL[a]}  {sums[a]:.4f} s  节时 {1-sums[a]/sums["A"]:.2%}  证优 {ok}/{2*len(paired)}')
    print('日志目录',home)


def design(pr,prior,verify,smoke):
    need(tuple(pr.MAIN)==ORDER,'开发清单变动')
    if smoke:
        frames=prior.panel(16,2,False,verify)
        keys=list(frames)[:6]
        need(len({frames[k]['parent']for k in keys})==6,'冒烟母本不全')
        return {k:frames[k]for k in keys},[keys]
    states={}
    bands=[[] for _ in range(100)]
    for i,rep in enumerate(REPS):
        frames=prior.panel(rep,0,False,verify)
        for j,p in enumerate(ORDER):
            keys=sorted((k for k,s in frames.items()if s['parent']==p),key=lambda k:frames[k]['stage'])
            need(keys and len(keys)<=100 and all(frames[k]['split']=='val' for k in keys),'非开发状态')
            # One position per trajectory per block, uniformly spaced even
            # on the four truncated days. Offset family and time-of-day.
            for b,key in enumerate(keys):
                position=((2*b+1)*100)//(2*len(keys))
                bands[(position+19*i+13*j)%100].append(key)
        states.update(frames)
    groups=[]
    for b in range(100):
        keys=bands[(37*b+43)%100]
        offset=b%len(keys)
        groups.append(keys[offset:]+keys[:offset])
    need(len(states)==2846 and sorted(k for g in groups for k in g)==sorted(states),'归档可达数改变')
    for g in groups:
        need(26<=len(g)<=30 and {states[k]['parent']for k in g}==set(ORDER) and
             {int(k.split('_')[1][1:]) for k in g}==set(REPS) and
             {min(3,(states[k]['stage']-1)//25)for k in g}=={0,1,2,3},'分组失衡')
    return states,groups


def results(home,spec,verify,pr,f,driver):
    for j,(p,keys,methods) in enumerate(spec['schedule']):
        for m in methods:
            job=home/f'p{p}'/f'b{j}'/m
            path=job/f.read(job/'receipt.json')['folder']
            driver.audit_activity(path,spec['arms'][m],f.rows(path/'stages.csv'))
    by=defaultdict(dict)
    rows=f.rows(home/'trials.csv')
    for t in rows:
        k=t['block']
        info=spec['states'][k]
        need(t['input_sha']==info['sha'] and t['parent']==info['parent'],'输入或归属变动')
        idx=(int(t['pass_id']),t['arm'])
        need(idx not in by[k],'重复计时')
        by[k][idx]=t
    need(len(rows)==6*len(spec['states']) and by.keys()==spec['states'].keys(),'缺少回放')
    warnings=0
    for k,c in by.items():
        for p in (1,2):
            r,t=c[p,'insert'],c[p,'mix']
            if r['status']==t['status']=='Optimal':
                need(all(r[j]==t[j] for j in ('input28','nsource28','starter_tag','seed_extra','seed_base'))
                    and int(t['kept'])==int(r['kept'])+int(t['novel28'])
                    and 0<=int(t['changed28'])<=int(t['novel28']),'库的对照失配 '+k)
                if not int(t['changed28']):
                    warnings+=int(any(r[j]!=t[j] for j in ('quote_tag','root_it','nodes','signature')))
    scopes=defaultdict(list)
    for k in sorted(by):
        parent=spec['states'][k]['parent']
        day=k.rsplit('_',1)[0]
        for label in ('total',parent,day):
            scopes[label].append(k)
    data=[]
    for label,keys in scopes.items():
        values={a:[by[k][p,a] for k in keys for p in (1,2)]for a in ARMS}
        times={a:math.fsum(float(r['score'])for r in v)/2 for a,v in values.items()}
        for a,v in values.items():
            data.append(dict(scope=label,arm=a,inputs=len(keys),seconds=times[a],
                saving_percent=100*(1-times[a]/times['A']),proofs=sum(r['status']=='Optimal'for r in v),
                attempts=len(v),lost=sum(x['status']=='Optimal'and y['status']!='Optimal'
                                     for x,y in zip(values['A'],v,strict=True)),
                gained=sum(x['status']!='Optimal'and y['status']=='Optimal'
                                      for x,y in zip(values['A'],v,strict=True)),
                new_columns=sum(int(t['changed28'])for t in v)/2,
                pricing_traces_to_review=warnings if label=='total' and a=='mix' else ''))
    f.publish(home/'breakdown.csv',f.table(data),verify)
    if warnings:stamp(f'有 {warnings} 组未交入改写列但路径不同，须先复核。')


class Pause(RuntimeError):
    pass


class Tee:
    def __init__(self,other):
        self.other=other
    def write(self,s):
        self.other.write(s)
        return sys.__stdout__.write(s)
    def flush(self):
        self.other.flush()
        sys.__stdout__.flush()


def run(home,cmd):
    smoke=home.name==SMOKE
    verify=cmd in ('verify','smoke-verify')
    from common28 import pr,f,storage
    import run25
    import delta_run28 as delta
    from day28 import MODEL,BINARY
    need(home==storage('runs',home.name),'意外目录')
    home.mkdir(parents=True,exist_ok=True)
    pause=home/'requests.txt'
    def serial():
        return pause.stat().st_size if pause.exists() else 0
    first=serial()
    original=pr.interrupted
    def interrupted():
        original()
        if serial()!=first:
            raise Pause('新暂停请求已生效。再执行 run-ai28.cmd run 可接续已有回执。')
    pr.interrupted=interrupted
    driver,lib,ref=delta.configure(SimpleNamespace(kind='fixed',model='blocked1',methods=[*ARMS,'edit']))
    methods={m:lib[m]for m in ARMS}
    def fingerprint():
        h=ref()
        need(h[str(pr.EXE)]==BINARY and h[methods['mix']['HP_LMODEL28']]==MODEL,'冻结模型或程序已变动')
        for k in ('validate28.py','day28.py'):
            h[str(HERE/k)]=f.sha(HERE/k)
        return h
    with f.exclusive(OUT), f.exclusive(home), (home/'run.log').open('a',encoding='utf-8',buffering=1) as log:
        sys.stdout=Tee(log)
        try:
            stamp('先核对程序、权重与历史输入。仅限开发验证。')
            states,groups=design(pr,run25.prior,verify,smoke)
            schedule=[]
            for i,g in enumerate(groups):
                order=list(ARMS[i%3:]+ARMS[:i%3])
                schedule.extend([[1,g,order],[2,g[::-1],order[::-1]]])
            spec=dict(kind='fixed',kernel='delta',development_only=True,smoke=smoke,trace=False,
                positive_stages=True,limit=45,passes=2,arms=methods,schedule=schedule,states=states,
                original_index=run25.prior.LOG_HASH,hashes=fingerprint())
            run25.archive(spec['hashes'],verify)
            f.publish(home/'plan.json',f.encoded(spec),verify)
            stamp(f'{len(states)} 个固定输入 × 3 种方法 × 2 遍，共 {6*len(states)} 次求解。')
            if not smoke:stamp('旧档 3000 个计划时刻中 154 个未到达，4 个已到达的超时输入仍计入。')
            if cmd=='plan':
                stamp('清单已锁定，未调用求解器。')
                return
            if cmd=='smoke-pause' and not (home/'progress.csv').exists():
                def simulate():
                    if (home/'progress.csv').exists() and serial()==first:
                        with pause.open('ab') as p:p.write(b'test\n')
                    interrupted()
                pr.interrupted=simulate
            if not verify:stamp('逐组输出正反两遍的累计和，配齐两遍的均值用 status 查看。')
            run25.fixed(home,spec,verify)
            results(home,spec,verify,pr,f,driver)
            need(fingerprint()==spec['hashes'],'运行中所用的文件发生变化')
            stamp('已复核本地回执。汇总见 breakdown.csv。')
            status(home)
        except Pause as ex:
            stamp(str(ex))
        finally:
            sys.stdout.flush()
            sys.stdout=sys.__stdout__


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('action',nargs='?',default='summary',
        choices=('summary','plan','run','status','stop','verify','smoke','smoke-pause','smoke-verify'))
    mode=parser.parse_args().action
    path=OUT/'runs'/(SMOKE if mode.startswith('smoke')else FULL)
    need(path.resolve()==path,'非预期的验证目录')
    if mode=='summary':evidence()
    elif mode=='status':status(path)
    elif mode=='stop':
        if (path/'plan.json').exists():
            with (path/'requests.txt').open('ab') as f:f.write(b'stop\n')
            stamp('已发出暂停请求。正在运行的一包会正常结束，下一次 run 可恢复。')
        else:stamp('没有已锁定的扩大实验。')
    else:run(path,mode)
