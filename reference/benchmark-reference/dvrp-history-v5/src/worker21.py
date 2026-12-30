"""Single-owner overnight process. Locks inputs, guards wall time, retains all outcomes."""
from pathlib import Path
import os,time,sys,subprocess,traceback,psutil,argparse,datetime as dt,re,uuid,math,shutil
import core21 as c
import report21
from core21 import require,f

class Pause(Exception):pass
class EndOfBudget(Pause):pass
class Worker:
    def __init__(self,out,plan,digest,until,max_jobs=None,verify=False):
        self.out,self.p,self.tag=out,plan,digest
        self.until,self.max_jobs,self.verify=until,max_jobs,verify
        self.in_group=False
        self.last_check=-1.e8
        self.checked=0
        self.days=[];self.records=[];self.tests=[];self.errors=[]
        self.count=0
        self.current='prepare'
        self.stage=''
        self.last_save=0
        self.verified=set()
        self.last_power=0
        self.power={}
    def state(self,s,**extra):
        if not self.verify:
            c.dump(self.out/'status.json',dict(updated=c.pretty(),pid=os.getpid(),phase=self.stage,current=self.current,
                   state=s,until=c.pretty(self.until),new_jobs=self.count,verified=len(self.days)+len(self.tests)+len(self.records),
                   days=len(self.days),recorded=len(self.records),replayed=len(self.tests),errors=len(self.errors),**extra))
    def saving(self,why,force=False):
        now=time.monotonic()
        if force or now-self.last_save>180:
            report21.persist(self.out if not self.verify else self.out/'checked',self.p,self.days,self.records,self.tests,self.errors,why)
            self.last_save=now
    def guard(self,kind):
        if self.verify:raise Pause('check only')
        if self.max_jobs is not None and self.count>=self.max_jobs:raise Pause('job limit')
        while True:
            if (self.out/'STOP_NOW').exists() or (not self.in_group and (self.out/'STOP').exists()):raise Pause('requested stop')
            if not self.in_group and not c.may_launch(time.time(),self.until,kind):raise EndOfBudget('morning checkpoint')
            if kind=='replay' and time.monotonic()-self.last_check<4:return
            free=psutil.virtual_memory().available/2**30
            cpu=psutil.cpu_percent(.12)
            names=sorted([p.info['name'] or '' for p in psutil.process_iter(['name']) if
                       re.match(r'^(?:dvrp.*|cvrp.*|vrptw.*|cplex.*|gurobi_cl)(?:\.exe)?$',p.info['name'] or '',re.I)])
            if time.monotonic()-self.last_power>45 or not self.power:
                self.power=c.power()
                self.last_power=time.monotonic()
            ac=psutil.sensors_battery()
            self.host=dict(cpu_before=cpu,available_GiB=free,
                   active_power=self.power.get('power','') if isinstance(self.power,dict) else '',ac=ac.power_plugged if ac else None)
            capacity=shutil.disk_usage(self.out).free/2**30
            if not names and free>=1.1 and cpu<=75 and capacity>=5 and (not ac or ac.power_plugged):
                self.last_check=time.monotonic()
                return
            if time.time()>self.until or (self.out/'STOP').exists():raise Pause('busy host at end of window')
            self.state('waiting for host',others=names,resources=self.host,disk=capacity)
            c.event(self.out,'busy',others=names,cpu=cpu,free=round(free,2),disk=round(capacity,1),ac=self.host['ac'])
            time.sleep(30)
    def launch(self,target,key,path,sha,flags,kind):
        self.guard(kind)
        if kind in ('day','replay'):self.in_group=True
        exe=self.p['executable' if kind=='day' else 'exe19']
        if kind!='replay' or self.checked%100==0:
            for name in [exe,str(Path(exe).with_name('cplex2210.dll')),*[v for k,v in flags.items() if k=='HP_MODEL18']]:
                require(f.sha(name)==self.p['files'][name],'changed executable, DLL or model')
        self.checked+=1
        require(f.sha(path)==sha,'input file changed '+str(path))
        temp=target/uuid.uuid4().hex[:12]
        temp.mkdir(parents=True)
        env={k:v for k,v in os.environ.items() if not k.upper().startswith(('HP_','HG_','D6_'))}
        env.update(flags,HP_CSV=str(temp/'stages.csv'))
        if kind=='record':env['HP_CAPTURE']=str(temp/'states.dat')
        if kind=='replay':env['HP_REPLAY']=str(path)
        cmd=[exe,str(path),*self.p['args']]
        creation=getattr(subprocess,'BELOW_NORMAL_PRIORITY_CLASS',0)|getattr(subprocess,'CREATE_NO_WINDOW',0)
        if kind!='replay' or self.count%30==0:
            self.state('running')
            c.event(self.out,'start',task=self.current,phase=self.stage,count=self.count)
        begin=time.time()
        cpu=psutil.cpu_percent(None)
        interrupted=''
        h=dict(self.host)
        peak=0
        low=h['available_GiB']
        with (temp/'log.txt').open('wb') as log:
            t=time.perf_counter()
            proc=subprocess.Popen(cmd,cwd=temp,env=env,stdout=log,stderr=subprocess.STDOUT,creationflags=creation)
            try:
                if kind!='replay':self.state('running',solver_pid=proc.pid,started=c.pretty(begin))
                while proc.poll() is None:
                    if (self.out/'STOP_NOW').exists():
                        interrupted='requested immediate stop'
                        proc.terminate()
                        try:proc.wait(timeout=8)
                        except subprocess.TimeoutExpired:proc.kill();proc.wait()
                        break
                    try:proc.wait(timeout=1.0)
                    except subprocess.TimeoutExpired:
                        low=min(low,psutil.virtual_memory().available/2**30)
                        try:peak=max(peak,psutil.Process(proc.pid).memory_info().rss)
                        except psutil.Error:pass
            finally:
                if proc.poll() is None:proc.terminate();proc.wait()
            elapsed=time.perf_counter()-t
        h.update(cpu_during=psutil.cpu_percent(None),min_free_GiB=round(low,3),peak_sample_MiB=round(peak/2**20,2))
        item=dict(plan=self.tag,key=key,sha=sha,exe=exe,kind=kind,started=begin,outer=elapsed,host=h,dir=temp.name,
                  exit=proc.returncode,files={p.name:f.sha(p) for p in temp.iterdir() if p.is_file()})
        if interrupted:
            c.dump(temp/'interrupted.json',dict(item,reason=interrupted))
            c.event(self.out,'interrupted',task=self.current,reason=interrupted,elapsed=round(elapsed,3))
            raise EndOfBudget(interrupted)
        f.publish(target/'receipt.json',f.encoded(item))
        self.count+=1
        if kind!='replay' or self.count%100==0:
            c.event(self.out,'end',task=self.current,code=proc.returncode,elapsed=round(elapsed,3),count=self.count)
    def task(self,target,key,path,sha,flags,kind):
        self.current='/'.join(map(str,key))
        if not (target/'receipt.json').is_file():
            if self.verify:return None
            self.launch(target,key,path,sha,flags,kind)
        r,tmp=c.receipt(target,key,self.tag,sha)
        require(r['kind']==kind and r['exe']==self.p['executable' if kind=='day' else 'exe19'],'wrong job')
        return r,tmp
    def fault(self,e,target):
        # A bad solution or crash never becomes a faster timing. Keep the receipt and continue independent cases.
        issue=dict(phase=self.stage,task=self.current,path=str(target.relative_to(self.out)),reason=str(e)[:350])
        self.errors.append(issue)
        if not self.verify:
            c.event(self.out,'invalid',**issue)
            c.write(target/'validation_error.txt',traceback.format_exc())
            self.saving('存在异常',True)
            if len(self.errors)>=4 and len(self.errors)*5>max(10,len(self.days)+len(self.records)+len(self.tests)):
                raise Pause('repeated invalid results')
    def days_for(self,lab,num,single=None,methods=None):
        cases=c.index(self.p,lab)
        refs={}
        self.in_group=False
        schedule=c.order(self.p['panels'][lab],num) if single is None else [(single,m) for m in methods]
        for k,m in schedule:
            one=cases[k]
            path=Path(one['file'])
            require(f.sha(path)==one['sha'],'source changed')
            tgt=c.daypath(self.out,lab,num,k,m)
            flags=self.p['day'][m]
            try:
                pair=self.task(tgt,[lab,num,k,m],path,one['sha'],flags,'day')
                if pair is None:continue
                r,tmp=pair
                day,states=c.audit20.verify(tmp,one,m,flags,45,r['outer'],r['exit'])
                for sig,z in states:
                    if z['status']=='Optimal':f.close(refs.setdefault((k,sig),float(z['ub'])),z['ub'],2.e-4)
                day.update(panel=lab,repeat=num,started=c.pretty(r['started']),**r['host'])
                self.days.append(day)
                if not self.verify:
                    c.dump(tgt/'verified.json',day)
                    self.saving('运行中',True)
            except Pause:raise
            except Exception as exc:
                if not (tgt/'receipt.json').is_file():raise
                self.fault(exc,tgt)
    def recording(self,lab):
        records,states={},{}
        self.in_group=False
        cases=c.index(self.p,lab)
        keys=[s[3] for s in self.p.get('stages',[]) if s[0]=='day' and s[1]==lab and s[2]==1]
        if set(keys)!=set(cases):keys=list(cases)
        for key in keys:
            item=cases[key]
            k=item['parent'];path=Path(item['file'])
            require(f.sha(path)==item['sha'],'source changed')
            tgt=self.out/'fixed'/'record'/k
            try:
                couple=self.task(tgt,['record',lab,k],path,item['sha'],dict(f.CONTROL,HP_METHOD='record'),'record')
                if couple is None:continue
                r,tmp=couple
                day,blocks,refs=f.recorded(item,tmp)
                require(bool(day['complete'])==(r['exit']==0),'bad recorder return code')
                day.update(outer=r['outer'])
                self.records.append(day)
                records[k]=refs
                for snap,payload,fresh in blocks:
                    code=k+'_'+str(snap[0]).zfill(3)
                    p=self.out/'fixed'/'states'/(code+'.dat')
                    f.publish(p,payload,self.verify)
                    states[code]=(k,snap,p,f.digest(payload),fresh)
                if not self.verify:self.saving('运行中',True)
            except Pause:raise
            except Exception as exc:
                if not (tgt/'receipt.json').is_file():raise
                self.fault(exc,tgt)
        return states,records
    def fixed(self,lab,num,states,records):
        methods=self.p['replay']
        if not states:return
        for run,code,rank,m in f.schedule(states,methods):
            if num!=run:continue
            if rank==1:self.in_group=False
            k,snap,path,sha,fresh=states[code]
            flags=methods[m]
            tgt=self.out/'fixed'/('p'+str(run))/code/m
            try:
                pair=self.task(tgt,['replay',lab,run,code,m],path,sha,flags,'replay')
                if pair is None:continue
                r,tmp=pair
                require(r['exit']==0,'replay failure')
                z,=f.rows(tmp/'stages.csv')
                action,=f.rows(tmp/'switch.csv')
                require(int(z['fresh'])==fresh and action['arm']==flags['HP_ARM10'],'bad switch')
                require(z['chosen']==flags['HP_METHOD'],'method')
                score=f.inspect(z,snap,flags['HP_METHOD'],records[k])
                require(z['status'] in {'Optimal','TimeLimit','ResourceLimit','NodeLimit','IterationLimit'},'invalid status')
                require(('rebuild.csv' in r['files'])==('HP_MODE18' in flags),'rebuild mismatch')
                active=0;network=0.;submitted=0
                if 'HP_MODE18' in flags:
                    info,=f.rows(tmp/'rebuild.csv')
                    require(info['stage']==z['stage'] and info['mode']==flags['HP_MODE18'],'rebuild mismatch')
                    active=int(info['actions']);network=float(info['network_s']);submitted=int(info['offered'])
                    require(network>=0 and math.isfinite(network) and (flags['HP_MODE18']=='net' or not network),'wrong network')
                self.tests.append(dict(panel=lab,parent=k,repeat=num,rank=rank,arm=m,input_sha=sha,
                    score45=score,outer_s=r['outer'],actions=active,network_s=network,submitted=submitted,
                    **c.casesummary(z),**r['host']))
                if not self.verify and len(self.tests)%100==0:self.saving('运行中')
            except Pause:raise
            except Exception as exc:
                if not (tgt/'receipt.json').is_file():raise
                self.fault(exc,tgt)
    def execute(self):
        finished='所有预定批次已结束'
        states,records={},{}
        try:
            for entry in self.p['stages']:
                kind,lab,num=entry[:3]
                self.stage=f'{kind}-{lab}-p{num}'
                if kind=='day':self.stage+=f'-group{entry[5]}'
                if not self.verify:
                    self.state('loading')
                    c.event(self.out,'phase',phase=self.stage)
                    if kind!='day' or entry[5]%8==1:c.locked(self.out)
                if kind=='day':self.days_for(lab,num,entry[3],entry[4])
                elif kind=='record':states,records=self.recording(lab)
                else:self.fixed(lab,num,states,records)
                if not self.verify and (kind!='day' or entry[5]%8==0):self.saving('运行中',True)
        except Pause as e:finished=str(e)
        except BaseException as e:
            self.saving('执行异常',True)
            self.state('failed',reason=str(e))
            raise
        self.saving('独立复核' if self.verify else finished,True)
        self.state('stopped',reason=finished)
        if not self.verify:c.event(self.out,'stopped',reason=finished,days=len(self.days),recorded=len(self.records),
                                   tests=len(self.tests),errors=len(self.errors))
        print('Verified days, records, replays, errors',len(self.days),len(self.records),len(self.tests),len(self.errors),flush=True)
        return int(bool(self.errors))

