"""Convert a single NDS VRPTW-100 row to RouteOpt's Chen-Xu event_v1.

The caller owns archive integrity, sample selection and CPU tensor loading.
Source format: github.com/ahottung/NDS at ca374200f70f1954ec82348d6c4e92ad4aff3168,
src/generator_vrptw.py and generate_dataset.py. Only physical inputs are read.
"""
from hashlib import sha256
from importlib.util import module_from_spec, spec_from_file_location
import json
from math import isfinite
from pathlib import Path

GENERATOR = (Path(__file__).resolve().parents[3] /
             'packages_dvrp/application/dvrp/tools/generate_chen_xu_instances.py')
_spec = spec_from_file_location('_routeopt_chen_xu25', GENERATOR)
_event = module_from_spec(_spec)
_spec.loader.exec_module(_event)

_SHAPES = {'depot_xy': (1, 2), 'node_xy': (100, 2), 'node_demand': (100,),
           'capacity': (1,), 'depot_tw': (1, 2), 'node_tw': (100, 2), 'node_sd': (100,)}


def _integer(value, scale):
    # The source divides integer coordinates and times by 1000 in float32.
    # The serialized grid_size field is 1, not the physical conversion factor.
    x = float(value) * scale
    if not isfinite(x) or abs(x - round(x)) > (1.e-4 if scale == 1000 else 0.):
        raise ValueError('NDS value outside the original integer grid')
    return round(x)


def _point(pair):
    result = tuple(_integer(x, 1000) for x in pair)
    if not all(0 <= x <= 1000 for x in result):
        raise ValueError('NDS coordinate out of range')
    return result


def _fingerprint(rows, count):
    # Same sorted customer tuples as full18.identity, independent of labels and order.
    data = sorted([float(v) for v in row[1:1+count]] for row in rows[1:])
    raw = (json.dumps(data, indent=2, allow_nan=False) + '\n').encode('ascii')
    return sha256(raw).hexdigest()


def convert(tensors, index, split):
    """Return (ASCII bytes, metadata) for one zero-based valid or test row."""
    if split not in ('valid', 'test') or type(index) is not int:
        raise ValueError('Expected split valid or test and a zero-based integer index')
    size = len(tensors['node_xy'])
    if not 0 <= index < size:
        raise IndexError('NDS index out of range')
    data = {}
    for key, shape in _SHAPES.items():
        tensor = tensors[key]
        if tuple(tensor.shape) != (size, *shape):
            raise ValueError('Unexpected VRPTW-100 dimensions for ' + key)
        data[key] = tensor[index].tolist()

    capacity = _integer(data['capacity'][0], 1)
    start, horizon = (_integer(v, 1000) for v in data['depot_tw'][0])
    if (start, horizon) != (0, 1800):
        raise ValueError('Unexpected NDS depot horizon')
    rows = [(0, *_point(data['depot_xy'][0]), 0, start, horizon, 0)]
    for i in range(100):
        demand = _integer(data['node_demand'][i], 1)
        ready, due = (_integer(v, 1000) for v in data['node_tw'][i])
        service = _integer(data['node_sd'][i], 1000)
        if service != 50 or not 0 <= due - ready <= 400 or due > horizon:
            raise ValueError(f'Unexpected NDS time window or service at customer {i+1}')
        rows.append((i+1, *_point(data['node_xy'][i]), demand, ready, due, service))

    limits = _event.bounds(rows, capacity)
    parent = f'nds100_{split}_{index:05d}'
    key = f'{_event.VERSION}:{_event.SEED}:{parent}:1'
    stream = sha256(key.encode('ascii')).hexdigest()
    lines = [parent, 'VEHICLE', 'NUMBER CAPACITY', f'100 {capacity}', 'CUSTOMER', _event.HEADER]
    lines.extend(' '.join(map(str, row)) for row in rows)
    raw, events = _event.render(lines, limits, parent + '_r01', int(stream, 16))
    initial = limits[1:].count(0)
    if events <= 1 or events - 1 != 100 - initial:
        raise ValueError('Expected one new customer per positive event')
    meta = dict(parent=parent, split=split, index=index, replicate=1, capacity=capacity,
                version=_event.VERSION, master_seed=_event.SEED, stream_sha256=stream,
                initial=initial, planned=events-1, events_including_zero=events,
                sha=sha256(raw).hexdigest(), static_id=_fingerprint(rows, 6),
                layout_id=_fingerprint(rows, 3), coordinates=_fingerprint(rows, 2))
    return raw, meta
