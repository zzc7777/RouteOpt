"""Expose the d-era offers and static hL3 graph in a new hp18 copy only.

After the DP17 graph patch run python -B restore18.py path/to/hp18.
Only adaptive11.hpp changes.  No solver, compiler or experiment is started.
"""
from argparse import ArgumentParser
from pathlib import Path

METHODS = {
    'P': 'cut', 'B': 'blank.hL3', 'G': 'cut.hL3', 'L': 'cut.hL3-DM1',
    'G0': 'drop.hL3', 'P0': 'drop',
}


def flags(arm):
    """Use with a clean HP_* environment. A is the original DP17 control."""
    if arm == 'A':
        return dict(HP_ARM10='A', HP_METHOD='cold')
    return dict(HP_ARM10='B', HP_POLICY11='legacy18', HP_METHOD=METHODS[arm],
                HP_TREE11='0', HP_RETAIN11='0', HP_RAW11='0', HP_PROMOTE11='0')


def render(src):
    """Skip the DP11 graph reallocation, leaving prepare/nextBatch untouched."""
    inserts = [
        ('    DP17::init17();',
         '''    if(policy=="legacy18"){
        const auto m=option("HP_METHOD");
        ensure(arm=='B'&&!continuity&&!follow11&&!raw&&!promote&&!DP17::enabled()
               &&option("HP_PRIORITY16").empty()&&!mass,"legacy18 requires fixed root behavior");
        ensure(m=="cut"||m=="drop"||m=="blank.hL3"||m=="drop.hL3"
               ||m=="cut.hL3"||m=="cut.hL3-DM1","unreviewed legacy18 variant");
    }'''),
        ('void build(const StageData& d,const RmpLpResult& lp,bool late,bool){',
         '''    if(policy=="legacy18"){
        // prepare() has already constructed the d-era graph, if requested.
        ensure(!late&&!tr.built&&!choice.after&&choice.adapt.empty()&&choice.extra.empty(),
               "legacy18 initial pass");
        tr.built=true;
        return;
    }'''),
        ('void update(const StageData& d,const RmpDuals& y,PricingLevel l){',
         '    if(policy=="legacy18")return;'),
    ]
    if '#include "graph17.inc"' not in src:
        raise ValueError('Run the DP17 graph patch first')
    for marker, extra in inserts:
        if src.count(marker) != 1:
            raise ValueError('Expected a single occurrence of ' + marker)
        combined = marker + '\n' + extra
        if combined not in src:
            src = src.replace(marker, combined)
    if src.count('if(policy=="legacy18")') != len(inserts):
        raise ValueError('Conflicting legacy18 edits')
    return src


def restore(root):
    root = Path(root).resolve(strict=True)
    target = root / 'adaptive11.hpp'
    if root.name.lower() in {'hp17', 'hp17_recheck', 'code', 'src16'} or target.resolve() != target:
        raise ValueError('Use a separate, writable hp18 experiment copy')
    if not (root / 'graph17.inc').is_file() or not (root / 'x' / 'policy.hpp').is_file():
        raise ValueError('Expected a DP17 graph workspace')
    raw = target.read_bytes()
    eol = b'\r\n' if b'\r\n' in raw else b'\n'
    out = render(raw.replace(b'\r\n', b'\n').decode('utf-8')).encode('utf-8').replace(b'\n', eol)
    if raw != out:
        target.write_bytes(out)
    return target


if __name__ == '__main__':
    cli = ArgumentParser(description=__doc__)
    cli.add_argument('root', nargs='?', type=Path, default=Path(__file__).resolve().parent)
    print('legacy18 ready:', restore(cli.parse_args().root))
