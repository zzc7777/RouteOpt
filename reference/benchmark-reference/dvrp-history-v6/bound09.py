"""Optional offline check of numerical stops. Never replaces the timed solver.

python -B bound09.py                 # check the isolated source edit
python -B bound09.py build           # only after the timed batch is idle
python -B bound09.py recheck         # only the unproved numerical records
"""
import argparse
from pathlib import Path
import uuid

from recover09 import NUMERIC, check, f, job, pr, trial

BASE = pr.ROOT/'build/hp22-bound09'
CG = 'x/frozen/application/dvrp/src/column_generation/src/root_cg_controller.cpp'
HOOK = '                result.status=RootCgDetail::classifyBound(lp,bound,o.absoluteGapTolerance,o.relativeGapTolerance);'
ADDITION = r'''
                // Cost LP only, after the current LP and complete all-start EXACT have
                // been checked. Reuse the very same dual, witnesses and rounding guards.
                // Each external start has an equality of RHS one; depot mass is
                // <= m - |K| because total route mass <= m in this formulation.
                // Every cut/branch contribution remains in the exact per-start RC.
                if(result.status==RootCgStatus::NumericalUnresolved && lp.phase==RmpPhase::Cost &&
                   lp.artificialSum && *lp.artificialSum==0. && !lp.softBoxActive && !lp.relaxCapacity &&
                   p.candidates.empty() && !s.externalStarts.empty() &&
                   std::all_of(p.starts.begin(),p.starts.end(),[](const auto& k) {
                       return k.startKey==0 || k.minimumReducedCost.has_value();
                   })) {
                    const auto down=[](double v) {return finite(std::nextafter(finite(v),
                        -std::numeric_limits<double>::infinity()));};
                    double correction=0.;
                    for(const auto& k:p.starts) {
                        const auto mass=k.startKey==0?bound.rowCount-s.externalStarts.size():std::size_t{1};
                        const auto guarded=down(std::min(0.,k.minimumReducedCost.value_or(0.))-bound.rcRoundingGuard);
                        correction=down(correction+down(double(mass)*guarded));
                    }
                    const auto improved=down(down(bound.dualSum+correction)-bound.sumRoundingGuard);
                    if(improved>bound.lowerBound && improved<=bound.rmpObjective) {
                        bound.lowerBound=improved;
                        bound.gap=finite(bound.rmpObjective-improved);
                        bound.totalLowerBound=finite(improved+s.fixedCostAfterTau);
                        result.status = RootCgDetail::classifyBound(lp,bound,o.absoluteGapTolerance,o.relativeGapTolerance);
                        log.bound=bound;
                        result.snapshot->bound=bound;
                        const auto updated=o.routeoptSchedule && mode==DVRP_NodeSolver::Mode::Full
                            ?bound.integerRouteLowerBound(s):bound.lowerBound;
                        result.retainedLowerBound=std::max(result.retainedLowerBound.value_or(0),updated);
                    }
                }
'''


def render():
    files = job.probe.render()
    source = files[CG].decode()
    check(source.count(HOOK) == 1, 'unexpected classifier')
    files[CG] = source.replace(HOOK, HOOK + ADDITION).encode()
    return files


def recheck(files):
    home = pr.WORK/'fixed'/'paired09'
    check(home.resolve() == home and BASE.resolve() == BASE, 'redirected folder')
    spec = job.design()
    plan = f.read(home/'plan.json')
    check(spec == plan['spec'], 'changed r09 setup')
    exe = BASE/'x/b/Release/dvrp_solve.exe'
    check(f.read(BASE/'digests.json') == dict(binary=f.sha(exe), **{k:f.digest(v) for k,v in files.items()}),
          'build the isolated check first')
    check(f.sha(exe.with_name('cplex2210.dll')) == f.sha(pr.DLL), 'different CPLEX runtime')
    states, days = job.st.recorded(job.PANEL, True)
    schedule = [[1, k, m] for k, m in job.inspect_frame(states, days)]
    f.publish(home/'plan.json', f.encoded(dict(spec=spec, states=states, days=days, schedule=schedule)), True)
    sig = f.sha(home/'plan.json')
    for item in schedule:
        _, key, method = item
        place = home/'p1'/key/method
        receipt = place/'receipt.json'
        if not receipt.is_file() or f.read(receipt)['code'] != 1:
            continue
        flags = spec['arms'][method]
        source, state = pr.snapshot(key, states[key])
        _, failed, _ = trial(place, item, sig, source, flags, True)
        check(failed['status'] == NUMERIC and f.inspect(failed, state, flags['HP_METHOD'], {}) == 45.,
              'not a numerical stop')
        pr.available()
        dst = BASE/'rechecks'/key/method/uuid.uuid4().hex
        check(dst.resolve() == dst, 'redirected recheck')
        elapsed, code = pr.child(exe, source, flags, dst)
        record, = f.rows(dst/'stages.csv')
        pr.actions(dst, flags, [record])
        check(code == 0 and record['status'] == 'Optimal' and record['chosen'] == flags['HP_METHOD']
              and int(record['fresh']) == 1, 'still unproved')
        refs = {}
        f.inspect(record, state, flags['HP_METHOD'], refs)
        # Only compare objectives once the independent recheck has finished.
        for other, mode in spec['arms'].items():
            old = home/'p1'/key/other
            if (old/'receipt.json').is_file():
                _, row, _ = trial(old, [1, key, other], sig, source, mode, True)
                f.inspect(row, state, mode['HP_METHOD'], refs)
        f.publish(dst/'diagnostic.json', f.encoded(dict(plan=sig, key=item, binary=f.sha(exe),
                  original=f.sha(receipt), stage=f.sha(dst/'stages.csv'), outer=elapsed)))
        print('Diagnostic only', key, method, record['status'], record['ub'], dst)


if __name__ == '__main__':
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('action', nargs='?', choices=('check', 'build', 'recheck'), default='check')
    args = cli.parse_args()
    files = render()
    if args.action == 'check':
        print('Isolated bound check source', f.digest(files[CG]))
    else:
        with f.exclusive(pr.WORK):
            if args.action == 'build':
                pr.available()
                job.probe.builder.BASE = BASE
                job.probe.builder.build(files, 1)
            else:
                recheck(files)
