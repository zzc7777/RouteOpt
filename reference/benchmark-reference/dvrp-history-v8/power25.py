"""Read-only power overlap audit for one named hp25 batch, including frozen panels.

    python -B power25.py --path build/hp25/cohorts/half200 --guard 90
    python -B power25.py --path build/hp25/runs/entry200 --since 2026-12-31T23:30+08:00 --until 2027-01-01T00:05+08:00
    python -B power25.py --path build/hp25/runs/entry200 --interval 2026-12-31T23:59+08:00 2027-01-01T00:01+08:00

Only receipt.json is read. log.txt and stages.csv are stat'ed, never opened.
Each receipt represents a whole invocation, possibly a replay pack or a day.
Overlapping wall time is exposure, not an estimate of the slowdown. No timing
or result is edited. Exit 0 means no overlap with the stated evidence, 1 means
possible exposure, and 2 means missing or incomplete evidence. Use --json for
all job times, including those outside the stated evidence. No solver import.
"""
import argparse
import datetime as dt
import json
import math
import os
from pathlib import Path
import re
import subprocess
import sys
import time

BASE = Path(__file__).resolve().parents[3] / 'build' / 'hp25'
NAME = r'[a-zA-Z0-9][a-zA-Z0-9_-]*'
VALID = r'(?:nds|layout|windows)/valid/'
ALLOWED = (
    (rf'runs/{NAME}', 'p[12]/*/*'),
    (rf'training_pairs/{NAME}', 'p[12]/*/*'),
    (r'(?:windows|nds|layout)/test', 'pair/g*/*'),
    (r'(?:windows|nds|layout)/test', 'cold_recheck/record/*'),
    (r'rollouts/(?:gh|windows|layout|nds)', 'p[12]/*/*'),
    (rf'cohorts/{NAME}', 'source/*'),
    (rf'{VALID}runs/{NAME}', 'pair/g*/*'),
    (rf'{VALID}cold_recheck', 'record/*'),
    (rf'flows/(?:200|800|half200|half800|nds-valid|layout-valid|windows-valid)/{NAME}', 'p[12]/*/*'),
)
UTC = dt.timezone.utc


def instant(s):
    stamp = dt.datetime.fromisoformat(s)
    if stamp.tzinfo is None:
        raise argparse.ArgumentTypeError('use an ISO date and explicit UTC offset, e.g. 2027-01-01T00:03:25+08:00')
    return stamp.timestamp()


def show(t):
    return dt.datetime.fromtimestamp(t, UTC).astimezone().isoformat(timespec='milliseconds')


def require(value, message):
    if not value:
        raise ValueError(message)


def checked(path):
    require(path.resolve(strict=True) == path, 'redirected timestamp path')
    return path


def jobs(path):
    path = path.absolute()
    require('..' not in path.parts, 'ambiguous timestamp path')
    if path == BASE.parent/'hp25-evaluation'/'gh':
        patterns = ['record/*', 'p[12]/*/*']
    else:
        require(path.is_relative_to(BASE), 'expected an hp25 batch or the frozen GH evaluation')
        rel = path.relative_to(BASE).as_posix()
        patterns = [g for r,g in ALLOWED if re.fullmatch(r, rel)]
    require(patterns, 'choose a single run, capture cohort, frozen panel or rollout')
    checked(path)
    found, missing, extras = [], [], []
    for root in sorted({p for pattern in patterns for p in path.glob(pattern)}):
        who = root.relative_to(path).as_posix()
        try:
            checked(root)
            receipt = checked(root / 'receipt.json')
            info = json.loads(receipt.read_bytes())
            token = info['folder']
            require(re.fullmatch('[0-9a-f]{8}', token), 'invalid folder')
            require({'log.txt', 'stages.csv'} <= set(info['raw']), 'missing time anchors')
            log, stages = [checked(root / token / f).stat() for f in ('log.txt', 'stages.csv')]
            outer = float(info['outer'])
            # protocol.child opens log.txt, starts perf_counter, then runs the
            # solver. The stage CSV is created after startup. Both output
            # handles close before the caller hashes files and writes receipt.
            start = birth(log)
            end = start + outer
            last = max(log.st_mtime, stages.st_mtime)
            require(stages.st_size and math.isfinite(outer) and outer > 0, 'empty stages or bad outer')
            require(start - .1 <= birth(stages) <= end + .1 and
                    end - 1 <= last <= end + .25 and receipt.stat().st_mtime >= end - .1,
                    'inconsistent file clocks versus outer, inspect copied files or clock changes')
            found.append((who, token, start, max(last, end), outer))
            extras.extend(who+'/'+p.name for p in root.iterdir()
                          if p.name != token and re.fullmatch('[0-9a-f]{8}', p.name))
        except (OSError, KeyError, TypeError, ValueError) as exc:
            missing.append([who, str(exc)])
    return found, missing, extras


def birth(stat):
    if hasattr(stat, 'st_birthtime'):
        return stat.st_birthtime
    if os.name == 'nt':
        return stat.st_ctime  # Python <3.12 on Windows
    raise ValueError('creation time unavailable on this file system')


