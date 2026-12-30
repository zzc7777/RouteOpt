"""Post-run audit. No solver launch. Keep the original checker and its decisions available."""
import argparse
from pathlib import Path
import tempfile

import core21 as c
import worker21, report21, review21
from core21 import f, require

# The legacy parser accepts key=value pairs inside the final quoted message.
# Only this exact, independently corroborated terminal timeout is disambiguated.
SUFFIX = b' message="CPLEX LP status=11"'

def disambiguate(log, rows, code):
    terminal = rows[-1]
    stage = int(terminal['stage'])
    require(code == 4 and terminal['status'] == 'TimeLimit' and stage == len(rows)-1,
            'not a recorded terminal timeout')
    lines = log.splitlines(keepends=True)
    headers = [line for line in lines if line.startswith(b'SUMMARY ')]
    require(len(headers)==1 and all(x in headers[0].split() for x in
            (b'complete=false', b'bp_status=TimeLimit', b'stage=%d'%stage)), 'summary disagrees')
    indexes = [i for i,line in enumerate(lines) if line.startswith(b'SOLVE stage=%d '%stage)]
    require(len(indexes)==1, 'terminal solve is not unique')
    i = indexes[0]
    line = lines[i].rstrip(b'\r\n')
    require(line.endswith(SUFFIX) and line.startswith(b'SOLVE stage=%d status=TimeLimit executed=false '%stage)
            and line.count(b' status=')==2 and line.count(b' message=')==1, 'unrecognized message')
    # Change no data field. Hide the equals sign within the diagnostic text from the old regex.
    lines[i] = line[:-len(SUFFIX)] + SUFFIX.replace(b'status=',b'status ') + lines[i][len(line):]
    return b''.join(lines),stage

def key_of(z):
    return '/'.join([z['panel'],str(z['repeat']),z['parent'],z['arm']])

class GroupAudit(worker21.Worker):
    def __init__(self,out,plan,tag,faults,space):
        super().__init__(out,plan,tag,0,verify=True)
        self.faults, self.space, self.notes = faults, space, []

    def task(self,target,key,path,sha,flags,kind):
        require(self.verify and kind=='day', 'day audit only')
        result = super().task(target,key,path,sha,flags,kind)
        if self.current not in self.faults:
            return result
        receipt, original = result
        cleaned, stage = disambiguate((original/'log.txt').read_bytes(),
                                       f.rows(original/'stages.csv'), receipt['exit'])
        require(self.faults[self.current] == 'wrong input/acceptance at '+str(stage), 'different validation error')
        copy = self.space / str(len(self.notes))
        copy.mkdir()
        (copy/'log.txt').write_bytes(cleaned)
        (copy/'stages.csv').write_bytes((original/'stages.csv').read_bytes())
        self.notes.append(dict(task=self.current, stage=stage, original_reason=self.faults[self.current],
                               log_sha256=receipt['files']['log.txt'], detail='CPLEX LP status=11',
                               outcome='TimeLimit', complete=0))
        return receipt,copy

def reconcile(out, plan, tag, initial):
    faults = {z['task']:z['reason'] for z in initial.errors}
    require(len(faults)==len(initial.errors), 'multiple errors for a single task')
    original = {key_of(z):z for z in initial.days}
    require(len(original)==len(initial.days), 'duplicate verified day')
    with tempfile.TemporaryDirectory() as temp:
        repeat = GroupAudit(out, plan, tag, faults, Path(temp))
        for item in plan['stages']:
            if item[0]!='day':
                continue
            _,lab,n,parent,methods,_ = item
            if any(f'{lab}/{n}/{parent}/{m}' in faults for m in methods):
                repeat.days_for(lab,n,parent,methods)
        require(not repeat.errors, 'a disputed group failed full verification again')
        require({z['task'] for z in repeat.notes}==set(faults), 'an unresolved exception remains')
        admitted = []
        for z in repeat.days:
            key = key_of(z)
            if key in faults:
                require(not z['complete'] and z['status']=='TimeLimit', 'a failed task cannot become a success')
                admitted.append(z)
            else:
                require(z==original[key], 'valid peer result changed')
        require(len(admitted)==len(faults), 'unresolved task')
    return sorted(initial.days+admitted,key=lambda z:z['started']),repeat.notes

def run(out):
    with f.exclusive(out):
        plan,tag = c.locked(out)
        worker = worker21.Worker(out,plan,tag,0,verify=True)
        worker.execute()  # writes the unmodified check to checked/
        days,notes = reconcile(out,plan,tag,worker)
        dst = out/'audited'
        if notes:
            c.write(dst/'message_cases.csv',f.table(notes))
        report21.persist(dst,plan,days,worker.records,worker.tests,[],
                         '复核完成，已单列提示文字中的超时码' if notes else '复核完成')
        totals,cases = review21.review(dst)
        review21.write(dst/'coverage.csv',totals)
        review21.write(dst/'paired_days.csv',cases)
        c.dump(dst/'audit.json',dict(plan=tag, raw_exceptions=len(worker.errors),
                confirmed_timeouts=len(notes), days=len(days), recordings=len(worker.records),
                replay_trials=len(worker.tests), checked_at=c.pretty()))
        print('Audit complete',dst,'verified days',len(days),'message cases counted as timeouts',len(notes))

if __name__=='__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--batch',default='n20261229')
    run(c.directory(parser.parse_args().batch))
