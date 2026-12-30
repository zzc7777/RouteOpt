"""Scope and end-to-end tests. No production executable or protected input."""
from pathlib import Path
import host20
import sys,os,subprocess, tempfile
from types import SimpleNamespace
root=Path(os.environ.get('R18_PROJECT',Path(__file__).resolve().parents[4])).resolve()
sys.path.insert(0,str(root/'reference/benchmark-reference/dvrp-history-v3/src'))
import confirm19 as c
f=c.f
EXE=root/'build/hp20/x/b/Release/dvrp_solve.exe'
def smoke():
    cfg=c.methods()['arms']
    day=f.panel(SimpleNamespace(project=root,manifest=None,mode='dev',replicate=4))[0][0]
    f.require(day['parent']=='c107','fixture')
    def go(arm,expect,**flags):
        with tempfile.TemporaryDirectory() as td:
            place=Path(td)
            env={k:v for k,v in os.environ.items() if not k.upper().startswith(('HP_','D6_','HG_'))}
            env.update(cfg[arm],HP_CSV=str(place/'stages.csv'))
            env.update(flags)
            cmd=[str(EXE),day['file'],'--profile','aligned','--resource-mode','full','--stage-seconds','45']
            host20.check()
            r=subprocess.run(cmd,cwd=td,env=env,stderr=subprocess.STDOUT,stdout=subprocess.PIPE,
                creationflags=getattr(subprocess,'BELOW_NORMAL_PRIORITY_CLASS',0)|getattr(subprocess,'CREATE_NO_WINDOW',0))
            out=r.stdout.decode('utf8','replace')
            f.require(r.returncode==expect,(r.returncode,out[-550:]))
            if expect:
                f.require('history experiment' in out, out[-200:])
                return
            rows=f.rows(place/'stages.csv')
            f.require(len(rows)==101 and 'SUMMARY status=Completed complete=true' in out and 'served=100 ' in out,'short day')
            first,*rest=rows
            f.require(all(z['status']=='Optimal' for z in rows) and
                      not any(float(first[k]) for k in ('early20','later20','actions20','oldpool','network20')),'initial')
            for prev,z in zip(rows,rest):
                f.require(int(z['oldpool'])==int(prev['newpool']) and int(z['prior_n20'])==int(prev['n']),'inheritance')
                f.close(z['prior_t20'],prev['t'])
                f.require(int(z['prior_routes20'])==(0 if arm=='A' else len(f.routes(prev))), 'prev plan')
            f.require((arm=='FU')==any(float(z['network20'])>0 for z in rows),'network')
            if arm=='A':
                f.require(all(z['chosen']=='cold' and not int(z['newpool']) for z in rows),'cold')
            else:
                f.require(any(int(z['early20']) for z in rows),'never used early')
            print(arm,len(rows),'events with old pool',sum(int(z['oldpool'])>0 for z in rows),
                  'dynamic s',round(sum(float(z['seconds']) for z in rest),3),flush=True)
            return rows
    go('FU',1)
    go('FU',1,HP_DAY20='1',HP_REPLAY='forbidden.dat')
    go('FU',1,HP_DAY20='1',HP_TEACH='yes')
    a,h,u=[go(k,0,HP_DAY20='1') for k in ('A','FH','FU')]
    for z in (h[0],u[0]):
        f.require(all(a[0][k]==z[k] for k in ('signature','ub','it','exact','nodes')),'initial parity')
    print('day and safety checks passed')
if __name__=='__main__':smoke()