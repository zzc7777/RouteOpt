"""Run the frozen r09 comparison from CMD. Resume interrupted batches with the same frozen solver."""
import argparse
import csv
import math
from datetime import datetime
import os
from pathlib import Path
import subprocess
import sys
import time

import followup09 as job

ROOT, WORK = job.pr.ROOT, job.pr.WORK
CONTROL = WORK / 'cmd09'
LOG = CONTROL / 'run.log'
OUT = WORK / 'fixed' / 'paired09'
STOP = WORK / 'STOP'
REQUEST = b'run-ai.cmd / paired09 / user pause\n'
PARENTS = {'c107': 100, 'r109': 100, 'rc107': 87, 'c207': 100, 'r209': 100, 'rc207': 100}
METHODS = {
    'A': '关闭历史模块',
    'QF8R': '强规则束搜索',
    'Q12R': '匹配规则',
    'Q12R2': '加强匹配规则',
    'Q12X': '去历史特征重训',
    'Q12N': '完整 AI（主比较）',
    'Q12CR': '简化流程匹配规则',
    'Q12CR2': '简化流程加强规则',
    'Q12CX': '简化流程去历史特征重训',
    'Q12CN': '简化 AI',
}
COUNT = sum(PARENTS.values()) * len(METHODS)


def busy(folder):
    if not (folder / '.running').is_file():
        return False
    try:
        with job.f.exclusive(folder):
            return False
    except (PermissionError, BlockingIOError):
        return True


def status():
    receipts = sum(1 for p in (OUT / 'p1').glob('*/*/receipt.json') if p.is_file())
    print('r09 运行锁', '占用' if busy(CONTROL) or busy(OUT) else '空闲')
    print(f'已保存 {receipts} / {COUNT} 次求解记录。记录完整性以最终复核为准。')
    if STOP.exists():
        print('当前存在暂停标记', STOP)
    if (OUT / 'report.md').is_file():
        print('已生成核验报告', OUT / 'report.md')
    if LOG.is_file():
        print('日志', LOG)
        print('\n'.join(LOG.read_text(encoding='utf-8').splitlines()[-4:]))


def request_stop():
    # The research protocol's STOP is shared. Only signal our own active run.
    if not (busy(CONTROL) and busy(OUT)):
        print('当前没有正在求解的 CMD 批次，未创建暂停标记。')
        return
    try:
        with STOP.open('xb') as marker:
            marker.write(REQUEST)
        print('已请求暂停。当前求解完成后不再启动下一次。请等原窗口退出后续跑。')
    except FileExistsError:
        print('已存在暂停标记，保留原文件。')


def release_request():
    # Leave manual stop markers and other experiments untouched.
    if not STOP.is_symlink() and STOP.is_file() and STOP.read_bytes() == REQUEST:
        STOP.rename(CONTROL / f'paused-{time.time_ns()}.txt')


def stage(action, emit):
    emit(f'开始 {action}')
    driver = Path(job.__file__)
    if (action in ('run', 'verify') and ((OUT/'recovery.json').exists() or
            (action == 'run' and (OUT/'plan.json').is_file() and not (OUT/'trials.csv').exists()))):
        driver = driver.with_name('recover09.py')
        emit('按原计划恢复并核验。完整定价后数值界不足的记录单列未证优，计 45 秒。')
    cmd = [sys.executable, '-B', '-u', '-X', 'utf8', str(driver), action]
    env = dict(os.environ, PYTHONIOENCODING='utf-8')
    with subprocess.Popen(cmd, cwd=ROOT, env=env, stdout=subprocess.PIPE,
                          stderr=subprocess.STDOUT, text=True, encoding='utf-8',
                          errors='replace') as proc:
        last = ''
        for line in proc.stdout:
            last = line.rstrip()
            emit(last)
        rc = proc.wait()
    if rc and last.endswith('paused before starting another solve'):
        raise InterruptedError('已暂停。再次运行 run-ai.cmd 将从已核验的记录继续。')
    if rc:
        raise RuntimeError(f'{action} 失败，退出码 {rc}。保留全部记录，请检查上方日志。')


