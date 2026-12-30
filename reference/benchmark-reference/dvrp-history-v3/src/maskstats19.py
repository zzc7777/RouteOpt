"""Descriptive, single-seed paired model comparison on already exposed validation states."""
import math


def measure(data, states, metadata):
    result={}
    for key, other in [('mask19a','familydev'), ('mask19b','bridge19'), ('versions19','bridge19')]:
        if key=='versions19':
            pairs={(z['parent'],z['block'].split('_')[1]) for z in data[key]}
            if not (len(states[key])==18 and len(pairs)==18 and len(data[key])==288 and
                    states[key].isdisjoint(states['mask19a'] | states['mask19b'])):
                raise ValueError('Missing or repeated prior disclosure')
        elif states[key]!=states[other]:
            raise ValueError('Non-matching feature controls')
        if metadata[key]['exe']!=metadata[other]['exe']:
            raise ValueError('Wrong development replay or executable')
        by={(x['block'],int(x['rep']),x['arm']):x for x in data[key]}
        blocks=sorted({x['block'] for x in data[key]})
        parents=sorted({x['parent'] for x in data[key]})
        def total(arm, subset=blocks, reps=(1,2), field='score45'):
            return math.fsum(float(by[k,p,arm][field]) for k in subset for p in reps)/len(reps)
        def pair(h, m):
            def gain(subset=blocks, reps=(1,2)):
                return 100*(1-total(h,subset,reps)/total(m,subset,reps))
            for k in blocks:
                if len({by[k,p,a]['actions'] for p in (1,2) for a in (m,h)})!=1:
                    raise ValueError('Models saw a different number of actions')
            def vals(a):
                return {k:total(a,field=k) for k in
                        ('score45','actions','network_s','offered','root_it','simplex','lp','exact_s','nodes')}
            def parent_keys(p, keep):
                return [k for k in blocks if (by[k,1,'A']['parent']==p)==keep]
            return dict(with_history=h, masked=m, full_work=vals(h), masked_work=vals(m),
                        gain_over_masked_pct=gain(),
                        full_vs_A_pct=100*(1-total(h)/total('A')), masked_vs_A_pct=100*(1-total(m)/total('A')),
                        per_pass_pct=[gain(reps=(j,)) for j in (1,2)],
                        win_states=sum(gain([k])>0 for k in blocks),
                        parent_pct={p:gain(parent_keys(p,True)) for p in parents},
                        leave_out_pct={p:gain(parent_keys(p,False)) for p in parents})
        result[key]=dict(states=len(blocks),trials=len(by),parents=len(parents),baseline=total('A'),
                         sequences=pair('FU','FX'),concrete_actions=pair('FM','FQ'))
        if key=='versions19':
            largest=max(blocks,key=lambda k:total('A',[k]))
            rest=[k for k in blocks if k!=largest]
            result[key].update(largest_cold_state=largest, largest_share=total('A',[largest])/total('A'),
                   with_largest_removed_pct={a:100*(1-total(a,rest)/total('A',rest))
                                             for a in metadata[key]['arms']},
                   leave_parent_out_pct={a:{p:100*(1-total(a,q)/total('A',q))
                         for p in parents for q in [[k for k in blocks if by[k,1,'A']['parent']!=p]]}
                         for a in metadata[key]['arms']})
    return result
