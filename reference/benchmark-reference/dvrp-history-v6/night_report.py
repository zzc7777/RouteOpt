"""A pure Markdown summary of paired development runs, including partial nights."""
from collections import Counter, defaultdict
from math import fsum, isclose, isfinite

FIXED = ('A', 'Q12N', 'Q12R', 'Q12X', 'QF8R', 'Q12R2', 'Q12CN', 'Q12CR')
DAYS = ('A', 'Q12N', 'Q12R', 'Q12X', 'QF8R', 'Q12CN')
NUMERIC = 'NumericalUnresolved'


def _id(row):
    return int(row['rep']), row['parent'].lower()


def _complete(row):
    return str(row['complete']).lower() in ('1', 'true')


def _groups(rows, methods):
    groups, meta = defaultdict(dict), {}
    for row in rows:
        key = row['block'] if methods == FIXED else _id(row)
        m = row['arm']
        if m not in methods or m in groups[key]:
            raise ValueError(f'unexpected or repeated observation {key} {m}')
        if methods == FIXED:
            fields = (_id(row), int(row['stage']), row.get('input_sha'))
            if fields != meta.setdefault(key, fields) or fields[1] <= 0:
                raise ValueError(f'unmatched input {key}')
        groups[key][m] = row
    paired = [g for g in groups.values() if len(g) == len(methods)]
    return paired, len(groups) - len(paired)


def _pct(num, den):
    return f'{100*num/den:.2f}%' if den > 0 else '—'


def _save(base, value):
    return _pct(base-value, base)


def _score(row):
    value = float(row['score'])
    expected = 45.
    if row['status'] == 'Optimal':
        elapsed = float(row['bp']) + float(row['copy'])
        if not isfinite(elapsed) or elapsed < 0:
            raise ValueError('invalid stage clock')
        expected = min(45., elapsed)
    if not isclose(value, expected, abs_tol=1.e-7):
        raise ValueError('inconsistent stage score')
    return expected


def _totals(groups):
    return {m: fsum(_score(g[m]) for g in groups) for m in FIXED}


def _event(g):
    r = g['A']
    return f"{r['parent'].upper()} r{int(r['rep']):02d} 第 {r['stage']} 期"


def _fixed(out, trials, captures):
    paired, partial = _groups(trials, FIXED)
    n = len(paired)
    out.extend(['', '## 固定状态回放', '',
                f'八种方法配齐 {n} 组，待配齐 {partial} 组。仅统计已配齐组。'])
    if captures:
        planned, reached, missing = [sum(int(r[k]) for r in captures)
                                     for k in ('planned', 'reached', 'not_reached')]
        out.append(f'冷启动录制 {len(captures)} 条轨迹，计划 {planned} 期，到达 {reached}，'
                   f'未到达 {missing}。未到达的状态不补零。')
    if not paired:
        out.append('暂无配齐的固定状态。')
        return
    totals = _totals(paired)
    a, net = totals['A'], totals['Q12N']
    out += ['', f"完整 AI 对 A 节时 **{_save(a, net)}**，累计从 {a:.3f} 秒到 {net:.3f} 秒。"
            '按各阶段求解与交接合计，含在线推理和完整证明。每阶段上限 45 秒，未证优计满。'
            '不含初始阶段、进程启动和训练。',
            '', '| 方法 | 计分秒 | 对 A 节时 | 证优 | 超时 | 其他未证优 | 相对 A 少证优 | 新增证优 |',
            '|---|---:|---:|---:|---:|---:|---:|---:|']
    for m in FIXED:
        counts = Counter(g[m]['status'] for g in paired)
        lost = sum(g['A']['status'] == 'Optimal' and g[m]['status'] != 'Optimal' for g in paired)
        gained = sum(g['A']['status'] != 'Optimal' and g[m]['status'] == 'Optimal' for g in paired)
        ok, late = counts['Optimal'], counts['TimeLimit']
        out.append(f'| {m} | {totals[m]:.3f} | {_save(a, totals[m])} | {ok}/{n} | '
                   f'{late} | {n-ok-late} | {lost} | {gained} |')
    out += ['', '### 用相同构造流程看学习增量', '',
            '正数表示网络节省时间。学习份额仅对匹配规则计算，分母是 AI 相对 A 节省的秒数。'
            'X 对照只检验历史特征的增量。强规则采用另一种构造方式。',
            '', '| 网络 | 对照 | 多省秒 | 相对对照节时 | 学习份额 |', '|---|---|---:|---:|---:|']
    for m, controls in [('Q12N', ('Q12R', 'Q12X', 'Q12R2', 'QF8R')), ('Q12CN', ('Q12CR', 'QF8R'))]:
        for control in controls:
            diff = totals[control]-totals[m]
            share = _pct(diff, a-totals[m]) if control == controls[0] else '—'
            out.append(f'| {m} | {control} | {diff:+.3f} | {_save(totals[control], totals[m])} | {share} |')
    by_parent = defaultdict(list)
    for g in paired:
        by_parent[g['A']['parent'].upper()].append(g)
    out += ['', '### 母本与敏感性检查', '',
            '每次去掉一个母本的全部披露版本。增量为 Q12R 减 Q12N，用秒表示。',
            '', '| 母本 | 状态 | A 秒 | Q12N 秒 | 对 A 节时 | 增量 | 去掉后节时 | 去掉后增量 |',
            '|---|---:|---:|---:|---:|---:|---:|---:|']
    for parent, groups in sorted(by_parent.items()):
        t = _totals(groups)
        extra = t['Q12R']-t['Q12N']
        keep = len(groups) < n
        saving = _save(a-t['A'], net-t['Q12N']) if keep else '—'
        remain = f"{totals['Q12R']-net-extra:+.3f}" if keep else '—'
        out.append(f"| {parent} | {len(groups)} | {t['A']:.3f} | {t['Q12N']:.3f} | "
                   f"{_save(t['A'], t['Q12N'])} | {extra:+.3f} | {saving} | {remain} |")
    if n > 1:
        out.append('')
        for m, ref in (('Q12N', 'A'), ('Q12N', 'Q12R'), ('Q12CN', 'Q12CR')):
            g = max(paired, key=lambda group: abs(_score(group[ref])-_score(group[m])))
            base, test = totals[ref]-_score(g[ref]), totals[m]-_score(g[m])
            out.append(f'- {m} 与 {ref} 的绝对秒差最大事件为 {_event(g)}。仅去掉该事件后，'
                       f'相对 {ref} 节时 {_save(base, test)}，多省 {base-test:+.3f} 秒。')
    clean = [g for g in paired if not any(r['status'] == NUMERIC for r in g.values())]
    if len(clean) < n:
        out.extend(['', f'各方法同步去掉 {n-len(clean)} 个数值未证优状态，仅供敏感性检查。'])
        if clean:
            t = _totals(clean)
            out.append(f"Q12N 对 A 节时 {_save(t['A'], t['Q12N'])}，比 Q12R 多省 "
                       f"{t['Q12R']-t['Q12N']:+.3f} 秒。Q12CN 比 Q12CR 多省 {t['Q12CR']-t['Q12CN']:+.3f} 秒。")


