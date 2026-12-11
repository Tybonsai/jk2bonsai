"""A master's intent model: from what an AI Padawan sees, whether its master would be fighting now.

    python trainer/intent.py <data> [--files <folder or .obs> ...] [--bots] [--out <folder>] [--person <id>]
    python trainer/intent.py --check <observations file> <intent file>
                    the engine's scores in a file a server wrote with sv_ai_padawanIntent, worked out again

<data> is the game's AI Padawans' folder. The model learns from the master's own recordings (<data>/me,
or --files; --bots learns from the bots in them instead, for tests) to predict "deals damage within the
next 3 seconds", from about thirty numbers of what the player sees now and did in the last seconds
(INPUTS). It is measured on the newest quarter of the play, which it never learns from, then learned
again from all of it and written to <out> (<data>/networks) as intent_<person>_<when>.jkpn, with a
report (.json) beside it.

What it is for (docs/ai-padawan.md, "Behaviour"): its score says when an AI Padawan plays as its
master would in a fight, the combat specialist's moment, and when it does something else. A score
alone flickers, so it is used with a working setting, measured here as the engine would use it: combat
turns on when the score reaches ON or the player is hit, stays on at least HOLD seconds, and turns off
when the score has been under OFF for RELEASE seconds. ON is chosen on part of the training play so
that 95% of the fights that start are already in combat at their first hit; the report says, on the
held-out play, how many it catches and how early, how often it turns on for nothing (a false alarm:
no damage dealt while on or in the 3 seconds after), and how long it spends in combat; and the same
for the plain rule it has to beat, combat whenever an enemy is within 256 units (or the player is hit).

Kind I2 (2026-12-11, docs/ai-padawan.md "Version 4", 5): the same, with what perception (a kind P1 file,
perception_model.py) understands of each step added after I1's inputs (perception_model.PERCEPTION_INPUTS: the
threats, what the most threatening player does next, room to run, a fall ahead): --perception <file>. Learnt
from recordings of version 4 (or version 3 ones made version 4); the report has I1 learnt from the same minutes
and measured on the same held-out play beside it ("compare"), so it says whether perception helped. The header
names the perception it was made with ("perception": its id).

The file is a network file (network.py) of kind I1: the header names the inputs in order and the working
setting; tensors mean and sd scale the inputs, then layer l0 (with ReLU) and l1 give one number, the
score's logit. The engine (qcommon/ai_padawan_intent.cpp) works the inputs, the score and the working setting
out as inputs(), score_file() and combat() do; a server with sv_ai_padawanIntent writes them in its
observations file, and --check works them out again from that file's records.
"""
import argparse
import json
import sys
import time
from pathlib import Path

import numpy as np
import torch
from torch import nn

sys.path.insert(0, str(Path(__file__).resolve().parent))
import corpus        # noqa: E402
import network       # noqa: E402
import observations  # noqa: E402
import train         # noqa: E402

# in order; "near" is the nearest enemy it knows of (seen or heard): a living player, not of its team
INPUTS = (
    "near.distance",        # in 1024 units, 4 when none
    "near.there",           # 1 when there is one
    "enemies.512",          # how many known enemies within 512 units
    "near.seen", "near.heard", "near.holstered", "near.facingcos", "near.facingsin", "near.bearingcos",
    "near.velforward", "near.velright", "near.saberinflight",
    "near.closing",         # how much nearer it is than half a second ago, in 1024 units a second (0 without one then)
    "own.toward",           # own speed toward it, in 300 units a second
    "own.health", "own.armor", "own.holstered", "own.speed", "own.velforward", "own.velright", "own.onground",
    "own.weapontime", "own.chain",
    "dealt.1s", "dealt.3s",  # 1 when it dealt damage in the last 1 / 3 seconds
    "taken.1s",             # 1 when it lost health or shields in the last second
    "taken.3s",             # health and shields lost in the last 3 seconds, in hundreds, at most 3
    "since.dealt", "since.taken",   # seconds since it last dealt / took damage, in tens, at most 1
)
AHEAD_S = 3.0       # the label: deals damage within this many seconds
CATCH = 0.95        # the working setting catches this share of fight starts (on the validation part)
HOLD_S, RELEASE_S = 2.0, 1.0


