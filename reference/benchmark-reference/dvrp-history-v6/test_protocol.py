"""Run with python -B test_protocol.py. Synthetic rows only; no optimization."""
import sys
import unittest
from pathlib import Path

sys.path.insert(0,str(Path(__file__).resolve().parent/'core'))
import evidence
import stages
import day

METHODS = ['A','F12R','F12X','F12N']


def panel(scores=((1,1,1,0.5),(9,8,7,7.5)),passes=1):
    rows=[]
    for case,times in enumerate(scores):
        for repeat in range(1,passes+1):
            for arm,t in zip(METHODS,times,strict=True):
                rows.append(dict(block='b'+str(case),parent='p'+str(case),input_sha=str(case),
                    stage=case+1,arm=arm,repeat=repeat,status='Optimal',score=t,bp=t,
                    copy=0.,outer=t+.01,network20=0.,lp=t/5,root=t/4,light_s=0.,heavy_s=0.,
                    exact_s=0.,nodes=1,inference_count=int(arm.endswith(('X','N')))))
    return rows


def contrast(rows,ctrl='F12R',passes=1):
    return next(r for r in stages.contrasts(rows,METHODS,passes) if r['control']==ctrl)


class Contract(unittest.TestCase):
    def test_weighted_total_and_ordered_contribution(self):
        # A sums to 10, R to 9 and N to 8. The average of the two percentages is different.
        rows=panel()
        summary,_=stages.summary(rows,METHODS,1)
        self.assertAlmostEqual(summary[-1]['saving'],20.)
        r=contrast(rows)
        self.assertAlmostEqual(r['saving'],100/9)
        self.assertAlmostEqual(r['extra_points'],10.)
        self.assertAlmostEqual(r['ordered_share'],50.)
        self.assertIsNone(contrast(rows,'F12X')['ordered_share'])

    def test_repetition_not_duplicated(self):
        rows=panel(passes=2)
        totals,_=stages.summary(rows,METHODS,2)
        self.assertAlmostEqual(totals[-1]['seconds'],8.)
        self.assertEqual(contrast(rows,passes=2)['stages'],2)
        # Keep the same length and same repeat labels but substitute a different input.
        for patch in (dict(input_sha='different'), dict(stage=0), dict(parent='other'), dict(repeat=1)):
            bad=rows[:-1]+[dict(rows[-1],**patch)]
            with self.assertRaises(ValueError):
                stages.summary(bad,METHODS,2)
        with self.assertRaises(ValueError):
            stages.contrasts(rows[:-1],METHODS,2)
        with self.assertRaises(ValueError):
            stages.contrasts([dict(r,input_sha='repeated') for r in rows],METHODS,2)

    def test_failures_and_common_only(self):
        rows=panel(((45,10,4,5),(4,4,4,45)))
        rows[0]['status']=rows[-1]['status']='TimeLimit'
        totals,_=stages.summary(rows,METHODS,1)
        out=totals[-1]
        self.assertEqual((out['lost'],out['gained'],out['same_completed']),(1,1,0))
        self.assertLess(out['saving'],0)
        self.assertIsNone(out['common_saving'])
        self.assertIsNone(contrast(rows)['ordered_share'])

    def test_no_action_no_credit(self):
        rows=panel()
        for r in rows:
            r['inference_count']=0
        self.assertEqual(contrast(rows)['active'],0)
        self.assertIsNone(contrast(rows)['ordered_share'])

    def test_daily_incomplete_is_reported(self):
        data=[]
        for m in METHODS:
            for p in ('a','b'):
                data.append(dict(parent=p,arm=m,complete=(m,p)!=('F12N','b'),pass_id=1,
                    dyn_s=2 if p=='a' else 5,t0_s=1,total_s=3,outer_s=4,distance=5,net_s=0,nodes=1,
                    lp_s=1,exact_s=0,heuristic_s=0,net_calls=0,graphs=0))
        out=day.summarize_days(data,dict(arms=METHODS,passes=1))
        self.assertEqual(out['F12N']['lost_vs_A'],['b'])
        self.assertEqual(out['A']['complete'],2)
        self.assertEqual(out['A']['dyn_s'],2)

    def test_training_and_development_do_not_mix(self):
        sample={'a':dict(stage=1,parent='c101',split='train')}
        with self.assertRaises(ValueError):
            list(stages.cycle(sample,METHODS,31,'val'))
        self.assertTrue(set(stages.MAIN+stages.EXT).isdisjoint(
            p for p,v in stages.SPLIT.items() if v!='val'))


    def test_separate_learning_and_rule_history(self):
        methods=['A','Q12D','Q12R','Q12R2','Q12N','L22X','L22N']
        values=[10.,8.,7.,6.,5.,4.,3.]
        rows=[dict(block='b',parent='p',stage=1,input_sha='b',repeat=1,score=s,bp=s,
                   root=s/2,status='Optimal',arm=m,inference_count=int(m.endswith(('X','N'))))
              for m,s in zip(methods,values,strict=True)]
        gains={(r['candidate'],r['control']):r for r in stages.contrasts(rows,methods,1)}
        self.assertEqual(gains['Q12R','Q12D']['saved_s'],1.)
        self.assertIsNone(gains['Q12R','Q12D']['ordered_share'])
        self.assertAlmostEqual(gains['L22N','Q12R']['ordered_share'],400/7)
        self.assertEqual(gains['L22N','Q12N']['comparison'],'added_training_loss')
        self.assertEqual(gains['L22N','L22X']['saved_s'],1.)
        self.assertNotIn(('L22N','Q12X'),gains)

    def test_bound_is_not_an_observed_method(self):
        rows = {}
        for i,(p,y,z) in enumerate([('one',1,8), ('one',6,2), ('two',9,2), ('two',8,2)]):
            rows[i] = {m:dict(parent=p,score=t) for m,t in [('A',10),('R',7),('Y',y),('Z',z)]}
        b = evidence.time_envelope(rows,('Y','Z'),'R')
        self.assertEqual((b['A'],b['rule'],b['fixed'],b['parent'],b['each']), (40,28,14,11,7))
        self.assertEqual(b['half_threshold'],16)

    def test_day_handoff_and_time(self):
        info = dict(methods=['A','N'],parents=['one'],rep=7)
        days,events = [],[]
        for m in info['methods']:
            common=dict(rep=7,pass_id='1',parent='one',arm=m)
            days.append(dict(common,reached=1,positive_optimal=1,complete='1',positive_planned=1,served=100,
                             status='Optimal',distance=10,t0_s=.5,dyn_s=2,total_s=2.5,outer_s=3))
            for j,t in enumerate((.5,2)):
                events.append(dict(common,stage=j,t=j,seconds=t,bp=t-.1,copy=.1,chosen='cold',network20=0,
                                   status='Optimal',fresh=j,oldpool=j,newpool=j+1))
        def check(rows):
            return evidence.day_audit(days,rows,info,{'one'})
        self.assertEqual(check(events)['N']['dyn_s'],2.)
        for patch in (dict(oldpool=4),dict(stage=0),dict(bp=2),dict(fresh=0),dict(status='TimeLimit')):
            with self.assertRaises(ValueError):
                check(events[:-1]+[dict(events[-1],**patch)])
        with self.assertRaises(ValueError):
            check(events+[events[-1]])


    def test_first_batch_repeats(self):
        records=[]
        for trial in (1,2):
            for method,x,c in [('N',10,4),('R',14,4),('C',8,5)]:
                row=dict(block='p_1',parent='p',arm=method,repeat=trial,input_sha='a',stage=1,n=7,digest='same',
                         candidates=18,held=16,forced=2,addH=10,reprice=0,packets=1,status='Optimal',simplex=x,
                         exact=c,ub=4,selection=method)
                row.update({'replace_'+v:int(v!=method) for v in 'NRC'})
                records.append(row)
        count,pairs=evidence.batch_audit(records,{'p'})
        self.assertEqual((count['changed_work'],pairs['R']['network'],pairs['C']['tradeoff']),(1,1,1))
        for patch in (dict(digest='changed'),dict(held=15),dict(repeat=1),dict(selection='x'),dict(ub=5)):
            with self.assertRaises(ValueError):
                evidence.batch_audit(records[:-1]+[dict(records[-1],**patch)],{'p'})

    def test_first_batch_ranking(self):
        import first_batch
        import tempfile
        with tempfile.TemporaryDirectory() as folder:
            path=Path(folder)/'first.txt'
            lines=['17 16 16 0']+[f'{int(i<16)} {int(i==0)} {-17+i} 0 0 0 {i+1}' for i in range(17)]
            path.write_text('\n'.join(lines), encoding='ascii')
            props,taken=first_batch.inspect(path,'C',dict(packets=1),7)
            self.assertEqual((props['forced'],taken),(1,set(range(16))))
            lines[16]='0'+lines[16][1:]
            lines[17]='1'+lines[17][1:]
            path.write_text('\n'.join(lines), encoding='ascii')
            with self.assertRaises(ValueError):
                first_batch.inspect(path,'C',dict(packets=1),7)


    def test_only_admission_policy_changes(self):
        import price_control
        keys='A QF8R Q12R Q12R2 Q12X Q12N L22X L22N Q12D QF8D'.split()
        source={m:stages.arms()[m] for m in keys}
        paired=price_control.methods(source)
        for suffix in ('R','R2','X','N'):
            original=paired['Q12'+suffix]
            self.assertEqual(original['HP_PACK22'],'prob')
            self.assertEqual(paired['Q12C'+suffix],dict(original,HP_PACK22='rc'))
        self.assertEqual(paired['A'],source['A'])
        self.assertEqual(paired['QF8R'],source['QF8R'])


    def test_day_control_keeps_matched_inputs_and_models(self):
        import price_control
        source=stages.arms()
        a={m:source[m] for m in 'A FG QF8R Q12N Q12R Q12R2 Q12X'.split()}
        b=price_control.methods({m:source[m] for m in
             'A QF8R Q12R Q12R2 Q12X Q12N L22X L22N Q12D QF8D'.split()})
        for k in ('Q12X','Q12R','Q12R2'):
            del b[k]
        meta=dict(parents=['p'],cases={'p':'digest'},rep=7)
        left,right=dict(meta,options=a),dict(meta,options=b)
        evidence.daily_configs(left,right)
        for changed in (dict(right,rep=8),dict(right,cases={'p':'different'}),
                        dict(right,options=dict(b,Q12CN=b['Q12CX']))):
            with self.assertRaises(ValueError):
                evidence.daily_configs(left,changed)


    def test_followup_rejects_alias_and_wrong_partition(self):
        import followup09 as study
        days=[dict(parent=k,planned=100,not_reached=13 if k=='rc107' else 0) for k in study.pr.MAIN]
        states={(d['parent']+'_'+str(i)):dict(parent=d['parent'],split='val',stage=i,
                sha=d['parent']+'_'+str(i)) for d in days for i in range(1,101-d['not_reached'])}
        pairs=study.inspect_frame(states,days)
        self.assertEqual(len(pairs),5870)
        self.assertEqual(study.inspect_frame(states,days),pairs)
        p,q=list(states)[:2]
        for change in [dict(sha=states[q]['sha']),dict(split='train'),dict(stage=0)]:
            with self.assertRaises(ValueError):
                study.inspect_frame({**states,p:dict(states[p],**change)},days)


    def test_first_supply_uses_one_frame_and_equal_sizes(self):
        records=[]
        expected={'p_1':('p','a','1')}
        modes=['N','R2','S']
        for i in (1,2):
            for m in (modes if i==1 else modes[::-1]):
                v=dict(block='p_1',parent='p',input_sha='a',stage='1',arm=m,repeat=i,
                       size=2,addH=2,n=4,score=1,bp=1,copy=0,status='Optimal',
                       lb=8,ub=8,frame='equal',action=m)
                records.append(dict(v,**{'replace_'+u:int(u!=m) for u in modes}))
        self.assertEqual(len(evidence.supply_audit(records,expected)),1)
        for fix in (dict(addH=1),dict(frame='other'),dict(action='R2'),dict(ub=9),dict(replace_S=2)):
            with self.assertRaises(ValueError):
                evidence.supply_audit(records[:-1]+[dict(records[-1],**fix)],expected)
        with self.assertRaises(ValueError):
            evidence.supply_audit(records[:3]*2,expected)

    def test_supply_verifies_route_cost(self):
        from unittest.mock import patch
        import supply_probe as probe
        import tempfile
        state=(None,None,None,{1:None,2:None},{0:None},None)
        with tempfile.TemporaryDirectory() as temp, patch.object(probe.f,'visit',return_value=(5.,None)):
            text='B 1 2 3 1\nD 1 3\nD 2 6\n'+''.join('P %d -4 0 1 2\n'%j for j in range(3))+'E\n'
            p=Path(temp)/'fixture'
            p.write_text(text,encoding='ascii')
            self.assertEqual(probe.inspect(p,state)[0],1)
            for term,replacement in [('D 2 6','D 2 2'),('1 2 3 1','1 2 3 2'),('0 1 2','0 1 1')]:
                p.write_text(text.replace(term,replacement),encoding='ascii')
                with self.assertRaises(ValueError):
                    probe.inspect(p,state)


if __name__=='__main__':
    unittest.main()
