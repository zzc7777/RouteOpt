"""Six 100-customer samples from new 1000-customer sources. Static data only. No solver."""
from pathlib import Path
import os,sys,urllib.request,io,csv,json,time
from build19 import root,v2,here
import reserve18 as h
from prepare18 import BASE,keep,check,render_json,sha,event,SEED
SOURCES={676+10*i:f'{c}_10_1' for i,c in enumerate(h.CLASSES)}
def prepare(dst):
    ev,src=event(root)
    records=[]
    known=json.loads((here/'gh19.json').read_bytes()) if (here/'gh19.json').exists() else {}
    for i,name in SOURCES.items():
        p=dst/'static'/(name+'.txt')
        if not p.exists():
            for attempt in range(3):
                try:
                    with urllib.request.urlopen(BASE+str(i),timeout=20) as reply:
                        check(reply.geturl().startswith('https://galgos.inf.puc-rio.br/cvrplib/'),'redirect')
                        data=reply.read(260001)
                    check(len(data)<=260000,'file size')
                    h.parse(data,1000,name)
                    keep(p,data);time.sleep(.4);break
                except (ConnectionError,TimeoutError,urllib.error.URLError):
                    if attempt==2:raise
                    time.sleep(2)
        b=p.read_bytes()
        hsh=sha(b)
        if known:check(known[name]==hsh,'unexpected static instance '+name)
        cap,rows=h.parse(b,1000,name)
        ids=[0]+sorted(sorted(range(1,1001),key=lambda j:sha(f'HG1000:{SEED}:{j}'.encode()))[:100])
        xy=[(j,*rows[i][1:]) for j,i in enumerate(ids)]
        parent='hg_'+name.lower();label=parent+'_d100_r01'
        header=[label,'VEHICLE','NUMBER CAPACITY',f'100 {cap}','CUSTOMER',ev.HEADER]
        key=sha(f'{ev.VERSION}:42:{parent}:1'.encode())
        limits=ev.bounds(xy,cap)
        txt,total=ev.render(header+[' '.join(map(str,r)) for r in xy],limits,label,int(key,16))
        check(total-1==100-limits[1:].count(0),'simultaneous positive disclosure')
        fn='inputs/'+label+'.txt';keep(dst/fn,txt)
        static,layout,_=h.identity(dst/fn)
        rec=dict(parent=parent,file=fn,source=BASE+str(i),raw_sha=hsh,name=name,ids=ids,input_sha=sha(txt),
                 static=static,layout=layout,dynamic=total-1,stream_sha=key)
        records.append(rec)
        print(name,total-1,flush=True)
    check(len({r['static'] for r in records})==6,'static overlap')
    handle=io.StringIO()
    w=csv.DictWriter(handle,fieldnames=['parent','file','source'],lineterminator='\n',extrasaction='ignore')
    w.writeheader();w.writerows(records)
    keep(dst/'pilot.csv',handle.getvalue().encode())
    keep(dst/'sources19.json',render_json(dict(event_v1_sha=src,seed=SEED,instances=records)))
    keep(dst/'gh19.json',render_json({r['name']:r['raw_sha'] for r in records}))
if __name__=='__main__':prepare(Path(sys.argv[1]).resolve())
