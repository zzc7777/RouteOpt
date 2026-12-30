"""Independent near-domain supplement. First static file in each GH-200 class.
Do not pool these reduced inputs with XTW or Solomon. Never request solutions.
"""
from prepare18 import *
IDS={436:'C1_2_1',446:'C2_2_1',456:'R1_2_1',466:'R2_2_1',476:'RC1_2_1',486:'RC2_2_1'}
def parse_hg(b,name):
    text=b.decode('ascii').strip().split()
    check(text[0].upper()==name,'unexpected instance '+text[0])
    i=text.index('CAPACITY')
    cap=int(text[i+2])
    data=list(map(int,text[-201*7:]))
    rows=[data[j*7:(j+1)*7] for j in range(201)]
    check([r[0] for r in rows]==list(range(201)) and cap>0,'bad HG data')
    return cap,rows
def main():
    p=argparse.ArgumentParser()
    p.add_argument('--project',type=Path,default=HERE.parents[3])
    p.add_argument('--out',type=Path,required=True)
    args=p.parse_args()
    ev,h=event(args.project);out=args.out.resolve();records=[];checks={}
    hashes=HERE/'hg18.json'
    prior=json.loads(hashes.read_bytes()) if hashes.is_file() else {}
    for idx,name in IDS.items():
        url=BASE+str(idx)
        local=out/'static'/(name+'.txt')
        if not local.exists():
            with urllib.request.urlopen(url,timeout=25) as f:
                check(f.geturl().startswith('https://galgos.inf.puc-rio.br/cvrplib/'),'unexpected redirect')
                b=f.read(256000)
            parse_hg(b,name);keep(local,b);time.sleep(.4)
        b=local.read_bytes()
        if prior:check(prior[name]==sha(b),'HG input changed')
        cap,rows=parse_hg(b,name)
        # Same original customer indices in all six, deterministic and independent of results.
        ids=[0]+sorted(sorted(range(1,201),key=lambda j:sha(f'HG200:{SEED}:{j}'.encode()))[:100])
        xy=[(j,*rows[i][1:]) for j,i in enumerate(ids)]
        parent='hg_'+name.lower();label=parent+'_d100_r01'
        header=[label,'VEHICLE','NUMBER CAPACITY',f'100 {cap}','CUSTOMER',ev.HEADER]
        key=sha(f"{ev.VERSION}:42:{parent}:1".encode())
        limits=ev.bounds(xy,cap)
        txt,n=ev.render(header+[' '.join(map(str,r)) for r in xy],limits,label,int(key,16))
        check(n-1==100-limits[1:].count(0),'duplicate disclosure')
        file='inputs/'+label+'.txt';keep(out/file,txt);checks[name]=sha(b)
        records.append(dict(parent=parent,file=file,source=url,stream_sha=key,input_sha=sha(b),output_sha=sha(txt),dynamic=n-1))
        print(name,n-1,flush=True)
    s=io.StringIO()
    w=csv.DictWriter(s,fieldnames=['parent','file','source'],extrasaction='ignore',lineterminator='\n')
    w.writeheader();w.writerows(records)
    keep(out/'sample.csv',s.getvalue().encode())
    keep(out/'hg18.json',render_json(checks))
    keep(out/'sources.json',render_json(dict(records=records,ids=ids,event_v1_sha=h)))
if __name__=='__main__':main()

