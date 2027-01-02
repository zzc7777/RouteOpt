"""Official NDS VRPTW-100 static instance files. No solutions or model files."""
import os
os.environ.setdefault('OMP_NUM_THREADS','1')
os.environ.setdefault('MKL_NUM_THREADS','1')
from build25 import OUT,pr,f
from pathlib import Path
from urllib.request import Request,urlopen
import io,hashlib,zipfile,urllib.parse
home=OUT/'nds'
revision='ca374200f70f1954ec82348d6c4e92ad4aff3168'
SOURCES={
    'valid':(1233,2423312,'9d1152e67b669bf3585f09858bd5717bd1a4e7da'),
    'test':(1234,24203269,'8b13186731bf6d19a277a85ea9e5c08b174d1607')}
def source(split):
    seed,length,blob=SOURCES[split]
    name=f'vrptw100_{split}_seed{seed}_2_2_2_3_1800_400_50.pt'
    path=home/'source'/name
    pr.req(path.resolve()==path,'redirected cache')
    url=f'https://raw.githubusercontent.com/ahottung/NDS/{revision}/data/vrptw/{name}'
    return path,url,length,blob

def verify(raw,n,blob):
    pr.req(len(raw)==n and hashlib.sha1(f'blob {n}\0'.encode()+raw).hexdigest()==blob,'official Git blob mismatch')
    with zipfile.ZipFile(io.BytesIO(raw)) as z:
        pr.req(sum(q.file_size for q in z.infolist())<=n*4 and len(z.infolist())<100,'unexpected archive')
    return f.digest(raw)

def fetch(split):
    path,url,n,blob=source(split)
    if not path.is_file():
        errors=[]
        for link in (url,'https://api.github.com/repos/ahottung/NDS/git/blobs/'+blob):
            try:
                headers={'User-Agent':'RouteOpt-research-inputs','Accept':'application/vnd.github.raw+json'}
                with urlopen(Request(link,headers=headers),timeout=40)as r:
                    q=urllib.parse.urlparse(r.geturl())
                    pr.req(q.scheme=='https' and q.hostname in ('raw.githubusercontent.com','api.github.com'),'unexpected redirect')
                    raw=r.read(n+1)
                verify(raw,n,blob)
                f.publish(path,raw)
                break
            except Exception as e:errors.append(str(e))
        pr.req(path.is_file(),' ; '.join(errors))
    return verify(path.read_bytes(),n,blob)

def tensors(split):
    import torch
    torch.set_num_threads(1)
    path,url,n,blob=source(split)
    raw=path.read_bytes();verify(raw,n,blob)
    data=torch.load(io.BytesIO(raw),map_location='cpu',weights_only=True)
    expected={'depot_xy','node_xy','node_demand','capacity','depot_tw','node_tw','node_sd','grid_size'}
    pr.req(type(data)==dict and set(data)==expected and data['grid_size']==1,'unknown field')
    for k in expected-{'grid_size'}:
        v=data[k]
        pr.req(type(v)==torch.Tensor and v.device.type=='cpu' and torch.isfinite(v).all().item(),'bad tensor')
    return data

if __name__=='__main__':
    print('NDS validation',fetch('valid'),flush=True)
    print({k:(tuple(v.shape),str(v.dtype))if hasattr(v,'shape')else v for k,v in tensors('valid').items()})
