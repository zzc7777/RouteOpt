"""DP18 route set scorer. Python 3.10+, PyTorch 2.6 and NumPy.

python -B fit18.py train train.csv weights.txt --parents parents.csv --labels ../hp17/labels17
python -B fit18.py train train.csv final.txt --parents parents.csv --labels ../hp17/labels17 --holdout none
python -B fit18.py train pairs.csv new.txt --parents parents.csv --objective benefit --init final.txt --holdout none

CSV: block,parent,file[,target,benefits,weight]. Paths relative to CSV.
Each file contains one route per line, without a header:
k id1 ... idk f1 ... fd. A negative first id encodes an external start,
absence of such an id means the depot. The positive ids keep customer order.
target: DP17 target17.txt from this train stage. benefits: one scalar per
candidate, larger is better. weight: positive importance for this stage.
Prediction needs candidate inputs only. It does not use labels or the solver.
For a feature ablation, train from scratch with --mask-columns 0,1,2.
The zero-based columns are suppressed in both Torch and C++ inference.
Features alone do not remove the history dependence of the candidate set.
"""
from __future__ import annotations
import argparse
import csv
import hashlib
import io
import json
import math
import os
from pathlib import Path
import random
import time
from collections import Counter
from dataclasses import dataclass

for name in ("OMP_NUM_THREADS", "MKL_NUM_THREADS", "OPENBLAS_NUM_THREADS"):
    os.environ[name] = "1"
os.environ.setdefault("CUBLAS_WORKSPACE_CONFIG", ":4096:8")
import numpy as np
import torch
from torch import nn

PARENTS_SHA = "a1ff7e08b148ea35c4f249b1920726449f0f72a73ec5b2f7c35bf02454b8a1a4"
DEFAULT_HOLDOUT = "c105,c205,r105,r205,rc105,rc205"
D, HEADS = 16, 2


def check(cond, msg):
    if not cond:
        raise ValueError(str(msg))


def sha(data):
    return hashlib.sha256(data).hexdigest()


def read_csv(data):
    return list(csv.DictReader(io.StringIO(data.decode("utf-8-sig"))))


def read_routes(data):
    routes, feats = [], []
    for line in data.splitlines():
        v = line.split()
        if not v:
            continue
        k = int(v[0])
        check(k > 0 and len(v) > k + 1, "malformed candidate")
        q = tuple(map(int, v[1:k + 1]))
        check(q[0] != 0 and min(q[1:], default=1) > 0 and len(set(q)) == k,
              "invalid row ids or repeated customer")
        routes.append(q)
        feats.append(v[1 + k:])
    x = np.asarray(feats, dtype=np.float32)
    check(not routes or (1 <= x.shape[1] <= 1024 and np.isfinite(x).all()), "invalid features")
    return routes, x


def route_edges(q):
    prev = 0
    for i, j in enumerate(q):
        if i or j > 0:
            yield prev, j
        prev = j
    yield prev, 0


def dist(x):
    z = x.sum()
    return x / z if z > 0 else x


def support_targets(routes, raw, edge_share):
    # An LP can have several alternate supports. Weak ordered-edge feedback
    # is normalized separately so a large pool cannot bury exact matches.
    exact, edge = Counter(), Counter()
    lines = raw.splitlines()
    check(lines and len(lines[0].split()) == 3, "invalid teacher header")
    for line in lines[1:]:
        w, start, *seq = line.split()
        w, start = float(w), int(start)
        check(math.isfinite(w) and w > 0 and start >= 0, "invalid LP support")
        q = ((-start,) if start else ()) + tuple(map(int, seq))
        exact[q] += w
        for e in route_edges(q):
            edge[e] += w
    y = np.array([exact[q] for q in routes], dtype=np.float64)
    if not edge_share:
        return dist(y), y
    soft = np.array([(sum(min(1., edge[e]) for e in route_edges(q)) /
                      (len(q) + int(q[0] > 0))) ** 3 for q in routes], dtype=np.float64)
    return dist((1 - edge_share) * dist(y) + edge_share * dist(soft)), y


