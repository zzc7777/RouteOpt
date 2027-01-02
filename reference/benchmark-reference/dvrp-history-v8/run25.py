"""Pre-specified 100-customer development panels. No test cases here."""
from build25 import OUT,BASE,EXE,pr,f,HERE,guard
import argparse,collections,json,math,os,re,sys,time
from pathlib import Path
import test25
import run24 as prior
import day as days

req=pr.req

def flags(arm,trace=False,day=False):
    z=dict(HP_METHOD='cold',HP_ARM10='A')
    if arm!='A':
        m=re.fullmatch(r'([RN])(\d+)b(\d+)p(\d+)(V?)(Q?)((?:H(?=T))?)(T?)(L?)(S?)([CGZ]?)([JYX]?)([WUDP]?)([IKBMH]?)([AI]?)([YDN]?)(Vx|[EFORV]?)(?:-(trim|reserve|relay|bank|plain|one|fixed|gain|primal|units|phase|basis|sets|warmsets|bestset|move|movebase|first|along|firstbase|alongbase))?(?:_([a-z][a-z0-9]*))?',arm)
        req(m,'arm '+arm)
        option,fan,batch,passes,live,quota,event,twin,release,scaled,shared,join,portfolio,complete,span,drop,immediate,lifetime,name=m.groups()
        if lifetime in ('first','along','firstbase','alongbase'):
            req(twin and int(fan)==0 and int(batch)>0 and
                not any([join,portfolio,shared,drop,span,release,quota,live,event,scaled])
                and (not immediate or (immediate=='O' and lifetime.endswith('base')))
                and complete in ('','M') and (not complete or int(passes)>1)
                and (not lifetime.endswith('base') or complete=='M'),'ordinary heuristic pricing only')
            z['HP_LOOP25']='1' if lifetime.startswith('first') else '2'
            if lifetime.endswith('base'):z['HP_START25']='2'
            lifetime=None
        if lifetime in ('move','movebase'):
            req(twin and int(fan)==0 and int(batch)>0 and int(passes)>=2 and
                not any([join,portfolio,shared,drop,span,release,quota,live,event,scaled])
                and complete in ('','M') and immediate in ('','V','O','R')
                and (lifetime=='move' or complete=='M'),'one additional surviving stop')
            z['HP_MOVE25']='1'
            if lifetime=='movebase':z['HP_START25']='2'
            lifetime=None
        if lifetime in ('sets','warmsets','bestset'):
            req(complete=='M' and twin and int(batch)>0 and int(fan)==0 and not
                any([join,portfolio,shared,drop,span,release,quota,live,event])
                and immediate in ('','O','V','R'),'ordered cover repair')
            z['HP_SETS25']='2' if lifetime=='bestset' else '1'
            if lifetime!='sets':z['HP_START25']='2'
            lifetime=None
        if lifetime in ('primal','units','phase','basis'):
            req(complete=='M' and not any([join,portfolio,shared,drop,span,release,quota,live,event])
                and immediate in ('','O','V','Vx','R'),'ordinary initial repair required')
            z['HP_START25']=str(1+('primal','units','phase','basis').index(lifetime))
            lifetime=None
        if lifetime=='gain':
            req(twin and int(batch)>0 and not any([live,quota,event,release,scaled,drop,portfolio,
                join,shared,span,complete]) and immediate in ('','O','V','Vx'),'weighted repair pricing')
            z['HP_GAIN25']='1'
            lifetime=None
        if lifetime in ('one','fixed'):
            req(twin and int(batch)>0 and complete in ('','M') and not
                any([live,quota,release,span,drop,portfolio,join,shared]),'one repair per old order')
            z['HP_PICK25']='1' if lifetime=='one' else '2'
            lifetime=None
        if drop in ('D','N'):
            req(complete=='M' and not lifetime and not join,'plan deletions need M')
            if drop=='N':req(not span and int(batch)>0,'need a nomination budget')
            z['HP_PLAN_DROP25']='2' if drop=='N' else '1'
        elif drop:
            req(complete=='M' and int(batch)>0 and not lifetime,'single deletion without warm plan')
            z['HP_DROP25']='1'
        if span:
            req(complete=='M' and int(batch)>0 and not lifetime,'initial panel')
            z['HP_SPAN25']='2' if span=='I' else '1'
        if lifetime:
            req(not join and complete not in ('B','M') and not immediate and (int(batch)>0 or lifetime=='plain'),'early edit bank')
            z['HP_LIFETIME25']=lifetime
        if shared:
            req(int(fan)>0 and not any([portfolio,release,join]),'coupled graph or tree')
            z['HP_LIBRARY25']=shared
        if immediate=='R':
            req(int(passes)>=2 and int(batch)>0 and not int(fan) and complete in ('','M') and
                not any([join,shared,release,quota,live,portfolio,lifetime]),'bounded repair pricing')
            z['HP_HANDOFF25']='R'
        elif immediate=='F':
            req(int(batch)>0 and int(passes)>=2,'need a budget for repricing')
            z['HP_HANDOFF25']='F'
        elif immediate in ('O','V','Vx'):
            if immediate=='Vx':req(int(fan)>0,'no extension to keep')
            if immediate in ('V','Vx'):
                req(twin and complete in ('','M') and not any([release,drop,span,z.get('HP_PICK25')]),
                    'ordinary edits for local gap check')
            req(int(batch)>0 and not any([join,shared,portfolio,lifetime]) and complete!='B',
                'require full repair library and ordinary singletons')
            z['HP_HANDOFF25']=immediate
        elif immediate:z['HP_HANDOFF25']='1'
        if join:
            req(not any([live,quota,release,portfolio]) and int(fan)==0 and int(batch)>0 and int(passes)>=2,'splice mode')
            z['HP_JOIN25']=join
        if complete in ('B','M'):z['HP_SEED25']=complete
        elif complete:
            req(complete not in ('K','H') or int(batch)>0,'anchor requires a nonempty edit budget')
            z['HP_COMPLETE25']=complete
        if scaled:z['HP_UNITS25']='1'
        if portfolio=='P':
            req(option=='R' and not any([twin,release,quota,live,name]) and int(fan)==0,'prior projection only')
            z['HP_INHERIT25']='1'
        elif portfolio:
            req(int(fan)>0,'nonpositive row budget')
            z['HP_ROWS25']=portfolio
        if release:z['HP_RELEASE25']='1'
        if live:z['HP_LIVE25']='1'
        if quota:z['HP_QUOTA25']='1'
        if event:
            req(twin and not release and portfolio!='P','need projected event edits')
            z['HP_EVENT25']='1'
        if twin:z['HP_TWIN25']='1'
        req(0<=int(fan)<=20 and 0<=int(batch)<=64 and 1<=int(passes)<=20,'budget')
        z.update(HP_METHOD='record',HP_EDIT25='rule' if option=='R' else 'net',
                 HP_FAN25=fan,HP_BATCH25=batch,HP_PASSES25=passes)
        if option=='N':
            name=name or 'edit1'
            p=HERE/'models'/name/'policy.txt'
            if not p.exists():p=OUT/'training'/name/'policy.txt'
            req(p.resolve()==p and f.read(p.parent/'fit.json')['model']==f.sha(p),'model changed')
            req(f.read(p.parent/'fit.json').get('twin',False)==bool(twin),'anchor mismatch')
            req(f.read(p.parent/'fit.json').get('release',False)==bool(release),'editing policy mismatch')
            req(f.read(p.parent/'fit.json').get('event',False)==bool(event),'event feature layout')
            z['HP_MODEL25']=str(p)
        if trace:z['HP_TRACE25']='1'
    if day:z['HP_DAY20']='1'
    return z

