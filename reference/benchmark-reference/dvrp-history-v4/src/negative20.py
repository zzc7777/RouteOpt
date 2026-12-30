"""Small negative tests for chronology and the timing denominator. Run on the isolated dev04 output."""
from pathlib import Path
import tempfile,shutil
from audit20 import f,verify
from summarize20 import compute
def test(folder):
    plan=f.read(folder/'plan.json')
    target=folder/'p1'/'c107'/'FU'
    rec=f.read(target/'receipt.json')
    original=target/rec['dir']
    def check(t):
        return verify(t,plan['cases']['c107'],'FU',plan['arms']['FU'],plan['limit'],rec['outer'],rec['exit'])
    good,_=check(original)
    with tempfile.TemporaryDirectory() as d:
        td=Path(d)
        log=td/'log.txt'
        reports=[]
        for name in ('prior_t20','bad_pool','clock','incumbent','truncated','not_executed','travel'):
            zs=f.rows(original/'stages.csv')
            text=(original/'log.txt').read_text(encoding='utf8')
            if name=='prior_t20':zs[3]['prior_t20']='6147'
            if name=='bad_pool':zs[19]['oldpool']='-1'
            if name=='clock':zs[19]['seconds']='0'
            if name=='incumbent':zs[7]['signature']='0:999|'
            if name=='truncated':zs.pop()
            if name=='not_executed':text=text.replace('executed=true','executed=false',1)
            if name=='travel':text=text.replace('actual_distance=','actual_distance=11',1)
            log.write_text(text,encoding='utf8')
            (td/'stages.csv').write_bytes(f.table(zs))
            try:check(td)
            except ValueError as ex:reports.append((name,str(ex)[:70]))
            else:raise AssertionError(name)
    # Even an extremely quick stop cannot reduce the complete-day denominator.
    rows=[dict(good,arm=k,repeat=1) for k in ('A','FU')]
    rows.append(dict(rows[0],parent='mixed',dyn_s=2000,outer_s=2001,total_s=2000+good['t0_s']))
    rows.append(dict(rows[1],parent='mixed',positive_optimal=1,reached=2,status='TimeLimit',
                      served=1,complete=0,distance='',dyn_s=1,total_s=1+good['t0_s'],outer_s=1.1))
    x=compute(rows)
    assert x['common']==['c107'] and x['groups']['FU']['vs_A_pct_outer_s']==0
    assert x['groups']['FU']['complete_runs']==1 and x['groups']['A']['complete_runs']==2
    print('rejected',reports,'complete-only scoring correct')
if __name__=='__main__':
    import sys
    test(Path(sys.argv[1]))
