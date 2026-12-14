"""Budgeted production-profile experiments; separate cases/batches, immutable results.

Examples: --output build/alignment-20261202/dev-root --exe <dvrp_solve.exe>
 --cases rc101 --profile baseline --seconds 60 --extra-json <array.json>
No auto-build, no best-known UB in the CPLEX primary track. The optional cutoff
track is explicit. Executable and adjacent DLLs are copied before measurement.
"""
import argparse
from collections import Counter
import json
import math
from pathlib import Path
import re
import shutil
import sys

sys.dont_write_bytecode = True
import alignment_harness as h
import run_routeopt_baseline as b
import static_gap_baseline as controls
sys.path.insert(0, str(Path(__file__).resolve().parent.parent/'cuts'))
import run_solomon56 as solomon

PRIMARY = 'c101,c103,c104,c201,c203,c204,r101,r103,r112,r201,r202,r211,rc101,rc103,rc104,rc201,rc203,rc204'.split(',')
SECONDARY = 'c101,c201,r101,r201,rc101,rc201'.split(',')

# The imported audit code is part of the experiment, not just the solver binary.
# Capture it before preparation and refuse subsequent source changes.
AUDIT_TOOLS = tuple(Path(x).resolve() for x in
                    (__file__, h.__file__, b.__file__, controls.__file__, solomon.__file__, b.CHECKER))
LOADED_TOOL_HASHES = {str(p): b.digest(p) for p in AUDIT_TOOLS}


def freeze_audit_tools(output, tool_hashes=None):
    tool_hashes = LOADED_TOOL_HASHES if tool_hashes is None else tool_hashes
    record = dict(sourceHashes={}, frozenHashes={})
    for filename, digest in tool_hashes.items():
        source = Path(filename).resolve()
        relative = source.relative_to(h.ROOT).as_posix()
        target_relative = 'audit-tools/' + relative
        if not source.is_file() or b.digest(source) != digest:
            raise ValueError('Audit tool changed after import: ' + relative)
        target = b.child_path(output, target_relative)
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(source, target)
        record['sourceHashes'][relative] = digest
        record['frozenHashes'][target_relative] = digest
    verify_audit_tools(output, record)
    return record


def verify_audit_tools(output, record):
    changed = b.changed(h.ROOT, record['sourceHashes']) + b.changed(output, record['frozenHashes'])
    if changed:
        raise ValueError('Audit tool provenance changed: ' + repr(changed[:5]))


def freeze_inputs(output, cases):
    """Freeze original and eight-column inputs before any solver is started."""
    records, stages = {}, {}
    for case in cases:
        relative = f'reference/instance/solomon-100/In/{case}.txt'
        source = h.ROOT / relative
        original = output / 'original-inputs' / source.name
        original.parent.mkdir(parents=True, exist_ok=True)
        source_hash = b.digest(source)
        shutil.copy2(source, original)
        if b.digest(source) != source_hash or b.digest(original) != source_hash:
            raise ValueError('Input changed during freeze: ' + case)
        text, stage = solomon.input_data(original)
        fixture = output / (case + '.txt')
        b.atomic_text(fixture, text)
        records[case] = dict(source=relative, sourceHash=source_hash,
                             original=original.relative_to(output).as_posix(), originalHash=source_hash,
                             dvrp=fixture.relative_to(output).as_posix(), dvrpHash=b.digest(fixture))
        stages[case] = stage
        verify_input(output, records[case])
    return records, stages


def verify_input(output, record):
    checks = ((h.ROOT, record['source'], record['sourceHash']),
              (output, record['original'], record['originalHash']),
              (output, record['dvrp'], record['dvrpHash']))
    for root, name, digest in checks:
        if b.changed(root, {name: digest}):
            raise ValueError('Frozen input changed: ' + name)


def one_fields(log, prefix):
    lines = re.findall('^'+prefix+r' (.*)$', log, re.M)
    if len(lines) != 1:
        raise ValueError('Expected one '+prefix+' record, got '+str(len(lines)))
    return solomon.fields(lines[0])