def fingerprint(arms):
    paths=[EXE,EXE.with_name('cplex2210.dll'),BASE/'digests.json',HERE/'run25.py',HERE/'test25.py',HERE/'witness25.py',
           HERE/'build25.py',HERE/'basis25.inc',HERE/'edit25.inc',HERE/'join25.inc',HERE/'chain25.inc',HERE/'subsequence25.inc',HERE/'span25.inc',HERE/'transfer25.inc',HERE/'inloop25.inc',HERE/'policy25.inc',Path(pr.__file__),Path(f.__file__),
           Path(prior.__file__),Path(days.__file__),Path(days.audit20.__file__)]
    for env in arms.values():
        if 'HP_MODEL25' in env:
            model=Path(env['HP_MODEL25'])
            provenance=model.parent/'fit.json'
            target=f.read(provenance).get('target')
            if target=='persist':
                src=HERE/'survival25.py'
                req(f.read(provenance)['survival_teacher']==f.sha(src),'changed paired prices')
                paths.append(src)
            if target=='oneextra':
                src=HERE/'transfercheck25.py'
                req(f.read(provenance)['extra_stop_teacher']==f.sha(src),'extra-stop teacher changed')
                paths.append(src)
            if target in ('aligned','exactuse','oneextra'):
                src=HERE/'alignment25.py'
                req(f.read(provenance)['alignment']==f.sha(src),'ordered teacher changed')
                paths.append(src)
            if target in ('delta','pairs'):
                src=HERE/'delta25.py'
                req(f.read(provenance)['prior_support']==f.sha(src),'support source mismatch')
                paths.append(src)
            if target in ('bank','miss','face','choice','uptake'):
                src=HERE/'bankteach25.py'
                req(f.read(provenance)['repair_teacher']['source']==f.sha(src),'training bank teacher mismatch')
                paths.append(src)
            if target=='face':
                src=HERE/'face25.py'
                req(f.read(provenance)['face_teacher']['source']==f.sha(src),'price probe mismatch')
                paths.append(src)
            if target=='miss':
                src=HERE/'bankmiss25.py'
                req(f.read(provenance)['omission_teacher']['source']==f.sha(src),'training omissions mismatch')
                paths.append(src)
            paths.extend([model,provenance])
    return {str(p):f.sha(p)for p in paths}

