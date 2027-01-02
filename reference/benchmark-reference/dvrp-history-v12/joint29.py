"""Paired AI x mixed-R1C development replay, using the frozen r28 executable.
No training, production builds, or simulated trajectories. See README.md.
"""
import argparse
import csv
import json
import math
import os
import subprocess
import sys
import time
from collections import defaultdict, Counter
from datetime import datetime
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
OLD = ROOT/'build/hp28'
BASE = OLD/'runs/expand28/plan.json'
OUT = ROOT/'build/hp29'
V11 = HERE.parent/'dvrp-history-v11'
PIN = 'ad4ef5bb60a4a972be54611136beff89d6b9cccd6ebde17687b8b8d9ee39d94a'
BINARY = ROOT/'build/hp28-delta-core/x/b/Release/dvrp_solve.exe'
WEIGHT = OLD/'mask/blocked1/policy.txt'
# Two separate panels. R and RC isolate the learned part of the AI stack.
PANELS = {'main': ('A','AI','C','AC','R','RC'), 'bridge': ('oldA','oldAI')}
METHOD = dict(A='A', AI='mix', C='A', AC='mix', R='insert', RC='insert',
              oldA='A', oldAI='mix')
ON = {'C','AC','RC'}
SMALL = ['c107_r12_44','r109_r13_11','rc107_r14_10','rc107_r13_11','rc107_r14_50']
PARAMS = ['--profile','aligned','--resource-mode','full','--stage-seconds','45']
LABEL = dict(A='全关', AI='仅AI', C='仅混合割', AC='双开', R='普通插入', RC='普通插入+混合割',
             oldA='旧设置全关', oldAI='旧设置AI')
EXTRA = 'net infer kept input28 nsource28 ncut28 skip28 novel28 changed28'.split()
FIELDS = ('stage n ext status lb ub bp copy lp light_s heavy_s exact_s cut_seconds branch_s '
          'nodes it root_it exact light heavy hl xl cols addH mix_checks mix_selected mix_present '
          'cut_calls cut_lm cut_rcc').split()


def check(test, why):
    if not test:
        raise ValueError(why)


def arguments(arm):
    if arm in PANELS['bridge']:
        return PARAMS[:]
    return PARAMS + ['--cuts','both','--lm-scope','per-start','--mixed-r1c','on' if arm in ON else 'off']


def design(base, small):
    plan = base['schedule']
    check(len(plan)==200 and len(base['states'])==2846, 'unexpected r28 panel')
    groups = []
    for first, second in zip(plan[::2], plan[1::2], strict=True):
        check(first[0]==1 and second[0]==2 and first[1]==second[1][::-1], 'wrong pass order')
        groups.append(first[1])
    tally = Counter(k for keys in groups for k in keys)
    check(tally==Counter(base['states'].keys()), 'missing or repeated state')
    if small:
        groups = [SMALL]
    schedule = []
    for panel, arms in PANELS.items():
        for i, keys in enumerate(groups):
            shift = i % len(arms)
            order = list(arms[shift:] + arms[:shift])
            schedule.append([panel,i,1,keys,order])
            schedule.append([panel,i,2,keys[::-1],order[::-1]])
    return schedule