def numeric(value):
    if value in ('NA', 'null', None):
        return None
    x = float(value)
    if not math.isfinite(x):
        raise ValueError('Nonfinite result')
    return x


def family(case):
    # C1/R1/RC1 vs C2/R2/RC2, not just the six representative names.
    return 'type1' if re.fullmatch(r'(?:c|r|rc)1\d\d', case) else 'type2'


def report(output, rows, complete=False):
    b.dump(output/'results.json',rows)
    summary=dict(complete=complete,statuses=dict(Counter(x['status'] for x in rows)),results=rows)
    b.dump(output/'summary.json',summary)
    lines=['# 性能主链对齐实测', '', '每行是单次串行运行，不是中位数。超时不记成最优；参考阈值不是整数见证。', '',
           '| 实例 | 程序 | 状态 | 墙钟秒 | UB | LB | 路线核查 |',
           '| --- | --- | --- | ---: | ---: | ---: | --- |']
    for r in rows:
        lines.append(f"| {r['case']} | {r['engine']} | {r['status']} | {r['execution']['wallSeconds']:.3f} | {r['ub']} | {r['lb']} | {r['validated']} |")
    lines+=['', '配置/源码与二进制来源：manifest.json；逐次命令、stdout、stderr、峰值内存和外部截止：结果 work 字段；累计预算：主目录 budget.json。']
    b.atomic_text(output/'summary.md','\n'.join(lines)+'\n')


def read_upper_changes(events, nodes, row, reference):
    """Only stage-verified strict improvements; never treat a cutoff as a plan."""
    if not events and not any('ub_updates' in n for n in nodes):
        return  # Before the per-node UB trace.
    allowed = {'cg_session', 'cg_return', 'recovery', 'post_cg_pool', 'enumeration', 'branch_probe'}
    elapsed = numeric(row['metrics']['elapsed_seconds'])
    current, last, pos = None, 0., 0
    for node in nodes:
        if numeric(node['entry_ub']) != current:
            raise ValueError('Entry UB disagrees with accepted improvements')
        count = int(node['ub_updates'])
        if count < 0 or count > len(events)-pos:
            raise ValueError('Missing UB improvement')
        for record in events[pos:pos+count]:
            value, at = numeric(record['route_ub']), numeric(record['seconds'])
            if (record['schema'] != '1' or record['stage'] != node['stage'] or
                    record['node'] != node['node'] or record['source'] not in allowed or
                    at is None or elapsed is None or not last <= at <= elapsed + 1e-6 or
                    value is None or value < reference-1e-5 or (current is not None and value >= current)):
                raise ValueError('Invalid UB improvement')
            current, last = value, at
        pos += count
    if pos != len(events) or current != row['ub']:
        raise ValueError('Final UB disagrees with accepted improvements')
    row['upperProgress'] = events


def read_root_work(groups, roots, nodes, row):
    """Counters refer to the pass that ran, not the decision made at its end."""
    if not groups and not any('work_groups' in n for n in nodes):
        return
    allowed = {'initial', 'ng_recovery', 'ng_strengthen', 'ng_mandatory', 'ng_rollback',
               'cut_rcc', 'cut_rank1', 'cut_arc', 'retirement', 'cut_shrink', 'cut_rollback', 'capacity_repair'}
    names = {r['work'] for r in groups}
    if (not names <= allowed or len(names) != len(groups) or len(groups) != int(nodes[0]['work_groups']) or
            any(int(n['work_groups']) for n in nodes[1:]) or
            any(r['schema'] != '1' or r['stage'] != nodes[0]['stage'] for r in groups) or
            any(r['work'] not in names if r['level'] != 'none' else r['work'] != 'none' for r in roots)):
        raise ValueError('Invalid root work breakdown')
    for tier in ('light', 'heavy', 'exact'):
        if sum(int(g[tier]) for g in groups) != int(nodes[0][tier]):
            raise ValueError('Root work disagrees with formal pricing: ' + tier)
        for group in groups:
            observed = sum(r['level'] == tier and r['work'] == group['work'] for r in roots)
            count = int(group[tier])
            if observed > count or (tier == 'exact' and observed != count):
                raise ValueError('Root work disagrees with samples: ' + tier)
    row['rootWork'] = groups