def main():
    ap=argparse.ArgumentParser()
    ap.add_argument('action',choices=['freeze','run','check','status','stop','stopnow'])
    ap.add_argument('--batch',default='n20261229')
    ap.add_argument('--until',help='Local ISO timestamp, e.g. 2026-12-30T09:00:00')
    ap.add_argument('--max-jobs',type=int)
    args=ap.parse_args()
    out=c.directory(args.batch)
    if args.action=='status':
        for k in ('status.json','summary.md'):
            if (out/k).exists():print((out/k).read_text(encoding='utf8'))
        return 0
    if args.action in ('stop','stopnow'):
        require((out/'plan.json').exists(),'No run to stop')
        c.write(out/('STOP' if args.action=='stop' else 'STOP_NOW'),c.pretty())
        return 0
    out.mkdir(parents=True,exist_ok=True)
    with f.exclusive(out):
        plan,h=c.locked(out,args.action in ('freeze','run'))
        if args.action=='freeze':
            print('Frozen',h,'panels',len(plan['panels']))
            return 0
        if args.action=='check':
            return Worker(out,plan,h,0,verify=True).execute()
        if args.until:until=dt.datetime.fromisoformat(args.until).timestamp()
        elif (out/'window.json').exists():until=f.read(out/'window.json')['until']
        else:
            now=dt.datetime.now();end=now.replace(hour=9,minute=0,second=0,microsecond=0)
            until=(end+dt.timedelta(days=int(end<=now))).timestamp()
        require(time.time()<until<=time.time()+86400,'Pass a future stopping time within 24 hours')
        for name in ['STOP','STOP_NOW']:
            if (out/name).exists():os.replace(out/name,out/('requested-stop-'+uuid.uuid4().hex[:10]))
        c.dump(out/'window.json',dict(until=until,local=c.pretty(until),started=c.pretty(),pid=os.getpid()))
        if os.name=='nt':psutil.Process().nice(psutil.BELOW_NORMAL_PRIORITY_CLASS)
        awake=c.awake(True)
        try:
            c.event(out,'launch',worker=os.getpid(),tag=h,deadline=c.pretty(until),awake=awake,power=c.power())
            return Worker(out,plan,h,until,args.max_jobs).execute()
        finally:c.awake(False)
if __name__=='__main__':sys.exit(main())
