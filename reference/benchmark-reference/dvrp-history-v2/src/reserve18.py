"""One fixed near-domain holdout. Fetch static CVRPLib files only, never solutions.
No solver is run. GH-200 pilot and XTW are separate.
"""
from prepare18 import *
from full18 import identity
CLASSES=('C1','C2','R1','R2','RC1','RC2')
IDS={base+10*j+v-1:(s*100,f'{group}_{s}_{v}') for s,base in ((4,496),(6,556))
     for j,group in enumerate(CLASSES) for v in (1,3)}
PILOT_IDS={616+10*j:(800,f'{group}_8_1') for j,group in enumerate(CLASSES)}
def parse(raw,n,name):
    z=raw.decode('ascii').strip().split()
    check(z[0].upper()==name, f'Unexpected GH instance {name} vs {z[0]}')
    cap=int(z[z.index("CAPACITY")+2])
    data=list(map(int,z[-(n+1)*7:]))
    points=[data[j*7:(j+1)*7] for j in range(n+1)]
    check([p[0] for p in points]==list(range(n+1)) and cap>0, "GH size or order")
    return cap,points
def fetch(idx,path):
    n,k=(IDS if idx in IDS else PILOT_IDS)[idx]
    if not path.exists():
        for retry in range(3):
            try:
                with urllib.request.urlopen(BASE+str(idx),timeout=25) as f:
                    check(f.geturl().startswith("https://galgos.inf.puc-rio.br/cvrplib/"),"Unexpected redirect")
                    raw=f.read(262145)
                check(len(raw)<=262144,"Unexpected input size")
                parse(raw,n,k)
                keep(path,raw);time.sleep(.35);break
            except (urllib.error.URLError,ConnectionError,TimeoutError):
                if retry==2:raise
                time.sleep(2)
    return path.read_bytes()
def generate_gh(project,out,pilot=False):
    ev,h=event(project);records=[];fingerprints={};geometry=set()
    tag='check800' if pilot else 'reserve18'
    hashes=HERE/(tag+'.json')
    prior=json.loads(hashes.read_bytes()) if hashes.is_file() else {}
    for idx,(n,name) in (PILOT_IDS if pilot else IDS).items():
        b=fetch(idx,out/'static'/(name+'.txt'));fingerprints[name]=sha(b)
        if prior:check(fingerprints[name]==prior[name],f'Static source changed {name}')
        cap,rows=parse(b,n,name)
        # One fixed customer subset per size, shared by all window variants.
        ids=[0]+sorted(sorted(range(1,n+1),key=lambda j:sha(f'HG{n}:{SEED}:{j}'.encode()))[:100])
        xy=[(j,*rows[i][1:]) for j,i in enumerate(ids)]
        parent='hg_'+name.lower();label=parent+'_d100_r01'
        header=[label,'VEHICLE','NUMBER CAPACITY',f'100 {cap}','CUSTOMER',ev.HEADER]
        key=sha(f'{ev.VERSION}:42:{parent}:1'.encode())
        limits=ev.bounds(xy,cap)
        txt,total=ev.render(header+[' '.join(map(str,r)) for r in xy],limits,label,int(key,16))
        check(total-1==100-limits[1:].count(0),'simultaneous positive disclosure')
        fn='inputs/'+label+'.txt';keep(out/fn,txt)
        static,layout,_=identity(out/fn)
        coords=sha(render_json(sorted([r[1:3] for r in xy[1:]])));geometry.add(coords)
        records.append(dict(parent=parent,file=fn,source=BASE+str(idx),size=n,stream_sha=key,
                            raw_sha=sha(b),input_sha=sha(txt),ids=ids,static=static,layout=layout,
                            coordinates=coords,dynamic=total-1))
        print(name,total-1,flush=True)
    check(len({r['static'] for r in records})==len(records),'identical static input')
    csvbuf=io.StringIO()
    w=csv.DictWriter(csvbuf,fieldnames=['parent','file','source'],extrasaction='ignore',lineterminator='\n')
    w.writeheader();w.writerows(records)
    keep(out/(tag+'.json'),render_json(fingerprints))
    keep(out/'sources.json',render_json(dict(seed=SEED,records=records,event_v1_sha=h)))
    keep(out/('pilot.csv' if pilot else 'reserve.csv'),csvbuf.getvalue().encode())
    print(len(records),'parents,',len(geometry),'customer coordinate sets. No solver started.')
if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--project',type=Path,required=True)
    p.add_argument('--out',type=Path,required=True)
    p.add_argument('--pilot800',action='store_true')
    args=p.parse_args()
    generate_gh(args.project,args.out.resolve(),args.pilot800)