def archive(hashes,verify):
    name=f.digest(f.encoded(hashes))
    dest=OUT/'revisions'/name
    for path,sha in hashes.items():
        p=Path(path)
        if p.suffix=='.dll':continue
        q=dest/sha/p.name
        if not q.exists():f.publish(q,p.read_bytes(),verify)
        req(f.sha(q)==sha,'archive mismatch')
    f.publish(dest/'paths.json',f.encoded(hashes),verify)

def method_check(folder,flags,zs):
    req(not (folder/'actions.csv').exists(),'other policy')
    mode=flags.get('HP_EDIT25')
    file=folder/'edits25.csv'
    req(bool(mode)==file.exists(),'edits file')
    info=f.rows(file) if mode else [None]*len(zs)
    for t,z in zip(info,zs,strict=True):
        req(all(float(z[k])==0 for k in ('actions20','network20','early20','later20','addD','alt_added')),'other injection')
        if not t:
            req(not int(z['addH']) and not int(z['touched']),'cold contaminated')
            continue
        req(t['mode']==mode and t['stage']==z['stage'] and all(t[k]==flags['HP_'+k.upper()+'25']
            for k in ['fan','batch','passes']),'arm identity')
        integrated=int(flags.get('HP_LOOP25',0))
        req(integrated==int(t.get('inline',0)),'pricing integration mismatch')
        turns=int(t.get('inline_rounds',0))
        req(0<=int(t.get('box_rounds',0))<=turns<=int(t['calls']) and
            0<=int(t.get('parallel',0))<=turns,'inconsistent native calls')
        if integrated:
            req(int(t['calls'])==turns+int(int(t['seed_base'])>0) and
                int(t['bundle_offers'])==int(t['offered']) and
                int(t['offered'])<=turns*min(160,int(z['n'])*int(t['batch'])+4)
                and (integrated==2 or not int(t['parallel'])),'incorrect simultaneous pricing')
            req(int(t['checked'])<=1 and (not int(t['checked']) or
                (flags.get('HP_HANDOFF25')=='O' and int(t['seed_extra'])>0)),
                'invalid initial repair check')
        else:req(not turns,'unexpected integrated prices')
        strategy=int(flags.get('HP_START25',0))
        req(strategy==int(t.get('strategy',0)),'wrong basis control')
        used=int(t.get('set_basis',0))
        take=int(t.get('basis_edits',0))
        called=int(t.get('basis_ready',0))
        saved=int(t.get('same_plan',0))
        primal=int(t.get('warm_primal',0))
        req(used in (0,1) and 0<=take<=int(t.get('seed_extra',0)) and
            (not used or (strategy>1 and int(t['seed_base']))) and
            (not take or (used and strategy>=3)),'invalid basis')
        req(0<=saved<=used and 0<=primal<=called<=1 and (not saved or called) and
            (not called or ((used or strategy==1) and int(t['seed_base']))) and
            (not primal or strategy in (1,2,4)),'invalid first LP request')
        if int(t.get('basis_pivots',0)):req(called,'unexpected phase-one pivots')
        gain=int(flags.get('HP_GAIN25',0))
        contests=int(t.get('contests',0))
        eligible=int(t.get('eligible_gain',0))
        req(int(t.get('gain',0))==gain and 0<=contests<=gain*int(t['calls']),'misidentified gain pricing')
        if gain:
            cap=min(160,int(z['n'])*int(t['batch'])+4)
            req(int(t['offered'])+contests<=eligible<=int(t['calls'])*int(t['kept']) and
                contests*cap<=int(t['offered']),'inconsistent competition count')
            if contests==0:req(eligible==int(t['offered']),'dropped eligible edits without competition')
        else:req(not eligible,'unexpected gain log')
        if int(t.get('tried',0)):
            req(flags.get('HP_HANDOFF25') and int(t['calls']) and int(z['oldpool']),'unexpected handoff')
        joined=int(t.get('joined',0))
        if 'joined' in t:
            req(0<=int(t['flipped'])<=joined and 0<=int(t['bridge'])<=joined<=int(t['offered']),'join count')
            if flags.get('HP_JOIN25') not in ('Y','J') or int(t['calls'])<2:req(not joined,'unexpected splice')
            if flags.get('HP_JOIN25')!='J':req(not int(t['flipped']),'reversed suffix')
        derived=int(t.get('derived',0))
        req(0<=derived<=int(t['offered']) and derived<=max(0,int(t['calls'])-1)*min(160,int(t['batch'])*int(z['n'])+4),
            'subsequence count')
        if flags.get('HP_JOIN25')!='X' and not flags.get('HP_MOVE25'):req(not derived,'unexpected edit')
        if flags.get('HP_MOVE25') and flags.get('HP_TRACE25'):
            req((folder/'moved25.csv').is_file() and (folder/'moveprices25.csv').is_file(),'missing transfer trace')
        req(0<=int(t['calls'])<=int(t['passes']) and 0<=int(t['offered'])-joined-derived<=int(t['kept'])<=int(t['variants'])
            and not int(t['failed']) and
            int(t['offered'])+int(t.get('child_offers',0))==int(z['addH']),'accounting')
        if 'measured'in t:
            req(0<=int(t['measured'])<=int(t['tried'])<=1 and int(t['returned'])>=0,'full price check')
            if not int(t['measured']):req(not int(t['returned']),'no returned batch without check')
        req(int(t.get('span',0))==int(flags.get('HP_SPAN25',0)),'wrong joint selection')
        pick=int(t.get('pick',0))
        req(pick==int(flags.get('HP_PICK25',0)),'wrong family selection')
        if pick:
            groups=int(t['groups'])
            req(bool(groups)==bool(int(t['variants'])) and 0<=int(t['routes'])<=groups<=int(t['kept'])
                and t['kept']==t['groups' if pick==2 else 'variants'],'wrong surviving orders')
            req(int(t.get('seed_extra',0))<=groups and int(t['offered'])<=int(t['calls'])*groups,'repeated repair')
        if 'visits'in t:
            req(int(t['tried'])<=int(t['visits'])<=int(t['inspected'])<=int(t['calls']) and int(t['supplement'])>=0,
                'history entry count')
            if flags.get('HP_HANDOFF25')=='R':
                if int(t['visits']):req(int(t['offered'])+int(t['seed_extra'])>0,'cold repair cycle')
            else:req(int(t['visits'])==int(t['tried']) and not int(t['supplement']),'unexpected repeated handoff')
        if 'checked'in t:
            check=flags.get('HP_HANDOFF25')
            omissions=int(t.get('omissions',0))
            witnesses=int(t.get('witnesses',0))
            req(0<=witnesses<=omissions and (not omissions or check in ('V','Vx')),'unrequested deletion check')
            if check in ('O','V','Vx'):
                used=int(t['checked'])-int(t['pending'])
                req(0<=used==int(t['tried'])+int(witnesses>0)<=1,'local handoff')
                if used:req(int(t['offered'])+int(t['seed_extra'])>0,'empty handoff')
                else:req(not omissions,'premature deletion check')
            else:req(int(t['pending'])==int(t['checked'])==0,'unexpected repair check')
        if 'trimmed'in t:
            life=flags.get('HP_LIFETIME25')
            req(0<=int(t['removed'])<=int(t['trimmed'])*int(t['offered']),'trimmed edits')
            if life not in ('trim','relay'):req(not int(t['trimmed']),'unexpected trim')
            req(0<=int(t['child_offers'])<=int(t['evaluated'])<=320*int(t['queries']) and
                float(t['query_time'])>=0,'child queries')
            if 'child_tried'in t:
                req(0<=int(t['child_zero'])<=int(t['child_returns'])<=int(t['child_tried']),'child pricing')
                if life=='bank':
                    req(int(t['child_tried'])<=int(t['queries']),'unchecked child')
                    if int(t['child_tried']):req(int(t['offered'])>0,'unanchored child')
                elif life!='plain':req(not int(t['child_tried']),'child handoff')
            if life not in ('reserve','relay','bank') or not int(t['calls']):
                req(not int(t['queries']) and float(t['query_time'])==0,'unexpected child offer')
        req(int(t['net'])==int(mode=='net' and int(t['variants'])>0),'network call')
        if mode!='net':req(float(t['infer'])==0,'rule infer')
        if int(z['stage'])==0 or not int(z['oldpool']):req(not int(t['calls']) and not int(t['edges']),'no history')
        req(0<=int(t['sent_drop'])<=int(t['dropped'])<=int(t['kept']),'release counts')
        if not flags.get('HP_RELEASE25'):req(not int(t['dropped']),'unexpected substitution')
        if 'repriced'in t:
            req(0<=int(t['later'])<=int(t['offered']) and 0<=int(t['repriced'])<=int(t['calls']),'late pricing')
            if flags.get('HP_HANDOFF25')=='F':
                req(int(t['repriced'])==max(0,int(t['calls'])-1),'deferred budget')
            else:req(not int(t['repriced']) and not int(t['later']),'unexpected late offer')
        if 'children'in t:
            req(int(t['children'])>=0,'negative child count')
            if flags.get('HP_LIBRARY25') not in ('G','Z'):req(not int(t['children']),'child leak')
            if flags.get('HP_LIBRARY25') in ('C','G'):
                req(t['kept']==t['routes'],'different direct and overlap libraries')
        if flags.get('HP_ROWS25')=='U':req(t['routes']==t['kept'],'split active portfolios')
        if not int(t['fan']) or flags.get('HP_ROWS25')=='D':req(not int(t['edges']) and not int(z['touched']),'graph disabled')
        if not int(t['batch']):req(not int(t['offered']),'supply disabled')
        if 'seed_base' in t:
            base,extra=int(t['seed_base']),int(t['seed_extra'])
            req(0<=extra<=int(t['kept'])-int(t['offered'])+joined+derived,'startup count')
            sets=int(t.get('sets',0))
            examined=int(t.get('set_examined',0))
            spare=int(t.get('set_extra',0))
            improved=int(t.get('set_better',0))
            req(sets==int(flags.get('HP_SETS25',0)),'wrong set control')
            if sets:
                req(0<=improved<=extra<=examined<=int(t['kept']) and 0<=spare<=extra*base,
                    'invalid repaired covers')
            else:req(not (spare or examined or improved),'unexpected cover columns')
            priced_rounds=int(t['calls'])-int(base>0)
            limit=min(160,int(t['batch'])*int(z['n'])+4) if int(t['batch']) else 0
            req(0<=int(t['offered'])<=priced_rounds*limit,'aggregate root pricing budget')
            req(int(t.get('plan_drop',0))==int(flags.get('HP_PLAN_DROP25',0)),'wrong plan deletion flag')
            plan_size=int(t.get('plan_size',0))
            alt=int(t.get('alt_parent',0))
            req(0<=alt<=plan_size and (not alt or flags.get('HP_PLAN_DROP25')=='2'),'bad nomination count')
            req(0<=plan_size<=int(z['n']) and (not plan_size or (base and flags.get('HP_PLAN_DROP25'))),
                'inconsistent plan deletions')
            size=int(t.get('family_size',0))
            req(0<=size<=min(extra,max(0,int(z['n'])-1)) and (not size or flags.get('HP_DROP25')),
                'startup deletion budget')
            if flags.get('HP_SEED25'):
                req(bool(base)==bool(int(t['calls'])) and extra+size+spare+(plan_size if int(t['batch']) else 0)<=min(160,int(t['batch'])*int(z['n'])+4),
                    'startup budget')
                if int(t['passes'])==1:req(not int(t['offered']),'pre-LP counted as priced')
            else:req(not base and not extra,'unexpected initial columns')
        if 'confirmed'in t:
            confirmed,updated=int(t['confirmed']),int(t['updated'])
            value,base=float(t['cover_cost']),float(t['insert_cost'])
            req(0<=updated<=confirmed<=1 and confirmed==(value>=0),'invalid completion accounting')
            if not flags.get('HP_COMPLETE25') or not int(t['calls']):
                req(not confirmed and base<0 and not int(t['completed']),'unexpected upper bound')
            if 'chain_mode'in t:
                req(int(t['chain_mode'])==int(flags.get('HP_COMPLETE25')=='H'),'wrong plan constructor')
                if int(t['chain_mode']):req(int(t['best_edit'])<=int(t['kept']),'wrong chain origin')
            if flags.get('HP_COMPLETE25') not in ('H','K'):req(not int(t['completed']) and value==base,'unexpected anchor')
            if base>=0:req(confirmed and value<=base+1.e-6,'worse than first insertion')
            if confirmed and z['status']=='Optimal':req(value+1.e-5>=float(z['ub']),'invalid cover')
            if int(t['best_edit'])>0:req(int(t['completed'])>0 and (int(t['offered'])>0 or flags.get('HP_COMPLETE25')=='H'),'no witness')
    req((folder/'joined25.csv').exists()==bool(flags.get('HP_TRACE25') and flags.get('HP_JOIN25') in ('J','Y')),'join trace')
    req((folder/'skipped25.csv').exists()==bool(flags.get('HP_TRACE25') and flags.get('HP_JOIN25')=='X'),'subsequence trace')
    for name in ['variants25.csv','offered25.csv']:
        req((folder/name).exists()==bool(flags.get('HP_TRACE25')),'trace mismatch')
    return info

