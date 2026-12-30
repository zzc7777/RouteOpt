"""A fixed balanced stream. Each eight consecutive planned slots in a block span all six types."""
from pathlib import Path
import random
from collections import Counter
# Four sets of 8, assigned using family, split and initial counts only.
# Common slots 1..7 keep the six families present even across boundaries.
BLOCKS=(
    ('c107','r203','rc106','r106','c206','r110','rc203','r209'),
    ('c103','r208','rc107','r111','c208','r107','rc206','r210'),
    ('c106','r206','rc103','r109','c203','r112','rc207','r211'),
    ('c108','r207','rc108','r108','c207','r103','rc208','c109'))
FAM={'c1','c2','r1','r2','rc1','rc2'}
def queue(panels,disc,rep,arms,seed):
    group={x['parent']:(lab,x) for lab in ('prior'+str(disc),'dev'+str(disc)) for x in panels[lab]}
    if len(group)!=32 or set(group)!={k for block in BLOCKS for k in block}:raise ValueError('unrecognized parents')
    rng=random.Random(seed+int(disc))
    orders={}
    for b in BLOCKS:
        if len({k[:-2] for k in b})!=6 or sum(group[k][0].startswith('dev') for k in b)!=2:
            raise ValueError('bad family or parent split')
        counts=Counter(100-group[k][1]['planned'] for k in b)
        if counts[0]!=5 or counts[50]!=2 or counts[25]+counts[75]!=1:raise ValueError('initial count mismatch')
        for start in (0,4):
            values=list(arms);rng.shuffle(values)
            for j in range(4):
                numbers=values[j:]+values[:j]
                orders[b[start+j]]=numbers if rep==1 else numbers[::-1]
    offset=((int(disc)-11)*2+(rep-1)*2)%4
    stream=BLOCKS[offset:]+BLOCKS[:offset]
    return [(group[k][0],k,orders[k]) for block in stream for k in block]
def schedule(panels,disclosures,arms,seed):
    # Finish the broad first pass before any repeats. r12 is prioritized before fixed-state work.
    result=[]; count=0
    action=[(11,1),(11,2),(12,1),'paired',(12,2)]
    for d in disclosures[2:]:action.extend([(d,1),(d,2)])
    for item in action:
        if item=='paired':
            result.extend([['record','prior11',1],['replay','prior11',1],['replay','prior11',2]])
            continue
        disc,rep=item
        for lab,k,methods in queue(panels,disc,rep,arms,seed):
            count+=1
            result.append(['day',lab,rep,k,methods,count])
    return result
def export(plan):
    indexes={label:{x['parent']:x for x in cases} for label,cases in plan['panels'].items()}
    result=[]
    for row in plan['stages']:
        if row[0]!='day':continue
        _,panel,rep,parent,methods,i=row
        case=indexes[panel][parent]
        result.append(dict(group=i,block=(i-1)//8+1,panel=panel,pass_number=rep,parent=parent,
            family=parent[:-2],initial=100-case['planned'],events=case['planned'],order=' '.join(methods)))
    return result
