"""Check archived input, stop, route and timing records without running any solver."""
from pathlib import Path,PurePosixPath
import zipfile,tempfile,json,os
from audit20 import run,f,root,require
from summarize20 import compute
def verify(archive,evidence):
    metadata=f.read(evidence/'meta20.json')
    require(f.sha(archive)==metadata['zip_sha256'],'wrong archive')
    with tempfile.TemporaryDirectory(prefix='hp20check-') as td:
        out=Path(td).resolve()
        with zipfile.ZipFile(archive) as src:
            require(len(set(src.namelist()))==len(src.namelist()),'duplicate members')
            for entry in src.infolist():
                name=entry.filename
                rel=PurePosixPath(name)
                dst=(out/rel).resolve()
                require(name==rel.as_posix() and not rel.is_absolute() and '..' not in rel.parts and
                        not any(c in name for c in '\\:') and rel.parts[0] in metadata['panels'] and
                        out in dst.parents and not dst.exists(),'unexpected name')
                dst.parent.mkdir(parents=True,exist_ok=True)
                dst.write_bytes(src.read(entry))
        for panel,info in metadata['panels'].items():
            source=out/panel
            require(f.sha(source/'plan.json')==info['plan_sha256'],'plan')
            days,overlap=run(source,produce=False)
            for report,records in [('days.csv',days),('input_overlap.csv',overlap)]:
                report_path=evidence/panel/report
                expected=report_path.read_bytes().replace(b'\r\n',b'\n')
                require(f.table(records).replace(b'\r\n',b'\n')==expected,report)
                require(f.digest(expected)==info[report],'unrecognized table')
            require(compute(days)==f.read(evidence/panel/'summary.json'),'inconsistent summary')
            import events20
            require(events20.extract(source,days)==(evidence/panel/'events.csv').read_bytes().replace(b'\r\n',b'\n'),'event times')
            print(panel,'audited',len(days),'days, completed',sum(x['complete'] for x in days),
                  'optimal positive stages',sum(x['positive_optimal'] for x in days),flush=True)
if __name__=='__main__':
    verify(root/'build/hp20-evidence/day20.zip',Path(__file__).resolve().parents[1]/'evidence')