def _days(out, days):
    groups, partial = _groups(days, DAYS)
    common = [g for g in groups if all(_complete(r) for r in g.values())]
    n = len(groups)
    out += ['', '## 连续动态求解', '',
            f'按母本和披露版本分组。六种方法配齐 {n} 组，待配齐 {partial} 组，共同完成 {len(common)} 组。']
    if not groups:
        out.append('暂无配齐的连续轨迹。')
        return
    out += ['', '完成率以配齐组为分母。时间与里程只在六种方法均完整走完的同一批轨迹上累计。'
            '每种方法自行推进，后续车辆状态可能不同。节时按动态秒合计计算，进程开销另计。',
            '', '| 方法 | 完成 | 完成率 | 动态秒 | 对 A 节时 | 含初始秒 | 里程 | 未完成原因及次数 |',
            '|---|---:|---:|---:|---:|---:|---:|---|']
    base = fsum(float(g['A']['dyn_s']) for g in common)
    for m in DAYS:
        errors = Counter(g[m]['status'] for g in groups if not _complete(g[m]))
        done = n-sum(errors.values())
        why = '、'.join(f'{key} × {value}' for key, value in sorted(errors.items())) or '—'
        cells = '— | — | — | —'
        if common:
            dyn, total, dist = [fsum(float(g[m][k]) for g in common)
                                for k in ('dyn_s', 'total_s', 'distance')]
            cells = f'{dyn:.3f} | {_save(base, dyn)} | {total:.3f} | {dist:.1f}'
        out.append(f'| {m} | {done}/{n} | {_pct(done, n)} | {cells} | {why} |')


def render(days, trials, captures):
    """Summarize verified rows from memory or CSV. Never mix the two clocks."""
    out = ['# 百客户动态求解夜间验证', '',
           '仅限已接触的开发母本。不同披露版本不增加独立母本数。固定回放与连续求解分开统计。',
           '', 'A 关闭增强，Q12N 为完整 AI，Q12R 为匹配规则，Q12X 去掉历史特征后重训，'
           'QF8R 为强规则束搜索，Q12R2 为加强匹配规则，Q12CN 和 Q12CR 分别是简化 AI 与对应规则。']
    _fixed(out, trials, captures)
    _days(out, days)
    return '\n'.join(out) + '\n'
