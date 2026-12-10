"""R211: isolated RouteOpt/DVRP pair, serial 30 minutes each, no known UB.

Reuses the C203 runner. No source patch, build or solve happens on import.
Default: no extra test suite; --validation smoke/full opts in to user-run gates.
"""
import sys

sys.dont_write_bytecode = True
from run_c203_diagnostic import main


if __name__ == '__main__':
    try:
        sys.exit(main(default_case='r211',default_validation='none'))
    except KeyboardInterrupt:
        sys.exit('Interrupted; evidence kept. Resume with the same output directory.')
    except (OSError,ValueError,KeyError) as exc:
        sys.exit('ERROR: '+str(exc))
