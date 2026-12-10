"""A master's goals: what they are doing when they are not fighting, learned from their own play (kind G1).

    python trainer/goals.py <data> --intent <intent or padawan file> [--files <recordings>] [--person <id>] [--out <folder>]
    python trainer/goals.py --check <observations file> <goals or padawan file>

The intent model (intent.py) says when its master fights. Its goals model says what they are doing otherwise,
one of five, and whether they break off a fight:

  hunt    going for an enemy it knows of: one known now and still known 2 s later is 256 units nearer
  escape  getting away: an enemy within 512 units is 256 units farther 2 s later and it is moving away
  item    going for something to pick up: health or shields within 3 s
  roam    moving about with none of those
  idle    nearly still (under 60 units a second over the next 2 s), but not away from the keys (nothing
          pressed, no turning, no moving for 5 s either side: such steps teach nothing)

hunt, item, roam and idle are learned from the calm steps (no damage dealt or taken in the last 3 s): which
the master did. Escape is learned twice: out of combat as one of the five, and in combat (the intent model's
working setting has it in combat) as whether it breaks off. A step's inputs are the intent model's (INPUTS of
intent.py) and what it sees to pick up and how long since it knew of an enemy (GOAL_INPUTS).

The working setting turns the model's numbers into one goal a step, the same in the engine
(qcommon/ai_padawan_goals.cpp): in combat it escapes when its escape score is at least escape_on, else it
fights; out of combat the goal with the highest number plus its bias. A goal is held at least HOLD_S, unless
combat begins. The biases are set so that it chooses each goal as often as its master did, and escape_on
so that it breaks off fights as often: at the moments most like theirs.

The AI Padawan's navigation specialist plays hunt, escape, item and roam (with a target the engine works
out: ai_padawan_goals.cpp), its copy idle, its combat specialist combat.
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
import intent        # noqa: E402
import network       # noqa: E402
import observations  # noqa: E402

GOALS = ("hunt", "escape", "item", "roam", "idle")       # the engine's PG_HUNT .. PG_IDLE
HUNT, ESCAPE, ITEM, ROAM, IDLE = range(5)
COMBAT = 5                                              # the goal a step has in combat when it does not escape
NONE = -1
EXTRA = ("item.distance", "item.there", "item.bearingcos", "item.bearingsin", "items", "since.known")
GOAL_INPUTS = intent.INPUTS + EXTRA
ET_ITEM = 2
HOLD_S = 1.5
NEAR, AWAY = 0.25, 0.5          # 256 units nearer (hunt), an enemy within 512 (escape), in 1024s
STILL = 60.0                    # units a second
PICKUP = 5.0                    # health and shields gained, a pickup
AWAY_S = 5.0                    # nothing done this long either side: away from the keys


def future(x, n, fill):
    return np.concatenate([x[n:], np.full(min(n, len(x)), fill, x.dtype)])[:len(x)]


def past(x, n, fill):
    return np.concatenate([np.full(min(n, len(x)), fill, x.dtype), x[:-n] if n else x])[:len(x)]


def extra_inputs(rows, spec, X):
    """EXTRA for an unbroken stretch: the nearest thing to pick up it sees, and seconds since it knew of an enemy."""
    T, per_s = len(rows), 1000.0 / spec.step
    ef = spec.ent_floats
    ent = np.asarray(rows["entfloat"], np.float32).reshape(T, spec.slots, -1)
    cats = [n for n, _t in spec.ent_cats]
    etype = np.asarray(rows["entcat"]).reshape(T, spec.slots, -1)[:, :, cats.index("etype")]
    item = (np.asarray(rows["there"]) > 0) & (etype == ET_ITEM)
    dist = np.where(item, ent[:, :, ef.index("distance")], np.inf)
    k = dist.argmin(1)
    has = np.isfinite(dist.min(1))
    at = lambda name: np.where(has, ent[np.arange(T), k, ef.index(name)], 0.0)    # noqa: E731
    known = X[:, intent.INPUTS.index("near.there")] > 0
    return np.stack([np.where(has, dist.min(1), 4.0), has, at("bearingcos"), at("bearingsin"), item.sum(1),
                     intent.since(known, per_s, 10) / 10], 1).astype(np.float32)


def labels(rows, spec, X, w):
    """The goal its master had at each step (NONE where it had none of the five: in a fight, dead), and whether it was
    escaping."""
    T, per_s = len(rows), 1000.0 / spec.step
    two, three = int(round(2 * per_s)), int(round(3 * per_s))
    s = np.asarray(rows["selffloat"], np.float32)
    sf = spec.self_floats
    I = intent.INPUTS.index
    d, has = X[:, I("near.distance")], X[:, I("near.there")] > 0
    calm = (X[:, I("dealt.3s")] == 0) & (X[:, I("taken.3s")] == 0)
    dead = s[:, sf.index("dead")] > 0
    alive = ~dead & ~future(dead, two, True)
    d2, has2 = future(d, two, 4.0), future(has, two, False)
    toward = X[:, I("own.toward")]
    ahead = np.convolve(toward, np.ones(two) / two, "full")[two - 1:][:T]
    hunt = calm & has & has2 & (d - d2 >= NEAR) & alive
    escape = has & (d < AWAY) & has2 & (d2 - d >= NEAR) & (future(ahead, 1, 0.0) < 0) & alive
    life = (s[:, sf.index("health")] + s[:, sf.index("armor")]) * 100
    gain = np.concatenate([[0.0], life[1:] - life[:-1]])
    pickup = (gain >= PICKUP) & ~dead & ~past(dead, 1, False)
    _, pick_next = intent.windows(pickup.astype(np.float32), three)
    item = calm & (pick_next > 0) & alive
    vf, vr = s[:, sf.index("velforward")] * 300, s[:, sf.index("velright")] * 300
    speed = np.sqrt(vf * vf + vr * vr)
    still = future(np.convolve(speed, np.ones(two) / two, "full")[two - 1:][:T], 1, 0.0) < STILL
    goal = np.full(T, NONE, np.int64)
    ok = calm & alive & ~away(rows, speed, per_s)
    goal[ok] = ROAM
    goal[ok & still] = IDLE
    goal[hunt] = HUNT
    goal[item] = ITEM
    goal[escape & calm] = ESCAPE
    return goal, escape


def away(rows, speed, per_s):
    """Steps of a player away from their keys: nothing pressed, no turning and no moving within AWAY_S either side
    (they have no goal to learn)."""
    turn = np.abs(np.asarray(rows["turn"], np.float32)).sum(1)
    pressed = np.asarray(rows["button"]).reshape(len(rows), -1).sum(1) > 0
    active = (pressed | (turn > 0.5) | (speed > 30)).astype(np.float32)
    n = int(round(AWAY_S * per_s))
    before, after = intent.windows(active, n)
    return (before + after) == 0


def read(paths, bots, intent_net):
    """[(file, minutes, [(X, goal, escape, combat)])] of the recordings, and their spec: combat is the intent model's
    working setting on them, as the engine has it."""
    files, spec = intent.read(paths, bots)
    rows_of = {}
    for p in map(Path, paths):
        for f in (sorted(p.glob("*.obs")) if p.is_dir() else [p]):
            rows_of[f.name] = f
    out = []
    for name, minutes, _parts in files:
        o = observations.Observations(rows_of[name])
        parts = []
        for _client, rows in o.by_client().items():
            flags = int(rows["flags"][0])
            if flags & observations.FLAG_NETWORK or bool(flags & observations.FLAG_BOT) != bots:
                continue
            rows = np.array(observations.conform(rows, o.spec, spec))
            for part in intent.train.stretches(rows, spec):
                if len(part) < 4 * 1000 // spec.step:
                    continue
                X, w = intent.inputs(part, spec)
                goal, esc = labels(part, spec, X, w)
                c = intent.marks(intent_net, part, spec)
                parts.append((np.concatenate([X, extra_inputs(part, spec, X)], 1), goal, esc, c))
        if parts:
            out.append((name, minutes, parts))
    return out, spec


class Model(nn.Module):
    def __init__(self, mean, sd, width=48):
        super().__init__()
        self.register_buffer("mean", torch.as_tensor(mean))
        self.register_buffer("sd", torch.as_tensor(sd))
        self.l0, self.l1 = nn.Linear(len(GOAL_INPUTS), width), nn.Linear(width, len(GOALS) + 1)

    def forward(self, x):
        return self.l1(torch.relu(self.l0((x - self.mean) / self.sd)))

    def numbers(self, X):
        """(the five goals' numbers, the escape score) for inputs X"""
        with torch.no_grad():
            out = self(torch.as_tensor(X)).numpy()
        return out[:, :len(GOALS)], 1 / (1 + np.exp(-out[:, len(GOALS)]))


def stacked(parts):
    return (np.concatenate([p[0] for p in parts]), np.concatenate([p[1] for p in parts]),
            np.concatenate([p[2] for p in parts]), np.concatenate([p[3] for p in parts]))


def fit(parts, epochs, valid=None, seed=0):
    torch.manual_seed(seed)
    rng = np.random.default_rng(seed)
    X, g, e, c = stacked(parts)
    model = Model(X.mean(0), X.std(0) + 1e-3)
    opt = torch.optim.Adam(model.parameters(), lr=3e-3, weight_decay=1e-4)
    xt = torch.as_tensor(X)
    gt = torch.as_tensor(np.maximum(g, 0))
    gm = torch.as_tensor((g >= 0).astype(np.float32))
    et = torch.as_tensor(e.astype(np.float32))
    em = torch.as_tensor(c.astype(np.float32))
    # each goal weighed by how rare it is (at most 20 times), so the rare ones are learned at all
    share = np.bincount(g[g >= 0], minlength=len(GOALS)) / max((g >= 0).sum(), 1)
    weight = torch.as_tensor(np.minimum(1 / np.maximum(share, 1e-3) / len(GOALS), 20).astype(np.float32))
    best, best_state, best_epoch = -1.0, None, epochs
    for epoch in range(1, epochs + 1):
        model.train()
        for b in np.array_split(rng.permutation(len(X)), max(1, len(X) // 2048)):
            opt.zero_grad()
            out = model(xt[b])
            ce = nn.functional.cross_entropy(out[:, :len(GOALS)], gt[b], weight=weight, reduction="none")
            loss = (ce * gm[b]).sum() / gm[b].sum().clamp(min=1)
            bce = nn.functional.binary_cross_entropy_with_logits(out[:, len(GOALS)], et[b], reduction="none")
            loss = loss + (bce * em[b]).sum() / em[b].sum().clamp(min=1)
            loss.backward()
            opt.step()
        if valid is not None:
            model.eval()
            a = aucs(model, valid)["mean"]
            if a > best:
                best, best_epoch = a, epoch
                best_state = {k: v.clone() for k, v in model.state_dict().items()}
    if best_state is not None:
        model.load_state_dict(best_state)
    return model.eval(), best_epoch


def aucs(model, parts):
    X, g, e, c = stacked(parts)
    G, E = model.numbers(X)
    out = {}
    calm = g >= 0
    p = np.exp(G - G.max(1, keepdims=True))
    p /= p.sum(1, keepdims=True)
    for k, name in enumerate(GOALS):
        out[name] = round(intent.auc(g[calm] == k, p[calm, k]), 3)
    out["escape_in_combat"] = round(intent.auc(e[c], E[c]), 3) if c.any() else float("nan")
    vals = [v for v in out.values() if v == v]
    out["mean"] = round(float(np.mean(vals)), 3) if vals else 0.0
    return out


def choose(G, E, combat, bias, escape_on, hold):
    """The working setting over one stretch: the goal at each step (COMBAT in combat without escaping)."""
    cand = np.argmax(G + bias, 1)
    esc = E >= escape_on
    out = np.empty(len(G), np.int64)
    goal, held = NONE, 0
    for t in range(len(G)):
        if combat[t]:
            new = ESCAPE if (goal == ESCAPE and held < hold) or esc[t] else COMBAT
        else:
            c = int(cand[t])
            new = goal if 0 <= goal < len(GOALS) and goal != c and held < hold else c
        if new != goal:
            goal, held = new, 0
        held += 1
        out[t] = goal
    return out


def shares(numbers, parts, bias, escape_on, hold):
    """Of the calm steps out of combat, the share it chooses each goal; of the steps in combat, the share it escapes."""
    got, n, esc, cn = np.zeros(len(GOALS)), 0, 0, 0
    for (G, E), (_X, g, _e, c) in zip(numbers, parts):
        k = choose(G, E, c, bias, escape_on, hold)
        calm = (g >= 0) & ~c
        got += np.bincount(k[calm], minlength=COMBAT + 1)[:len(GOALS)]
        n += int(calm.sum())
        esc += int((k[c] == ESCAPE).sum())
        cn += int(c.sum())
    return got / max(n, 1), esc / max(cn, 1)


def calibrate(model, parts, hold):
    """The biases and escape_on that make the working setting (its hold too) choose each goal as often as its master
    did on these stretches, and break off fights as often."""
    X, g, e, c = stacked(parts)
    G, E = model.numbers(X)
    calm = (g >= 0) & ~c
    want = np.bincount(g[calm], minlength=len(GOALS)) / max(calm.sum(), 1)
    bias = np.zeros(len(GOALS), np.float32)
    for _ in range(200):
        got = np.bincount(np.argmax(G[calm] + bias, 1), minlength=len(GOALS)) / max(calm.sum(), 1)
        bias += (0.5 * np.log((want + 1e-4) / (got + 1e-4))).astype(np.float32)
    want_esc = float(e[c].mean()) if c.any() else 0.0
    numbers = [model.numbers(p[0]) for p in parts]
    lo, hi = 0.0, 1.0
    for _ in range(16):
        mid = (lo + hi) / 2
        if shares(numbers, parts, bias, mid, hold)[1] > want_esc:
            lo = mid
        else:
            hi = mid
    escape_on = hi
    for _ in range(12):
        got, _esc = shares(numbers, parts, bias, escape_on, hold)
        bias += (0.5 * np.log((want + 1e-4) / (got + 1e-4))).astype(np.float32)
    return np.round(bias, 4).astype(np.float32), round(min(max(escape_on, 1e-4), 1.0), 4)


def measure(model, parts, bias, escape_on, hold):
    """How the working setting does on some stretches: shares chosen against the master's, agreement."""
    chosen, wanted, esc_c, esc_w, csteps = [], [], 0, 0, 0
    for X, g, e, c in parts:
        G, E = model.numbers(X)
        k = choose(G, E, c, bias, escape_on, hold)
        calm = (g >= 0) & ~c
        chosen.append(k[calm])
        wanted.append(g[calm])
        csteps += int(c.sum())
        esc_c += int((k[c] == ESCAPE).sum())
        esc_w += int(e[c].sum())
    ch, wa = np.concatenate(chosen), np.concatenate(wanted)
    n = max(len(wa), 1)
    common = int(np.bincount(wa, minlength=len(GOALS)).argmax()) if len(wa) else 0
    return {"calm_steps": len(wa),
            "theirs": {name: round(float((wa == k).sum() / n), 3) for k, name in enumerate(GOALS)},
            "chosen": {name: round(float((ch == k).sum() / n), 3) for k, name in enumerate(GOALS)},
            "agrees": round(float((ch == wa).mean()) if len(wa) else 0.0, 3),
            "agrees_most_common_rule": round(float((wa == common).mean()) if len(wa) else 0.0, 3),
            "breaks_off_fights": {"theirs": round(esc_w / max(csteps, 1), 3), "chosen": round(esc_c / max(csteps, 1), 3)}}


def to_file(model, spec, bias, escape_on, person, minutes):
    net = network.Network()
    net.header = {"arch": "G1", "spec": spec.hash, "inputs": " ".join(GOAL_INPUTS), "goals": " ".join(GOALS),
                  "bias": " ".join(f"{b:.4f}" for b in bias), "escape_on": escape_on, "hold": HOLD_S,
                  "person": person, "minutes": round(minutes, 1)}
    f = lambda t: np.ascontiguousarray(t.detach().float().cpu().numpy(), "<f4")     # noqa: E731
    net.tensors = {"mean": f(model.mean), "sd": f(model.sd), "l0.w": f(model.l0.weight), "l0.b": f(model.l0.bias),
                   "l1.w": f(model.l1.weight), "l1.b": f(model.l1.bias)}
    return net


def numbers_file(net, X):
    """What a kind G1 file gives these inputs, in numpy as the engine works it out: (goals' numbers, escape score)."""
    t = net.tensors
    if net.header.get("inputs", "").split() != list(GOAL_INPUTS):
        raise ValueError("the file's inputs are not these")
    h = np.maximum(t["l0.w"] @ ((X - t["mean"]) / t["sd"]).T + t["l0.b"][:, None], 0)
    out = (t["l1.w"] @ h + t["l1.b"][:, None]).T
    return out[:, :len(GOALS)], 1 / (1 + np.exp(-out[:, len(GOALS)]))


def setting_of(net):
    h = net.header
    return (np.array([float(v) for v in str(h["bias"]).split()], np.float32), float(h["escape_on"]),
            int(float(h["hold"]) * 1000 / 50 + 0.5))


def check(obs_path, net_path):
    """The engine's goals in an observations file worked out again from its records with the goals file and the
    recorded combat: (steps, steps whose goal differs, the first that differs)."""
    net, obs = network.Network(net_path), observations.Observations(obs_path)
    if net.header.get("arch") != "G1":
        net = net.part("goals")
    if "goal" not in obs.records.dtype.names:
        return 0, 0, None
    bias, escape_on, hold = setting_of(net)
    steps, differ, first = 0, 0, None
    for client, rows in obs.by_client().items():
        breaks = np.nonzero(np.diff(rows["time"]) > obs.spec.step * 2)[0] + 1
        for part in np.split(rows, breaks):
            if not len(part) or (part["goal"] < 0).all():
                continue
            X, _w = intent.inputs(part, obs.spec)
            X = np.concatenate([X, extra_inputs(part, obs.spec, X)], 1)
            G, E = numbers_file(net, X)
            k = choose(G, E, part["combat"] > 0, bias, escape_on, hold)
            steps += len(part)
            bad = np.nonzero(k != part["goal"])[0]
            differ += len(bad)
            if len(bad) and first is None:
                first = (client, int(part["time"][bad[0]]), int(k[bad[0]]), int(part["goal"][bad[0]]))
    return steps, differ, first


def learn(paths, intent_net, bots=False, person="me", epochs=30, say=print):
    """A master's goals model from their recordings, measured on the newest quarter, then learned again from all of
    it: (the file as a network.Network of kind G1, its report). intent.TooLittle when there is too little play."""
    started = time.time()
    if isinstance(intent_net, (str, Path)):
        intent_net = network.Network(intent_net)
    files, spec = read(paths, bots, intent_net)
    per_s = 1000.0 / spec.step
    hold = int(HOLD_S * per_s + 0.5)
    minutes = sum(m for _f, m, _p in files)
    learnp, held = intent.split(files, 0.25)
    parts = [p for _f, _m, ps in learnp for p in ps]
    cut = int(len(parts) * 0.8)
    fitp, valid = parts[:cut], parts[cut:]
    if not fitp or not valid or not held:
        raise intent.TooLittle(f"too little play to learn its goals from: {minutes:.1f} minutes in {len(files)} recordings")
    hparts = [p for _f, _m, ps in held for p in ps]
    model, epochs = fit(fitp, epochs, valid)
    bias, escape_on = calibrate(model, valid, hold)
    report = {"person": person, "minutes": round(minutes, 1), "files": len(files), "held_out_from": held[0][0],
              "epochs": epochs, "goals": list(GOALS), "hold_s": HOLD_S,
              "held_out": {"auc": aucs(model, hparts), "working_setting": measure(model, hparts, bias, escape_on, hold)}}
    ws = report["held_out"]["working_setting"]
    say(f"goals: on the held-out play AUC {report['held_out']['auc']['mean']} (per goal "
        f"{', '.join(f'{g} {report['held_out']['auc'][g]}' for g in GOALS)}); its choice agrees with its master's "
        f"{ws['agrees']:.0%} of calm steps (always the commonest: {ws['agrees_most_common_rule']:.0%})")
    allp = [p for _f, _m, ps in files for p in ps]
    final, _e = fit(allp, epochs)
    bias, escape_on = calibrate(final, allp, hold)
    net = to_file(final, spec, bias, escape_on, person, minutes)
    X = stacked(hparts)[0][:2000]
    G1, E1 = numbers_file(net, X)
    G2, E2 = final.numbers(X)
    gap = float(max(np.abs(G1 - G2).max(), np.abs(E1 - E2).max()))
    report.update({"bias": [float(b) for b in bias], "escape_on": escape_on, "file_matches_model": gap < 1e-4,
                   "seconds": round(time.time() - started)})
    return net, report


def main():
    if len(sys.argv) > 1 and sys.argv[1] == "--check":
        ap = argparse.ArgumentParser(description="the engine's goals in an observations file, worked out again")
        ap.add_argument("--check", required=True, metavar="OBS")
        ap.add_argument("model")
        a = ap.parse_args()
        steps, differ, first = check(a.check, a.model)
        print(f"{steps} steps worked out again: the goal differs in {differ}" + (f" (first: {first})" if first else ""))
        sys.exit(0 if steps and differ <= steps // 1000 else 1)
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("data", help="the game's AI Padawans' folder")
    ap.add_argument("--intent", required=True, help="the intent model (or a padawan's file with one) whose combat it uses")
    ap.add_argument("--files", nargs="*", help="recordings (folders or .obs); <data>/me if not given")
    ap.add_argument("--bots", action="store_true", help="learn from the bots in the recordings (a test)")
    ap.add_argument("--person", default="me")
    ap.add_argument("--out", help="where the file goes (<data>/networks)")
    ap.add_argument("--epochs", type=int, default=30)
    args = ap.parse_args()
    data = Path(args.data)
    try:
        net, report = learn(args.files or [data / "me"], args.intent, args.bots, args.person, args.epochs)
    except intent.TooLittle as e:
        raise SystemExit(str(e))
    out = Path(args.out) if args.out else data / "networks"
    name = f"goals_{args.person}_{time.strftime('%Y%m%d_%H%M%S')}"
    net.save(out / f"{name}.jkpn")
    report["file"] = f"{name}.jkpn"
    (out / f"{name}.json").write_text(json.dumps(report, indent=1) + "\n")
    print(f"written {out / name}.jkpn (the file gives the model's numbers: {report['file_matches_model']})")


if __name__ == "__main__":
    main()