# Keep the script constant. DateTimeOffset avoids local DST ambiguity in
# Event Log queries. Include the last event before the requested window.
QUERY = r"""
$ErrorActionPreference = 'Stop'
[Console]::OutputEncoding = [Text.UTF8Encoding]::new($false)
$start = [DateTimeOffset]::FromUnixTimeMilliseconds([long]$env:POWER25_START).UtcDateTime
$end = [DateTimeOffset]::FromUnixTimeMilliseconds([long]$env:POWER25_END).UtcDateTime
function Get-RouteOptPowerEvents([DateTime]$upper, [bool]$prior) {
    # FilterHashtable on some Windows PowerShell builds converts UTC inputs
    # twice. FilterXPath compares the UTC system timestamp without conversion.
    $stamp = $upper.ToString('o')
    $condition = "@SystemTime <= '$stamp'"
    if (-not $prior) {$condition += " and @SystemTime >= '$($start.ToString('o'))'"}
    $query = "*[System[Provider[@Name='Microsoft-Windows-Kernel-Power'] and EventID=105 and TimeCreated[$condition]]]"
    $parameters = @{LogName='System'; FilterXPath=$query; ErrorAction='Stop'}
    if ($prior) {$parameters.MaxEvents=1}
    try {
        Get-WinEvent @parameters | ForEach-Object {
            $value = $_.Properties[0].Value
            if ($value -isnot [bool]) {throw 'Unexpected Kernel-Power 105 payload'}
            [PSCustomObject]@{time=$_.TimeCreated.ToUniversalTime().ToString('o'); ac=$value; id=$_.RecordId}
        }
    } catch {
        if ($_.FullyQualifiedErrorId -notlike 'NoMatchingEventsFound*') {throw}
    }
}
$events = @(Get-RouteOptPowerEvents ($start.AddTicks(-1)) $true) + @(Get-RouteOptPowerEvents $end $false)
ConvertTo-Json -InputObject $events -Compress
"""


def events(lo, hi):
    require(os.name == 'nt', 'automatic audit requires Windows, use --interval for explicit dates')
    env = dict(os.environ, POWER25_START=str(math.floor(lo*1000)), POWER25_END=str(math.ceil(hi*1000)))
    proc = subprocess.run(['powershell.exe', '-NoProfile', '-NonInteractive', '-Command', QUERY],
                          capture_output=True, timeout=45, env=env, encoding='utf-8', errors='replace',
                          creationflags=subprocess.CREATE_NO_WINDOW)
    require(proc.returncode == 0, 'cannot read Windows System events. '+proc.stderr.strip()[:400])
    records = json.loads(proc.stdout.lstrip('\ufeff'))
    require(isinstance(records, list) and all(type(e['ac']) is bool for e in records), 'invalid power events')
    return sorted((instant(e['time']), e['id'], e['ac']) for e in records)


def off_times(records, lo, hi, issues):
    prior = [ac for t, _, ac in records if t < lo]
    changes = [(t, ac) for t, _, ac in records if lo <= t <= hi]
    if not changes:
        issues.append('No Kernel-Power 105 transitions in query window. Continuous AC is unverified.')
    if not prior and not changes:
        return []
    # A first reconnect with no prior record gives a conservative left bound.
    disconnected = not prior[-1] if prior else changes[0][1]
    if not prior:
        issues.append('Unknown starting power state. Initial state inferred from first transition.')
    since = lo if disconnected else None
    windows = []
    for t, ac in changes:
        if ac and since is not None:
            windows.append((since, t))
            since = None
        elif not ac and since is None:
            since = t
    if since is not None:
        windows.append((since, hi))
        issues.append('No reconnect observed before the end of the query.')
    return windows


def merge(ranges):
    groups = []
    for a, b in sorted(ranges):
        require(math.isfinite(a) and math.isfinite(b) and a <= b, 'range start must not follow end')
        if groups and a <= groups[-1][1]:
            groups[-1] = (groups[-1][0], max(groups[-1][1], b))
        else:
            groups.append((a, b))
    return groups


def overlap(start, end, windows):
    return sum(max(0., min(b, end) - max(a, start)) for a, b in windows)


def summarize(tasks, windows, guard):
    core = merge(windows)
    envelope = merge((a-guard, b+guard) for a, b in core)
    rows = []
    for name, folder, begin, end, outer in tasks:
        direct = overlap(begin, end, core)
        combined = overlap(begin, end, envelope)
        risk = 'off' if direct > 0 else 'guard' if combined > 0 else 'no_observed_overlap'
        rows.append(dict(job=name, folder=folder, start=show(begin), end=show(end), outer_s=outer,
                         risk=risk, off_s=direct, guard_only_s=combined-direct))
    return rows


