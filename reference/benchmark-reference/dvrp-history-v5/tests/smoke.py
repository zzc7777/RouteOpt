"""Exercise all modes on an already-open C107 development input. Results never enter the night."""
import os,sys,time,tempfile
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'src'))
import core21 as c
from worker21 import Worker
c.BASE.mkdir(exist_ok=True,parents=True)
with tempfile.TemporaryDirectory(dir=c.BASE,prefix='smoke_') as td:
    out=Path(td)
    plan=c.make_plan()
    day=next(x for x in c.f.panel(c.SimpleNamespace(project=c.ROOT,mode='dev',manifest=None,replicate=4))[0] if x['parent']=='c107')
    plan['panels']={'fixture':[day]}
    stamp=c.f.digest(c.f.encoded(plan))
    w=Worker(out,plan,stamp,time.time()+1500)
    w.days_for('fixture',1)
    assert len(w.days)==4 and all(z['complete'] for z in w.days) and not w.errors
    states,answers=w.recording('fixture')
    assert len(states)==100 and len(w.records)==1
    chosen={k:v for k,v in states.items() if v[1][0] in (25,50,75)}
    for num in (1,2):w.fixed('fixture',num,chosen,answers)
    assert len(w.tests)==30 and all(z['status']=='Optimal' for z in w.tests) and not w.errors
    w.saving('smoke',True)
    n=w.count
    assert n==35 and c.f.read(out/'summary.json')['fixed']['results']['2']['states']==3
    again=Worker(out,plan,stamp,time.time()+1500)
    again.days_for('fixture',1)
    states2,expected=again.recording('fixture')
    for num in (1,2):again.fixed('fixture',num,{k:states2[k] for k in chosen},expected)
    assert again.count==0 and again.days==w.days and again.tests==w.tests and not again.errors
    print('OK: four day arms, recorder, five fixed arms x three events x two orders. Resume reused all 35 receipts.')
