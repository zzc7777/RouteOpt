"""Run the frozen development replay. No training, day solve or new captures."""
import argparse
from datetime import datetime
from itertools import zip_longest
import math
import os
from pathlib import Path
import sys
import time
import traceback
import uuid

import capacity23 as cap
import report23 as report
import night
from night import recover09, launch09, emit
from capacity23 import check, f, pr, SOURCE, HOME

SEED=230104
PANEL='2b20ce3fa12d12ef0f10cea6b578d6490eb044ee5430c298ada515261b3e75c8'
OLD='9cc5ec53847e7b06a64d125219a39a304e6eb881a115ef369ab73088165b16ac'
SMOKE=('c207_r16_74','rc207_r12_19')
PILOT=300
MARK=b'run-ai-sweep.cmd stop\n'
STOP=HOME/'pause.request'
LOG=HOME/'run.log'


def schedule(smoke=False):
    """Use only the pinned, reached state metadata. Do not inspect old times."""
    arms=cap.methods()
    check(tuple(arms)==tuple(report.LABEL),'report order')
    files=[SOURCE/f'r{i}'/'fixed.json' for i in range(12,17)]
    check(f.digest(b''.join(p.read_bytes() for p in files))==PANEL,'source manifests changed')
    states={}
    sequences=[]
    width=len(arms)
    for rep,path in enumerate(files,12):
        old=f.read(path)
        data=old['states']
        check(old['plan']==OLD and {q['parent'] for q in data.values()}==set(pr.MAIN),'wrong panel')
        for key,q in data.items():
            p=q['parent']
            check(pr.SPLIT[p]==q['split']=='val' and 1<=q['stage']<=100 and
                  key==f"{p}_r{rep}_{q['stage']}" and key not in states,'unexpected input')
            states[key]=dict(q,rep=rep)
        seq=pr.cycle(data,list(arms),SEED+rep,'val')
        groups=[]
        for i in range(0,len(seq),width):
            key=seq[i][0]
            part=seq[i:i+width]
            check(set(part)=={(key,m) for m in arms},'invalid comparison')
            groups.append([key,[m for k,m in part]])
        sequences.append(groups)
    agenda=[pair for sweep in zip_longest(*sequences) for pair in sweep if pair]
    check(len(agenda)==len(states)==len({q['sha'] for q in states.values()})==2846 and
          {x[0] for x in agenda}==set(states),'missing or duplicated states')
    if smoke:
        agenda=[[k,list(arms)] for k in SMOKE]
        states={k:states[k] for k in SMOKE}
    return arms,states,agenda


def design(home,smoke=False):
    cap.configure(home)
    modes,states,agenda=schedule(smoke)
    doc=pr.identify(['A','Q12N','Q12R','QF8R'])
    for module in (cap,cap.bound,cap.job.probe,cap.job,night,launch09,recover09,report):
        doc['hashes'][str(module.__file__)]=f.sha(module.__file__)
    doc['hashes'][str(Path(__file__).resolve())]=f.sha(__file__)
    doc.update(policy='hp23-fixed-v1',source=PANEL,seed=SEED,smoke=smoke,states=states,
               arms=modes,sequence=agenda)
    return doc


def prepare(home,spec,verify=False,check_only=False):
    plan=home/'plan.json'
    if not check_only or plan.exists():
        f.publish(plan,f.encoded(spec),verify or check_only)
    for key,meta in spec['states'].items():
        src=night.filesafe(SOURCE/'inputs'/(key+'.dat'))
        raw=src.read_bytes()
        check(f.digest(raw)==meta['sha'],'source state changed '+key)
        if not check_only:
            dst=night.filesafe(home/'inputs'/src.name)
            f.publish(dst,raw,verify)
        if check_only and plan.exists():
            f.publish(home/'inputs'/src.name,raw,True)
    emit(f"已核对 {len(spec['states'])} 个输入、{len(spec['arms'])} 种方法、模型与程序 {f.sha(pr.EXE)[:12]}。")


def observe(place,key,arm,sig,snap,mode,meta,refs,verify):
    row=recover09.observation(place,[1,key,arm],sig,snap,mode,meta,refs,verify)
    folder=place/f.read(place/'receipt.json')['folder']
    a,=f.rows(folder/'stages.csv')
    row['rep']=meta['rep']
    for k in ('n','ext','exact','light','heavy','root_light','root_heavy','root_exact','hadd','xadd'):
        row[k]=int(a[k])
    row.update(cap.diagnostics(folder,mode,a))
    row.update(report.progress(folder,a))
    return row