def windows(x, n):
    """Sums of x over the last n steps (this one included) and over the next n (this one not)."""
    c = np.concatenate([[0.0], np.cumsum(x, dtype=np.float64)])
    i, T = np.arange(len(x)), len(x)
    return c[i + 1] - c[np.maximum(i + 1 - n, 0)], c[np.minimum(i + 1 + n, T)] - c[i + 1]


def since(flag, per_s, cap):
    """Seconds since flag was last true (cap when never, or longer ago)."""
    out, last = np.empty(len(flag), np.float32), -1e9
    for t, f in enumerate(flag):
        if f:
            last = t
        out[t] = min((t - last) / per_s, cap)
    return out


def inputs(rows, spec):
    """One player's unbroken stretch of records to (X: steps x len(INPUTS), what happened: a dict of arrays)."""
    sf, ef = spec.self_floats, spec.ent_floats
    T, per_s = len(rows), 1000.0 / spec.step
    s = rows["selffloat"].astype(np.float32)
    ent = rows["entfloat"].reshape(T, spec.slots, -1).astype(np.float32)
    e = lambda name: ent[:, :, ef.index(name)]       # noqa: E731
    foe = (rows["there"] > 0) & (e("player") > 0) & (e("dead") == 0)
    if "sameteam" in ef:
        foe &= e("sameteam") == 0
    known = foe & ((e("seen") > 0) | (e("heard") > 0))
    dist = np.where(known, e("distance"), np.inf)
    k, has = dist.argmin(1), np.isfinite(dist.min(1))
    d1 = np.where(has, dist.min(1), 4.0).astype(np.float32)
    near = ent[np.arange(T), k] * has[:, None]
    n = lambda name: near[:, ef.index(name)]         # noqa: E731
    half = int(round(per_s / 2))
    before = np.concatenate([np.full(half, 4.0, np.float32), d1[:-half]])[:T]
    had = np.concatenate([np.zeros(half, bool), has[:-half]])[:T]
    closing = np.where(has & had, (before - d1) * 2, 0.0)
    fx, fy = n("forward"), n("right")
    norm = np.sqrt(fx * fx + fy * fy) + 1e-6
    toward = np.where(has, (s[:, sf.index("velforward")] * fx + s[:, sf.index("velright")] * fy) / norm, 0.0)

    tally = rows["tally"].astype(np.float64)
    step = np.diff(tally, axis=0, prepend=tally[:1])
    ti = observations.TALLIES.index
    dealt = step[:, ti("dealt")] > 0 if (tally[:, ti("dealt")] >= 0).all() else step[:, ti("hits")] > 0
    dead = s[:, sf.index("dead")] > 0
    life = (s[:, sf.index("health")] + s[:, sf.index("armor")]) * 100
    taken = np.maximum(0, np.concatenate([[0], life[:-1] - life[1:]]))
    taken[dead] = 0
    one, three = int(round(per_s)), int(round(per_s * AHEAD_S))
    dealt1, _ = windows(dealt, one)
    dealt3, dealt_next = windows(dealt, three)
    taken1, _ = windows(taken, one)
    taken3, _ = windows(taken, three)
    _, dead_next = windows(dead, three)
    own = lambda name: s[:, sf.index(name)]          # noqa: E731
    X = np.stack([
        d1, has, (dist < 0.5).sum(1),
        n("seen"), n("heard"), n("holstered"), n("facingcos"), n("facingsin"), n("bearingcos"),
        n("velforward"), n("velright"), n("saberinflight"),
        closing, toward,
        own("health"), own("armor"), own("holstered"), own("speed"), own("velforward"), own("velright"), own("onground"),
        own("weapontime"), own("chain"),
        dealt1 > 0, dealt3 > 0, taken1 > 0, np.minimum(taken3 / 100, 3),
        since(dealt, per_s, 10) / 10, since(taken > 0, per_s, 10) / 10,
    ], 1).astype(np.float32)
    assert X.shape[1] == len(INPUTS)
    return X, {"fight": dealt_next > 0, "dealt": dealt, "hit": taken1 > 0, "calm": dealt3 == 0,
               "use": ~dead & (dead_next == 0)}