def setup(small):
    sys.path.insert(0,str(V11))
    from common28 import pr, f
    import event_run28
    import direct_run28
    check(f.sha(BASE)==PIN,'第28轮清单不匹配，请检查本机冻结档案。')
    base = f.read(BASE)
    check(base['development_only'] and base['limit']==f.LIMIT==45 and base['passes']==2
          and base['kind']=='fixed' and base['positive_stages'] and not base['smoke']
          and base['kernel']=='delta' and set(base['arms'])=={'A','insert','mix'}, 'protocol')
    hashes = dict(base['hashes'])
    for path in (BINARY, BINARY.with_name('cplex2210.dll'), WEIGHT, Path(pr.__file__),
                 Path(f.__file__), Path(direct_run28.__file__), Path(event_run28.__file__)):
        check(str(path) in hashes, 'not signed '+str(path))
    hashes[str(Path(__file__).resolve())] = f.sha(Path(__file__))
    hashes[str(BASE)] = PIN
    validate_files(f, hashes)
    check(base['arms']['mix']['HP_LMODEL28']==str(WEIGHT), 'unexpected model')
    pr.EXE, pr.WORK = BINARY, OLD
    event_run28.check_calls()
    schedule = design(base,small)
    keys = sorted({k for _,_,_,group,_ in schedule for k in group})
    states = {k:base['states'][k] for k in keys}
    for k, m in states.items():
        check(pr.SPLIT[m['parent']]==m['split']=='val' and m['stage']>0 and
              k.split('_')[0]==m['parent'] and 12<=int(k.split('_')[1][1:])<=16,'development only')
        pr.snapshot(k,m)
    arms = {a:dict(args=arguments(a),env=base['arms'][method]) for a,method in METHOD.items()}
    spec = dict(development_only=True,kind='fixed',smoke=small,limit=45,states=states,
                schedule=schedule,arms=arms,hashes=hashes)
    return pr,f,direct_run28,spec


def validate_files(f, hashes):
    for name,expected in hashes.items():
        check(f.sha(Path(name))==expected,'frozen file differs: '+name)


def command(exe, path, flags, folder, arm, f):
    env = {k:v for k,v in os.environ.items() if not k.upper().startswith(('D6_','HP_','HG_'))}
    env.update(flags,HP_CSV=str(folder/'stages.csv'),HP_REPLAY=str(path))
    folder.mkdir(parents=True,exist_ok=False)
    cmd = [str(exe),str(path),*arguments(arm)]
    f.publish(folder/'argv.json',f.encoded(dict(cmd=cmd,flags=flags,pack=f.sha(path))))
    with (folder/'log.txt').open('wb') as log:
        start = time.perf_counter()
        result = subprocess.run(cmd,env=env,cwd=folder,stdout=log,stderr=subprocess.STDOUT,
                creationflags=getattr(subprocess,'CREATE_NO_WINDOW',0) |
                              getattr(subprocess,'BELOW_NORMAL_PRIORITY_CLASS',0))
        elapsed = time.perf_counter()-start
    check(result.returncode==0,f'阶段求解异常 {result.returncode}，请看 {folder/"log.txt"}')
    return elapsed, result.returncode


def trial(pr, f, driver, spec, sig, dest, tag, arm, path, snapshots, verify):
    panel, batch, turn, keys = tag
    control = spec['arms'][arm]
    flags = dict(control['env'], HP_PACK25=str(len(keys)))
    def child(exe, source, env, temp, kind):
        check(kind=='replay' and exe==BINARY and source==path,'expected frozen replay')
        return command(exe,source,env,temp,arm,f)
    prev = pr.child
    try:
        pr.child = child
        job, zs, receipt = pr.trial(dest,[*tag,arm],sig,path,flags,'replay',verify)
    finally:
        pr.child = prev
    check(receipt['code']==0 and 'argv.json' in receipt['raw'] and
          f.read(job/'argv.json')==dict(cmd=[str(BINARY),str(path),*control['args']],
                                        flags=flags,pack=f.sha(path)), 'command or input mismatch')
    edits = driver.audit_activity(job,flags,zs)
    records = []
    for k, (_, state), z, e in zip(keys,snapshots,zs,edits,strict=True):
        check(z['chosen']==flags['HP_METHOD'] and z['status'] in
              {'Optimal','TimeLimit','ResourceLimit','IterationLimit','NodeLimit'},'method or status')
        score = f.inspect(z,state,flags['HP_METHOD'],{})
        counts = [int(z[i]) for i in ('mix_checks','mix_selected','mix_present')]
        check(min(counts)>=0 and (not any(counts) or (arm in ON and int(z['ext'])>0)),
              'unexpected mixed cut activity '+k)
        row = dict(panel=panel,batch=batch,pass_id=turn,block=k,arm=arm,
                   parent=spec['states'][k]['parent'],input_sha=spec['states'][k]['sha'],score=score)
        row.update({j:z[j] for j in FIELDS})
        row.update({j:e[j] if e else 0 for j in EXTRA})
        check(0<=int(row['changed28'])<=int(row['novel28'])<=
              2*(int(row['ncut28'])-int(row['skip28'])), 'bad neural edit count')
        records.append(row)
    return records


