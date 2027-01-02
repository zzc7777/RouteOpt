"""Do learned repair priorities actually change additions to the RMP?

The two 64-bit tags are diagnostic only. An unequal tag establishes
different canonical submissions. Equality is not a mathematical proof.
Summaries keep all reached states, including discordant repeats.
"""
from collections import defaultdict
from math import fsum, isclose
from cmd25 import ensure


def telemetry(edit):
    return {k+'_edit':int(edit[k]) if edit else 0
            for k in ('starter_tag','quote_tag','seed_base','seed_extra','offered','net')}


def categories(plan,rows,report):
    arms=list(plan['arms'])
    r,n=plan['rule'],plan['candidate']
    ensure(arms==['A','R0b4p4P',r,n] and plan['passes']==2,'four methods, two passes required')
    grouped=defaultdict(dict)
    for x in rows:
        case=grouped[x['block']]
        item=(x['arm'],int(x['rep']))
        ensure(item not in case, 'duplicate action row')
        case[item]=x
    def pair(x):
        return tuple(int(x[k+'_edit']) for k in ('starter_tag','seed_base','seed_extra')),(
            int(x['quote_tag_edit']),int(x['offered_edit']))
    def label(case):
        ensure(set(case)=={(a,p) for a in arms for p in (1,2)} and
               len({(x['input_sha'],x['parent']) for x in case.values()})==1,'unpaired actions')
        for a in (r,n):
            if (pair(case[a,1])!=pair(case[a,2]) or
                int(case[a,1]['net_edit'])!=int(case[a,2]['net_edit'])):
                return 'discordant_repeats'
        if any(case[a,p]['status']!='Optimal' for a in (r,n) for p in (1,2)):
            return 'incomplete_rule_or_network'
        initial,priced=pair(case[n,1])
        base,other=pair(case[r,1])
        if initial!=base:return 'different_start'
        if priced!=other:return 'different_price_only'
        if not int(case[n,1]['net_edit']):return 'no_inference'
        return 'inferred_same_tags'

    groups=defaultdict(list)
    for g in grouped.values():groups[label(g)].append(g)
    ensure(len(grouped)==report['dynamic_states'],'unexpected states')
    def sums(blocks):
        score={a:fsum(float(d[a,p]['score45'])/2 for d in blocks for p in (1,2))for a in arms}
        return dict(states=len(blocks),score45_s=score,vs_rule_s=score[r]-score[n],vs_cold_s=score['A']-score[n])
    parts={k:sums(s)for k,s in sorted(groups.items())}
    for a in arms:
        ensure(isclose(fsum(v['score45_s'][a] for v in parts.values()),
                       report['score45_s'][a],abs_tol=1.e-7,rel_tol=1.e-9),'different times')
    both=[g for g in grouped.values() if all(int(g[n,p]['net_edit']) for p in (1,2))]
    return dict(note='Diagnostic conditional breakdown only. Different-start can also differ later. '
                     'R and N may face different prices after their first change.',
                inference_both=len(both),by_submissions=parts)


def selfcheck():
    m=['A','R0b4p4P','R','N']
    plan=dict(arms=dict.fromkeys(m),passes=2,rule='R',candidate='N')
    score=dict.fromkeys(m,6.)
    report=dict(dynamic_states=6,score45_s=score)
    rows=[]
    for i in range(6):
        for p in (1,2):
            for a in m:
                n=a=='N'
                info=telemetry(None)
                info.update(starter_tag_edit=int(n and (i==1 or i==4 and p==2)),
                            quote_tag_edit=int(n and i in (1,2)),net_edit=int(n and i>0))
                rows.append(dict(block=i,rep=p,arm=a,parent='p',input_sha=str(i),score45=1.,
                                 status='Optimal',**info))
    score['R']+=22
    rows[-2].update(status='TimeLimit',score45=45.)
    q=categories(plan,rows,report)
    ensure(q['inference_both']==5 and len(q['by_submissions'])==6,'mechanism partition')
    try:categories(plan,rows[:-1],report)
    except ValueError:return
    raise AssertionError('accepted missing repeat')


if __name__=='__main__':
    selfcheck()
    print('Action partition and incomplete pairing checks passed.')
