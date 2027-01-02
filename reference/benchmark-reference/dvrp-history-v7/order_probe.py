"""Instrument one validation state in which ALL edits fit into the budget."""
import argparse, copy
from build24 import f, pr, EXE, OUT, guard, HERE
from run24 import fixed, check_plans
from test_repair import unpack

def run(name,source,block,verify):
    guard()
    home=OUT/'runs'/pr.checked(name)
    old=OUT/'runs'/pr.checked(source)
    base=f.read(old/'plan.json')
    pr.req(base['kind']=='fixed' and not base['trace'] and block in base['states'],'unknown input')
    pr.req(base['hashes'][str(EXE)]==f.sha(EXE),'new build, use a matching source')
    spec=copy.deepcopy(base)
    arms=['CPR12','CPD12']
    spec.update(kind='trace',trace=True,passes=1,states={block:base['states'][block]},
                arms={k:dict(base['arms'][k],HP_TRACE24='1') for k in arms},
                schedule=[[1,block,arms]],source=source)
    spec['hashes'][str(HERE/'order_probe.py')]=f.sha(HERE/'order_probe.py')
    # Keep the normal paired summary API, including the cold control.
    spec['arms']={'A':base['arms']['A'],**spec['arms']}
    spec['schedule']=[[1,block,['A',*arms]]]
    home.mkdir(parents=True,exist_ok=True)
    with f.exclusive(OUT),f.exclusive(home):
        f.publish(home/'plan.json',f.encoded(spec),verify)
        fixed(home,spec,verify)
    edits=[];columns=[]
    for arm in arms:
        head=home/'p1'/block/arm
        folder=head/f.read(head/'receipt.json')['folder']
        row,=f.rows(folder/'repair.csv')
        pr.req(0<int(row['first'])<=int(row['width']) and row['first']==row['plans'],'not all edits')
        edits.append(sorted(tuple(sorted(unpack(r['plan'])))for r in f.rows(folder/'edits.csv')))
        columns.append([(int(r['start']),tuple(map(int,r['seq'].split('.'))),float(r['rc']))
                        for r in f.rows(folder/'submitted.csv')])
        print(arm,'column sequence',[(s,seq)for s,seq,price in columns[-1]])
    pr.req(edits[0]==edits[1] and sorted(columns[0])==sorted(columns[1]),'different sets')
    print('Identical complete edits and accepted columns with prices. Same order:',columns[0]==columns[1])
    rows={r['arm']:r for r in f.rows(home/'trials.csv')}
    keys=['it','nodes','root_it','exact','addH','status']
    for m in arms:print(m,[rows[m][k] for k in keys])
    if columns[0]==columns[1]:
        pr.req(all(rows[arms[0]][k]==rows[arms[1]][k]for k in keys),'solver path differs')

if __name__=='__main__':
    cli=argparse.ArgumentParser()
    cli.add_argument('name')
    cli.add_argument('source')
    cli.add_argument('--block',default='rc107_r14_76')
    cli.add_argument('--verify',action='store_true')
    opt=cli.parse_args()
    run(opt.name,opt.source,opt.block,opt.verify)
