"""Post hoc diagnostic only. Frozen pilot states, new payments, no retraining or reselection."""
from eval19 import *
from run19 import flags
NAMES_AUDIT=('A','FC','FQ','FY','FH','FU')
def audit(src,out,check):
    oldtag,old=f.load_lock(src)
    f.require(old['mode']=='pilot' and old['candidate']=='FU' and old['rule']=='FH','Wrong pilot')
    prev=f.Batch(SimpleNamespace(out=src,action='check'))
    f.require(len(f.rows(src/'paired.csv'))==324,'Need finished pilot')
    if not (out/'lock.sha256').is_file():
        f.require(not check,'No receipt')
        out.mkdir(parents=True,exist_ok=False)
        conf=configuration()
        conf.update(candidate='FQ',rule='FC',arms={a:flags(a) for a in NAMES_AUDIT})
        conf['artifacts'].extend([str(src/'lock.json'),str(src/'paired.csv'),str(Path(__file__).resolve())])
        p=out/'methods.json';f.publish(p,f.encoded(conf))
        obj,files=f.specification(p)
        plan=dict(old,**obj)
        plan['base']=oldtag
        plan['purpose']='posthoc mechanism check, not a new holdout'
        plan['files']={**old['files'],**{str(z):f.sha(z) for z in files}}
        f.publish(out/'lock.json',f.encoded(plan))
        f.publish(out/'lock.sha256',(f.digest(f.encoded(plan))+'\n').encode())
    class Fixed(f.Batch):
        def job(self,name,srcfile,fingerprint,arm=None):
            if arm is None:return prev.job(name,srcfile,fingerprint)
            return super().job(name,srcfile,fingerprint,arm)
    b=Fixed(SimpleNamespace(out=out,action='check' if check else 'run'))
    f.require(b.p['base']==oldtag,'Mismatched source')
    with f.exclusive(out):
        b.run()
    for x in ['paired.csv']:
        def keys(root):return {(r['block'],r['input_sha']) for r in f.rows(root/x)}
        f.require(keys(src)==keys(out),'Inputs differ from initial pilot')
if __name__=='__main__':
    ap=argparse.ArgumentParser()
    ap.add_argument('source',type=Path);ap.add_argument('out',type=Path);ap.add_argument('--check',action='store_true')
    a=ap.parse_args()
    audit(a.source.resolve(),a.out.resolve(),a.check)