Z=('lb','ub','bp','copy','lp','root','light_s','heavy_s','exact_s','it','nodes','addH','build','offer',
   'ng_changes','exact','root_it','first_exact','xadd','hadd','xsup','hl','xl','xe','he','cols','root_cols',
   'active','touched','oldpool','n','ext','cut_seconds','branch_s','simplex','pack','signature')
E=('calls','parents','variants','kept','net','infer','routes','edges','anchor','dropped','sent_drop','insert_cost','cover_cost',
   'completed','best_edit','confirmed','updated','seed_base','seed_extra','joined','flipped','bridge','derived','tried','children','repriced','later',
   'trimmed','removed','queries','evaluated','child_offers','query_time','checked','pending','measured','returned',
   'child_tried','child_returns','child_zero','visits','inspected','supplement','family_size','plan_size','alt_parent','groups','omissions','witnesses','contests','eligible_gain','set_basis','basis_edits',
   'basis_ready','same_plan','warm_primal','basis_pivots','set_examined','set_extra','set_better')
def summarize(data,arms):
    pairs=collections.defaultdict(dict)
    for t in data:
        g=pairs[t['pass_id'],t['block']]
        req(t['arm'] not in g,'duplicate')
        g[t['arm']]=t
    req(pairs and all(g.keys()==arms.keys() for g in pairs.values()),'not paired')
    results={}
    for m in arms:
        v=[g[m] for g in pairs.values()]
        r={k:math.fsum(float(t[k]) for t in v) for k in ('score',*Z[:-1],*E) if k in v[0]}
        by_parent={}
        for p in sorted({x['parent'] for x in v}):
            a,b=[math.fsum(float(g[j]['score'])for g in pairs.values()if g[j]['parent']==p) for j in ('A',m)]
            by_parent[p]=dict(A=a,T=b,saving=100*(1-b/a))
        r.update(count=len(v),optimal=sum(z['status']=='Optimal' for z in v),
                 lost=sum(g['A']['status']=='Optimal' and g[m]['status']!='Optimal' for g in pairs.values()),
                 gained=sum(g['A']['status']!='Optimal' and g[m]['status']=='Optimal' for g in pairs.values()),
                 parents_detail=by_parent,saving=100*(1-r['score']/results.get('A',r)['score']))
        results[m]=r
    return results

