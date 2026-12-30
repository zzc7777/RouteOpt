"""Final, bounded transfer check across three prior disclosures of the same development parents."""
from features19 import setup, p, f, flags, here, psutil
import sys


def select():
    opts,groups=setup()
    states=p.states()
    val={k:s for k,s in states.items() if s['group']=='val'}
    parents=sorted({s['parent'] for s in val.values()})
    blocks=[]
    for parent in parents:
        for rep in ['r01','r02','r03']:
            keys=sorted((k for k,v in val.items() if v['k']==parent+'_'+rep),key=lambda k:val[k]['i'])
            f.require(len(keys)>0,parent+' missing '+rep)
            blocks.append(keys[(len(keys)-1)//2])
    f.require(len(set(blocks))==18 and set(blocks).isdisjoint(groups['all18']+groups['repeat']),
              'Need 18 development snapshots distinct from r04')
    arms={a:(opts[a] if a in opts else flags(a)) for a in ('A','FG','FH','FU','FX','FC','FQ','FM')}
    return blocks,arms


if __name__=='__main__':
    blocks,arms=select()
    print(blocks,list(arms),flush=True)
    if sys.argv[1:]==['check']:
        sys.exit(0)
    f.require(sys.argv[1:]==['run'],'Use run or check.')
    psutil.Process().nice(psutil.BELOW_NORMAL_PRIORITY_CLASS)
    print(f.resource_check(),flush=True)
    p.launch('versions19',blocks,arms,2,191231)
