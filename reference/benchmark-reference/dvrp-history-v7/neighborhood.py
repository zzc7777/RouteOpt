"""On training data only: what fraction of certified costs is reachable?"""
import collections
import statistics
from build24 import OUT,pr,f
from test_repair import projected

def run():
    train=OUT/'training'
    states=f.read(train/'pair1/examples.json')
    goal=[]
    for parent,key,digest,new,labels in states:
        lab=pr.ROOT/'build/hp22'
        p=lab/'inputs'/(key+'.dat')
        pr.req(pr.SPLIT[parent]=='train' and key.split('_')[0]==parent and f.sha(p)==digest,'split')
        old,fresh,starts,cust,depot=projected(p)
        home=lab/'teach'/key
        raw=home/f.read(home/'record.json')['folder']/'stages.csv'
        pr.req(f.sha(raw)==labels['stages.csv'] and fresh==new,'teacher')
        z,=f.rows(raw)
        pr.req(z['status']=='Optimal','teacher incomplete')
        goal.append(float(z['ub'])-sum(f.visit(starts[s],q,cust,depot)[0]for s,q in old))
    hits=[]
    for folder in ('edit1','pair1'):
        base=train/folder
        info=f.read(base/'fit.json')
        raw=base/'export/actions.txt'
        pr.req(f.sha(raw)==info['features'] and f.read(base/'examples.json')==states,'data mismatch')
        allowed=collections.defaultdict(list);single=collections.defaultdict(list)
        with raw.open('rt',encoding='ascii') as actions:
            for line in actions:
                i,g,start,y,seq,c,*features=line.split()
                if g!='0':continue
                allowed[int(i)].append(float(c))
                if y=='0':single[int(i)].append(float(c))
        for mode,rows in [('one route',single),('up to two',allowed)]:
            gaps=[min(rows[i],default=float('inf'))-c for i,c in enumerate(goal)]
            pr.req(min(gaps)>-1e-4,'beat the certified cost')
            hits.append({i for i,gap in enumerate(gaps)if gap<1e-4})
            print(folder,mode,'reachable',len(hits[-1]),'of',len(states),
                  'median actions',statistics.median(len(rows[i])for i in range(len(goal))))
    print('paired adds',len(hits[3]-hits[1]),'loses',len(hits[1]-hits[3]))
    print('This is a training-only coverage diagnostic. No timing or model selection.')
if __name__=='__main__':run()