def validate(batch,refs,smoke):
    stage=batch[0]['stage']
    check(len({t['input_sha'] for t in batch})==1,'state mismatch')
    for r in batch:
        if stage in refs:
            opt=refs[stage]
            check(math.isfinite(r['lb']) and r['lb']<=opt+2.e-4 and
                  (r['ub']==-1 or r['ub']+f.EPS>=opt),'inconsistent replay bounds')
    good=report.common_lp(batch)
    for r in batch:r['common_lp']=good
    if not smoke:return
    by={r['arm']:r for r in batch}
    check(all(t['status']=='Optimal' for t in batch),'smoke not solved')
    check(all(t['light_mask']>0 and t['root_heavy']>0 for t in batch if t['arm']!='A'),
          'smoke did not exercise both levels')
    for m,d in cap.methods().items():
        if m=='A':continue
        check((by[m]['heavy_mask']>0)==(d['HP_HEAVY23']=='masked'),'wrong mask')
    check(len({r['addH'] for m,r in by.items() if m.startswith(('M','H'))})==1,'different seed')
    for prefix in ('M','H'):
        group=[by[prefix+k] for k in ('1','2','4','ALL')]
        check(len({(r['pre_light'],r['pre_heavy'],r['first_in']) for r in group})==1,
              'front end changed before admission')
        emit(f"{batch[0]['block']} {prefix} 首个合格批次 {group[0]['first_in']} 条，"
             f"提交 {[r['first_out'] for r in group]}")
    if batch[0]['block']==SMOKE[0]:
        check(by['M1']['first_in']==792 and [by['M'+k]['first_out'] for k in ('1','2','4','ALL')]==[60,120,240,792],
              'unexpected reference admission')
        check(good,'LP diagnostic not covered')


def save(home,data,ns,total,status,sig,verify):
    if data:
        for name,blob in [('trials.csv', f.table(data)), ('report.md',report.tables(data,home!=HOME).encode())]:
            path=night.filesafe(home/name)
            if verify:f.publish(path,blob,True)
            else:pr.write(path,blob)
    count=len(data)//len(report.LABEL)
    progress=dict(time=datetime.now().strftime('%Y-%m-%d %H:%M:%S'),status=status,
                  groups=count,total=total,receipts=ns,plan=sig)
    if verify:
        check(ns==sum(1 for _ in (home/'fixed').glob('*/*/receipt.json')),'gap in receipts')
        saved=f.read(home/'status.json')
        for k in ('groups','total','receipts','plan'):
            check(saved[k]==progress[k],'summary not current, use resume')
    else:
        pr.write(home/'status.json',f.encoded(progress))
    emit(f'{status} · 已配齐 {count}/{total} 个状态，累计 {ns} 次求解。')


def replay(home,spec,limit,deadline,verify=False):
    data=[]
    total=len(spec['sequence'])
    sig=f.digest(f.encoded(spec))
    status='全部完成' if limit>=total else '小批完成，可用 resume 继续'
    flush=poll=0.
    ns=0
    completed=0
    try:
        for key,order in spec['sequence'][:limit]:
            if verify and STOP.exists():
                emit('核验已暂停，保留上次汇总。')
                return False
            meta=spec['states'][key]
            snap=pr.snapshot(key,meta)
            batch=[]
            refs={}
            for m in order:
                place=night.filesafe(home/'fixed'/key/m)
                fresh=not (place/'receipt.json').is_file()
                if fresh:
                    if verify:raise night.Finish('已有记录核验完成')
                    night.budget(deadline)
                    if time.monotonic()>=poll or not batch:
                        night.ready(deadline,False)
                        poll=time.monotonic()+8
                    night.budget(deadline)
                q=observe(place,key,m,sig,snap,spec['arms'][m],meta,refs,verify)
                batch.append(q)
                ns+=1
                if fresh and q['status']!='Optimal':emit(f"{key} {m} {q['status']} 计 45 秒")
                if not fresh and ns%2000==0:emit(f'已复核 {ns} 份原始记录')
            validate(batch,refs,spec['smoke'] and not verify)
            data.extend(batch)
            completed+=1
            if not verify and time.monotonic()>=flush:
                # Do not publish a shorter prefix while rebuilding an existing summary.
                if not (home/'status.json').exists() or ns>=f.read(home/'status.json')['receipts']:
                    save(home,data,ns,total,'运行中',sig,False)
                flush=time.monotonic()+120
            if not verify and completed%20==0:emit(f'当前已配齐 {completed}/{total} 组 · {key}')
    except night.Finish as stop:
        status=str(stop)
    if verify:status='核验完成'
    save(home,data,ns,total,status,sig,verify)
    return True