def read(paths, bots, perceive=None):
    """[(file name, minutes, [(X, what happened)])], oldest file first, and the spec they are read as. perceive(rows, spec):
    perception's numbers for a stretch, added after I1's (kind I2; only files of version 4 are read then)."""
    files = []
    for p in map(Path, paths):
        files += sorted(p.glob("*.obs")) if p.is_dir() else [p]
    files = [observations.Observations(f) for f in sorted(files, key=lambda f: f.name)]
    if not files:
        raise TooLittle("no recordings to learn when it fights from")
    spec = corpus.newest(o.spec for o in files)
    out = []
    for o in files:
        if not corpus.fits(o.spec, spec) or (perceive and o.spec.version < 4):
            print(f"  {o.path.name}: another version of what a bot sees: left out")
            continue
        parts, steps = [], 0
        for _client, rows in o.by_client().items():
            flags = int(rows["flags"][0])
            if flags & observations.FLAG_NETWORK or bool(flags & observations.FLAG_BOT) != bots:
                continue
            rows = np.array(observations.conform(rows, o.spec, spec))
            for part in train.stretches(rows, spec):
                if len(part) >= 4 * 1000 // spec.step:
                    X, w = inputs(part, spec)
                    if perceive:
                        X = np.concatenate([X, perceive(part, spec)], 1).astype(np.float32)
                    parts.append((X, w))
                    steps += len(part)
        if parts:
            out.append((o.path.name, steps * spec.step / 60000, parts))
    return out, spec


def split(files, share):
    """The files before the newest `share` of the minutes, and those."""
    total, acc = sum(m for _f, m, _p in files), 0.0
    for i in range(len(files) - 1, -1, -1):
        acc += files[i][1]
        if acc >= total * share:
            return files[:i], files[i:]
    return [], files


def stack(files=None, parts=None):
    parts = parts if parts is not None else [p for _f, _m, ps in files for p in ps]
    return parts, np.concatenate([X for X, _w in parts]), {k: np.concatenate([w[k] for _X, w in parts]) for k in parts[0][1]}


def split_parts(files, share):
    """The stretches of some files, oldest first, cut before the newest `share` of their steps."""
    parts = [p for _f, _m, ps in files for p in ps]
    total, acc = sum(len(X) for X, _w in parts), 0
    for i in range(len(parts) - 1, -1, -1):
        acc += len(parts[i][0])
        if acc >= total * share:
            return parts[:i], parts[i:]
    return [], parts


class Model(nn.Module):
    def __init__(self, mean, sd, width=32):
        super().__init__()
        self.register_buffer("mean", torch.as_tensor(mean))
        self.register_buffer("sd", torch.as_tensor(sd))
        self.l0, self.l1 = nn.Linear(len(mean), width), nn.Linear(width, 1)

    def forward(self, x):
        return self.l1(torch.relu(self.l0((x - self.mean) / self.sd)))[:, 0]

    def score(self, X):
        with torch.no_grad():
            return torch.sigmoid(self(torch.as_tensor(X))).numpy()


class Within:
    """The rule to beat: a score of 1 while a known enemy is within this many units."""
    def __init__(self, units):
        self.d = units / 1024

    def score(self, X):
        return ((X[:, INPUTS.index("near.there")] > 0) & (X[:, INPUTS.index("near.distance")] < self.d)).astype(np.float32)