def paired(rows, arms):
    groups = defaultdict(dict)
    expected = {(p,a) for p in (1,2) for a in arms}
    for r in rows:
        g = groups[r['block']]
        key = int(r['pass_id']), r['arm']
        check(key in expected and key not in g,'unexpected or duplicate solve')
        g[key] = r
    for k,g in groups.items():
        check(g.keys()==expected, 'missing solve '+k)
        check(len({(r['parent'],r['input_sha'],r['stage'],r['n'],r['ext']) for r in g.values()})==1,
              'different state '+k)
        # Compare all certified optima, regardless of arm order or pass.
        proven = [float(r['ub']) for r in g.values() if r['status']=='Optimal']
        if proven:
            check(max(proven)-min(proven)<=1e-6 and all(float(r['ub'])<0 or
                  float(r['ub'])>=max(proven)-1e-6 for r in g.values()), 'objective mismatch '+k)
        learned = [r for r in g.values() if METHOD[r['arm']]!='A' and r['status']=='Optimal']
        check(len({(r['input28'],r['nsource28']) for r in learned})<=1,'history mismatch '+k)
        if 'R' in arms:
            for p in (1,2):
                for rule,ai in [('R','AI'),('RC','AC')]:
                    r,t = g[p,rule],g[p,ai]
                    if r['status']==t['status']=='Optimal':
                        check(int(t['kept'])==int(r['kept'])+int(t['novel28']), 'insertion bank lost')
    return groups


def summarize(rows, panel):
    arms = PANELS[panel]
    groups = paired(rows,arms)
    scopes = defaultdict(list)
    for k,g in groups.items():
        first = g[1,arms[0]]
        for scope in ('total',first['parent'],k.rsplit('_',1)[0],
                      'external' if int(first['ext']) else 'no_external'):
            scopes[scope].append(g)
    stats, contrasts = [], []
    for scope, cases in scopes.items():
        values = {a:[g[p,a] for g in cases for p in (1,2)] for a in arms}
        def total(a,key):
            return math.fsum(float(r[key]) for r in values[a])/2
        seconds = {a:total(a,'score') for a in arms}
        def proof(r):
            return r['status']=='Optimal'
        meta = dict(panel=panel,scope=scope,states=len(cases))
        for a,v in values.items():
            row = dict(**meta,arm=a,seconds=seconds[a],attempts=len(v),
                       proofs=sum(map(proof,v)),timeouts=sum(r['status']=='TimeLimit' for r in v),
                       states_proven_twice=sum(proof(g[1,a]) and proof(g[2,a]) for g in cases))
            for key in ('bp','copy','lp','light_s','heavy_s','exact_s','branch_s','cut_seconds',
                        'exact','nodes','it','root_it','hl','xl','cols','addH','infer','mix_checks',
                        'mix_selected','mix_present','net','novel28','changed28'):
                row[key] = total(a,key)
            for key in ('mix_checks','mix_selected','mix_present','net','changed28'):
                row[key+'_runs'] = sum(int(r[key])>0 for r in v)
            stats.append(row)
        # Direction: enable from base -> full. Removal uses the full version denominator.
        pairs = [('A','AC'),('C','AC'),('AI','AC'),('A','AI'),('A','C'),
                 ('RC','AC'),('R','AI'),('A','R'),('C','RC'),('R','RC')] if panel=='main' else [('oldA','oldAI')]
        for base,full in pairs:
            b,t = seconds[base],seconds[full]
            check(min(b,t)>0,'zero score')
            before,after = values[base],values[full]
            contrasts.append(dict(**meta,base=base,full=full,base_s=b,full_s=t,saved_s=b-t,
                enable_saving_pct=100*(1-t/b),remove_overhead_pct=100*(b/t-1),
                lost_proofs=sum(proof(x) and not proof(y) for x,y in zip(before,after,strict=True)),
                gained_proofs=sum(not proof(x) and proof(y) for x,y in zip(before,after,strict=True)),
                interaction_s=(seconds['AI']+seconds['C']-seconds['A']-seconds['AC'])
                              if (base,full)==('A','AC') else ''))
    return stats,contrasts


