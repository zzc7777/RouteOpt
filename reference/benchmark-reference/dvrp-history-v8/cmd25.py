"""Launch one explicitly frozen research panel from CMD. No model selection."""
import argparse,datetime,hashlib,json,os,subprocess,sys,uuid
from pathlib import Path

HERE=Path(__file__).resolve().parent
ROOT=HERE.parents[2]
B=ROOT/'build'
OUT=B/'hp25'
LOG=OUT/'cmd25'
PANELS=('gh','windows','layout','nds')
STAMP=b'run-ai25 deliberate pause\n'

def ensure(ok,message):
    if not ok:raise ValueError(message)

def clock():
    return datetime.datetime.now().astimezone().strftime('%Y-%m-%d %H:%M:%S')

def home(panel,continuous=False):
    if continuous:return OUT/'rollouts'/panel
    return B/'hp25-evaluation/gh' if panel=='gh' else OUT/panel/'test'

def checked_lock(base):
    path=base/'lock.json'
    ensure(base.resolve()==base and path.resolve()==path,'结果目录含重定向')
    ensure(path.is_file() and (base/'lock.sha256').is_file(),'还未冻结这一组实验，未启动求解。')
    raw=path.read_bytes()
    sig=hashlib.sha256(raw).hexdigest()
    ensure(sig==(base/'lock.sha256').read_text('ascii').strip(),'冻结文件摘要与原始记录不符')
    data=json.loads(raw)
    ensure(data['mode']=='external' and data['passes']==2 and data['limit']==45 and
           list(data['arms'])==['A','R0b4p4P',data['rule'],data['candidate']],
           '方法、顺序或口径不一致')
    return data,sig

def cross_check(plan,other):
    ensure(other['candidate']==plan['candidate'] and other['arms']==plan['arms'],
           '跨面板候选、对照或在线参数已变化。')
    from build25 import EXE
    core=[str(EXE),plan['arms'][plan['candidate']]['HP_MODEL25'],str(HERE/'edit25.inc')]
    common=plan['files'].keys() & other['files'].keys()
    ensure(set(core)<=common and all(plan['files'][k]==other['files'][k] for k in common),
           '同名模型、训练依据或共享内核摘要与已有冻结记录不一致。')

def check_peers(plan):
    """Require the same solver and policy in every present external lock."""
    for name in PANELS:
        base=home(name)
        if (base/'lock.json').is_file():
            other,_=checked_lock(base)
            cross_check(plan,other)

def freeze_pair(base,plan):
    """Expose both verification files together, under the caller's lock.

    An interruption before the rename can leave a separate .partial-...
    folder. It cannot expose half of a live external lock to another panel.
    """
    from build25 import f
    ensure(plan.get('mode')=='external' and base.resolve()==base and not base.exists(),
           '外测目录已存在或路径异常')
    check_peers(plan)
    raw=f.encoded(plan)
    tag=f.digest(raw)
    pending=base.with_name('.'+base.name+'.partial-'+uuid.uuid4().hex)
    pending.mkdir(parents=True,exist_ok=False)
    f.publish(pending/'lock.json',raw)
    f.publish(pending/'lock.sha256',(tag+'\n').encode('ascii'))
    ensure(checked_lock(pending)[1]==tag and not base.exists(),'外测计划与摘要不一致')
    pending.rename(base)
    return tag

def prospective(panel,candidate):
    """In-memory plan only. Do not open, generate or download external inputs."""
    import holdout25,rollout25
    from build25 import guard,EXE,f
    guard()
    if panel=='gh':
        plan=holdout25.design(candidate)
    else:
        import nds25
        methods=['A','R0b4p4P','R'+candidate[1:],candidate]
        plan=nds25.pin(methods,candidate,0,'test',2,panel)
    rollout25.controls(plan)
    check_peers(plan)
    if (home(panel)/'lock.json').is_file():
        other,_=checked_lock(home(panel))
        ensure(other==json.loads(f.encoded(plan)),'原始冻结计划不一致')
    model=plan['arms'][candidate]['HP_MODEL25']
    print(clock(),panel,'候选配置已核验',candidate,'程序',plan['files'][str(EXE)][:16],
          '模型',plan['files'][model][:16],'未打开留出输入。')
    return plan

def jobs_done(root,panel,continuous):
    if continuous:
        return sum(1 for _ in root.glob('**/receipt.json')),None
    pattern='p[12]/*/*/receipt.json' if panel=='gh' else 'pair/*/*/receipt.json'
    count=sum(1 for _ in root.glob(pattern))
    schedule=root/'schedule.json'
    if not schedule.is_file():return count,None
    tasks=json.loads(schedule.read_text('utf8'))
    total=len(tasks) if panel=='gh' else sum(len(seq) for _,_,seq in tasks)
    return count,total

