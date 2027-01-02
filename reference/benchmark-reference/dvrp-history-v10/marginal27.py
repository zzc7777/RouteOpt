"""How much do submitted edits buy in a common plain restricted LP?

Post-hoc only. Solve equality LPs from the recorded starter, ordinary unit
and empty-return routes, and actual extra submissions. Never treat that LP
as the algorithm's timed, stabilized RMP or an exact pricing certificate.
"""
from common27 import *
import argparse
import numpy as np
from scipy.optimize import linprog
from scipy.sparse import csc_matrix
from witness27 import starters,pair
from exchange26 import checker,projected
from credit26 import ordinary,rowids


def master(starts,cust,cost):
    ids=rowids(starts,cust)
    pos={j:i for i,j in enumerate(ids)}
    def solve(candidates):
        pool=ordinary(starts,cust,cost,candidates)
        values=np.array([v for _,v in pool])
        row=[];at=[0]
        for (k,q),_ in pool:
            if k:row.append(pos[-k])
            row.extend(pos[i]for i in q)
            at.append(len(row))
        A=csc_matrix((np.ones(len(row)),row,at),shape=(len(ids),len(pool)))
        b=np.ones(len(ids))
        sol=linprog(values,A_eq=A,b_eq=b,method='highs')
        req(sol.success and np.abs(A@sol.x-b).max()<1.e-6 and
            abs(sol.fun-b@sol.eqlin.marginals)<1.e-5,'restricted master failed')
        return float(sol.fun)
    return solve


def load(h,key,m):
    base=h/'witness'/key/m
    rec=f.read(base/'receipt.json')
    folder=base/rec['folder']
    req(folder.resolve()==folder and folder.parent==base,'bad trace directory')
    files=['initial25.txt','variants25.csv','offered25.csv','actions27.csv','edits25.csv']
    for name in files:
        path=folder/name
        if path.is_file():req(rec['raw'].get(name)==f.sha(path),'different record '+name)
    return folder


def run(name):
    setup()
    h=storage('runs',name)
    spec=f.read(h/'plan.json')
    req(spec['trace'] and 'react'in spec['arms'],'need quote trace')
    cols=['base','seed','R','manual','static','lock','frozen_rows','react','all_R','all_R_plus']
    print('common hard LP',*cols)
    rows=[]
    for key,meta in spec['states'].items():
        p,_=pr.snapshot(key,meta)
        plan,x,starts,cust,depot=projected(p)
        if not plan:continue
        cost=checker(starts,cust,depot)
        solve=master(starts,cust,cost)
        sets={};folders={}
        for m in ['R','manual','static','lock','react']:
            folder=folders[m]=load(h,key,m)
            seed=set(starters(folder))
            if m=='react':
                req(seed==set(starters(folders['lock']))==set(starters(folders['static'])),
                    'different initial restricted master')
                t,=f.rows(folder/'edits25.csv')
                sets['base']=set(starters(folder)[:int(t['seed_base'])])|set(plan)
                sets['seed']=seed
            sets[m]=seed|{pair(v)for v in f.rows(folder/'offered25.csv')}
        stored={pair(row) for row in f.rows(folders['react']/'actions27.csv')}
        sets['frozen_rows']=(sets['react']&stored)|sets['seed']
        sets['all_R']=sets['R']|{pair(v)for v in f.rows(folders['R']/'variants25.csv')}
        sets['all_R_plus']=sets['all_R']|sets['react']
        values=[solve(sets[k])for k in cols]
        req(values[7]<=values[6]+1.e-5 and values[9]<=values[8]+1.e-5,'nonmonotonic LP')
        rows.append(values)
        print(key,*np.round(values,4))
    z=np.array(rows)
    print('SUM',*np.round(z.sum(0),4))
    for i,j in [(1,7),(6,7),(5,7),(2,7),(8,9)]:
        v=z[:,i]-z[:,j]
        print(cols[i],'-',cols[j], 'reduced',int((v>1.e-5).sum()),'increased',
              int((v<-1.e-5).sum()),'total',round(float(v.sum()),5))


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('name',nargs='?',default='active1')
    run(p.parse_args().name)
