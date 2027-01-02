"""Time-boxed paired validation of the frozen GAT with separate all-day runs."""
import argparse
from datetime import datetime
import math
import os
from pathlib import Path
import sys
import time
import traceback

import bound09 as bound
import recover09
from recover09 import job, check, pr, st, f
import day
import launch09
import night_day
import night_report

ORIGINAL = pr.ROOT/'build'/'hp22-results'
HOME = pr.ROOT/'build'/'hp22-night'
DAY = 'A Q12N Q12R Q12X QF8R Q12CN'.split()
FIXED = 'A Q12N Q12R Q12X QF8R Q12R2 Q12CN Q12CR'.split()
PARENTS = 'c107 r209 rc107 c207 r109 rc207'.split()
REPS = list(range(12, 21))
SEED = 123031
HOURS = 8.5
MARK = b'run-ai-night.cmd pause\n'
LOG = HOME/'run.log'
STOP = HOME/'pause.request'
CONSOLE = None


def emit(message):
    line = datetime.now().strftime('[%Y-%m-%d %H:%M:%S] ') + str(message)
    if CONSOLE is not None:
        print(line, file=CONSOLE, flush=True)
    print(line, flush=True)


def rotate(items, index):
    index %= len(items)
    return items[index:] + items[:index]


def configure():
    pr.BUILD = bound.BASE
    pr.EXE = pr.BUILD/'x/b/Release/dvrp_solve.exe'
    pr.DLL = pr.EXE.with_name('cplex2210.dll')
    pr.render = bound.render
    pr.WORK = HOME
    check(pr.DLL.is_file() and f.sha(pr.DLL) == f.sha(job.probe.EXE.with_name(pr.DLL.name)),
          'missing or unexpected CPLEX runtime')
    pr.guard()


def design():
    configure()
    choices = st.frame('stress23')['methods']
    arms = job.probe.methods({m: pr.arms()[m] for m in choices})
    modes = {m:arms[m] for m in FIXED}
    check(len(set(PARENTS)) == 6 and set(PARENTS) == set(pr.MAIN), 'development mothers only')
    spec = pr.identify(['A', 'Q12N', 'Q12R', 'Q12R2', 'Q12X', 'QF8R'])
    spec.update(arms=modes, day={m:dict(modes[m], HP_DAY20='1') for m in DAY},
                capture=dict(f.CONTROL, HP_METHOD='record'), policy='night-v1',
                seed=SEED, rounds=[], parents=PARENTS, disclosures=REPS)
    for module in (job, job.probe, bound, recover09, st, day, day.audit20, night_day, night_report):
        spec['hashes'][module.__file__] = f.sha(module.__file__)
    for file in (Path(__file__).resolve(), pr.BENCH/'dvrp-history-v5/src/recheck21.py'):
        spec['hashes'][str(file)] = f.sha(file)
    for i, rep in enumerate(REPS):
        cases = pr.case_list(PARENTS, rep)
        order = rotate(PARENTS, i)
        agenda = []
        for j, parent in enumerate(order):
            case = cases[parent]
            check(case['planned'] == 100 and pr.SPLIT[parent] == 'val', 'unexpected panel')
            case.update(case=f'{parent}_r{rep:02d}', known_layout=True)
            methods = rotate(DAY, j+2*i)
            agenda.extend([[rep,parent,m] for m in methods])
        agenda.extend([[rep,p,'record'] for p in order])
        spec['rounds'].append(dict(rep=rep, cases=cases, agenda=agenda))
    return spec


class Finish(Exception):
    """A safe boundary, never a claim that the entire schedule finished."""


def budget(deadline, long_job=False):
    if STOP.exists():
        raise Finish('用户暂停')
    if time.monotonic() + (300 if long_job else 0) >= deadline:
        raise Finish('已到预算或剩余不足五分钟，不再启动新的整日任务')


def write_table(name, records):
    if records:
        pr.write(HOME/(name+'.csv'), f.table(records))


def filesafe(path):
    check(path.resolve() == path, 'redirected path '+str(path))
    return path


