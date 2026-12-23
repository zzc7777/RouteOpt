import compare as c
from compare import *
with open('detail.csv',newline='',encoding='utf8') as f:
    rows=list(csv.DictReader(f))
for db,phase in [('rc103','replay'),('synthetic','weighted'),('synthetic','raw'),('controlled','raw')]:
    data=[r for r in rows if r['panel']==db and r['phase']==phase and r['swap']=='0']
    for b in sorted(set(int(r['B']) for r in data)):
        for rule in ['beam','last','graph','combined']:
            top=defaultdict(lambda:[0,0])
            for r in data:
                if int(r['B'])==b and r['rule']==rule:
                    t=top[r['id']]
                    t[0]=max(t[0],float(r['oracle']))
                    t[1]=max(t[1],float(r['selected']))
            y=[(i,j) for i,j in top.values() if i>EPS]
            print(db,phase,rule,b,len(top),len(y),sum(v>EPS for _,v in y),sum(v>=o-EPS for o,v in y),round(np.mean([v for o,v in y]),6),round(np.mean([o for o,v in y]),6))
c.paired()
q=c.inputs()[:44]
print('history checks',max(max(abs(a@x-1)) for a,x in map(matrix,q)),sum(matrix(r)[0].max()>1 for r in q),len(set(tuple(sorted((k,tuple(sorted(p)),round(x,10))for k,p,x in r['support']))for r in q)))
print('raw rc #C',sum(sum(len(sets(r['n'],c))*len(plans(c)) for c in (3,4)) for r in q))
for r in json.loads(Path('supports.json').read_text()):
    if r['panel']=='trace':print(r['id'],r['obj'],r['fractional'])