def benefit_targets(routes, raw, temperature):
    values = np.asarray([float(x) for x in raw.split()], dtype=np.float64)
    check(len(values) == len(routes) and np.isfinite(values).all(), "invalid benefit vector")
    gain = values - values.min()
    if gain.max() == 0:
        return gain, gain
    return dist(np.exp((values - values.max()) / temperature)), gain


@dataclass
class Group:
    name: str
    parent: str
    x: np.ndarray
    labels: np.ndarray
    primary: np.ndarray
    weight: float
    route: np.ndarray
    row: np.ndarray
    degrees: np.ndarray
    nrows: int

    @classmethod
    def make(cls, name, parent, x, labels, primary, weight, routes):
        degrees = np.array(list(map(len, routes)), dtype=np.int64)
        route = np.repeat(np.arange(len(x), dtype=np.int64), degrees)
        ids, row = np.unique(np.fromiter((j for q in routes for j in q), np.int64), return_inverse=True)
        return cls(name, parent, x, labels, primary, weight, route, row, degrees, len(ids))


def groups(args):
    parents = args.parents.read_bytes()
    check(sha(parents.replace(b"\r\n", b"\n")) == PARENTS_SHA, "use benchmark v1 parents.csv")
    train = {r["parent"] for r in read_csv(parents) if r["split"] == "train"}
    hold = set() if args.holdout == "none" else set(args.holdout.lower().split(","))
    check(hold <= train, "validation parents must be selected within train")
    records = read_csv(args.manifest.read_bytes())
    seen = set()
    # Reject nontraining groups before opening any of their feature / target files.
    for r in records:
        key, parent = r["block"], r["parent"].lower()
        check(parent in train and (r.get("split") or "train").lower() == "train" and
              key.lower().startswith(parent + "_") and
              Path(key).name == key and key not in seen, "invalid, nontrain or repeated block " + key)
        seen.add(key)
    root = args.manifest.parent
    training, validation, audit = [], [], []
    dim = None
    for r in records:
        name, parent = r["block"], r["parent"].lower()
        weight = float(r.get("weight") or 1.)
        check(0 < weight < 1e8, name + " invalid weight")
        raw = (root / r["file"]).read_bytes()
        routes, features = read_routes(raw)
        info = dict(block=name, parent=parent, rows=len(routes), file_sha=sha(raw), weight=weight)
        audit.append(info)
        if not routes:
            info["skip"] = "empty"
            continue
        if dim is None:
            dim = features.shape[1]
        check(features.shape[1] == dim, name + " feature dimensions")
        if args.objective == "support":
            if r.get("target"):
                path = root / r["target"]
            else:
                check(args.labels is not None, "specify --labels or target")
                path = args.labels / name / "A" / "target17.txt"
            target = path.read_bytes()
            y, exact = support_targets(routes, target, args.edge_share)
        else:
            target = (root / r["benefits"]).read_bytes()
            y, exact = benefit_targets(routes, target, args.temperature)
        info.update(target_sha=sha(target), supervised=int((exact > 0).sum()))
        if len(routes) < 2 or y.sum() <= 0:
            info["skip"] = "no ranking signal"
            continue
        g = Group.make(name, parent, features, y, exact, weight, routes)
        (validation if parent in hold else training).append(g)
    check(training, "no effective training blocks")
    check(not hold or validation, "no effective internal validation blocks; --holdout none trains all")
    return training, validation, audit


def index_sum(x, ids, count):
    return x.new_zeros((count,) + x.shape[1:]).index_add_(0, ids, x)


