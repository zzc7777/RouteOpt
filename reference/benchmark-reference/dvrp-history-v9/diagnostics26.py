"""Record independent offline diagnostics under build/hp26, training only."""
import datetime
import hashlib
import json
import subprocess
import sys
from pathlib import Path

HERE=Path(__file__).resolve().parent
LAB=HERE.parents[2]/'build/hp26'
ACTIONS={
    'component':('component26.py','audit'),
    'moves':('exchange26.py','audit','--block','1'),
    'blocks':('exchange26.py','audit','--block','2'),
    'structure':('order26.py','audit'),
    'build':('family26.py','build'),
    'flexible':('family26.py','audit'),
    'strict':('family26.py','audit','--min-old','2')
}

def sha(p):
    return hashlib.sha256(p.read_bytes()).hexdigest()

def digest():
    return {f.name:sha(f)for f in HERE.iterdir()if f.suffix in {'.py','.hpp','.cpp','.txt'}}

def run(tasks):
    if not all(t in ACTIONS for t in tasks) or len(set(tasks))!=len(tasks):
        raise ValueError('Unknown or repeated diagnostic.')
    timestamp=datetime.datetime.now(datetime.timezone.utc).strftime('%Y%m%dT%H%M%S.%fZ')
    home=LAB/'diagnostics'/timestamp
    if home.resolve()!=home:raise ValueError('unexpected redirection')
    home.mkdir(parents=True,exist_ok=False)
    print(home,flush=True)
    errors=[]
    for key in tasks:
        if 'build' in errors and key in ('flexible','strict'):continue
        path=home/(key+'.log')
        before=digest()
        args=ACTIONS[key]
        with path.open('xb')as out:
            trial=subprocess.run([sys.executable,'-B','-u','-X','utf8',str(HERE/args[0]),*args[1:]],
                                 cwd=HERE.parents[2],stdout=out,stderr=subprocess.STDOUT)
        ok=not trial.returncode and before==digest()
        info=dict(argv=list(args),exit=trial.returncode,source=before,unchanged=before==digest(),
                  python=sys.version,sha256=sha(path))
        (home/(key+'.json')).write_text(json.dumps(info,sort_keys=True,indent=2)+'\n','utf8')
        print(key,'completed' if ok else 'FAILED',info['sha256'][:12],flush=True)
        lines=path.read_text('utf8',errors='replace').splitlines()
        if not ok:
            errors.append(key)
            print('\n'.join(lines[-6:]),flush=True)
        else:
            print('\n'.join(x for x in lines if x.startswith(('all ','union ','Enumerated ')))[:518],flush=True)
    if errors:raise RuntimeError('Diagnostics with problems '+str(errors))

if __name__=='__main__':
    run(sys.argv[1:] or list(ACTIONS))