def selfcheck():
    a = instant('2026-12-31T23:59:45+08:00')
    b = instant('2027-01-01T00:00:15+08:00')
    assert b == instant('2026-12-31T16:00:15Z') and b-a == 30
    messages = []
    cuts = off_times([(a-12, 1, True), (a, 2, False), (b, 3, True)], a-10, b+110, messages)
    assert cuts == [(a, b)] and not messages
    tasks = [('p1/b1/A','deadbeef',lo,hi,hi-lo) for lo,hi in (
        (a-95,a-90), (a-3,a+5), (b+5,b+15), (b+90,b+100), (a,b+20))]
    rows = summarize(tasks, cuts+[(a+2,a+12)], 90)
    assert [r['risk'] for r in rows] == ['no_observed_overlap','off','guard','no_observed_overlap','off']
    assert [r['off_s'] for r in rows] == [0,5,0,0,30] and rows[4]['guard_only_s']==20
    assert off_times([(a-1,1,False)],a,b,messages)==[(a,b)] and messages
    assert off_times([],a,b,messages)==[] and len(messages)>=2
    print('Cross-midnight, offset, exact endpoint, overlapping guard and missing history checks passed.')


def main():
    cli = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    cli.add_argument('--path', type=Path)
    cli.add_argument('--since', type=instant, help='inclusive Windows query start, with UTC offset')
    cli.add_argument('--until', type=instant, help='inclusive Windows query end, with UTC offset')
    cli.add_argument('--interval', type=instant, nargs=2, action='append', metavar=('START', 'END'),
                     help='explicit outage with UTC offsets. Repeat for multiple outages. No event-log query.')
    cli.add_argument('--guard', type=float, default=90., help='seconds on both sides of each outage (default 90)')
    cli.add_argument('--json', action='store_true', help='print per-task timing metadata')
    cli.add_argument('--selfcheck', action='store_true')
    opt = cli.parse_args()
    if opt.selfcheck:
        selfcheck()
        return 0
    if not opt.path or not math.isfinite(opt.guard) or opt.guard < 0:
        cli.error('--path and a nonnegative finite --guard are required')
    if opt.interval and (opt.since is not None or opt.until is not None):
        cli.error('use --interval or Windows log bounds, not both')
    tasks, skipped, unreceipted = jobs(opt.path)
    require(tasks, 'no usable receipts in this folder. '+str(skipped[:2]))
    earliest = min(t[2] for t in tasks)
    latest = max(t[3] for t in tasks)
    issues = []
    if skipped:
        issues.append('Some receipts are missing or ambiguous. See skipped.')
    if unreceipted:
        issues.append('Extra attempt folders are not referenced by a receipt. See unreceipted.')
    data = dict(batch=opt.path.as_posix(), first=show(earliest), last=show(latest), guard_s=opt.guard,
                skipped=skipped, unreceipted=unreceipted, warnings=issues)
    if opt.interval:
        windows = merge(opt.interval)
        data['source'] = 'explicit intervals only'
    else:
        now = time.time()
        lo = opt.since if opt.since is not None else earliest - max(1800., opt.guard)
        hi = opt.until if opt.until is not None else min(now, latest+max(1800., opt.guard))
        require(lo < hi <= now, 'provide chronological past query bounds')
        if lo > earliest-opt.guard or hi < latest+opt.guard:
            issues.append('Query excludes some jobs or part of the guard period.')
        records = events(lo,hi)
        windows = off_times(records,lo,hi,issues)
        data.update(source='Windows System Kernel-Power 105', query=[show(lo),show(hi)],
                    transitions=[[show(t), ac] for t, _, ac in records if lo<=t<=hi])
    rows = summarize(tasks,windows,opt.guard)
    data.update(outages=[[show(a),show(b)] for a,b in windows], receipts=len(rows),
                off_jobs=sum(r['risk']=='off' for r in rows), guard_only_jobs=sum(r['risk']=='guard' for r in rows),
                process_s=sum(t[4] for t in tasks), off_s=sum(r['off_s'] for r in rows),
                guard_only_s=sum(r['guard_only_s'] for r in rows), tasks=rows)
    if opt.json:
        print(json.dumps(data, ensure_ascii=False, allow_nan=False, indent=2))
    else:
        print(data['source'],data['batch'],data['first'],'to',data['last'])
        if 'query' in data:
            print('query',*data['query'],'transitions',data['transitions'])
        print('outages',data['outages'],'guard each side (s)',opt.guard)
        print('receipts',len(rows),'direct',data['off_jobs'],'guard-only',data['guard_only_jobs'],
              'outer_s',round(data['process_s'],4),'off_s',round(data['off_s'],4),
              'guard_only_s',round(data['guard_only_s'],4))
        for r in rows:
            if r['risk']!='no_observed_overlap':
                print(r['risk'],r['job'],r['folder'],r['start'],r['end'],'off_s',round(r['off_s'],4),
                      'guard_only_s',round(r['guard_only_s'],4))
        for note in issues:
            print('UNVERIFIED',note)
        if skipped:
            print('skipped',skipped)
        if unreceipted:
            print('unreceipted',unreceipted)
    return 2 if issues else int(bool(data['off_jobs'] or data['guard_only_jobs']))


if __name__=='__main__':
    try:
        sys.exit(main())
    except (OSError, KeyError, TypeError, ValueError, OverflowError, subprocess.SubprocessError) as exc:
        print('UNVERIFIED',exc,file=sys.stderr)
        sys.exit(2)