def check_branch_trace(nodes, metrics, revision=0):
    # Earlier snapshots did not report the actual side at the parent.
    if not any('side' in n or 'parent' in n or 'enum_status' in n for n in nodes):
        return
    seen, siblings, attempts = {}, set(), []
    for n in nodes:
        parent, side = n['parent'], n['side']
        if not seen:
            if n['node'] != '0' or parent != 'NA' or side != 'NA' or int(n['depth']):
                raise ValueError('Invalid root visit')
        elif (parent not in seen or 'choice' not in seen[parent] or side not in ('minus', 'plus')
              or int(n['depth']) != int(seen[parent]['depth']) + 1 or (parent, side) in siblings):
            raise ValueError('Invalid branch parent or repeated side')
        siblings.add((parent, side))
        if 'choice' in n or 'flow' in n:
            flow = numeric(n.get('flow'))
            if not n.get('choice') or flow is None or not 0 < flow < 1:
                raise ValueError('Missing or nonfractional branching decision')
        probing = any(k.startswith('probe_') for k in n)
        seeds = {'seed_before', 'seed_after'}
        if seeds.intersection(n) or (revision >= 9 and probing):
            if not probing or not seeds.issubset(n) or not 0 <= int(n['seed_after']) <= int(n['seed_before']):
                raise ValueError('Invalid branch seed counts')
        if probing:
            seconds = numeric(n['probe_seconds'])
            if seconds is None or seconds < 0 or int(n['probe_cg']) < 0:
                raise ValueError('Invalid probe time or pricing count')
            for tier in ('lp', 'heur', 'exact'):
                requested, attempted, paired = map(int, n['probe_' + tier].split('/'))
                if not 0 <= 2 * paired <= attempted <= 2 * requested:
                    raise ValueError('Invalid paired branch tests: ' + tier)
            if 'probe_side_seconds' in n:
                parts = [numeric(t) for t in n['probe_side_seconds'].split('/')]
                if (len(parts) != 3 or any(t is None or t < 0 for t in parts)
                        or sum(parts) > seconds + 1e-6):
                    raise ValueError('Invalid branch side time')
        counts = {'support_labels', 'support_checks', 'support_prunes'}
        support = counts | {'support_step', 'support_reused'}
        if support.intersection(n) or (revision >= 9 and 'enum_status' in n):
            if ('enum_status' not in n or not (counts | {'support_step'}).issubset(n)
                    or (revision >= 9 and 'support_reused' not in n)
                    or any(int(n[k]) < 0 for k in counts)
                    or not 0 <= int(n.get('support_reused', 0)) <= int(n['support_labels'])
                    or n['support_step'] not in ('start', 'bounds', 'support_backward', 'support_forward',
                                                 'last_backward', 'last_forward', 'elementary_backward',
                                                 'elementary_forward', 'joins', 'recover', 'done')
                    or (n['support_step'] == 'done') != (n['enum_status'] == 'Complete')):
                raise ValueError('Invalid completion-table evidence')
        times = ('enum_search_seconds', 'enum_final_seconds', 'enum_solver_seconds')
        if set(times + ('enum_recovered_rows',)).intersection(n) or (revision >= 9 and 'enum_status' in n):
            search, final, solver = (numeric(n.get(k)) for k in times)
            recovered = int(n.get('enum_recovered_rows', -1))
            if ('enum_status' not in n or recovered < 0 or None in (search, final, solver)
                    or search < 0 or not 0 <= solver <= final
                    or (n['enum_status'] != 'Complete' and (final or recovered))):
                raise ValueError('Invalid final MIP evidence')
        if 'enum_status' in n:
            attempts.append(n)
            if (n['enum_status'] not in ('Complete', 'NotApplicable', 'ResourceLimit', 'TimeLimit', 'Error')
                    or (n['enum_status'] != 'Complete' and int(n['enum_routes']) != 0)
                    or numeric(n['enum_threshold']) is None or int(n['enum_candidates']) < int(n['enum_routes'])
                    or min(int(n['enum_routes']), int(n['enum_labels']), int(n['enum_joins'])) < 0):
                raise ValueError('Invalid enumeration evidence')
        seen[n['node']] = n
    totals = {'calls': len(attempts), 'complete': sum(n['enum_status'] == 'Complete' for n in attempts)}
    for key, suffix in [('routes', 'routes'), ('labels', 'labels'), ('join_checks', 'joins')]:
        totals[key] = sum(int(n['enum_' + suffix]) for n in attempts)
    if any(int(metrics['enumeration_' + key]) != total for key, total in totals.items()):
        raise ValueError('Enumeration totals disagree with node records')


