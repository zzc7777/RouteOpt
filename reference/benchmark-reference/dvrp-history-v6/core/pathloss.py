"""Min-max path coverage surrogate, optional diagnostic, trained on past instances only.
The network and test-time generator are unchanged. For every productive cold
query, the easiest observed complete negative route should survive top three.
An unrestricted route already visible avoids any training penalty.
"""
import math
import numpy as np

def indexes(batch,files,read):
    offset=0
    groups=[];row_of=[];links=[];length=[];queries=[];weights=[];always=0;total=0
    for g in batch['states']:
        meta=files[g.name]
        if g.parent!=meta['parent']:raise ValueError('misaligned parent')
        d=read(g.name)
        # Preserve depot departures and returns. With boundary ranking all
        # incoming arcs of the fresh customer share a separate top-three row.
        group=g.local_ids[:,0].copy()
        active=(g.x[:,13]==0.)&(g.x[:,14]==0.)
        group[g.x[:,16]>.5]=group.max()+1
        rows=np.full(len(g.x),-1,np.int32)
        for u in np.unique(group[active]):
            ids=np.flatnonzero(active&(group==u))
            if len(ids)>3:
                rows[ids]=len(groups)
                groups.append(ids+offset)
        row_of.append(rows)
        if np.any(rows[d['arcs']]<0):raise ValueError('unmasked arc')
        a=0;b=0;kept=0
        for n in d['count']:
            span=d['length'][a:a+n]
            width=int(span.sum())
            if span.min()>0:
                length.append(span)
                links.append(d['arcs'][b:b+width]+offset)
                queries.append(n);kept+=1
            else:always+=1
            a+=n;b+=width;total+=1
        if a!=meta['columns'] or a!=len(d['length']) or b!=len(d['arcs']):raise ValueError('route alignment')
        if kept:weights.extend([1./(kept*batch['nstates'])]*kept)
        offset+=len(g.x)
    if not weights:return dict(always=always,total=total)
    # Padding column points at the sentinel -infinity, never a real edge.
    table=np.full((len(groups),max(len(g)for g in groups)),offset,dtype=np.int32)
    for i,g in enumerate(groups):table[i,:len(g)]=g
    return dict(always=always,total=total,table=table,row=np.maximum(np.concatenate(row_of),0),
                links=np.concatenate(links),length=np.concatenate(length),queries=np.asarray(queries,dtype=np.int32),
                weights=np.asarray(weights,dtype=np.float32))
def send(items,device):
    import torch
    return {k:torch.as_tensor(z,dtype=torch.float32 if k=='weights' else torch.long,device=device)
            if isinstance(z,np.ndarray) else z for k,z in items.items()}

def surrogate(score,idx):
    import torch
    if 'table' not in idx:return score.sum()*0.,score.new_tensor(idx['always'])
    s=score.reshape(-1)
    # Only the competitors' identities are discrete; backpropagate through
    # both selected logits. The only groups here have four or more choices.
    with torch.no_grad():
        table=idx['table']
        pad=torch.cat((s,s.new_tensor([-math.inf])))
        order=torch.argsort(pad[table],dim=1,descending=True,stable=True)[:,2:4]
        comp=table.gather(1,order)[idx['row']]
        rival=torch.where(s>=s[comp[:,0]],comp[:,1],comp[:,0])
    # Work with deficits, not margins. The loss is identical, but now the
    # upstream derivative of both segment reductions is nonnegative. With
    # PyTorch 2.6 a negative upstream gradient was replicated at tied extrema
    # rather than split. Many different routes share a single bottleneck arc.
    deficit=(s[rival]-s)[idx['links']]
    worst=torch.segment_reduce(deficit,'max',lengths=idx['length'],unsafe=True)
    best=torch.segment_reduce(worst,'min',lengths=idx['queries'],unsafe=True)
    value=(idx['weights']*torch.relu(1.+best)).sum()
    hits=(best.detach()<0.).sum()+idx['always']
    return value,hits