def rows(path):
    with path.open(encoding='utf-8-sig', newline='') as stream:
        return list(csv.DictReader(stream))


def pct(value):
    return '—' if value in ('', None) else f'{float(value):.2f}%'


def failure_notes(folder):
    path = folder/'trials.csv'
    if not path.is_file():
        return ''
    records = rows(path)
    failures = [r for r in records if r['status'] == 'NumericalUnresolved']
    if not failures:
        return ''
    dropped = {r['block'] for r in failures}
    lines = ['', '## 数值未证优与敏感性检查', '',
             '本批使用恢复协议。下列各项完成定价后数值界不足，退出码 1，状态保留为 '
             'NumericalUnresolved。主表每项计 45 秒，不计为超时或证优。'
             '外部计时含异常处理，不用于节时率。', '']
    for r in failures:
        lines.append(f"- {r['block']} · {r['arm']} · 阶段与交接实耗 "
                     f"{float(r['bp']) + float(r['copy']):.4f} 秒")
    kept = [r for r in records if r['block'] not in dropped]
    if kept:
        job.st.validate_pairs(kept, job.ORDER, 1)
        totals = {m: math.fsum(float(r['score']) for r in kept if r['arm'] == m)
                  for m in job.ORDER}
        lines += ['', f'仅作敏感性检查。对所有方法同时去掉上述 {len(dropped)} 个状态，'
                  f'剩余 {len(kept)//len(job.ORDER)} 个状态，不替换主表。', '',
                  '| 方法 | 累计秒 | 相对 A 节时 |', '|---|---:|---:|']
        for m, t in totals.items():
            rate = 100*(1-t/totals['A']) if totals['A'] else None
            lines.append(f'| {m} | {t:.3f} | {pct(rate)} |')
    return '\n'.join(lines) + '\n'


def report(folder):
    # Called only after the selected driver verified all receipts and tables.
    summary = {r['arm']: r for r in rows(folder / 'summary.csv')}
    reach = rows(folder / 'reach.csv')
    parents = {(r['arm'], r['parent']): r for r in rows(folder / 'parents.csv')}
    effects = {(r['candidate'], r['control']): r for r in rows(folder / 'effects.csv')}
    job.check(len(reach) == 6 and {r['parent']: int(r['reached']) for r in reach} == PARENTS
              and sum(int(r['not_reached']) for r in reach) == 13, 'unexpected coverage')
    job.check(set(summary) == set(METHODS) and len(parents) == 60 and
              all(int(r['states']) == 587 for r in summary.values()), 'incomplete results')
    lines = [
        '# 百客户 r09 固定状态验证',
        '',
        '6 个已见验证母本共 600 个计划事件。RC107 录制在第 87 次事件超时，保留该事件。'
        '未到达的 13 次不补零。其余 587 份相同输入各比较 10 种方法，共 5,870 次。',
        '',
        '按完整阶段求解加历史交接累计，相对同批 A 计算节时。每次上限 45 秒，未证优计满。'
        '不含初始阶段、启动进程和离线训练。结果限于固定状态回放，独立测试与全天实耗另行评价。',
        '',
        '| 方法 | 累计秒 | 对 A 节时 | 证优数 | A 证优而本方法未证优 | 去掉任一母本后的最低节时 |',
        '|---|---:|---:|---:|---:|---:|',
    ]
    for m, label in METHODS.items():
        s = summary[m]
        lines.append(f"| {m} {label} | {float(s['seconds']):.3f} | {pct(s['saving'])} | "
                     f"{s['solved']} | {s['lost']} | {pct(s['min_without_parent'])} |")
    lines += ['', '## 学习贡献', '',
              '额外节时相对该行对照计算。学习份额只对匹配规则且总节时为正时解释，'
              '计算为（规则秒数 − AI 秒数）÷（A 秒数 − AI 秒数）。',
              '', '| AI | 对照 | 额外节省秒 | 相对对照节时 | 占总节时 |',
              '|---|---|---:|---:|---:|']
    for m in ('Q12N', 'Q12CN'):
        for ref in (m[:-1]+'R', m[:-1]+'R2', m[:-1]+'X', 'QF8R'):
            e = effects[m, ref]
            lines.append(f"| {m} | {ref} | {float(e['saved_s']):+.3f} | "
                         f"{pct(e['saving'])} | {pct(e['ordered_share'])} |")
    lines += ['', '## 分母本复查', '',
              '| 母本 | 事件数 | A 秒 | 强规则对 A 节时 | 完整 AI 对 A 节时 | 简化 AI 对 A 节时 | 完整 AI 比匹配规则多省秒 |',
              '|---|---:|---:|---:|---:|---:|---:|']
    for p, count in PARENTS.items():
        a, beam, n, cn, r = [parents[m, p] for m in ('A', 'QF8R', 'Q12N', 'Q12CN', 'Q12R')]
        lines.append(f"| {p.upper()} | {count} | {float(a['seconds']):.3f} | {pct(beam['saving'])} | "
                     f"{pct(n['saving'])} | {pct(cn['saving'])} | {float(r['seconds'])-float(n['seconds']):+.3f} |")
    return '\n'.join(lines) + '\n' + failure_notes(folder)