def fixed(home,spec,verify):
    results=[];refs=collections.defaultdict(dict)
    records=f.rows(home/'trials.csv')[0] if verify else E
    next_check=0.
    sig=f.sha(home/'plan.json')
    for i,(p,keys,order) in enumerate(spec['schedule']):
        snapshots=[pr.snapshot(k,spec['states'][k])for k in keys]
        path=home/'packs'/f'{i}.dat'
        f.publish(path,b''.join(file.read_bytes().rstrip()+b'\n' for file,s in snapshots),verify)
        for m in order:
            flags=dict(spec['arms'][m],HP_PACK25=str(len(keys)))
            dest=home/f'p{p}'/f'b{i}'/m
            if not verify and not (dest/'receipt.json').is_file() and time.monotonic()>=next_check:
                # Like the external protocol, sample capacity outside BP time.
                # pr.trial still checks STOP at the start of every process.
                pr.available()
                next_check=time.monotonic()+4.
            folder,zs,r=pr.trial(dest,[p,keys,m],sig,path,flags,'replay',verify)
            rows=method_check(folder,flags,zs)
            for k,(orig,s),z,e in zip(keys,snapshots,zs,rows,strict=True):
                item=spec['states'][k]
                score=f.inspect(z,s,flags['HP_METHOD'],refs[k])
                req(z['chosen']==flags['HP_METHOD'],'wrong component')
                if e and spec['trace']:test25.audit(orig,folder,e)
                t=dict(pass_id=p,block=k,parent=item['parent'],arm=m,stage=z['stage'],status=z['status'],
                       input_sha=item['sha'],score=score)
                t.update({j:z[j] for j in Z});t.update({j:e[j] if e else 0 for j in E if j in records})
                results.append(t)
        if not verify:
            pr.write(home/'progress.csv',f.table(results))
            print(i+1,'/',len(spec['schedule']),keys[-1],
                  {m:round(t['score'],3)for m,t in summarize(results,spec['arms']).items()},flush=True)
    sums=summarize(results,spec['arms'])
    f.publish(home/'trials.csv',f.table(results),verify)
    f.publish(home/'summary.json',f.encoded(sums),verify)
    for m,z in sums.items():
        print(m,z['optimal'],'/',z['count'],round(z['score'],4),round(z['saving'],2),'%  LP H X build',
              *(round(t,3) for t in (z['lp'],z['light_s']+z['heavy_s'],z['exact_s'],z['build']+z['offer'])),
              'added',int(z['addH']),'activated',int(z['routes']),flush=True)

