"""Verify the online network against a separate Python forward pass on trace inputs."""
import argparse, collections, math, tempfile
from pathlib import Path
from build24 import EXE, OUT, f, pr, guard
from test_repair import unpack, check_plans

def read_model(path, pair):
    rows=path.read_text('ascii').splitlines()
    pr.req(rows[0]==('PAIR24' if pair else 'EDIT24')+' 32 24','policy family')
    params=[list(map(float,row.split())) for row in rows[1:]]
    pr.req(list(map(len,params))==[768,24,24,1152,24,24],'invalid checkpoint')
    return params

def dot(x,y):
    return math.fsum(a*b for a,b in zip(x,y,strict=True))

def compute(weights,edits):
    w,b,a,v,c,u=weights
    def dense(x,m,d):
        return [max(0.,offset+dot(x,m[j*len(x):(j+1)*len(x)])) for j,offset in enumerate(d)]
    h=[dense(r[-1],w,b) for r in edits]
    logits=[dot(x,a) for x in h]
    z=max(logits)
    e=[math.exp(l-z) for l in logits]
    total=math.fsum(e)
    context=[dot(col,e)/total for col in zip(*h)]
    return [dot(dense(x+context,v,c),u) for x in h]

def collect(folder,paths,pair):
    pack=folder/'states.dat'
    pack.write_bytes(b''.join(p.read_bytes().rstrip()+b'\n' for p in paths))
    # Export only. The process exits before the solver and receives no labels.
    pr.available()
    pr.child(EXE,pack,dict(HP_METHOD='record',HP_ARM10='A',HP_REPAIR24='dump',
                          HP_PAIR24=str(int(pair))),folder/'export')
    groups=collections.defaultdict(list)
    with (folder/'export/actions.txt').open(encoding='ascii') as handle:
        for line in handle:
            stage,group,start,moved,seq,_,*x=line.split()
            key=(int(start),tuple(map(int,seq.split('.'))) if seq!='-' else ())
            pr.req(len(x)==32,'feature count')
            groups[int(stage),int(group)].append((int(moved),key,tuple(map(float,x))))
    return groups

def verify(name):
    home=OUT/'runs'/pr.checked(name)
    spec=f.read(home/'plan.json')
    pr.req(spec['trace'] and spec['hashes'][str(EXE)]==f.sha(EXE),'need trace of this build')
    keys=list(spec['states'])
    paths=[pr.snapshot(k,spec['states'][k])[0] for k in keys]
    for m,settings in spec['arms'].items():
        if settings.get('HP_REPAIR24')!='learn':continue
        pair=settings.get('HP_PAIR24')=='1'
        path=Path(settings['HP_MODEL24'])
        pr.req(f.sha(path)==spec['hashes'][str(path)],'model changed')
        weights=read_model(path,pair)
        with tempfile.TemporaryDirectory(dir=OUT) as raw:
            groups=collect(Path(raw),paths,pair)
        largest=0.
        tested=0
        for i,k in enumerate(keys):
            container=home/'p1'/k/m
            receipt=f.read(container/'receipt.json')
            folder=container/receipt['folder']
            for file in ('edits.csv','submitted.csv','repair.csv'):
                pr.req(f.sha(folder/file)==receipt['raw'][file],'altered trace')
            check_plans(paths[i],folder)
            plans=f.rows(folder/'edits.csv')
            first=groups[i,0]
            pr.req(len(plans)==min(len(first),int(settings['HP_WIDTH24'])),'missing feasible proposals')
            if not first:continue
            values=compute(weights,first)
            ordered=sorted(values,reverse=True)
            for row,z in zip(plans,ordered):
                witness=unpack(row['plan'])
                moved=int(row['moved'])
                score=float(row['first_score'])
                possible=[v for v,(out,route,_) in zip(values,first) if out==moved and route in witness]
                pr.req(possible,'unknown implemented move')
                errors=[abs(z-score),min(abs(v-score) for v in possible)]
                if moved:
                    choices=groups[i,moved]
                    if pair:
                        pr.req(len(choices)==1 and (choices[0][1] in witness or choices[0][1]==(0,())),
                               'wrong paired replacement')
                    else:
                        second=compute(weights,choices)
                        observed=float(row['second_score'])
                        actual=[v for v,(_,route,_) in zip(second,choices) if route in witness]
                        pr.req(actual,'unrecognized receiver')
                        errors.extend((abs(observed-max(second)),min(abs(v-observed)for v in actual)))
                largest=max(largest,*errors)
                tested+=1
        pr.req(tested>0 and largest<5e-4,'neural implementation mismatch '+str(largest))
        print(m,'verified edits',tested,'max score difference',largest)

if __name__=='__main__':
    args=argparse.ArgumentParser()
    args.add_argument('name')
    options=args.parse_args()
    guard()
    with f.exclusive(OUT):
        verify(options.name)