def fit(X, y, epochs, Xv=None, yv=None, seed=0):
    """A model learned from X, y; with a validation part, the epoch that did best on it is kept.
    (model, epochs it took)"""
    torch.manual_seed(seed)
    rng = np.random.default_rng(seed)
    model = Model(X.mean(0), X.std(0) + 1e-3)
    opt = torch.optim.Adam(model.parameters(), lr=3e-3, weight_decay=1e-4)
    xt, yt = torch.as_tensor(X), torch.as_tensor(y.astype(np.float32))
    best, best_state, best_epoch = -1.0, None, epochs
    for epoch in range(1, epochs + 1):
        model.train()
        for b in np.array_split(rng.permutation(len(X)), max(1, len(X) // 2048)):
            opt.zero_grad()
            nn.functional.binary_cross_entropy_with_logits(model(xt[b]), yt[b]).backward()
            opt.step()
        if Xv is not None:
            model.eval()
            a = auc(yv, model.score(Xv))
            if a > best:
                best, best_epoch = a, epoch
                best_state = {k: v.clone() for k, v in model.state_dict().items()}
    if best_state is not None:
        model.load_state_dict(best_state)
    return model.eval(), best_epoch


def auc(y, p):
    y = y.astype(bool)
    n1, n0 = int(y.sum()), int((~y).sum())
    if not n1 or not n0:
        return float("nan")
    _, inv, cnt = np.unique(p, return_inverse=True, return_counts=True)
    order = np.argsort(p, kind="mergesort")
    ranks = np.empty(len(p))
    ranks[order] = np.arange(1, len(p) + 1)
    ranks = (np.bincount(inv, weights=ranks) / cnt)[inv]
    return float((ranks[y].sum() - n1 * (n1 + 1) / 2) / (n1 * n0))


def combat(p, hit, on, off, per_s):
    """The working setting over one stretch: whether combat is on at each step."""
    hold, release = int(HOLD_S * per_s), int(RELEASE_S * per_s)
    out, state, held, low = np.zeros(len(p), bool), False, 0, 0
    for t in range(len(p)):
        if p[t] >= on or hit[t]:
            if not state:
                state, held = True, 0
            low = 0
        elif state:
            low = low + 1 if p[t] < off else 0
            if held >= hold and low >= release:
                state = False
        held += 1
        out[t] = state
    return out


def measure(model, parts, on, off, per_s):
    """How the working setting does on some stretches."""
    starts = caught = 0
    leads, alarms, turns, steps, on_steps, fight_steps = [], 0, 0, 0, 0, 0
    after = int(AHEAD_S * per_s)
    for X, w in parts:
        p = model.score(X)
        c = combat(p, w["hit"], on, off, per_s)
        steps += len(c)
        on_steps += int(c.sum())
        fight_steps += int(w["fight"].sum())
        # a fight start: it deals damage after 3 s without, alive
        for t in np.nonzero(w["dealt"] & np.concatenate([[True], w["calm"][:-1]]) & w["use"])[0]:
            starts += 1
            if c[t]:
                caught += 1
                b = t
                while b > 0 and c[b - 1]:
                    b -= 1
                leads.append((t - b) / per_s)
        # each time it turns on: a false alarm when no damage is dealt while on or in the 3 s after
        edges = np.nonzero(np.diff(np.concatenate([[0], c.astype(np.int8), [0]])))[0]
        for a, b in zip(edges[::2], edges[1::2]):
            turns += 1
            if not w["dealt"][a:min(b + after, len(c))].any():
                alarms += 1
    minutes = steps / per_s / 60
    return {"minutes": round(minutes, 1), "fight_starts": starts, "caught": round(caught / max(starts, 1), 3),
            "lead_s_median": round(float(np.median(leads)), 2) if leads else None,
            "turns_on_per_min": round(turns / max(minutes, 1e-9), 2),
            "false_alarms_per_min": round(alarms / max(minutes, 1e-9), 2),
            "false_alarm_share": round(alarms / max(turns, 1), 3),
            "time_in_combat": round(on_steps / max(steps, 1), 3), "time_before_damage": round(fight_steps / max(steps, 1), 3)}


def setting(model, parts, per_s):
    """ON and OFF so that the working setting catches CATCH of the fight starts in these stretches."""
    lo, hi = 0.01, 0.99
    for _ in range(14):
        mid = (lo + hi) / 2
        if measure(model, parts, mid, mid / 2, per_s)["caught"] >= CATCH:
            lo = mid
        else:
            hi = mid
    return round(lo, 4), round(lo / 2, 4)


def to_file(model, spec, on, off, person, minutes, perception=None):
    """perception: the id of the perception (kind P1) an I2 model was made with; None for kind I1."""
    import perception_model
    net = network.Network()
    names = INPUTS + (perception_model.PERCEPTION_INPUTS if perception else ())
    net.header = {"arch": "I2" if perception else "I1", "spec": spec.hash, "inputs": " ".join(names), "on": on, "off": off,
                  "hold": HOLD_S, "release": RELEASE_S, "ahead": AHEAD_S, "person": person, "minutes": round(minutes, 1)}
    if perception:
        net.header["perception"] = perception
    f = lambda t: t.detach().float().cpu().numpy()      # noqa: E731
    net.tensors = {"mean": f(model.mean), "sd": f(model.sd), "l0.w": f(model.l0.weight), "l0.b": f(model.l0.bias),
                   "l1.w": f(model.l1.weight), "l1.b": f(model.l1.bias)}
    return net


def score_file(net, X):
    """What a kind I1 file scores these inputs, worked out in numpy as the engine would."""
    import perception_model
    t = net.tensors
    if net.header.get("inputs", "").split() not in (list(INPUTS), list(INPUTS + perception_model.PERCEPTION_INPUTS)):
        raise ValueError("the file's inputs are not these")
    h = np.maximum(t["l0.w"] @ ((X - t["mean"]) / t["sd"]).T + t["l0.b"][:, None], 0)
    return 1 / (1 + np.exp(-(t["l1.w"] @ h + t["l1.b"][:, None])[0]))


def marks(net, rows, spec):
    """Whether the working setting of an intent model (a kind I1 file, or a padawan's file with its intent part) has a
    player in combat, step by step, over an unbroken stretch of their records."""
    net = net if net.header.get("arch") in ("I1", "I2") else net.part("intent")
    X, w = inputs(rows, spec)
    if net.header.get("arch") == "I2":
        X = np.concatenate([X, perceived(net, rows, spec)], 1).astype(np.float32)
    return combat(score_file(net, X), w["hit"], float(net.header["on"]), float(net.header["off"]), 1000.0 / spec.step)


_perceivers = {}


def perceived(net, rows, spec):
    """perception_model.features of a stretch, by the perception an I2 model names (found where perception files are
    kept: the AI Padawans' networks folder, the trainer's own perception folder)."""
    import perception_model
    pid = net.header.get("perception", "")
    key = (pid, spec.hash)
    if key not in _perceivers:
        path = perception_model.find(pid, *perception_model.FOLDERS)
        if path is None:
            raise ValueError(f"the perception {pid} its intent model was made with is not here")
        device = "cuda" if torch.cuda.is_available() else "cpu"
        _perceivers[key] = (perception_model.load(path, spec, device), device)
    model, device = _perceivers[key]
    return perception_model.features(model, spec, rows, device)


def check(obs_path, net_path):
    """The engine's scores in an observations file (a server with sv_ai_padawanIntent) worked out again from its
    records with the intent file: (steps it scored, the largest difference in score, steps whose combat differs)."""
    net, obs = network.Network(net_path), observations.Observations(obs_path)
    if net.header.get("arch") != "I1":          # a padawan's file with its intent part
        net = net.part("intent")
    if "intent" not in obs.records.dtype.names:
        return 0, float("inf"), 0
    per_s = 1000.0 / obs.spec.step
    on, off = float(net.header["on"]), float(net.header["off"])
    steps, worst, differ = 0, 0.0, 0
    for _client, rows in obs.by_client().items():
        breaks = np.nonzero(np.diff(rows["time"]) > obs.spec.step * 2)[0] + 1
        for part in np.split(rows, breaks):
            if not len(part) or (part["intent"] < 0).all():
                continue
            X, w = inputs(part, obs.spec)
            p = score_file(net, X)
            c = combat(p, w["hit"], on, off, per_s)
            steps += len(part)
            worst = max(worst, float(np.abs(p - part["intent"]).max()))
            differ += int((c != (part["combat"] > 0)).sum())
    return steps, worst, differ


def main():
    if len(sys.argv) > 1 and sys.argv[1] == "--check":
        ap = argparse.ArgumentParser(description="the engine's intent scores in an observations file, worked out again")
        ap.add_argument("--check", required=True, metavar="OBS", help="an observations file the server scored")
        ap.add_argument("model", help="the intent file it scored with")
        a = ap.parse_args()
        steps, worst, differ = check(a.check, a.model)
        print(f"{steps} steps worked out again: the largest difference from the engine's score is {worst:.2g}, "
              f"combat differs in {differ}")
        sys.exit(0 if steps and worst < 1e-3 and differ == 0 else 1)
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("data", help="the game's AI Padawans' folder")
    ap.add_argument("--files", nargs="*", help="recordings (folders or .obs) to learn from; <data>/me if not given")
    ap.add_argument("--bots", action="store_true", help="learn from the bots in the recordings (a test)")
    ap.add_argument("--person", default="me", help="whose intent it is (a profile id; the file's name)")
    ap.add_argument("--out", help="where the file goes (<data>/networks)")
    ap.add_argument("--epochs", type=int, default=30)
    ap.add_argument("--perception", help="a perception file (kind P1): learns kind I2, with I1 beside it")
    args = ap.parse_args()
    data = Path(args.data)
    try:
        net, report = learn(args.files or [data / "me"], args.bots, args.person, args.epochs, perception=args.perception)
    except TooLittle as e:
        raise SystemExit(str(e))
    out = Path(args.out) if args.out else data / "networks"
    name = f"intent_{args.person}_{time.strftime('%Y%m%d_%H%M%S')}"
    net.save(out / f"{name}.jkpn")
    report["file"] = f"{name}.jkpn"
    (out / f"{name}.json").write_text(json.dumps(report, indent=1) + "\n")
    print(f"written {out / name}.jkpn (the file scores as the model: {report['file_matches_model']})")


class TooLittle(Exception):
    """Too little play to learn and measure an intent model from."""


def learn(paths, bots=False, person="me", epochs=30, say=print, perception=None):
    """A master's intent model from their recordings (folders or .obs): measured on the newest quarter of the play,
    then learned again from all of it. (the file as a network.Network of kind I1, its report). TooLittle when there
    is too little play to measure. perception: a kind P1 file: kind I2, with I1 from the same play beside it."""
    started = time.time()
    perceive, pid = None, None
    if perception:
        import perception_model
        device = "cuda" if torch.cuda.is_available() else "cpu"
        pnet = network.Network(perception)
        pid = pnet.header.get("id") or Path(perception).stem
        models = {}

        def perceive(rows, sp):
            if sp.hash not in models:
                models[sp.hash] = perception_model.load(perception, sp, device)
            return perception_model.features(models[sp.hash], sp, rows, device)
    files, spec = read(paths, bots, perceive)
    per_s = 1000.0 / spec.step
    minutes = sum(m for _f, m, _p in files)
    learnp, held = split(files, 0.25)
    fitp, valid = split_parts(learnp, 0.2)
    if not learnp or not fitp or not valid:
        raise TooLittle(f"too little play to learn when it fights from: {minutes:.1f} minutes in {len(files)} recordings")
    m = lambda parts: sum(len(X) for X, _w in parts) / per_s / 60     # noqa: E731
    say(f"intent: {minutes:.1f} minutes of play in {len(files)} files: learns from {m(fitp):.1f}, sets the working setting "
        f"on the newest {m(valid):.1f} of those, measured on {sum(mi for _f, mi, _p in held):.1f} (from {held[0][0]})")

    _p, X, w = stack(parts=fitp)
    vparts, Xv, wv = stack(parts=valid)
    hparts, Xh, wh = stack(held)
    model, epochs = fit(X[w["use"]], w["fight"][w["use"]], epochs, Xv[wv["use"]], wv["fight"][wv["use"]])
    on, off = setting(model, vparts, per_s)
    use, start = wh["use"], wh["use"] & wh["calm"]
    report = {
        "person": person, "minutes": round(minutes, 1), "files": len(files), "held_out_from": held[0][0],
        "epochs": epochs, "on": on, "off": off, "hold_s": HOLD_S, "release_s": RELEASE_S,
        "held_out": {
            "auc_fight_within_3s": round(auc(wh["fight"][use], model.score(Xh[use])), 3),
            "auc_fight_starting": round(auc(wh["fight"][start], model.score(Xh[start])), 3),
            "share_before_damage": round(float(wh["fight"][use].mean()), 3),
            "working_setting": measure(model, hparts, on, off, per_s),
            "rule_enemy_within_256": measure(Within(256), hparts, 0.5, 0.25, per_s),
        },
    }
    ws = report["held_out"]["working_setting"]
    say(f"intent: on the held-out play AUC {report['held_out']['auc_fight_within_3s']}, fight starts in combat "
        f"{ws['caught']:.0%}, {ws['false_alarms_per_min']} false alarms a minute")
    if perception:
        # I1 from the same play, measured on the same held-out minutes: whether perception helped
        n1 = len(INPUTS)
        cut = lambda parts: [(X[:, :n1], w) for X, w in parts]      # noqa: E731
        m1, _e1 = fit(X[w["use"]][:, :n1], w["fight"][w["use"]], epochs, Xv[wv["use"]][:, :n1], wv["fight"][wv["use"]])
        on1, off1 = setting(m1, cut(vparts), per_s)
        report["compare"] = {
            "I1": {"auc_fight_within_3s": round(auc(wh["fight"][use], m1.score(Xh[use][:, :n1])), 3),
                   "auc_fight_starting": round(auc(wh["fight"][start], m1.score(Xh[start][:, :n1])), 3),
                   "on": on1, "working_setting": measure(m1, cut(hparts), on1, off1, per_s)},
            "I2": {"auc_fight_within_3s": report["held_out"]["auc_fight_within_3s"],
                   "auc_fight_starting": report["held_out"]["auc_fight_starting"], "on": on, "working_setting": ws},
        }
        w1 = report["compare"]["I1"]["working_setting"]
        say(f"intent: I1 on the same play AUC {report['compare']['I1']['auc_fight_within_3s']}, fight starts in combat "
            f"{w1['caught']:.0%}, {w1['false_alarms_per_min']} false alarms a minute")

    # then learned again from all of it, as long as it took
    _p, Xa, wa = stack(files)
    final, _e = fit(Xa[wa["use"]], wa["fight"][wa["use"]], epochs)
    net = to_file(final, spec, on, off, person, minutes, pid)
    saved = network.Network()
    saved.header, saved.tensors = dict(net.header), {k: np.ascontiguousarray(v, "<f4").copy() for k, v in net.tensors.items()}
    gap = float(np.abs(score_file(saved, Xh[:2000]) - final.score(Xh[:2000])).max())
    report.update({"file_matches_model": gap < 1e-4, "seconds": round(time.time() - started)})
    return net, report


if __name__ == "__main__":
    main()