def ready(deadline, long_job):
    # Poll resource pressure rather than aborting the entire night on a busy host.
    start = time.monotonic()
    while True:
        budget(deadline, long_job)
        ps = pr.psutil
        ac = ps.sensors_battery()
        names = [p.info['name'] for p in ps.process_iter(['name'])
                 if (p.info['name'] or '').lower().startswith(('dvrp','cvrp','vrptw','cplex','gurobi_cl'))]
        check(pr.shutil.disk_usage(HOME).free > 5*2**30, '磁盘可用空间不足 5 GB')
        if (not names and (ac is None or ac.power_plugged)
                and ps.virtual_memory().available > 1.05*2**30 and ps.cpu_percent(.1) <= 78):
            return
        if time.monotonic() >= start:
            emit(f'等待供电和计算资源，检测到其他求解进程 {names[:4]}')
            start = time.monotonic()+90
        time.sleep(8)


class Study:
    def __init__(self, spec, verify, deadline):
        self.spec, self.verify, self.deadline = spec, verify, deadline
        self.days, self.events, self.captures, self.trials = [], [], [], []
        self.sig = f.digest(f.encoded(spec))
        self.poll = self.flush = 0.
        self.old = 0
        self.new = 0
        self.seen = set()

    def before(self, place, long_job):
        filesafe(place)
        if (place/'receipt.json').is_file():
            self.old += 1
            if self.old % 500 == 0:
                emit(f'已复核 {self.old} 份既有记录')
            return False
        if self.verify:
            raise Finish('已复核现有连续记录，剩余任务未启动')
        budget(self.deadline, long_job)
        if long_job or time.monotonic() >= self.poll or self.new % 16 == 0:
            ready(self.deadline, long_job)
            self.poll = time.monotonic()+8
        budget(self.deadline, long_job)
        self.new += 1
        return True

    def save(self, status):
        for name, rows in (('days',self.days), ('events',self.events),
                           ('captures',self.captures), ('trials',self.trials)):
            write_table(name, rows)
        report = night_report.render(self.days, self.trials, self.captures)
        stamp = datetime.now().strftime('%Y-%m-%d %H:%M:%S')
        header = f'\n> {stamp} · {status} · 同一核界程序 · 仅统计配齐组\n'
        pr.write(HOME/'report.md', report.replace('\n', '\n'+header, 1).encode('utf-8'))
        stats = dict(time=stamp, status=status, plan=self.sig, day_runs=len(self.days),
                     day_groups=len(self.days)//len(DAY), recordings=len(self.captures),
                     fixed_runs=len(self.trials), fixed_groups=len(self.trials)//len(FIXED))
        pr.write(HOME/'status.json', f.encoded(stats))
        self.flush = time.monotonic()+90

    def run_days(self, item, directory):
        states, targets, initial, answers = {}, {}, {}, {}
        for task in item['agenda']:
            rep, parent, arm = task
            case = item['cases'][parent]
            place = directory/'days'/parent/arm
            fresh = self.before(place, True)
            check(pr.SPLIT[parent] == 'val' and f.sha(Path(case['file'])) == case['sha'], 'changed case')
            if fresh:
                emit(f'r{rep} {parent} {arm} 开始' + ('录制固定输入' if arm=='record' else '连续动态求解'))
            if arm == 'record':
                stats, blocks, baseline = night_day.capture_run(
                    place, task, self.sig, case, self.spec['capture'], self.verify)
                self.captures.append(stats)
                for data, raw, new_count in blocks:
                    i = data[0]
                    key = f'{parent}_r{rep}_{i}'
                    check(new_count == 1 and key not in states, 'duplicate or invalid state')
                    path = filesafe(HOME/'inputs'/(key+'.dat'))
                    f.publish(path, raw, self.verify)
                    meta = dict(parent=parent, stage=i, split='val', sha=f.digest(raw))
                    check(meta['sha'] not in self.seen, 'duplicate fixed input')
                    self.seen.add(meta['sha'])
                    states[key] = meta
                    if i in baseline:
                        targets[key] = baseline[i]
                if fresh:
                    emit(f"录制到达 {stats['reached']}/100，未到达 {stats['not_reached']}，{stats['end']}")
            else:
                summary, events = night_day.day_run(
                    place, task, self.sig, case, self.spec['day'][arm], self.verify)
                for i, (key, z) in enumerate(events):
                    if i == 0:
                        check(initial.setdefault(parent,key) == key, 'different initial states')
                    if z['status'] == 'Optimal':
                        f.close(z['ub'], answers.setdefault((parent,key), z['ub']))
                    fields = ('stage','t','n','ext','status','bp','copy','seconds','network20',
                              'lp','light_s','heavy_s','exact_s','nodes','it','lb','ub','signature')
                    self.events.append(dict(rep=rep, parent=parent, arm=arm, state_signature=key,
                                            **{name:z[name] for name in fields}))
                self.days.append(summary)
                if fresh:
                    emit(f"连续 {len(self.days)} 次 · {parent} {arm} {summary['status']} "
                         f"到达 {summary['reached']}/100，动态 {summary['dyn_s']:.3f} 秒")
            if fresh:
                self.save('运行中')
        return states, targets

    def replay(self, rep, directory, states, targets):
        # This schedule is determined by the cold history, not the scores of any treatment.
        todo = pr.cycle(states, FIXED, SEED+rep, 'val')
        panel = dict(plan=self.sig, states=states, sequence=todo)
        f.publish(directory/'fixed.json', f.encoded(panel), self.verify)
        sig = f.digest(f.encoded(panel))
        for j in range(0,len(todo),len(FIXED)):
            chunk = todo[j:j+len(FIXED)]
            key = chunk[0][0]
            check(set(chunk) == {(key,m) for m in FIXED}, 'incomplete arm block')
            meta = states[key]
            snap = pr.snapshot(key,meta)
            refs = {meta['stage']:targets[key]} if key in targets else {}
            batch = []
            for _, arm in chunk:
                place = directory/'fixed'/key/arm
                fresh = self.before(place, False)
                r = recover09.observation(place,[1,key,arm],sig,snap,self.spec['arms'][arm],
                                          meta,refs,self.verify)
                batch.append(dict(rep=rep, **r))
                self.trials.append(batch[-1])
                if fresh and r['status'] != 'Optimal':
                    emit(f"{key} {arm} {r['status']} 未证优，计 45 秒")
            if meta['stage'] in refs:
                opt = float(refs[meta['stage']])
                for r in batch:
                    check(math.isfinite(r['lb']) and r['lb'] <= opt+2.e-4 and
                          (r['ub']==-1 or r['ub']+f.EPS >= opt), 'inconsistent replay bounds')
            n = (j//len(FIXED))+1
            if self.new and (n%20 == 0 or time.monotonic() >= self.flush or n == len(states)):
                emit(f'r{rep} 固定回放已配齐 {n}/{len(states)} 组，累计 {len(self.trials)} 次')
                self.save('运行中')

    def execute(self):
        reason = '全部计划完成'
        try:
            for item in self.spec['rounds']:
                rep = item['rep']
                directory = filesafe(HOME/f'r{rep}')
                states, targets = self.run_days(item, directory)
                self.replay(rep, directory, states, targets)
        except Finish as exc:
            reason = str(exc)
        except KeyboardInterrupt:
            if self.verify:
                raise
            reason = '键盘中断，未完成任务下次重试'
        total = len(self.days)+len(self.captures)+len(self.trials)
        if self.verify:
            receipts = sum(1 for _ in HOME.glob('r*/**/receipt.json'))
            check(total == receipts, 'gap in stored schedule')
            for name, rows in (('days',self.days), ('events',self.events),
                               ('captures',self.captures), ('trials',self.trials)):
                if rows:
                    f.publish(HOME/(name+'.csv'),f.table(rows),True)
        else:
            self.save(reason)
        emit(f'{reason} · 连续 {len(self.days)} 次，录制 {len(self.captures)} 条，'
             f'固定回放 {len(self.trials)} 次 · {HOME/"report.md"}')
        return total


def summary():
    print('夜间实验', '运行或等待中' if launch09.busy(HOME) else '空闲')
    info = HOME/'status.json'
    if info.exists():
        s = f.read(info)
        print(f"{s['time']}  {s['status']}  连续求解 {s['day_runs']} 次，"
              f"录制 {s['recordings']} 条，固定回放已配齐 {s['fixed_groups']} 组")
        print(HOME/'report.md')
    if LOG.exists():
        print('\n'.join(LOG.read_text(encoding='utf-8').splitlines()[-5:]))


def control(action):
    if action == 'status':
        summary()
    elif not launch09.busy(HOME):
        print('当前没有夜间任务，未改变 r09 或其他实验。')
    elif STOP.exists():
        print('已请求暂停。')
    else:
        with STOP.open('xb') as fp:
            fp.write(MARK)
        print('已请求夜间任务在当次求解后暂停。已有收据保留。')


def release():
    if STOP.is_file() and not STOP.is_symlink() and STOP.read_bytes() == MARK:
        STOP.rename(HOME/f'paused-{time.time_ns()}.txt')


def night(action):
    start = time.monotonic()
    verify = action == 'verify'
    plan = HOME/'plan.json'
    if action in ('resume','verify'):
        check(plan.is_file(), '尚无已启动的夜间计划，请先用 run-ai-night.cmd。')
    spec = design()
    check(tuple(DAY)==night_report.DAYS and tuple(FIXED)==night_report.FIXED,'report arms changed')
    if plan.exists():
        f.publish(plan,f.encoded(spec),True)
    emit(f'百客户夜间验证 · r12–r20 · 最多 54 条轨迹 · 6 种连续求解 / 8 种固定回放')
    emit(f"独立程序 {f.sha(pr.EXE)[:12]}  输出 {HOME}")
    if action == 'check':
        emit('CHECK OK  程序、模型与 54 份输入检查通过，没有启动求解。')
        return
    if verify:
        Study(spec,True,0.).execute()
        emit('VERIFIED  已保存的原始记录和汇总一致。')
        return
    release()
    check(not STOP.exists(), '未知暂停标记，保留现场')
    # One experiment at a time. A stale .running file alone is not a lock.
    notice = 0.
    while launch09.busy(launch09.CONTROL) or launch09.busy(ORIGINAL):
        budget(start+9*3600)
        if time.monotonic() >= notice:
            emit('等待 r09 释放运行锁，夜间求解尚未开始，不会同时抢占资源。')
            notice = time.monotonic()+180
        time.sleep(5)
    with f.exclusive(ORIGINAL):
        active = time.monotonic()
        deadline = min(start+9*3600, active+HOURS*3600)
        emit('已取得独占锁。预计停止发起新求解的时间为 ' +
             datetime.fromtimestamp(time.time()+deadline-active).strftime('%m-%d %H:%M:%S'))
        f.publish(plan, f.encoded(spec))
        count = Study(spec,False,deadline).execute()
        if count and not STOP.exists():
            emit('重新读取收据与原始日志并独立复核，不再启动求解。')
            fresh = design()
            f.publish(plan, f.encoded(fresh), True)
            check(Study(fresh,True,0.).execute() == count, 'verification count mismatch')
            emit(f'VERIFIED  本次已核验 {count} 份收据，配齐的对照见 report.md。')


def main():
    global CONSOLE
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('action',nargs='?',default='run',
                     choices=('run','resume','verify','check','status','stop'))
    action = cli.parse_args().action
    for path in (HOME,LOG,STOP,ORIGINAL):
        filesafe(path)
    if action in ('status','stop'):
        control(action)
        return 0
    if action == 'check':
        night(action)
        return 0
    HOME.mkdir(exist_ok=True)
    awake = None
    try:
        with f.exclusive(HOME), LOG.open('a',encoding='utf-8',buffering=1) as stream:
            CONSOLE = stream
            try:
                emit(f'开始 {action}，Python {sys.version.split()[0]}')
                if os.name == 'nt' and action in ('run','resume'):
                    import ctypes
                    awake = ctypes.windll.kernel32.SetThreadExecutionState
                    if not awake(0x80000001):
                        emit('未能暂时阻止系统空闲休眠，请确认电源设置。')
                night(action)
            except (Finish, KeyboardInterrupt) as exc:
                emit(f'PAUSED  {exc}')
                return 2
            except Exception as exc:
                traceback.print_exc(file=stream)
                emit(f'ERROR  {exc}  已保留原始记录。')
                return 1
            finally:
                if awake:
                    awake(0x80000000)
                if action in ('run','resume'):
                    release()
                CONSOLE = None
    except (PermissionError, BlockingIOError) as exc:
        print('不能取得夜间实验运行锁，请检查是否已启动。',exc)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