def read_progress(log, row, reference):
    """Static stage only. A restricted objective or a child's bound is not a global LB."""
    roots = [solomon.fields(x) for x in re.findall(r'^ROOT_PROGRESS (.*)$', log, re.M)]
    nodes = [solomon.fields(x) for x in re.findall(r'^BP_PROGRESS (.*)$', log, re.M)]
    events = [solomon.fields(x) for x in re.findall(r'^UB_PROGRESS (.*)$', log, re.M)]
    groups = [solomon.fields(x) for x in re.findall(r'^ROOT_WORK (.*)$', log, re.M)]
    if not roots and not nodes and not events and not groups:
        return  # Historical logs, or interrupted before the first node.
    metrics = row.get('metrics') or {}
    if (not nodes or metrics.get('stage') != row['solve']['stage'] or
            any(r['schema'] != '1' or r['stage'] != metrics['stage'] for r in roots + nodes)):
        raise ValueError('Progress records missing or from another stage')
    if len({r['node'] for r in nodes}) != len(nodes):
        raise ValueError('Repeated BP node in progress')
    for k in ('light', 'heavy', 'exact'):
        counts = [int(r[k]) for r in nodes]
        samples = [int(r[k]) for r in roots]
        if (min(counts) < 0 or sum(counts) != int(metrics[k + '_calls']) or
                samples != sorted(samples) or (samples and (samples[0] < 0 or samples[-1] > counts[0]))):
            raise ValueError('Progress disagrees with pricing counters: ' + k)
    if sum(r['level'] == 'exact' for r in roots) != int(nodes[0]['exact']):
        raise ValueError('Incomplete exact root progress')
    for r in nodes:
        lb, ub = numeric(r['entry_lb']), numeric(r['entry_ub'])
        if ((lb is not None and lb > reference + 1e-5) or (ub is not None and ub < reference - 1e-5)
                or (lb is not None and ub is not None and lb > ub + 1e-5)):
            raise ValueError('Global bounds at node entry conflict with reference')
    for r in roots:
        lb, ub = numeric(r['priced_lb']), numeric(r['integer_proposal'])
        if lb is not None and (r['phase'] != 'cost' or r['level'] != 'exact' or
                               r.get('softbox') == 'true' or lb > reference + 1e-5):
            raise ValueError('Invalid exact root lower bound')
        if ub is not None and ub < reference - 1e-5:
            raise ValueError('Root proposal improves reference: review')
    read_root_work(groups, roots, nodes, row)
    check_branch_trace(nodes, metrics, int((row.get('profile') or {}).get('profile_revision', 0)))
    read_upper_changes(events, nodes, row, reference)
    row['rootProgress'], row['nodeProgress'] = roots, nodes