def check_shared_arc(device):
    import torch
    # One observation with 1 or many identical bottlenecks must have the
    # same gradient. This is separate from the random finite differences.
    for copies in (1,3,41):
        for same_links in (1,2):
            ids=dict(table=np.arange(4).reshape(1,4),row=np.zeros(4,dtype=int),
                links=np.repeat(3,copies*same_links),length=np.full(copies,same_links),
                queries=np.array([copies]),weights=np.ones(1),always=0)
            s=torch.tensor([3.,2.,1.,.5],device=device,requires_grad=True)
            loss,hit=surrogate(s,send(ids,device))
            loss.backward()
            if not (abs(float(loss.detach())-1.5)<1.e-6 and int(hit)==0 and
                    np.allclose(s.grad.cpu().numpy(),[0.,0.,1.,-1.],atol=1.e-6)):
                raise ValueError('shared bottleneck')

PACK_SHA='5072ebfdd5b41bc126ae62d28f63a53e60c1fde3c56e0ba110348f7c83c9f470'

def attach(parts,test,source,labels,device):
    import io,hashlib,json,zipfile
    from fit18 import DEFAULT_HOLDOUT
    for where in sorted({'cpu',device}):
        check_shared_arc(where)
    valid=set(DEFAULT_HOLDOUT.split(','))
    raw=labels.read_bytes()
    if hashlib.sha256(raw).hexdigest()!=PACK_SHA:raise ValueError('different path labels')
    with zipfile.ZipFile(source) as z:
        graphs={r['block']:r for r in json.loads(z.read('index.json'))}
    with zipfile.ZipFile(io.BytesIO(raw)) as z:
        meta=json.loads(z.read('index.json'))
        if set(meta)!=set(graphs) or len(meta)!=512:raise ValueError('data sizes')
        def get(name):
            r=meta[name]
            if r['internal']!=int(r['parent'] in valid) or any(r[k]!=graphs[name][k] for k in ('parent','features','input')):
                raise ValueError('different input')
            return {k:np.load(io.BytesIO(z.read(name+'/'+k)),allow_pickle=False) for k in ('arcs','count','length')}
        for batch in parts+test:
            ids=indexes(batch,meta,get)
            batch['path']=send(ids,device)
        if sum(b['path']['total'] for b in parts)!=1868 or sum(b['path']['total'] for b in test)!=910:
            raise ValueError('different pricing traces')

def pack(home,dest,source):
    """Extract only three arrays of arc identities and segment lengths, never times or stage answers."""
    import io,hashlib,json,zipfile
    manifest=(home/'manifest.json').read_bytes()
    if hashlib.sha256(manifest).hexdigest()!='4809699b765288ce57578e3826ab7980084fb951a9aa5736046aae50f714d52d':
        raise ValueError('changed label manifest')
    with zipfile.ZipFile(source) as z:
        graphs={r['block']:r for r in json.loads(z.read('index.json'))}
    meta={};stream=io.BytesIO()
    def write(z,name,b):
        z.writestr(zipfile.ZipInfo(name,date_time=(2026,12,30,0,0,0)),b,compress_type=zipfile.ZIP_DEFLATED)
    with zipfile.ZipFile(stream,'w') as out:
        for r in json.loads(manifest):
            name=r['block']
            raw=(home/(name+'.npz')).read_bytes()
            if hashlib.sha256(raw).hexdigest()!=r['sha'] or any(r[k]!=graphs[name][k] for k in ('parent','features','input')):
                raise ValueError('misaligned pricing trace')
            meta[name]={k:r[k] for k in ('parent','columns','input','features','internal')}
            with zipfile.ZipFile(io.BytesIO(raw)) as source:
                for k in ('arcs','count','length'):
                    write(out,name+'/'+k,source.read(k+'.npy'))
        if len(meta)!=512 or set(graphs)!=set(meta):raise ValueError('training group size')
        write(out,'index.json',json.dumps(meta,sort_keys=True).encode())
    buf=stream.getvalue()
    if not dest.exists():
        with dest.open('xb') as f:f.write(buf)
    if dest.read_bytes()!=buf:raise ValueError('different path labels on disk')
    print(hashlib.sha256(buf).hexdigest(),len(buf))