def methods(panel,continuous,verify=False):
    if continuous:return ['rollout25.py','verify' if verify else 'run',panel]+([] if verify else ['--open-holdout'])
    if panel=='gh':return ['holdout25.py','check'] if verify else ['holdout25.py','run','--open-holdout']
    return ['nds25.py','verify-test' if verify else 'run-test','--data',panel]+([] if verify else ['--open-holdout'])

def report_path(panel,continuous):
    return home(panel,continuous)/('summary.json' if continuous or panel=='gh' else 'report.json')

def metric(value,unit=''):
    return ('—' if value is None else f'{value:.3f}{unit}')

def present(data,plan,continuous):
    names=dict(zip(plan['arms'],('原算法','仅投影上期列','同预算规则','学习修复'),strict=True))
    if continuous:
        arms=data['arms']
        print('四组两遍共同完成的母本数',len(arms['A']['common']),'全体共同完成',data['all_complete'])
        print('下列秒数只统计共同完成母本，两遍取均值后累加。')
        for name,title in names.items():
            row=arms[name];seen=row['observed_attempts']
            print(title,'完整轨迹次数',str(seen['completed'])+'/'+str(seen['total']),
                  '初始停止',seen['t0_stops'],'已到达阶段',seen['reached'])
            print('  仅动态',metric(row['dyn_s'],' 秒'),'节时',metric(row.get('saving_dyn_s'),'%'),
                  '含初始',metric(row['total_s'],' 秒'),'节时',metric(row.get('saving_total_s'),'%'),
                  '累计距离',metric(row['distance']))
        return
    full=data.get('complete_coverage',data.get('full_reach'))
    n=data['dynamic_states']
    print('到达的不同动态状态',n,'未到达',data['unreachable'],'初始停止',data['initial_stops'],
          '冷启动完整轨迹',str(data['completed_cold_days'])+'/'+str(data['days']))
    print('每个状态两遍取均值再累加，未证优计 45 秒，不含初始阶段。')
    if not full:print('样本未全部到达。以下仅为已到达状态，不能认定整个面板达标。')
    usable=data['no_numerical_or_error']
    savings=data.get('saving_pct') or {}
    for name,title in names.items():
        print(title,metric(data['score45_s'][name],' 秒'),'比原算法节时',
              metric(savings.get(name) if usable else None,'%'),
              '相对原算法新增未证优次数',data['lost_proofs_vs_A'][name])
    if usable:
        learn=data['incremental_share']
        print('学习修复相对同预算规则节时',metric(data['candidate_vs_rule_pct'],'%'),
              '总节时中相对同预算规则的增量占比',metric(100*learn if learn is not None else None,'%'))
        diag=data.get('robustness')
        if diag:
            best=diag['best_control']
            print('全组总计最快的非学习方法',names[best],
                  '学习修复相对它节时',metric(diag['comparisons'][best]['saving_pct'],'%'))
    else:print('包含数值或求解异常，此批不报告节时率。')
    print('完整覆盖、证明、节时与同预算学习增量', '通过' if data['primary_pass'] else '未通过')
    if 'ai_majority_pass' in data:
        if usable:
            share=data['robustness']['incremental_share_vs_best']
            print('相对最快非学习对照的增量占总节时',
                  metric(100*share if share is not None else None,'%'))
        print('同时超过最强非学习对照且贡献至少一半总节时',
              '通过' if data['ai_majority_pass'] else '未通过')

def status(panel,continuous=False):
    fixed=home(panel)
    root=home(panel,continuous)
    ensure(root.resolve()==root,'结果目录重定向')
    print(clock(),panel,'连续动态' if continuous else '同状态回放')
    if not (fixed/'lock.json').exists():
        print('尚未冻结，没有打开任何留出输入。')
        return
    plan,sig=checked_lock(fixed)
    print('冻结候选',plan['candidate'],'摘要',sig[:16])
    jobs,total=jobs_done(root,panel,continuous)
    if continuous:
        print('连续实例已写凭据',jobs)
    else:
        record=root if panel=='gh' else root/'cold_recheck'
        recordings=sum(1 for _ in record.glob('record/*/receipt.json'))
        progress=str(jobs) if total is None else f'{jobs}/{total}'
        print('已采集冷启动轨迹',recordings,'已完成回放进程',progress,'合包进程数与动态阶段数不同。')
    print('暂停标志',int((root/'PAUSE').exists()),'开发区全局停止标志',int((OUT/'STOP').exists()))
    out=report_path(panel,continuous)
    if out.is_file():
        print('已生成报告',out)
        data=json.loads(out.read_text('utf8'))
        present(data,plan,continuous)
    print('输出目录',root)
    print('进程日志',logfile(panel,continuous))

