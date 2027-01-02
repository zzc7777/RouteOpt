"""Same read-only power audit, limited to stage and day receipts of v11."""
from pathlib import Path
import sys
HERE=Path(__file__).resolve().parent
sys.path.insert(0,str(HERE.parent/'dvrp-history-v8'))
import power25

if __name__=='__main__':
    power25.__doc__='Read-only timing guard for build/hp28/runs/<name>.'
    power25.BASE=HERE.parents[2]/'build/hp28'
    power25.ALLOWED=((rf'runs/{power25.NAME}','p[12]/*/*'),)
    sys.exit(power25.main())
