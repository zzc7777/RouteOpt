"""Crossed ablation: verify old priority with new endpoints and paired starts."""
from common27 import *
from types import FunctionType
import queue_witness27 as q
import numpy as np
import policy27,export27,contracts27


def crossed(key,m,folder,env,t,ref,path):
    if 'HP_ENDPOINT27'not in env:
        return q.check(key,m,folder,env,t,ref,path)
    # Apply the materialization checks shared with the hand-priority arm.
    info=q.check(key,m,folder,dict(env,HP_ACTION27='rule'),t,ref,path)
    if not info:return
    items,z=export27.view(folder/'orders27.txt',folder/'inputs27.bin')
    y=np.fromfile(folder/'out27.bin',dtype='<f4').reshape(-1,D)
    ref_y=policy27.predict(policy27.params(Path(env['HP_MODEL27']).read_bytes()),items,z)
    info['maxdiff']=float(np.max(np.abs(y-ref_y)))
    req(np.isfinite(y).all() and np.allclose(y,ref_y,rtol=2.e-4,atol=2.e-4),'point network')
    ids={};offset=0
    for _,identity,src,old in items:
        ids[identity]=y[offset:offset+len(old)];offset+=len(old)
    for r in f.rows(folder/'actions27.csv'):
        op=int(r['op'])
        if op<2:continue
        out=ids[int(r['mother'])]
        h=4+(op%2)*2
        best=contracts27.slow(out[:,h],out[:,h+1],op%2)
        req(best and (int(r['left']),int(r['right']))==(-best[1],-best[2]),'wrong actual edit')
    return info


def replay(home,plan,verify):
    original=q.replay
    FunctionType(original.__code__,dict(original.__globals__,check=crossed))(home,plan,verify)
    same=changed=0
    for key in plan['states']:
        def directory(arm):
            p=home/'witness'/key/arm
            return p/f.read(p/'receipt.json')['folder']
        if {'early','joint'}<=plan['arms'].keys():
            for name in ('actions27.csv','variants25.csv','initial25.txt','out27.bin','inputs27.bin'):
                a,b=[directory(arm)/name for arm in ('early','joint')]
                req(a.exists()==b.exists() and (not a.exists()or f.sha(a)==f.sha(b)),'different startup '+name)
        if {'manual','point'}<=plan['arms'].keys():
            def actions(arm):
                return {int(r['attempt']):tuple(r[k]for k in ('mother','op','value','left','right'))
                        for r in f.rows(directory(arm)/'actions27.csv')}
            a,b=actions('manual'),actions('point')
            for i in a.keys()&b.keys():
                req(a[i][:3]==b[i][:3],'inconsistent manual priority')
                same+=1;changed+=int(a[i][3:]!=b[i][3:])
    print('Matched priority instructions',same,'new intervals',changed)
