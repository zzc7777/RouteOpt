"""Negative controls for replay isolation, cold behavior and source continuity."""
from build25 import guard,HERE,OUT,EXE,f,pr
from run25 import flags,method_check,prior
from pathlib import Path
import argparse

def erase_history(raw):
    lines=raw.decode('ascii').splitlines()
    h=lines[0].split()
    n,m,p,c,u=map(int,h[6:11]);start=n+m+2
    pr.req(c>0 and len(lines)==start+p+c+u+1,'unrecognized prior history')
    h[8:11]=['0','0','0']
    return ('\n'.join([' '.join(h)]+lines[1:start]+lines[start+p+c+u:])+'\n').encode('ascii')

def execute(home,name,env,pack):
    states=home/(name+'.dat')
    f.publish(states,b''.join(raw.rstrip()+b'\n'for raw in pack))
    folder=home/name
    pr.available()
    a=dict(env,HP_PACK25=str(len(pack)))
    pr.child(EXE,states,a,folder)
    zs=f.rows(folder/'stages.csv')
    pr.req(len(zs)==len(pack),'replay group')
    return list(zip(zs,method_check(folder,a,zs),strict=True))

def key(pair):
    z,r=pair
    return tuple(z[k]for k in ('stage','n','status','it','nodes','exact','light','heavy','ng_changes','simplex',
            'hadd','xadd','root_it','root_cols','signature','addH','active'))

def main():
    c=argparse.ArgumentParser()
    c.add_argument('name')
    c.add_argument('--candidate',default='N3b4p4')
    opt=c.parse_args()
    guard();prior.OUT=OUT
    home=OUT/'checks'/pr.checked(opt.name)
    pr.req(not home.exists() and home.resolve()==home,'new check folder required')
    with f.exclusive(OUT):
        home.mkdir(parents=True)
        data=prior.panel(16,6,True,False)
        chosen=[list(data)[i]for i in (0,1,3)]
        states=[pr.snapshot(k,data[k])for k in chosen]
        raw=[p.read_bytes()for p,s in states]
        empty=[erase_history(r)for r in raw]
        cold=execute(home,'cold',flags('A'),raw)
        enhanced=flags(opt.candidate)
        control=execute(home,'absent',enhanced,empty)
        join=execute(home,'mix',enhanced,[raw[0],empty[2],raw[1],empty[0],raw[0],raw[2],empty[1]])
        for j,i in enumerate((3,6,1)):
            pr.req(key(cold[j])==key(control[j])==key(join[i]),'not identical to original without old columns')
            pr.req(not int(join[i][1]['net']) and not int(join[i][1]['calls']),'model ran without history')
            refs={}
            for z,r in (cold[j],control[j],join[i]):
                f.inspect(z,states[j][1],z['method'],refs)
            one,=execute(home,'single'+str(j),enhanced,[raw[j]])
            f.inspect(one[0],states[j][1],one[0]['method'],refs)
            pr.req(key(one)==key(join[(0,2,5)[j]]),'order or batching changed results')
        pr.req(key(join[0])==key(join[4]),'state carried from previous input')
        pr.req(int(join[0][1]['net'])>0,'neural control never ran')
        f.publish(home/'result.json',f.encoded(dict(exe=f.sha(EXE),arm=enhanced,
                  keys=chosen,erased_matches=6,packed_matches=4)))
        print('No-history and batching controls passed',home)
if __name__=='__main__':main()