class RouteAttention(nn.Module):
    def __init__(self, dim):
        super().__init__()
        self.register_buffer("mu", torch.zeros(dim))
        self.register_buffer("scale", torch.ones(dim))
        self.encoder = nn.Linear(dim, D)
        self.query = nn.Linear(D, HEADS, bias=False)
        self.update = nn.Linear(2 * D + HEADS, D)
        self.out = nn.Linear(D, 1)

    @torch.no_grad()
    def normalize(self, training):
        # Equal prior per training state, independent of candidate count.
        mu = np.mean([g.x.mean(axis=0, dtype=np.float64) for g in training], axis=0)
        var = np.mean([((g.x - mu) ** 2).mean(axis=0) for g in training], axis=0)
        self.mu.copy_(torch.from_numpy(mu))
        self.scale.copy_(torch.from_numpy(np.where(var < 1e-12, 0., 1 / np.sqrt(var + 1e-12))))

    def forward(self, b):
        x, i, j = b["x"], b["route"], b["row"]
        h = self.encoder(((x - self.mu) * self.scale).clamp(-6., 6.)).relu()
        w = self.query(h).clamp(-8., 8.).exp()
        msg = torch.cat([(w[:, :, None] * h.reshape(-1, HEADS, D // HEADS)).flatten(1), w], 1)
        pool = index_sum(msg[i], j, b["nrows"])
        den = pool[:, D:].reciprocal()
        value = pool[:, :D].reshape(-1, HEADS, D // HEADS) * den[:, :, None]
        reply = torch.cat([value.flatten(1), den], 1)
        context = index_sum(reply[j], i, len(h)) / b["degrees"][:, None]
        ownership = (1.e-6 + w * context[:, D:]).log()
        z = torch.cat([h, context[:, :D], ownership], 1)
        return self.out(h + self.update(z).relu()).flatten()

    def arrays(self):
        return [self.mu, self.scale, *self.parameters()]

    def encode(self):
        # Nine significant decimal digits round-trip any finite float32.
        parts = [f"DP18A {len(self.mu)}"]
        for t in self.arrays():
            a = t.detach().cpu().numpy().ravel()
            check(np.isfinite(a).all(), "nonfinite parameters")
            parts.append(" ".join(format(v, ".9g") for v in a))
        return ("\n".join(parts) + "\n").encode("ascii")

    @classmethod
    @torch.no_grad()
    def decode(cls, raw):
        magic, width, *body = raw.split()
        check(magic == b"DP18A" and 0 < int(width) <= 1024, "invalid model")
        model = cls(int(width))
        vals = np.array(body, dtype=np.float32)
        check(np.isfinite(vals).all(), "nonfinite weights")
        pos = 0
        for t in model.arrays():
            t.copy_(torch.from_numpy(vals[pos:pos + t.numel()]).reshape(t.shape))
            pos += t.numel()
        check(pos == len(vals), "trailing weights")
        return model.eval()


def pack(states, device):
    # Disjoint union of the stage graphs. Every customer / vehicle row is local.
    items = {k: [] for k in ("x", "route", "row", "degrees", "stage", "target", "target_row")}
    n, m = 0, 0
    total = sum(g.weight for g in states)
    for k, g in enumerate(states):
        items["x"].append(g.x)
        items["route"].append(g.route + n)
        items["row"].append(g.row + m)
        items["degrees"].append(g.degrees)
        items["stage"].append(np.full(len(g.x), k, dtype=np.int64))
        items["target"].append(g.labels * (g.weight / total))
        y = g.labels[g.route]
        z = np.bincount(g.row, weights=y, minlength=g.nrows)
        active = np.count_nonzero(z)
        y = y / np.maximum(z[g.row], 1e-30)
        items["target_row"].append(y * g.weight / (max(1, active) * total))
        n += len(g.x)
        m += g.nrows
    b = {k: torch.from_numpy(np.concatenate(v).astype(
        np.int64 if k in ("route", "row", "stage") else np.float32, copy=False)).to(device)
        for k, v in items.items()}
    b.update(nrows=m, nstates=len(states), states=states)
    return b


def nll(s, ids, n, y):
    peak = s.new_full((n,), -torch.inf).scatter_reduce_(0, ids, s.detach(), reduce="amax")
    z = s - peak[ids]
    return (y * (index_sum(z.exp(), ids, n).log()[ids] - z)).sum()


def loss(s, b, row_share):
    overall = nll(s, b["stage"], b["nstates"], b["target"])
    local = nll(s[b["route"]], b["row"], b["nrows"], b["target_row"])
    return (1 - row_share) * overall + row_share * local


def batches(states, args):
    if not states:
        return []
    ordered = sorted(states, key=lambda g: -len(g.x))
    count = max(1, math.ceil(len(ordered) / args.batch_size))
    return [pack(ordered[k::count], args.device) for k in range(count)]


@torch.no_grad()
def metrics(model, data, args):
    model.eval()
    captured, total, value, size, effective = 0., 0., 0., 0, 0
    for b in data:
        s = model(b)
        value += float(loss(s, b, args.row_share)) * b["nstates"]
        size += b["nstates"]
        off, logits = 0, s.cpu().numpy()
        for g in b["states"]:
            z = logits[off:off + len(g.x)]
            off += len(g.x)
            idx = np.argsort(-z, kind="stable")[:args.top]
            captured += float(g.primary[idx].sum())
            total += float(g.primary.sum())
            effective += int(g.primary.sum() > 0)
    return dict(groups=size, exact_groups=effective, loss=value / size if size else None,
                captured_mass=captured, available_mass=total, share=captured / total if total else None)


def fit(args):
    start = time.perf_counter()
    torch.set_num_threads(1)
    if args.device == "auto":
        args.device = "cuda" if torch.cuda.is_available() else "cpu"
    random.seed(args.seed)
    torch.manual_seed(args.seed)
    if args.device == "cuda":
        torch.backends.cuda.matmul.allow_tf32 = False
    if args.deterministic:
        torch.use_deterministic_algorithms(True)
    model_path = args.output
    report = model_path.with_suffix(model_path.suffix + ".json")
    check(not model_path.exists() and not report.exists(), "output exists, use a fresh name")
    training, validation, audit = groups(args)
    parents = sorted({g.parent for g in training})
    valid_parents = sorted({g.parent for g in validation})
    mask = sorted({int(j) for j in args.mask_columns.split(",")}) if args.mask_columns else []
    check(all(0 <= j < training[0].x.shape[1] for j in mask), "out-of-range feature mask")
    if args.init:
        src = args.init.read_bytes()
        meta = json.loads(args.init.with_suffix(args.init.suffix + ".json").read_text(encoding="utf8"))
        previous = set(meta["fit_parents"])
        permitted = {r["parent"] for r in read_csv(args.parents.read_bytes()) if r["split"] == "train"}
        reserved = set() if args.holdout == "none" else set(args.holdout.lower().split(","))
        check(sha(src) == meta["sha256"] and previous <= permitted - reserved,
              "unverified initialization or parent leakage")
        check(mask == meta.get("mask_columns", []), "feature mask must match initialization")
        parents = sorted(previous | set(parents))
        model = RouteAttention.decode(src)
        check(len(model.mu) == training[0].x.shape[1], "incompatible features")
    else:
        model = RouteAttention(training[0].x.shape[1])
        model.normalize(training)
    if mask:
        model.mu[mask] = 0.
        model.scale[mask] = 0.
    model.to(args.device)
    parts = batches(training, args)
    val = batches(validation, args)
    print("DP18", args.device, args.objective, len(training), "training blocks,",
          sum(len(g.x) for g in training), "routes,", len(validation), "internal validation blocks", flush=True)
    optimizer = torch.optim.AdamW(model.parameters(), lr=args.lr, weight_decay=0.002)
    history = []
    for epoch in range(args.epochs):
        model.train()
        lr = args.lr * (.15 + .85 * .5 * (1 + math.cos(math.pi * epoch / args.epochs)))
        for param in optimizer.param_groups:
            param["lr"] = lr
        random.shuffle(parts)
        epoch_loss = []
        for b in parts:
            optimizer.zero_grad(set_to_none=True)
            l = loss(model(b), b, args.row_share)
            l.backward()
            nn.utils.clip_grad_norm_(model.parameters(), 2.)
            optimizer.step()
            epoch_loss.append(l.detach())
        entry = dict(epoch=epoch + 1, train_loss=float(torch.stack(epoch_loss).mean()))
        if epoch == 0 or (epoch + 1) % 8 == 0 or epoch + 1 == args.epochs:
            entry["internal"] = metrics(model, val, args)
            print(json.dumps(entry), flush=True)
        history.append(entry)
    output = model.encode()
    info = dict(sha256=sha(output), fit_parents=parents, internal_parents=valid_parents, seed=args.seed,
                objective=args.objective, torch=torch.__version__, device=args.device,
                version="DP18A", feature_dim=len(model.mu), top=args.top, epochs=args.epochs,
                deterministic=args.deterministic, lr=args.lr, batch_size=args.batch_size,
                edge_share=args.edge_share, row_share=args.row_share, temperature=args.temperature,
                mask_columns=mask,
                parent_file=PARENTS_SHA, manifest_sha=sha(args.manifest.read_bytes()), fit_sha=sha(Path(__file__).read_bytes()),
                init_sha=sha(src) if args.init else None, history=history,
                train=metrics(model, parts, args), internal=metrics(model, val, args), blocks=audit,
                wall_seconds=time.perf_counter() - start)
    blob = (json.dumps(info, ensure_ascii=False, indent=1, allow_nan=False) + "\n").encode()
    model_path.parent.mkdir(exist_ok=True, parents=True)
    with model_path.open("xb") as f:
        f.write(output)
    with report.open("xb") as f:
        f.write(blob)
    print(json.dumps({k: info[k] for k in ("sha256", "train", "internal", "wall_seconds")}), flush=True)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("mode", choices=["train", "score"])
    p.add_argument("manifest", type=Path, help="for score, path to one unlabelled candidate file")
    p.add_argument("output", type=Path, help="model text file, must not exist for train")
    p.add_argument("--labels", type=Path)
    p.add_argument("--parents", type=Path)
    p.add_argument("--holdout", default=DEFAULT_HOLDOUT, help="comma-separated within-train parents, or none")
    p.add_argument("--objective", choices=["support", "benefit"], default="support")
    p.add_argument("--init", type=Path)
    p.add_argument("--mask-columns", default="", help="comma-separated zero-based suppressed inputs")
    p.add_argument("--edge-share", type=float, default=.08)
    p.add_argument("--row-share", type=float, default=.5)
    p.add_argument("--temperature", type=float, default=1.)
    p.add_argument("--epochs", type=int, default=24)
    p.add_argument("--lr", type=float, default=.004)
    p.add_argument("--batch-size", type=int, default=12)
    p.add_argument("--device", choices=["cpu", "cuda", "auto"], default="auto")
    p.add_argument("--top", type=int, default=32)
    p.add_argument("--seed", type=int, default=181229)
    p.add_argument("--deterministic", action="store_true")
    args = p.parse_args()
    if args.mode == "train":
        check(args.parents and args.epochs > 0 and args.lr > 0 and args.temperature > 0 and
              args.batch_size > 0 and args.top > 0 and 0 <= args.edge_share < 1 and 0 <= args.row_share <= 1,
              "check --parents and training parameters")
        fit(args)
    else:
        routes, x = read_routes(args.manifest.read_bytes())
        if len(routes):
            model = RouteAttention.decode(args.output.read_bytes())
            g = Group.make("predict", "", x, np.zeros(len(x)), np.zeros(len(x)), 1., routes)
            with torch.no_grad():
                z = model(pack([g], "cpu")).numpy()
            for s in z:
                print("%.9g" % s)


if __name__ == "__main__":
    main()
