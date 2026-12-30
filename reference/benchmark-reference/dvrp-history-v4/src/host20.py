"""Low-priority, one solver at a time. For small development runs only."""
import re,time,psutil
def check(grace=90):
    deadline=time.monotonic()+grace
    printed=False
    while True:
        cpu=psutil.cpu_percent(.25)
        free=psutil.virtual_memory().available/2**30
        names=[p.info['name'] or '' for p in psutil.process_iter(['name'])]
        other=[n for n in names if re.match(r'^(dvrp.*|cvrp.*|vrptw|cplex.*|gurobi_cl)(\.exe)?$',n,re.I)]
        if not other and cpu<=70 and free>=1.0:
            return dict(cpu_pct=cpu,free_gib=free)
        msg=f'Busy host, retry later. CPU={cpu:.1f}, available={free:.2f} GiB, other={other}'
        if time.monotonic()>=deadline:raise RuntimeError(msg)
        if not printed:print(msg,flush=True)
        printed=True
        time.sleep(4)
