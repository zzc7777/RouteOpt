"""Read-only audit for check2, before a validation fix in run27.py.

The only changed input is a guard on the first full-pricing handoff. It
was not used for trace replay. Check the archived source byte-for-byte,
the original receipts and all trace computations. Never regenerate trials.
"""
from common27 import *
import run27,witness27,build27


def verify():
    build27.guard()
    p=storage('runs','check2')
    plan=f.read(p/'plan.json')
    req(plan['trace'] and plan['passes']==1 and plan['rep']==16,'unexpected pilot')
    current=run27.fingerprint(plan['arms'])
    expected=plan['hashes']
    driver=HERE/'run27.py'
    req(set(current)==set(expected) and [k for k in current if current[k]!=expected[k]]==[str(driver)],
        'change outside driver')
    old=driver.read_bytes().replace(b"'edges','child_offers'",b"'edges','tried','child_offers'")
    req(f.digest(old)==expected[str(driver)],'unexpected driver modification')
    run27.old.OUT=OUT
    run27.prior.OUT=OUT
    run27.old.archive(expected,True)
    witness27.replay(p,plan,True)
    print('check2 original receipts and sole validator change confirmed.')


if __name__=='__main__':verify()
