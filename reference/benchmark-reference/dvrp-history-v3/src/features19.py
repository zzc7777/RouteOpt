"""Development-only ablation: history-derived candidates in every learned arm, mask values only."""
from pathlib import Path
from run19 import flags, panels, p, v2, here, psutil
import full18 as f
import sys

MASK = list(range(9)) + [34,35,36]
PANEL = {'mask19a': 'all18', 'mask19b': 'repeat'}


def check_pair(full, masked):
    a,b=[p.read(x.with_name(x.name+'.json')) for x in (full, masked)]
    for k in a:
        if k not in ('sha256','mask_columns','wall_seconds','history','train','internal'):
            f.require(a[k]==b[k], 'Different training: '+k)
    f.require(a['mask_columns']==[] and b['mask_columns']==MASK, 'Feature match')
    for file,s in ((full, a),(masked, b)):
        f.require(p.digest(file)==s['sha256'],file.name)
        values=file.read_text().split()
        f.require(values[:2]==['DP18A','41'],'Bad model')
        scale=list(map(float,values[2+41:2+82]))
        f.require([i for i,q in enumerate(scale) if q==0]==s['mask_columns'],'Mask')


def setup():
    check_pair(here/'ancestor19.txt',here/'without19.txt')
    check_pair(v2/'path18.txt',v2/'neutral18.txt')
    out={'A':flags('A'),'FU':flags('FU'),'FX':dict(flags('FU'), HP_MODEL18=str(here/'without19.txt')),
         'FQ':flags('FQ'),'FM':dict(flags('FQ'), HP_MODEL18=str(v2/'path18.txt'))}
    sets=panels()
    states=p.states()
    ids=sets['all18']+sets['repeat']
    f.require(len(set(ids))==len(ids)==45 and all(states[k]['group']=='val' for k in ids),
              'Development only')
    return out,sets


if __name__=='__main__':
    opts,sets=setup()
    print('Feature masks, labels, training manifests and validation blocks verified.')
    if sys.argv[1:]==['check']:
        sys.exit(0)
    f.require(sys.argv[1:]==['run'],'Use run or check.')
    psutil.Process().nice(psutil.BELOW_NORMAL_PRIORITY_CLASS)
    for label,q in PANEL.items():
        print(f.resource_check(),label,len(sets[q]),flush=True)
        p.launch(label,sets[q],opts,2,191230)
