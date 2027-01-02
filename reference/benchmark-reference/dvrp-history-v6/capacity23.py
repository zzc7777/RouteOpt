"""Render two controlled interventions in the frozen research solver only."""
import bound09 as bound
from recover09 import check, pr, f, job

BASE = pr.ROOT/'build/hp23-core'
EXE = BASE/'x/b/Release/dvrp_solve.exe'
HOME = pr.ROOT/'build/hp23-sweep'
SOURCE = pr.ROOT/'build/hp22-night'


def methods():
    previous = pr.arms()
    def arm(heavy, batch, source='Q12N'):
        return dict(previous[source], HP_HEAVY23=heavy, HP_BATCH23=batch)
    modes = {'A':previous['A'], 'RM1':arm('masked','1','Q12R'),
             'BEAM':arm('masked','1','QF8R'), 'RH1':arm('full','1','Q12R'),
             'RHALL':arm('full','ALL','Q12R')}
    for key,heavy in [('M','masked'), ('H','full')]:
        for scale in ('1','2','4','ALL'):
            modes[key+scale] = arm(heavy,scale)
    modes['HRC'] = dict(modes['H1'], HP_PACK22='rc')
    return modes


def accept(count,n,scale,witnesses):
    return count if scale=='ALL' else min(count,max(witnesses,int(scale)*max(16,2*n)))


def render():
    files=bound.render()
    def edit(file,old,new):
        data=files[file].decode()
        check(data.count(old)==1,'frozen hook changed '+file+' '+old)
        files[file]=data.replace(old,new).encode()

    graph='graph.inc'
    edit(graph,'thread_local bool noHistory;', 'thread_local bool noHistory,maskHeavy23;')
    edit(graph,'    mode=option("HP_LINK22");',r'''    mode=option("HP_LINK22");
    const auto heavy=option("HP_HEAVY23","masked");
    ensure(heavy=="masked"||heavy=="full","invalid HEAVY experiment");
    maskHeavy23=heavy=="masked";''')
    # Returning nullptr from the old graph() also disables its start mask.
    edit(graph,'mask.heavy=true;', 'mask.heavy=maskHeavy23;')

    file='selection.inc'
    edit(file,'struct Status {', '''thread_local size_t mult23;
struct Status {
    std::vector<std::array<size_t,3>> eligible23;''')
    edit(file,'    if(!enabled)return;',r'''    if(!enabled)return;
    const auto scale=option("HP_BATCH23","1");
    ensure(scale=="1"||scale=="2"||scale=="4"||scale=="ALL","invalid admission multiplier");
    mult23=scale=="ALL"?0u:static_cast<size_t>(scale[0]-'0');''')
    # No ranking or copying when the cap is off. The caller uses the
    # unchanged p.candidates for an empty packet, exactly as in the base.
    edit(file,'''    const size_t cap=std::max(16,2*d.n());
    if(batch.size()<=cap)return;''', '''    const size_t cap=mult23*std::max(16,2*d.n());
    status.eligible23.push_back({batch.size(),batch.size(),0});
    if(!mult23||batch.size()<=cap)return;''')
    edit(file,'    ++status.batches;', '''    status.eligible23.back()={batch.size(),out.size(),best.size()};
    ++status.batches;''')
    edit(file,r'heavy_applied,extra_eligible\n',r'heavy_applied,extra_eligible,batches23\n')
    edit(file,r"<<h.extra<<'\n';",r"""<<h.extra<<',';
    for(const auto& b:h.eligible23)out<<b[0]<<'/'<<b[1]<<'/'<<b[2]<<'|';
    out<<'\n';""")
    # A zero-add iteration can also be an integer-bound stop. Record only
    # the solver's actual initial LP closure callback, with the real objective.
    logic='x/logic.hpp'
    edit(logic,'void closedTarget17(','''thread_local int firstClosed23=-1;
void closedTarget17(''')
    edit(logic,'    Shift19::close();','''    if(firstClosed23<0)firstClosed23=iter;
    Shift19::close();''')
    edit(logic,'    Admission22::status={};','''    Admission22::status={};
    firstClosed23=-1;''')
    trace='adaptive11.hpp'
    edit(trace,'double lp,pricing;};','double lp,pricing,objective;int initial,closed;};')
    edit(trace,'it.lpSeconds,it.pricingSeconds});','''it.lpSeconds,it.pricingSeconds,
            it.objective.value_or(-1.),int(it.pricingWork==RootPricingWork::Initial),
            int(int(it.iteration)==firstClosed23)});''')
    edit(trace,r'relax,lp,pricing\n',r'relax,lp,pricing,objective,initial,closed\n')
    edit(trace,r"<<a.pricing<<'\n';",r"""<<a.pricing<<','<<a.objective<<','<<a.initial<<','<<a.closed<<'\n';""")
    return files


def build():
    check(not (HOME/'plan.json').exists(),'a plan already pins this binary')
    builder=job.probe.builder
    builder.BASE=BASE
    builder.build(render(),2)


def configure(home):
    pr.BUILD,pr.EXE,pr.DLL,pr.WORK,pr.render=BASE,EXE,EXE.with_name('cplex2210.dll'),home,render
    check(EXE.is_file(),'missing isolated solver: run-ai-sweep.cmd build')
    check(f.sha(pr.DLL)==f.sha(bound.BASE/'x/b/Release/cplex2210.dll'),'CPLEX runtime mismatch')
    pr.guard()


def diagnostics(folder, mode, row):
    """Counts describe the actual eligible batches, including those sent unchanged."""
    out=dict(eligible=0,offered=0,passed=0,trimmed=0,large_in=0,large_out=0,
             light_mask=0,heavy_mask=0,first_in=0,first_out=0)
    if 'HP_LINK22' not in mode:
        return out
    a,=f.rows(folder/'actions.csv')
    out.update(light_mask=int(a['light_applied']),heavy_mask=int(a['heavy_applied']))
    if mode['HP_HEAVY23']=='full':
        check(out['heavy_mask']==0,'HEAVY mask unexpectedly active')
    count=before=after=witness=0
    for cell in a['batches23'].split('|'):
        if not cell:continue
        raw,sent,best=map(int,cell.split('/'))
        check(0<=best<=sent<=raw and sent==accept(raw,int(row['n']),mode['HP_BATCH23'],best),
              'wrong per-batch limit')
        if not out['eligible']:out.update(first_in=raw,first_out=sent)
        out['eligible']+=1
        out['offered']+=raw
        out['passed']+=sent
        if raw>=1000:
            out['large_in']+=raw
            out['large_out']+=sent
        if best:
            count+=1;before+=raw;after+=sent;witness+=best
            check(mode['HP_BATCH23']!='ALL','ranked an uncapped batch')
        if sent<raw:
            check(best>0,'start witness missing')
            out['trimmed']+=1
    check([count,before,after,witness]==[int(a[k]) for k in ('packets','priced','submitted','witnesses')],
          'admission counters disagree')
    return out