def main():
    c=argparse.ArgumentParser()
    c.add_argument('name')
    c.add_argument('--kind',choices=['trace','fixed','day'],default='fixed')
    c.add_argument('--rep',type=int,default=16)
    c.add_argument('--count',type=int,default=6)
    c.add_argument('--pack',type=int,default=6)
    c.add_argument('--methods',nargs='+',default=['A','R3b4p1','N3b4p1'])
    c.add_argument('--passes',type=int,choices=[1,2],default=1)
    c.add_argument('--parents',nargs='+',default=list(pr.MAIN))
    c.add_argument('--verify',action='store_true')
    a=c.parse_args()
    guard()
    prior.OUT=OUT;prior.method_check=method_check
    home=OUT/'runs'/pr.checked(a.name)
    req(home.resolve()==home,'run path')
    home.mkdir(exist_ok=True,parents=True)
    trace,day=a.kind=='trace',a.kind=='day'
    req(a.count>=0 and 1<=a.pack<=40 and a.methods[0]=='A' and len(set(a.methods))==len(a.methods)>=2,'invalid schedule')
    lib={m:flags(m,trace,day)for m in a.methods}
    plan=dict(kind=a.kind,trace=trace,arms=lib,rep=a.rep,passes=a.passes,hashes=fingerprint(lib))
    with f.exclusive(OUT),f.exclusive(home):
        archive(plan['hashes'],a.verify)
        if day:
            plan['cases']=pr.case_list(a.parents,a.rep)
            groups=list(a.parents)
        else:
            req(12<=a.rep<=16 and a.parents==list(pr.MAIN),'development only')
            plan['states']=prior.panel(a.rep,a.count,trace,a.verify)
            keys=list(plan['states']);pack=1 if trace else a.pack
            groups=[keys[i:i+pack]for i in range(0,len(keys),pack)]
        schedule=[]
        for j,g in enumerate(groups):
            i=j%len(lib)
            schedule.append([1,g,a.methods[i:]+a.methods[:i]])
        if a.passes==2:schedule+=[[2,g if day else g[::-1],order[::-1]]for p,g,order in schedule[::-1]]
        plan['schedule']=schedule
        f.publish(home/'plan.json',f.encoded(plan),a.verify)
        print(home.name,len(groups),'groups',a.methods,flush=True)
        (prior.continuous if day else fixed)(home,plan,a.verify)
if __name__=='__main__':main()
