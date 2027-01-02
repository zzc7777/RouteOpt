"""Independent checks for edits, capacity/time, and the guarded pricing call."""
import collections
import unittest
from build24 import pr, f, render, OUT

def projected(path):
    it=iter(path.read_text('ascii').splitlines())
    h=next(it).split()
    assert h[-1]=='-1'
    n,m,p,k,q,b=map(int,h[6:12])
    cust={int(i):tuple(map(float,v)) for i,*v in (next(it).split() for _ in range(n))}
    rows=[next(it).split() for _ in range(m+1)]
    starts={int(s):tuple(map(float,v)) for s,l,*v in rows}
    anchored={int(l):int(s) for s,l,*_ in rows if int(s)}
    plan=[]
    for _ in range(p):
        s,size,*orig=map(int,next(it).split())
        assert size==len(orig)
        tail=tuple(i for i in orig if i in cust)
        if not tail:continue
        j=orig.index(tail[0])
        assert tail==tuple(orig[j:])
        plan.append((anchored[orig[j-1]] if j else s,tail))
    plan.extend((s,()) for s in starts if s and all(s!=u for u,_ in plan))
    for _ in range(k+q):next(it)
    old=set(map(int,next(it).split()))
    assert len(old)==b and not list(it)
    x,=set(cust)-old
    assert sorted(i for _,r in plan for i in r)==sorted(set(cust)-{x})
    return plan,x,starts,cust,tuple(map(float,h[3:6]))

def unpack(txt):
    return [(int(s),tuple(int(v) for v in body.split('.') if v))
            for s,body in (q.split(':') for q in txt.split('|') if q)]

def check_plans(path,folder):
    plan,x,starts,cust,depot=projected(path)
    checked=set()
    data=f.rows(folder/'repair.csv')[0]
    pair=data.get('pair')=='1'
    if pair:
        lines=path.read_text('ascii').splitlines()
        n,m,np,k=map(int,lines[0].split()[6:10])
        seqs={tuple(v for v in map(int,l.split()[4:])if v in cust)
              for l in lines[2+n+m+np:2+n+m+np+k]}
        seqs.update(p for s,p in plan);seqs.add(())
    for r in f.rows(folder/'edits.csv'):
        new=unpack(r['plan'])
        f.require(sorted(i for _,p in new for i in p)==sorted(cust),'not a cover')
        f.require(sorted(s for s,_ in new if s)==sorted(set(starts)-{0}),'not the same fleet')
        f.require(sum(k==0 and not p for k,p in new)==0,'empty origin')
        moved=int(r['moved'])
        if pair:
            f.require(all(tuple(v for v in q if v!=x)in seqs for s,q in new),'invented sequence')
            added=collections.Counter(new)-collections.Counter(plan)
            dropped=collections.Counter(plan)-collections.Counter(new)
            f.require(sum(added.values())<=2 and sum(dropped.values())<=2,
                      'more than two routes affected')
        else:
            verify_transfer(plan,x,cust,moved,new)
        dist=sum(f.visit(starts[s],q,cust,depot)[0] for s,q in new)
        f.close(dist,r['cost'])
        checked.update(new)
    for r in f.rows(folder/'submitted.csv'):
        s=int(r['start'])
        seq=tuple(map(int,r['seq'].split('.')))
        f.require((s,seq) in checked,'orphan column')
        if data.get('changes')=='1':f.require((s,seq) not in plan,'unchanged submission')
        c=f.visit(starts[s],seq,cust,depot)[0]
        rc=c-float(r['vehicle'])-sum(map(float,r['customers'].split('|')))
        f.close(rc,r['rc'])
        f.require(rc < -1e-5,'nonnegative')
    return checked

def verify_transfer(plan,x,cust,moved,new):
    def strip(routes):
        return collections.Counter((s,tuple(i for i in q if i!=moved and i!=x))
               for s,q in routes if s or any(i!=moved and i!=x for i in q))
    f.require(strip(plan)==strip(new),'unrelated old customer moved')
    if moved:
        f.require(moved in cust and moved!=x,'bad moved customer')
        a=next((s,p)for s,p in plan if moved in p)
        b=next((s,p)for s,p in new if x in p)
        f.require(a[0]==b[0] and tuple(i for i in a[1]if i!=moved)==tuple(i for i in b[1]if i!=x)
                  and moved not in b[1],'not the documented transfer')

class Check(unittest.TestCase):
    def test_pin(self):
        old=pr.build20.render() if hasattr(pr,'build20') else __import__('builder').build20.render()
        new=render()
        self.assertEqual({k for k in old if old[k]!=new[k]},
             {'x/logic.hpp','x/ports.hpp','x/frozen/application/dvrp/src/column_generation/src/root_cg_controller.cpp'})
        self.assertEqual(set(new)-set(old),{'repair.inc'})
    def test_example(self):
        p=pr.ROOT/'build/hp22-night/inputs/rc107_r16_55.dat'
        if not p.is_file():self.skipTest('example archive missing')
        plan,x,a,c,d=projected(p)
        self.assertEqual(x,28)
        self.assertIn((5,(31,29,27,62)),plan)
        self.assertIn((8,(71,67)),plan)
        with self.assertRaises(ValueError):f.visit(a[5],(31,29,28,27,62),c,d)
        new=[(s,q)for s,q in plan if s not in (5,8)]+[(5,(31,29,28,27)),(8,(71,67,62))]
        self.assertAlmostEqual(sum(f.visit(a[s],q,c,d)[0] for s,q in new),719.3)
    def test_remaining(self):
        path=pr.ROOT/'build/hp22/inputs/rc101_r01_75.dat'
        if not path.exists():self.skipTest('training archive missing')
        plan,x,a,c,d=projected(path)
        self.assertEqual(x,9)
        self.assertIn((15,(16,13)),plan)
        self.assertIn((12,(75,97)),plan)
        for s,p in plan:f.visit(a[s],p,c,d)
if __name__=='__main__':unittest.main()