def launch(action):
    with LOG.open('a', encoding='utf-8', buffering=1) as log:
        def emit(msg):
            line = datetime.now().strftime('[%Y-%m-%d %H:%M:%S] ') + msg
            print(line, file=log, flush=True)
            print(line, flush=True)
        try:
            emit(f'百客户 r09 验证 | {action} | 6 条轨迹 | 587 个固定输入 × 10 种方法')
            emit(f'Python {sys.version.split()[0]}  日志 {LOG}')
            job.check(job.ORDER == list(METHODS), 'unexpected set or order of methods')
            if action == 'check':
                stage('check', emit)
                emit('CHECK OK  输入和环境检查通过，未启动求解。')
                return 0
            if action == 'verify':
                job.check((OUT / 'plan.json').is_file(), '尚无批次可供核验。')
            elif not (OUT / 'report.md').exists():
                if action == 'resume':
                    job.check((OUT / 'plan.json').is_file(), '没有可续跑的批次，请直接运行 run-ai.cmd。')
                release_request()
                job.check(not STOP.exists(), f'已有其他暂停标记，请先确认其归属。{STOP}')
                emit('先检查程序、权重和输入，再按既定顺序求解。另开 CMD 用 run-ai.cmd status 查看，用 run-ai.cmd stop 暂停。')
                # The frozen "run" command performs the entire input check before the first solve.
                stage('run', emit)
            stage('verify', emit)
            job.f.publish(OUT / 'report.md', report(OUT).encode('utf-8'))
            if (OUT/'recovery.json').exists():
                count = sum(r['status'] == 'NumericalUnresolved' for r in rows(OUT/'trials.csv'))
                emit(f'RECOVERY VERIFIED  5,870 条记录核验通过，其中数值未证优 {count} 条。')
            else:
                emit('VERIFIED  5,870 条求解记录核验通过。')
            emit(f'中文报告 {OUT / "report.md"}')
            return 0
        except (KeyboardInterrupt, InterruptedError) as exc:
            emit('PAUSED  ' + (str(exc) or '手动中断。等待子进程结束后再运行原命令。'))
            return 2
        except (OSError, ValueError, RuntimeError, KeyError) as exc:
            emit(f'ERROR  {exc}')
            return 1
        finally:
            if action in ('run', 'resume') and not busy(OUT):
                release_request()


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('action', nargs='?', default='run',
                     choices=('run', 'check', 'status', 'stop', 'resume', 'verify'))
    action = cli.parse_args().action
    if any(p.resolve() != p for p in (CONTROL, OUT, LOG, STOP)):
        raise RuntimeError('Redirected r09 output directory')
    if action == 'status':
        status()
        return 0
    if action == 'stop':
        request_stop()
        return 0
    CONTROL.mkdir(parents=True, exist_ok=True)
    try:
        with job.f.exclusive(CONTROL):
            return launch(action)
    except (PermissionError, BlockingIOError) as exc:
        print('无法锁定或写入运行目录，请检查是否已有同批任务。', exc)
        return 1


if __name__ == '__main__':
    sys.exit(main())