def control(action):
    busy=launch09.busy(HOME)
    if action=='stop':
        if not busy:print('当前没有运行中的第 23 轮任务。')
        elif STOP.exists():print('已请求暂停。')
        else:
            with STOP.open('xb') as stream:stream.write(MARK)
            print('已请求当前求解结束后暂停。已完成的记录会保留。')
        return
    print('运行或核验中' if busy else '空闲')
    if (HOME/'status.json').is_file():
        z=f.read(HOME/'status.json')
        print(f"{z['time']} · {z['status']} · 配齐 {z['groups']}/{z['total']} 组，{z['receipts']} 次")
    elif not (HOME/'plan.json').exists():
        print('尚未启动第 23 轮批量回放。')
        return
    if LOG.exists():print('\n'.join(LOG.read_text(encoding='utf8').splitlines()[-4:]))
    if (HOME/'report.md').exists():print(HOME/'report.md')


def launch(action,hours):
    smoke=action=='smoke'
    home=HOME if not smoke else HOME.parent/('hp23-smoke-'+uuid.uuid4().hex[:8])
    night.filesafe(home)
    night.HOME,night.STOP,night.MARK=home,STOP,MARK
    if action=='build':
        with f.exclusive(night.ORIGINAL):
            cap.build()
        return
    if action in ('resume','verify'):check((home/'plan.json').exists(),'尚无计划，请先运行 run-ai-sweep.cmd')
    spec=design(home,smoke)
    if action=='check':
        prepare(home,spec,check_only=True)
        emit('CHECK OK · 没有启动求解。')
        return
    if action=='verify':
        prepare(home,spec,True)
        replay(home,spec,2846,0.,True)
        return
    if action=='pilot' and (home/'plan.json').exists():
        check(sum(1 for _ in (home/'fixed').glob('*/*/receipt.json'))<=PILOT*len(spec['arms']),
              '已超过小批长度，请用 resume')
    start=time.monotonic()
    deadline=start+hours*3600
    night.budget(deadline)
    notice=0.
    while launch09.busy(night.ORIGINAL) or launch09.busy(launch09.CONTROL) or launch09.busy(SOURCE):
        night.budget(deadline)
        if time.monotonic()>=notice:
            emit('等待旧实验释放运行锁。')
            notice=time.monotonic()+120
        time.sleep(5)
    with f.exclusive(night.ORIGINAL):
        prepare(home,spec)
        limit=PILOT if action=='pilot' else len(spec['sequence'])
        emit(f'仅固定回放 · 目标 {limit} 组 × 14 种方法 · 目录 {home}')
        if not smoke:emit('本次停止派发时间 '+datetime.fromtimestamp(time.time()+deadline-time.monotonic()).strftime('%m-%d %H:%M:%S'))
        if not replay(home,spec,limit,deadline):return
        if not STOP.exists():
            emit('复核原始输入、收据、目标及汇总，不再启动求解。')
            fresh=design(home,smoke)
            prepare(home,fresh,True)
            if replay(home,fresh,len(spec['sequence']),0.,True):
                emit('VERIFIED · '+str(home/'report.md'))
        else:emit('下次使用 resume 自动续跑。')


def main():
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument('action',nargs='?',default='run',
                     choices=('run','resume','pilot','status','stop','check','verify','build','smoke'))
    cli.add_argument('--hours',type=float,default=8.5)
    args=cli.parse_args()
    if not 0<args.hours<=48:cli.error('--hours must be >0 and <=48')
    for p in (HOME,STOP,LOG,SOURCE,cap.BASE,night.ORIGINAL):night.filesafe(p)
    if args.action in ('status','stop'):
        control(args.action)
        return 0
    if args.action=='check':
        launch('check',args.hours)
        return 0
    HOME.mkdir(exist_ok=True)
    active=args.action in ('run','resume','pilot')
    awake=None
    try:
        with f.exclusive(HOME),LOG.open('a',encoding='utf8',buffering=1) as output:
            night.CONSOLE=output
            try:
                if active or args.action=='verify':night.release()
                emit(f'第 23 轮 · {args.action} · Python {sys.version.split()[0]}')
                if active and os.name=='nt':
                    import ctypes
                    awake=ctypes.windll.kernel32.SetThreadExecutionState
                    if not awake(0x80000001):emit('未能请求防止空闲休眠，请保持接电。')
                launch(args.action,args.hours)
            except (KeyboardInterrupt,night.Finish):
                emit('已中断，保留收据。使用原命令恢复。')
                return 2
            except Exception as exc:
                traceback.print_exc(file=output)
                emit(f'ERROR · {exc} · 现场保留在 {LOG}')
                return 1
            finally:
                if awake:awake(0x80000000)
                if active or args.action=='verify':night.release()
                night.CONSOLE=None
    except (PermissionError,BlockingIOError) as exc:
        print('无法取得独占锁或访问日志，请检查是否已运行。',exc)
        return 1
    return 0


if __name__=='__main__':
    sys.exit(main())