def assess(log, execution, stage, reference, expected_profile):
    row = dict(status=execution['stopReason'] or 'IncompleteOutput', validated=False,
               optimal=False, referenceMatch=None, ub=None, lb=None, errors=[])
    if execution['stopReason']=='MonitorError':row['errors'].append('Process monitoring or affinity failed')
    if execution['stopReason']=='CleanupError' or execution.get('cleanupWarnings'):
        row['errors'].append('Process-tree cleanup requires review')
    try:
        # Diagnostics are evidence even when status/optimality review fails.
        # In particular, Error must not masquerade as missing METRICS merely
        # because its later status check raises before reaching this parser.
        metrics = re.findall(r'^METRICS (.*)$', log, re.M)
        row['metrics'] = solomon.fields(metrics[0]) if len(metrics) == 1 else None
        row['rootCuts'] = [solomon.fields(x) for x in re.findall(r'^ROOT_CUT (.*)$', log, re.M)]
        profile = one_fields(log, 'CONFIG')
        row['profile'] = profile
        if json.loads(profile.get('profile', 'null')) != expected_profile:
            raise ValueError('Requested and echoed profiles differ')
        st = one_fields(log, 'STAGE')
        if numeric(st.get('time')) != 0 or numeric(st.get('external_starts')) != 0:
            raise ValueError('Not a static original-depot stage')
        ids = [int(x) for x in st['customers'].strip('[]').split(',') if x]
        if ids != sorted(stage['customers']):
            raise ValueError('Static customer set changed')
        solve = one_fields(log, 'SOLVE')
        row['reportedStatus'] = solve['status']
        row['solve'] = solve
        row['ub'], row['lb'] = numeric(solve.get('ub')), numeric(solve.get('lb'))
        if not execution['stopReason']:
            row['status'] = solve['status']
        if row['ub'] is not None or re.search(r'^ROUTE ', log, re.M):
            row['validated'] = b.check_witness(log, stage, row['ub'])
            if not row['validated']:
                raise ValueError('Reported incumbent has no verified route witness')
        if row['lb'] is not None and row['ub'] is not None and row['lb'] > row['ub']+1e-5:
            raise ValueError('LB exceeds verified UB')
        if solve['status'] != 'Optimal':
            # A retained integer witness is a proposal, not executed service.
            if solve.get('executed') != 'false':
                raise ValueError('Nonoptimal solve was dispatched or lacks its execution flag')
            for line in re.findall(r'^ROUTE (.*)$', log, re.M):
                if solomon.fields(line).get('executed') != 'false':
                    raise ValueError('Nonoptimal route was dispatched')
            # An external kill may truncate the summary. A normal return may not.
            if not execution['stopReason'] or re.search(r'^SUMMARY ', log, re.M):
                summary = one_fields(log, 'SUMMARY')
                if (summary.get('complete') != 'false' or numeric(summary.get('actual_distance')) != 0
                        or numeric(summary.get('solve_calls')) != 1):
                    raise ValueError('Nonoptimal static stage continued execution or reported completion')
        if row['status'] == 'Optimal':
            summary = one_fields(log, 'SUMMARY')
            gap_tolerance=(float(profile.get('abs_gap_tolerance',1e-6))+
                           float(profile.get('rel_gap_tolerance',1e-8))*max(1.,abs(row['ub'] or 0.)))
            if not math.isfinite(gap_tolerance) or not 0<=gap_tolerance<=1e-3:
                raise ValueError('Invalid or unexpectedly loose numerical gap tolerance')
            if (execution['exit'] != 0 or not row['validated'] or row['lb'] is None
                    or abs(row['ub']-row['lb']) > gap_tolerance or summary.get('complete') != 'true'
                    or numeric(summary.get('solve_calls')) != 1
                    or abs(numeric(summary.get('actual_distance'))-row['ub']) > 1e-5):
                raise ValueError('Invalid optimum / simulation / actual distance')
            row['optimal'] = True
        elif not execution['stopReason']:
            exits = {'TimeLimit': 4, 'NodeLimit': 5, 'ResourceLimit': 5,
                     'IterationLimit': 5, 'CutoffReached': 1, 'Infeasible': 3,
                     'NumericalUnresolved': 1, 'Error': 1}
            if execution['exit'] != exits.get(row['status']):
                raise ValueError('Unexpected exit/status combination')
            if row['status'] in ('Error','NumericalUnresolved'):
                raise ValueError('Solver error/numerical unresolved requires review')
        if row['validated']:
            row['referenceMatch'] = abs(row['ub']-reference) <= 1e-5
            if row['ub'] < reference-1e-5:
                raise ValueError('Verified solution improves reference: review')
        if row['optimal'] and not row['referenceMatch']:
            raise ValueError('Claimed optimum differs from reference')
        if row['lb'] is not None and row['lb'] > reference+1e-5:
            raise ValueError('Bound exceeds reference feasible objective')
        if row['status'] == 'Infeasible':
            raise ValueError('Known feasible static instance reported infeasible')
        if not execution['stopReason']:
            read_progress(log, row, reference)
    except (ValueError, KeyError, TypeError, AssertionError) as exc:
        # An external cutoff before final output is incomplete, not a solver claim.
        if not execution['stopReason'] or row.get('reportedStatus'):
            row['errors'].append(str(exc))
        row['optimal'] = False
    if row['errors']:
        row['optimal'] = False
    return row


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--output', required=True)
    p.add_argument('--ledger', default='build/alignment-20261202')
    p.add_argument('--exe', required=True)
    p.add_argument('--cases', default=','.join(PRIMARY))
    p.add_argument('--profile', choices=('baseline','aligned'), default='baseline')
    p.add_argument('--seconds', type=float, default=300)
    p.add_argument('--phase', choices=('development','final'), default='development')
    p.add_argument('--extra-json', help='JSON array of explicit profile overrides; saved verbatim')
    p.add_argument('--cutoff', action='store_true', help='Secondary track only: reference + 0.1, not a route witness')
    p.add_argument('--paired', action='store_true', help='Run verified original immediately before each DVRP case')
    p.add_argument('--cpu-affinity-mask', type=int, default=1, help='Single logical CPU bit, default 1; 0 reproduces unpinned screening')
    args = p.parse_args()
    output, ledger, exe = Path(args.output).resolve(), Path(args.ledger).resolve(), Path(args.exe).resolve()
    cases = args.cases.lower().split(',')
    if not cases or len(set(cases)) != len(cases) or not set(cases) <= set(PRIMARY):
        raise ValueError('Cases must be distinct members of the approved 18')
    if args.cutoff and not set(cases) <= set(SECONDARY):
        raise ValueError('Cutoff track only covers the approved six')
    if not math.isfinite(args.seconds) or not 2 <= args.seconds <= 300:
        raise ValueError('Seconds must be 2..300')
    if args.cpu_affinity_mask<0 or args.cpu_affinity_mask&(args.cpu_affinity_mask-1):
        raise ValueError('CPU mask must be 0 or a single positive bit')
    provenance = h.verify_candidate(exe)
    if provenance['solver'] != ('GUROBI' if args.cutoff else 'CPLEX'):
        raise ValueError('Backend does not match the approved experiment track')
    extra = b.read_json(Path(args.extra_json)) if args.extra_json else []
    if not isinstance(extra,list) or not all(isinstance(x,str) for x in extra) or len(extra)%2:
        raise ValueError('Extra overrides must be a flat option/value array')
    if any(x in extra[::2] for x in ('--profile','--stage-seconds','--search-cutoff')):
        raise ValueError('Cannot override experiment profile/time/cutoff through extras')
    if output.exists() and any(output.iterdir()):
        raise ValueError('Use a new output directory; completed attempts are immutable')
    output.mkdir(parents=True,exist_ok=True)
    runtime=output/'runtime';runtime.mkdir()
    for src in [exe, *exe.parent.glob('*.dll')]:
        shutil.copy2(src,runtime/src.name)
    tools = freeze_audit_tools(output)
    inputs, stages = freeze_inputs(output, cases)
    original=None
    if args.paired:
        original=(controls.verify_and_copy_gurobi(h.ROOT,output/'originals') if args.cutoff else
                  controls.verify_and_copy_routeopt(h.ROOT,output/'originals',h.ROOT/'build/dvrp-gap-20261129'))
    manifest=dict(schema=1, cases=cases, profile=args.profile, extra=extra,
                  cutoff=args.cutoff, seconds=args.seconds, phase=args.phase,
                  buildProvenance=provenance, original=original, host=b.host_info(), cpuAffinityMask=args.cpu_affinity_mask,
                  runtimeHashes={x.name:b.digest(x) for x in runtime.iterdir()},
                  auditTools=tools, inputs=inputs,
                  note='Binary built from immutable source copy and copied again before experiment.')
    b.dump(output/'manifest.json',manifest)
    refs=b.references(h.ROOT/'reference/benchmark-reference/benchmark-reference.csv')
    # One full protected-tree check at each batch boundary. Per-run runtime
    # hashes and frozen inputs are still checked; no mutable source is executed.
    h.verify(ledger)
    rows=[]
    for case in cases:
        input_record=inputs[case]
        stage=stages[case]
        fixture=output/input_record['dvrp']
        original_input=output/input_record['original']
        for engine in (('routeopt','dvrp') if args.paired else ('dvrp',)):
            verify_audit_tools(output,tools)
            verify_input(output,input_record)
            host=b.host_info()
            if any(host[k]!=manifest['host'][k] for k in ('platform','cpu','logicalCpus','powerPlan')):
                raise ValueError('Host/power plan changed during batch; preserve evidence and review')
            assets=None
            if engine=='dvrp':
                command=[str(runtime/exe.name),str(fixture),'--profile',args.profile,
                         '--stage-seconds',str(args.seconds-1),*extra]
                if args.cutoff:command+=['--search-cutoff',str(refs[case]+.1)]
                if b.changed(runtime,manifest['runtimeHashes']):raise ValueError('Runtime changed')
            else:
                if b.changed(output/'originals',original['frozen']):raise ValueError('Original runtime changed')
                config=original['engines'][family(case)]
                command=[str(output/'originals'/config['executable']),str(original_input)]
                if args.cutoff:command+=['-u',str(refs[case]+.1)]
                assets=output/'originals'/config['runtime']/'model'
            name=output.name+'-'+case+'-'+engine
            print(f'Running {name} ...',flush=True)
            execution=h.run(ledger,args.phase,name,command,args.seconds,model_assets=assets,check_integrity=False,
                            cpu_affinity_mask=args.cpu_affinity_mask or None)
            work=ledger/'runs'/name
            log=(work/'stdout.log').read_text(encoding='utf-8',errors='replace')
            row=(assess(log,execution,stage,refs[case],args.profile) if engine=='dvrp' else
                 b.assess(log,execution['exit'],execution['stopReason'],stage,refs[case],case))
            for checker, record in ((verify_audit_tools, tools), (verify_input, input_record)):
                try:checker(output,record)
                except (OSError,ValueError) as exc:row['errors'].append(str(exc))
            if args.cpu_affinity_mask and not execution.get('affinityApplied'):
                row['errors'].append('Requested CPU affinity was not applied')
            if row['lb'] is not None and row['lb']>refs[case]+1e-5 and not row['errors']:
                row['errors'].append('Bound exceeds reference feasible objective')
            if row['errors']:row['optimal']=False
            row.update(case=case,engine=engine,reference=refs[case],execution=execution,work=str(work),
                       sourceHash=input_record['sourceHash'],
                       inputHash=input_record['dvrpHash'] if engine=='dvrp' else input_record['originalHash'],
                       evidence={x.name:b.digest(x) for x in work.iterdir() if x.is_file()})
            rows.append(row);report(output,rows)
            print(f"{case} {engine}: {row['status']} {execution['wallSeconds']:.3f}s UB={row['ub']} LB={row['lb']} audit={row['validated']} errors={row['errors']}",flush=True)
            if row['errors']:
                h.verify(ledger)
                raise ValueError('Correctness review required; performance progression stopped')
            if execution['stopReason']=='Interrupted':
                h.verify(ledger)
                return
    h.verify(ledger)
    verify_audit_tools(output,tools)
    for record in inputs.values():verify_input(output,record)
    report(output,rows,True)
    b.dump(output/'complete.json',dict(finished=h.now(),runs=len(rows),manifestHash=b.digest(output/'manifest.json')))


if __name__=='__main__':
    try:main()
    except (OSError,ValueError) as exc:sys.exit('ERROR: '+str(exc))