def status(home):
    print('固定回放目录',home)
    if not (home/'plan.json').is_file():
        print('尚未登记计划。')
        return
    spec = json.loads((home/'plan.json').read_bytes())
    done = 0
    for panel,batch,p,_,arms in spec['schedule']:
        done += sum((home/panel/str(batch)/str(p)/a/'receipt.json').is_file() for a in arms)
    print(f'已有 {done}/{sum(len(job[-1]) for job in spec["schedule"])} 份进程回执。')
    for panel in PANELS:
        path = home/panel/'summary.csv'
        if not path.exists():
            continue
        with path.open(encoding='utf-8-sig',newline='') as fin:
            data = [r for r in csv.DictReader(fin) if r['scope']=='total']
        n = int(data[0]['states'])
        print('主消融' if panel=='main' else '旧配置复测', f'已配齐 {n}/{len(spec["states"])} 个状态',
              '（冒烟，不计入实验）' if spec['smoke'] else ('（部分结果）' if n<len(spec['states']) else ''))
        for r in data:
            print(f'  {LABEL[r["arm"]]}  {float(r["seconds"]):.3f} s  证优 {r["proofs"]}/{r["attempts"]}'
                  f'  混合割入选 {r["mix_selected_runs"]} 次求解  新列提交 {r["changed28_runs"]} 次求解')
        with (home/panel/'contrasts.csv').open(encoding='utf-8-sig',newline='') as fin:
            for r in csv.DictReader(fin):
                if r['scope']=='total' and int(r['states'])==n and r['full'] in ('AC','oldAI'):
                    print(f'  {LABEL[r["base"]]} → {LABEL[r["full"]]}  启用节时 {float(r["enable_saving_pct"]):+.2f}%'
                          f'  反向移除增耗 {float(r["remove_overhead_pct"]):+.2f}%'
                          f'  证优减少/新增 {r["lost_proofs"]}/{r["gained_proofs"]}')
    if (home/'run.log').exists():
        lines = (home/'run.log').read_text(encoding='utf-8').splitlines()
        if lines:
            print(lines[-1])


class Pause(Exception):
    pass