def logfile(panel,continuous):
    return LOG/(panel+('_continuous' if continuous else '_fixed')+'.log')

def launch(args,log=None):
    file=HERE/args[0]
    ensure(file.is_file() and file.parent==HERE,'无可执行入口')
    with subprocess.Popen([sys.executable,'-B','-u','-X','utf8',str(file),*args[1:]],cwd=ROOT,
                          env=dict(os.environ,PYTHONIOENCODING='utf-8'),shell=False,stdout=subprocess.PIPE,
                          stderr=subprocess.STDOUT,text=True,encoding='utf8',errors='replace') as sub:
        for line in sub.stdout:
            msg='['+clock()+'] '+line.rstrip()
            if log:print(msg,file=log,flush=True)
            if len(msg)<650 and not msg[22:].startswith(' '):print(msg,flush=True)
        return sub.wait()

def main():
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument('action',nargs='?',default='run',choices=('preflight','status','freeze','run','verify','stop','resume'))
    cli.add_argument('panel',nargs='?',choices=PANELS,default='gh')
    cli.add_argument('--continuous',action='store_true')
    cli.add_argument('--candidate')
    a=cli.parse_args()
    if (a.action=='freeze' and not a.candidate) or (
            a.candidate and a.action not in ('preflight','freeze')) or (
            a.continuous and (a.action=='freeze' or a.candidate)):
        cli.error('冻结需指定 --candidate，预检可指定。连续验证沿用已冻结方法。')
    panel=a.panel;continuous=a.continuous
    base=home(panel);root=home(panel,continuous)
    ensure(root.resolve()==root and LOG.resolve()==LOG and HERE.parent.name=='benchmark-reference','项目路径异常')
    if a.action=='status':
        status(panel,continuous)
        return 0
    if a.action=='preflight':
        if a.candidate or (base/'lock.json').is_file():
            prospective(panel,a.candidate or checked_lock(base)[0]['candidate'])
            return 0
        from build25 import guard
        guard()
        if panel!='gh':
            import torch,nds25
            _,recipe=nds25.collection(panel)
            print(clock(),panel,recipe('test')['split'],'生成配置可用，PyTorch',torch.__version__,
                  '未指定模型，未打开留出输入。')
            return 0
        print(clock(),'检查当前研究副本，不启动求解。')
        return launch(['holdout25.py','preflight'])
    if a.action=='freeze':
        prospective(panel,a.candidate)
        op=(['holdout25.py','freeze'] if panel=='gh' else ['nds25.py','freeze-test','--data',panel])
        return launch(op+['--candidate',a.candidate])
    plan,_=checked_lock(base)
    pause=root/'PAUSE'
    ensure(pause.resolve()==pause,'暂停标记重定向')
    if a.action=='stop':
        ensure(root.is_dir(),'该批次还未启动')
        if not pause.exists():
            with pause.open('xb') as file:file.write(STAMP)
        print('已发出暂停请求。当前求解进程退出后停止，已完成的凭据保留。')
        return 0
    if a.action=='resume' and pause.exists():
        ensure(pause.read_bytes()==STAMP,'检测到手动创建的暂停文件，请先核对其来源。')
        pause.rename(root/('pause-'+uuid.uuid4().hex+'.txt'))
    if a.action!='verify':
        ensure(not pause.exists() and not (OUT/'STOP').exists(),'当前已暂停，未启动。请先检查 status。')
    if continuous:ensure(report_path(panel,False).is_file(),'先完成同一批的固定回放')
    if a.action=='verify':ensure(report_path(panel,continuous).is_file(),'当前批次尚未生成报告。')
    LOG.mkdir(parents=True,exist_ok=True)
    path=logfile(panel,continuous)
    ensure(path.resolve()==path,'日志重定向')
    print(clock(),a.action,panel,plan['candidate'],'两遍反序，单阶段上限 45 秒。日志',path)
    with path.open('a',encoding='utf8')as log:
        print(clock(),a.action,panel,plan['candidate'],file=log,flush=True)
        if a.action!='verify' and not report_path(panel,continuous).exists():
            result=launch(methods(panel,continuous),log)
            if result!=0:return result
        result=launch(methods(panel,continuous,True),log)
    if not result:status(panel,continuous)
    return result

if __name__=='__main__':
    try:raise SystemExit(main())
    except (OSError, ValueError, KeyError) as exc:
        print('未完成。',exc,file=sys.stderr)
        raise SystemExit(1)