def execute(home, action, small, hours):
    start = time.monotonic()
    end = time.time()+hours*3600
    verify = action=='verify'
    stop = home/'requests.txt'
    def serial():
        return stop.stat().st_size if stop.exists() else 0
    marker = serial()

    def log(msg):
        line = datetime.now().strftime('[%Y-%m-%d %H:%M:%S] ')+msg
        print(line,flush=True)
        with (home/'run.log').open('a',encoding='utf-8') as stream:
            print(line,file=stream)

    print('核查第28轮程序、权重、输入及本轮配置，请稍候。',flush=True)
    pr,f,driver,spec = setup(small)
    original = pr.interrupted
    def check_stop():
        original()
        if marker!=serial():
            raise Pause('收到停止请求')
        if min(hours*3600-time.monotonic()+start,end-time.time())<300:
            raise Pause('距离预算结束不足五分钟')

    def ready():
        while True:
            check_stop()
            try:
                pr.available()
                check_stop()
                return
            except RuntimeError as problem:
                if not str(problem).startswith('Host busy.'):
                    raise
                log('等待主机空闲，计入预算。')

    home.mkdir(parents=True,exist_ok=True)
    with f.exclusive(OLD), f.exclusive(home):
        f.publish(home/'plan.json',f.encoded(spec),verify)
        sig = f.sha(home/'plan.json')
        n = len(spec['states'])
        log(f'开发验证 | {n} 个正时刻 | 主消融 {n*12} 次 | 后续旧设置复测 {n*4} 次 | 每次 45 秒')
        if action=='plan':
            log('清单已锁定，未启动求解器。')
            return
        if not verify:
            pr.interrupted = check_stop
            log('本次时间预算至 '+datetime.fromtimestamp(end).strftime('%Y-%m-%d %H:%M:%S')+
                '。只运行固定回放。stop 可暂停，run 可接续。')
        history = defaultdict(list)
        parts = []
        try:
            for panel,batch,turn,keys,order in spec['schedule']:
                base = home/panel
                loc = base/str(batch)/str(turn)
                snapshots = [pr.snapshot(k,spec['states'][k]) for k in keys]
                path = loc/'pack.dat'
                f.publish(path,b''.join(q.read_bytes().rstrip()+b'\n' for q,_ in snapshots),verify)
                for arm in order:
                    dest = loc/arm
                    fresh = not (dest/'receipt.json').is_file()
                    if fresh and not verify:
                        ready()
                        log(f'{panel} 第{batch+1}组 第{turn}遍 {arm}，{len(keys)}个状态')
                    result = trial(pr,f,driver,spec,sig,dest,[panel,batch,turn,keys],arm,path,snapshots,verify)
                    parts.extend(result)
                    if action=='pause-test' and fresh:
                        raise Pause('冒烟测试暂停')
                if turn!=2:
                    continue
                check(set(paired(parts,PANELS[panel]))==set(keys), 'incomplete block')
                f.publish(base/str(batch)/'paired.csv',f.table(parts),verify)
                history[panel].extend(parts)
                parts = []
                size = len(history[panel])//(2*len(PANELS[panel]))
                if size==n or (not verify and (fresh or not (base/'summary.csv').is_file())):
                    stats,contrasts = summarize(history[panel],panel)
                    if size==n:
                        check({r['block'] for r in history[panel]}==spec['states'].keys(),'scope changed')
                        validate_files(f,spec['hashes'])
                        if panel=='main':
                            for arm in ON:
                                rows = [r for r in history[panel] if r['arm']==arm]
                                check(any(int(r['mix_selected']) for r in rows), '混合割从未入选 '+arm)
                            for arm in ('AI','AC'):
                                check(any(int(r['changed28']) for r in history[panel] if r['arm']==arm),
                                      '没有神经修复新列 '+arm)
                        f.publish(base/'trials.csv',f.table(history[panel]),verify)
                    for name,rows in [('contrasts.csv',contrasts),('summary.csv',stats)]:
                        if verify:
                            f.publish(base/name,f.table(rows),True)
                        else:
                            pr.write(base/name,f.table(rows))
                    log(f'{panel} 已核验两遍 {size}/{n} 个状态。')
            log('全部固定回放核验完成。')
        except Pause as why:
            log(f'{why}。已保留回执，重新执行同一命令可续跑。')
        except Exception as err:
            log(f'核验或求解中断，保留已有回执。{err}')
            raise
        finally:
            pr.interrupted = original
    status(home)


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('action',nargs='?',default='run',
                     choices=['plan','run','status','stop','verify','smoke','pause-test','smoke-verify'])
    cli.add_argument('--hours',type=float,default=10)
    args = cli.parse_args()
    check(0<args.hours<=24,'hours must be in (0,24]')
    small = args.action in ('smoke','pause-test','smoke-verify')
    home = OUT/('smoke-final' if small else 'joint')
    check(home.resolve()==home,'unexpected output directory')
    if args.action=='status':
        status(home)
    elif args.action=='stop':
        if (home/'plan.json').is_file():
            with (home/'requests.txt').open('ab') as stream:
                stream.write(b'stop\n')
            print('已请求在当前求解包结束后暂停。')
        else:
            print('尚无计划。')
    else:
        execute(home,{'smoke':'run','smoke-verify':'verify'}.get(args.action,args.action),small,args.hours)


if __name__=='__main__':
    main()
