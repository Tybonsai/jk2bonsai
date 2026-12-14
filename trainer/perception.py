"""Perception (docs/ai-padawan.md, "Version 4: perception every network shares"): what every padawan of
version 4 understands of the players round it. This first part is step 1 of that plan, offline: from
recordings there are, how well each player's next half second and the threat to the observer are
predicted, and whether a memory of each player helps.

    python trainer/perception.py probe <folder or .obs> [...] [--observers own|all] [--epochs 8] [--out <file.json>]
    python trainer/perception.py reobserve <folder or .obs> [...] --out <folder> [--engine <jk2bonsai.exe>] [--basepath <game>]

    python trainer/perception.py gather --out <folder> [--maps *routes|a,b] [--games 2] [--minutes 4] [--servers 6]
                                         [--nets <network.jkpn> ...]

gather plays fast games without a window on every map with bot routes (the game's own bots of every kind and
skill, and AI Padawans of the networks given) and records every player of them in version 4 into <out>/gather.
reobserve makes recordings of version 3 version 4: the game's dedicated server loads each one's map and traces the
depth view again for every step from the player's place, facing and pitch (ai_padawan_reobserve), into --out.

A recording holds, for every step of an observer, the players round it in slots ordered by distance,
and since 2026-12-09 who each slot is (`who`, a client number) and the damage each did to it
(`hitby`). Here one sequence is one player as one observer saw it through a game (from the step it
was first there to the game's end; steps it was not there are kept, marked absent). Its labels come
from the steps that follow, not from anyone's presses, so a player's own recordings teach it too:

    closes, backs    it moves toward the observer / away from it in the next half second (100 units a second)
    attack           it starts a saber attack in the next half second (not attacking now)
    block            it parries or knocks a blow away in the next half second (its animation)
    jump             it leaves the ground upward in the next half second (on the ground now)
    force            a Force power of its becomes active in the next half second
    threat1, threat3 it damages the observer within 1 s / 3 s

Three models, measured on the same held-out steps: the last quarter of each game, after a gap (--split
tail), or the newest quarter of the files whole (--split files: players met from the start, so both early and late):
    now      what is seen of that player this step (and the observer's own state)
    recent   the same, this step and 0.25, 0.5 and 1 s before
    memory   a recurrent memory (a GRU of 64) of that player over the whole game so far, and this step
The scores are areas under the ROC curve (0.5 chance, 1 perfect), on all held-out steps and split by
how long the observer had known that player: early (under 60 s) and late (over 180 s).
"""
import argparse
import json
import shutil
import struct
import subprocess
import sys
import time
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import observations  # noqa: E402

AHEAD = 10                                  # steps in "the next half second"
LAGS = (5, 10, 20)                          # the recent model's earlier steps
GAME_GAP_MS = 30000                         # a gap longer than this starts another game
HOLD_OUT = 0.25                             # the last quarter of each game is measured
GAP = 60                                    # steps left out between the learnt and the measured part
EARLY_S, LATE_S = 60, 180
LABELS = ("closes", "backs", "attack", "block", "jump", "force", "threat1", "threat3")
ATTACK = set(range(4, 25)) | set(range(32, 74))         # saber moves: attacks, their starts and chains (bg_public.h)
PARRY_ANIMS = (523, 533)                    # torso animations: parries and knock-aways (BOTH_P1_S1_*, BOTH_K1_S1_*, anims.h);
                                            # another player's saber move never shows a block, its animation does
CATS = (("sabermove", 256, 16), ("torsoanim", 2048, 16), ("legsanim", 2048, 16), ("stance", 8, 4), ("weapon", 32, 4))


def games(rows, step):
    """An observer's rows cut into games (a long gap, or time going back)."""
    t = rows["time"].astype(np.int64)
    cut = np.nonzero((np.diff(t) > GAME_GAP_MS) | (np.diff(t) < 0))[0] + 1
    return [g for g in np.split(rows, cut) if len(g) >= 400]


def sequences(o, observers):
    """[(floats [T, F], cats [T, C], labels [T, L], valid [T, L], known [T] in steps, file name)] for one file."""
    spec = o.spec
    ef = {n: i for i, n in enumerate(spec.ent_floats)}
    ec = {n: i for i, (n, _t) in enumerate(spec.ent_cats)}
    sf = {n: i for i, n in enumerate(spec.self_floats)}
    E, S, slots = len(spec.ent_floats), len(spec.self_floats), spec.slots
    powers = [ef[f"poweractive{i}"] for i in range(18) if f"poweractive{i}" in ef]
    out = []
    for _client, rows in o.by_client().items():
        flags = int(rows["flags"][0])
        if observers == "own" and not flags & observations.FLAG_OWN:
            continue
        if flags & observations.FLAG_NETWORK and observers == "own":
            continue
        for g in games(rows, spec.step):
            T = len(g)
            entf = np.asarray(g["entfloat"], np.float32).reshape(T, slots, E)
            entc = np.asarray(g["entcat"]).reshape(T, slots, len(spec.ent_cats))
            who = np.asarray(g["who"])
            hitby = np.asarray(g["hitby"])
            selff = np.asarray(g["selffloat"], np.float32)
            isplayer = (entf[:, :, ef["player"]] > 0.5) & (who >= 0) & (who < 32) & (np.asarray(g["there"]) > 0)
            for w in np.unique(who[isplayer]):
                slot_of = np.full(T, -1)
                tt, kk = np.nonzero(isplayer & (who == w))
                slot_of[tt] = kk
                first = int(tt.min())
                idx = np.arange(first, T)
                s = slot_of[idx]
                here = s >= 0
                n = len(idx)
                x = np.zeros((n, E + S + 2), np.float32)
                c = np.zeros((n, len(CATS)), np.int64)
                x[here, :E] = entf[idx[here], s[here]]
                x[:, E:E + S] = selff[idx]
                x[:, E + S] = here
                # steps since it was last there, in seconds, at most 10
                last, since = -10 ** 9, np.zeros(n, np.float32)
                for i in range(n):
                    if here[i]:
                        last = i
                    since[i] = min((i - last) * spec.step / 1000.0, 10.0)
                x[:, E + S + 1] = since
                for j, (name, _size, _d) in enumerate(CATS):
                    c[here, j] = entc[idx[here], s[here], ec[name]]
                seen = here & (x[:, ef["seen"]] > 0.5)
                # its own movement toward the observer: its velocity (relative, in the observer's frame) plus the observer's
                fwd, rgt = x[:, ef["forward"]] * 1024, x[:, ef["right"]] * 1024
                vf = (x[:, ef["velforward"]] + selff[idx, sf["velforward"]]) * 300
                vr = (x[:, ef["velright"]] + selff[idx, sf["velright"]]) * 300
                dist = np.maximum(np.hypot(fwd, rgt), 1.0)
                closing = -(fwd * vf + rgt * vr) / dist
                vup = (x[:, ef["velup"]] + selff[idx, sf["velup"]]) * 300
                move = c[:, 0]
                attacking = np.isin(move, list(ATTACK))
                blocking = (c[:, 1] >= PARRY_ANIMS[0]) & (c[:, 1] <= PARRY_ANIMS[1])
                onground = x[:, ef["onground"]] > 0.5
                active = x[:, powers] > 0.5 if powers else np.zeros((n, 1), bool)
                # damage this player did to the observer at each step
                hurt = np.zeros(n, bool)
                hb = hitby[idx]
                wh = who[idx]
                hurt[:] = ((wh == w) & (hb > 0)).any(axis=1)
                lab = np.zeros((n, len(LABELS)), np.float32)
                val = np.zeros((n, len(LABELS)), bool)
                for i in range(n - 1):
                    j = slice(i + 1, min(n, i + 1 + AHEAD))
                    sj = seen[j]
                    full = i + AHEAD < n
                    if seen[i] and full and sj.sum() >= AHEAD // 2:
                        cl = closing[j][sj].mean()
                        lab[i, 0], lab[i, 1] = cl > 100, cl < -100
                        val[i, 0] = val[i, 1] = True
                        if not attacking[i]:
                            lab[i, 2], val[i, 2] = attacking[j][sj].any(), True
                        lab[i, 3], val[i, 3] = blocking[j][sj].any(), True
                        if onground[i]:
                            lab[i, 4], val[i, 4] = ((~onground[j]) & (vup[j] > 180))[sj].any(), True
                        newp = active[j][sj] & ~active[i]
                        lab[i, 5], val[i, 5] = newp.any(), True
                    if here[i] and i + 20 < n:
                        lab[i, 6], val[i, 6] = hurt[i + 1:i + 21].any(), True
                    if here[i] and i + 60 < n:
                        lab[i, 7], val[i, 7] = hurt[i + 1:i + 61].any(), True
                known = np.arange(n, dtype=np.int64)
                out.append((x, c, lab, val, known, o.path.name))
    return out


def read(paths, observers):
    files = []
    for p in map(Path, paths):
        files += sorted(p.rglob("*.obs")) if p.is_dir() else [p]
    seqs, minutes = [], 0.0
    for f in files:
        try:
            o = observations.Observations(f)
        except Exception as e:                  # a file cut off badly, another version of the file
            print(f"  {f.name}: not read ({e})")
            continue
        if not len(o.records) or "who" not in o.records.dtype.names or o.spec.version < 3:
            continue
        got = sequences(o, observers)
        seqs += got
        minutes += sum(len(s[0]) for s in got) * o.spec.step / 60000
    return seqs, minutes


def split(seqs, how="tail"):
    """Each sequence's steps marked learnt and measured (the gap between is neither)."""
    out = []
    if how == "files":
        names = sorted({s[5] for s in seqs})
        steps = {n: sum(len(s[0]) for s in seqs if s[5] == n) for n in names}
        held, acc = set(), 0
        for n in reversed(names):
            if acc >= HOLD_OUT * sum(steps.values()):
                break
            held.add(n)
            acc += steps[n]
        for x, *_r, name in seqs:
            out.append((np.full(len(x), name not in held), np.full(len(x), name in held)))
        return out
    for x, c, lab, val, known, name in seqs:
        n = len(x)
        cut = int(n * (1 - HOLD_OUT))
        learn = np.zeros(n, bool)
        learn[:max(0, cut - GAP)] = True
        measure = np.zeros(n, bool)
        measure[cut:] = True
        out.append((learn, measure))
    return out


def lagged(x):
    """This step and LAGS steps before, side by side (zeros before the start)."""
    parts = [x]
    for k in LAGS:
        y = np.zeros_like(x)
        y[k:] = x[:-k]
        parts.append(y)
    return np.concatenate(parts, axis=1)


def probe(paths, observers="own", epochs=8, seed=0, how="tail", say=print):
    import torch
    import torch.nn as nn

    t0 = time.time()
    seqs, minutes = read(paths, observers)
    if not seqs:
        raise SystemExit("no recordings that say who each player is (since 2026-12-09)")
    marks = split(seqs, how)
    F = seqs[0][0].shape[1]
    allx = np.concatenate([s[0][m[0]] for s, m in zip(seqs, marks)])
    mean, sd = allx.mean(axis=0), allx.std(axis=0) + 1e-3
    say(f"{len(seqs)} players seen, {minutes:.0f} minutes of their sequences, {F} numbers a step; read in {time.time() - t0:.0f} s")
    dev = torch.device("cuda" if torch.cuda.is_available() else "cpu")
    torch.manual_seed(seed)
    np.random.seed(seed)
    L = len(LABELS)

    class Cats(nn.Module):
        def __init__(self):
            super().__init__()
            self.tables = nn.ModuleList(nn.Embedding(size, d) for _n, size, d in CATS)
            self.width = sum(d for _n, _s, d in CATS)

        def forward(self, c):
            return torch.cat([t(c[..., j]) for j, t in enumerate(self.tables)], dim=-1)

    class Flat(nn.Module):
        """now (lags 0) or recent (lags 3): one step's numbers, or with earlier ones, through two layers."""
        def __init__(self, k):
            super().__init__()
            self.cats = Cats()
            self.k = k
            w = (F + self.cats.width) * (k + 1)
            self.net = nn.Sequential(nn.Linear(w, 128), nn.ReLU(), nn.Linear(128, 128), nn.ReLU(), nn.Linear(128, L))

        def forward(self, x, c):                # x [B, T, F*(k+1)], c [B, T, C*(k+1)]
            C = len(CATS)
            e = torch.cat([self.cats(c[..., i * C:(i + 1) * C]) for i in range(self.k + 1)], dim=-1)
            return self.net(torch.cat([x, e], dim=-1))

    class Memory(nn.Module):
        def __init__(self):
            super().__init__()
            self.cats = Cats()
            w = F + self.cats.width
            self.enc = nn.Sequential(nn.Linear(w, 128), nn.ReLU())
            self.gru = nn.GRU(128, 64, batch_first=True)
            self.head = nn.Sequential(nn.Linear(128 + 64, 128), nn.ReLU(), nn.Linear(128, L))

        def forward(self, x, c, h=None):
            z = self.enc(torch.cat([x, self.cats(c)], dim=-1))
            m, h = self.gru(z, h)
            return self.head(torch.cat([z, m], dim=-1)), h

    def tensors(kind):
        """Per sequence: (x, c) as that model takes them, normalised."""
        out = []
        for x, c, *_rest in seqs:
            xn = (x - mean) / sd
            if kind == "recent":
                xn, c = lagged(xn), lagged(c)
            out.append((xn.astype(np.float32), c.astype(np.int64)))
        return out

    vv =np.concatenate([s[3][m[0]] for s, m in zip(seqs, marks)])
    ll = np.concatenate([s[2][m[0]] for s, m in zip(seqs, marks)])
    rate = (ll * vv).sum(axis=0) / np.maximum(vv.sum(axis=0), 1)
    weight = torch.tensor(np.clip((1 - rate) / np.maximum(rate, 1e-3), 1, 30), dtype=torch.float32, device=dev)

    CHUNK, BATCH = 200, 32
    order = sorted(range(len(seqs)), key=lambda i: len(seqs[i][0]))
    batches = [order[i:i + BATCH] for i in range(0, len(order), BATCH)]

    def padded(ids, data, which):
        T = max(len(seqs[i][0]) for i in ids)
        X = np.zeros((len(ids), T, data[ids[0]][0].shape[1]), np.float32)
        C = np.zeros((len(ids), T, data[ids[0]][1].shape[1]), np.int64)
        Y = np.zeros((len(ids), T, L), np.float32)
        V = np.zeros((len(ids), T, L), bool)
        for b, i in enumerate(ids):
            n = len(seqs[i][0])
            X[b, :n], C[b, :n] = data[i]
            Y[b, :n] = seqs[i][2]
            V[b, :n] = seqs[i][3] & (marks[i][0] if which == "learn" else marks[i][1])[:, None]
        return X, C, Y, V

    def run(model, kind, train):
        data = tensors(kind)
        lossf = nn.BCEWithLogitsLoss(reduction="none", pos_weight=weight)
        opt = torch.optim.Adam(model.parameters(), lr=1e-3) if train else None
        model.train(train)
        preds = [None] * len(seqs)
        for ids in batches:
            X, C, Y, V = padded(ids, data, "learn" if train else "measure")
            X, C, Y, V = (torch.tensor(a, device=dev) for a in (X, C, Y, V))
            h, outs = None, []
            for s in range(0, X.shape[1], CHUNK):
                sl = slice(s, s + CHUNK)
                with torch.set_grad_enabled(train):
                    if kind == "memory":
                        p, h = model(X[:, sl], C[:, sl], h)
                        h = h.detach()
                    else:
                        p = model(X[:, sl], C[:, sl])
                    if train:
                        v = V[:, sl].float()
                        if v.sum() > 0:
                            loss = (lossf(p, Y[:, sl]) * v).sum() / v.sum()
                            opt.zero_grad()
                            loss.backward()
                            opt.step()
                    else:
                        outs.append(torch.sigmoid(p).cpu().numpy())
            if not train:
                P = np.concatenate(outs, axis=1)
                for b, i in enumerate(ids):
                    preds[i] = P[b, :len(seqs[i][0])]
        return preds

    def auc(y, p):
        y = y.astype(bool)
        n1, n0 = int(y.sum()), int((~y).sum())
        if n1 < 20 or n0 < 20:
            return None
        order = np.argsort(p, kind="mergesort")
        ranks = np.empty(len(p))
        ranks[order] = np.arange(1, len(p) + 1)
        return round(float((ranks[y].sum() - n1 * (n1 + 1) / 2) / (n1 * n0)), 3)

    results = {"minutes": round(minutes, 1), "players": len(seqs), "labels": {}, "counts": {}}
    for kind in ("now", "recent", "memory"):
        t1 = time.time()
        model = (Memory() if kind == "memory" else Flat(0 if kind == "now" else len(LAGS))).to(dev)
        for _e in range(epochs):
            run(model, kind, True)
        preds = run(model, kind, False)
        for j, name in enumerate(LABELS):
            for part, test in (("all", lambda k: k >= 0), ("early", lambda k: k < EARLY_S * 20),
                               ("late", lambda k: k > LATE_S * 20)):
                ys, ps = [], []
                for (x, c, lab, val, known, _n), (learn, measure), p in zip(seqs, marks, preds):
                    m = measure & val[:, j] & test(known)
                    ys.append(lab[m, j])
                    ps.append(p[m, j])
                y, p = np.concatenate(ys), np.concatenate(ps)
                results["labels"].setdefault(name, {}).setdefault(part, {})[kind] = auc(y, p)
                results["counts"].setdefault(name, {})[part] = [int(len(y)), int(y.sum())]
        say(f"  {kind}: {time.time() - t1:.0f} s")
    return results


def table(r, say=print):
    say(f"{r['minutes']} minutes, {r['players']} player sequences; AUC (0.5 chance, 1 perfect); n: held-out steps, positives")
    say(f"{'label':9} {'part':6} {'now':>6} {'recent':>7} {'memory':>7}   n (pos)")
    for name in LABELS:
        for part in ("all", "early", "late"):
            a = r["labels"][name][part]
            n, k = r["counts"][name][part]
            f = lambda v: f"{v:.3f}" if v is not None else "  -  "
            say(f"{name:9} {part:6} {f(a['now']):>6} {f(a['recent']):>7} {f(a['memory']):>7}   {n} ({k})")


ROOT = Path(__file__).resolve().parents[1]
ENGINE = ROOT / "build" / "vs2026_x64" / "out" / "Release" / "jk2bonsai.exe"
BASEPATH = ROOT / ".local" / "out" / "mods" / "roots" / "report_test" / "game"


def header(path):
    """A recording's header lines as a dict of the first word to the rest (obs, map, ...), without its records."""
    with open(path, "rb") as f:
        magic, _version, length = struct.unpack("<4sII", f.read(12))
        if magic != b"JKPO":
            return {}
        text = f.read(length).decode("latin-1")
    out = {}
    for line in text.splitlines():
        key, _, rest = line.partition(" ")
        out.setdefault(key, rest)
    return out


def as_version3(src, dst):
    """A recording of version 4 or 5 written as version 3 would have had it (without the depth view, the ground probe,
    the room label and version 5's fight): what ai_padawan_reobserve takes, so its answer can be compared with what
    the game traced while it ran (the test of reobserve). Returns the steps written."""
    import zlib
    obs = observations.Observations(src)
    if obs.spec.version not in (4, 5):
        raise ValueError(f"{Path(src).name} is of version {obs.spec.version}, not 4 or 5")
    old = obs.spec.older(3)
    n3, e3, e_now = len(old.self_floats), len(old.ent_floats), len(obs.spec.ent_floats)
    parts = []
    for part in obs.spec.record.split():
        name = part.partition(":")[0]
        if name == "room":
            continue
        parts.append(f"selffloat:f{n3}" if name == "selffloat" else f"entfloat:f{old.slots * e3}" if name == "entfloat"
                     else part)
    old.record = " ".join(parts)
    rows = np.zeros(len(obs.records), old.dtype())
    for name in rows.dtype.names:
        if name == "selffloat":
            rows[name] = obs.records[name][:, :n3]
        elif name == "entfloat":
            rows[name] = np.asarray(obs.records[name]).reshape(len(rows), old.slots, e_now)[:, :, :e3].reshape(len(rows), -1)
        else:
            rows[name] = obs.records[name]
    text = old.description() + f"spec {old.hash}\nrecord {old.record}\n"
    text += "".join(f"{k} {v}\n" for k, v in obs.info.items() if k not in ("body", "reobserved")) + "body zlib\n"
    head = text.encode("latin-1")
    with open(dst, "wb") as f:
        f.write(struct.pack("<4sII", b"JKPO", 2, len(head)))
        f.write(head)
        f.write(zlib.compress(rows.tobytes(), 6))
    return len(rows)


def reobserve(paths, out, engine=ENGINE, basepath=BASEPATH, timeout=1800):
    """Recordings of version 3 made version 4 into the folder out (each with its name), a server for each map.
    Returns {map: [names done]}."""
    out = Path(out).resolve()
    by_map = {}
    for p in paths:
        p = Path(p)
        for f in sorted(p.rglob("*.obs")) if p.is_dir() else [p]:
            h = header(f)
            if h.get("obs") == "3" and h.get("map"):
                by_map.setdefault(h["map"].lower(), []).append(f)
            elif h.get("obs") != "4":
                print(f"  {f.name}: not of version 3 ({h.get('obs')}), left")
    work = out / "_work"
    done = {}
    for gmap, files in sorted(by_map.items()):
        if work.exists():
            shutil.rmtree(work)                 # (only copies this made)
        (work / "in").mkdir(parents=True)
        (work / "home" / "base").mkdir(parents=True)
        names = []
        for f in files:
            name = f.name if f.name not in names else f"{f.stem}_{len(names)}.obs"
            shutil.copy2(f, work / "in" / name)
            names.append(name)
        (work / "home" / "base" / "reobserve.cfg").write_text(
            f"devmap {gmap}\nwait 5\nai_padawan_reobserve in out\nquit\n")
        cmd = [str(engine), "+set", "dedicated", "1", "+set", "com_consoleWindow", "0", "+set", "fs_aiPadawanMigrate", "0",
               "+set", "fs_basepath", str(basepath), "+set", "fs_homepath", str(work / "home"),
               "+set", "fs_aiPadawanPath", str(work), "+set", "logfile", "2", "+set", "net_port", "29190",
               "+set", "sv_master1", "", "+set", "bot_enable", "0", "+exec", "reobserve"]
        t = time.time()
        flags = subprocess.CREATE_NO_WINDOW | subprocess.BELOW_NORMAL_PRIORITY_CLASS if sys.platform == "win32" else 0
        subprocess.run(cmd, cwd=str(work / "home"), timeout=timeout, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                       stdin=subprocess.DEVNULL, creationflags=flags)
        log = work / "home" / "base" / "qconsole.log"
        lines = [ln for ln in (log.read_text(errors="replace").splitlines() if log.exists() else []) if "ai_padawan_reobserve" in ln]
        made = sorted((work / "out").glob("*.obs")) if (work / "out").exists() else []
        for m in made:
            shutil.move(str(m), str(out / m.name))
        done[gmap] = [m.name for m in made]
        print(f"  {gmap}: {len(made)} of {len(files)} files in {time.time() - t:.0f} s" + ("" if made else f"; {lines[-1:] or 'no word from the server'}"))
    if work.exists():
        shutil.rmtree(work)
    return done


def upgrade(folder, engine, basepath, say=print):
    """A player's recordings of version 3 in this folder (not its subfolders) made version 4 in place, for a padawan
    of version 4 to learn from: the same file with the depth view added (reobserve; every number it had is kept). The
    originals are kept in <folder>/v3. A recording another map's server could not make (its map not in the game) stays
    as it was. Returns how many were made."""
    folder = Path(folder)
    old = [f for f in sorted(folder.glob("*.obs")) if header(f).get("obs") == "3"]
    if not old:
        return 0
    say(f"  {len(old)} of its person's recordings are of version 3: the depth view is added to them (once)")
    tmp = folder / "_v4"
    tmp.mkdir(exist_ok=True)
    reobserve(old, tmp, engine=engine, basepath=basepath)
    keep = folder / "v3"
    made = 0
    for f in old:
        new = tmp / f.name
        if not new.exists() or header(new).get("obs") != "4":
            continue
        keep.mkdir(exist_ok=True)
        shutil.move(str(f), str(keep / f.name))
        shutil.move(str(new), str(f))
        made += 1
    shutil.rmtree(tmp, ignore_errors=True)
    say(f"  {made} made version 4" + (f"; {len(old) - made} could not be (their maps are not in the game)" if made < len(old) else ""))
    return made


BOT_NAMES = ["Desann", "Tavion", "Shadowtrooper", "Reborn", "Galak", "Reelo", "Chiss", "Krussk", "Ak-Buz", "Beedo",
             "Lieutenant_Cabbel", "IW-323", "SP-597", "SW-967", "TK-421", "Luke", "Kyle", "Jedi_Trainer", "Morgan", "Jedi",
             "Jan", "Mon_Mothma", "Prisoner", "Bespin_Officer", "Rebel", "Ree-Yees", "Lando", "Ugnaught"]   # (botfiles/bots.txt)


def gather(out, maps=None, games=2, minutes=4.0, servers=6, nets=(), bots=4, engine=ENGINE, basepath=BASEPATH, seed=0):
    """Games of the game's bots (bots of them, names and skills at random) and an AI Padawan of each network in nets on
    each map (default: every map with bot routes), games of each, every player recorded (sv_ai_padawanObs 1) into
    <out>/gather/<map>_<n>.obs. Returns the files."""
    import practice
    rng = np.random.default_rng(seed)
    work = Path(out).resolve()
    (work / "networks").mkdir(parents=True, exist_ok=True)
    names = []
    for n in nets:
        n = Path(n)
        shutil.copy2(n, work / "networks" / n.name)
        import perception_model
        perception_model.place(n, work / "networks")
        names.append(n.stem)
    if not maps:
        bsps, routes, _ffa = practice.game_maps(basepath)
        maps = sorted(m for m in bsps if m in routes)
    plan = [(m, g) for m in maps for g in range(games)]
    srv = practice.Servers(engine, basepath, work, maps, servers, minutes, rng)
    B = chr(92)
    made = []
    for at in range(0, len(plan), servers):
        t = time.time()
        batch = []
        for k, (gmap, g) in enumerate(plan[at:at + servers]):
            lines = [f"map {gmap}", "wait 20"]
            for j, name in enumerate(names):
                line = B.join(["", "n", f"Padawan {j + 1}", "m", "kyle/default", "c1", str(1 + j % 8), "c2", "1", "s", "4",
                               "id", f"seen{j}", "net", name])
                lines.append(f'ai_padawan_add "{line}"')
            for name in rng.choice(BOT_NAMES, bots, replace=False):
                lines.append(f"addbot {name} {int(rng.integers(1, 6))}")
            lines += [f"wait {int(minutes * 60 * 20)}", "quit"]
            game = srv.game(k, lines, f"gather/{gmap}_{g}.obs", ["+set", "sv_ai_padawanObs", "1"])
            batch.append(game)
        srv.wait(lambda: False, timeout=max(300, minutes * 60 * 3))
        for game in batch:
            if game["obs"].exists():
                made.append(game["obs"])
            else:
                print(f"  {game['obs'].name}: nothing written ({practice.server_error(game)})")
        print(f"  {', '.join(sorted({m for m, _g in plan[at:at + servers]}))}: {len(batch)} games in {time.time() - t:.0f} s; "
              f"{sum(g['obs'].stat().st_size for g in batch if g['obs'].exists()) / 1e6:.0f} MB")
    return made


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("probe")
    p.add_argument("paths", nargs="+")
    p.add_argument("--observers", choices=("own", "all"), default="own")
    p.add_argument("--epochs", type=int, default=8)
    p.add_argument("--split", choices=("tail", "files"), default="tail")
    p.add_argument("--seed", type=int, default=0)
    p.add_argument("--out")
    p = sub.add_parser("reobserve")
    p.add_argument("paths", nargs="+")
    p.add_argument("--out", required=True)
    p.add_argument("--engine", default=str(ENGINE))
    p.add_argument("--basepath", default=str(BASEPATH))
    p = sub.add_parser("gather")
    p.add_argument("--out", required=True)
    p.add_argument("--maps", default="")
    p.add_argument("--games", type=int, default=2)
    p.add_argument("--minutes", type=float, default=4.0)
    p.add_argument("--servers", type=int, default=6)
    p.add_argument("--bots", type=int, default=4)
    p.add_argument("--nets", nargs="*", default=[])
    p.add_argument("--seed", type=int, default=0)
    p.add_argument("--engine", default=str(ENGINE))
    p.add_argument("--basepath", default=str(BASEPATH))
    a = ap.parse_args()
    if a.cmd == "gather":
        made = gather(a.out, [m for m in a.maps.split(",") if m], a.games, a.minutes, a.servers, a.nets, a.bots, a.engine,
                      a.basepath, a.seed)
        print(f"{len(made)} files, {sum(f.stat().st_size for f in made) / 1e6:.0f} MB")
        return
    if a.cmd == "reobserve":
        Path(a.out).mkdir(parents=True, exist_ok=True)
        reobserve(a.paths, a.out, a.engine, a.basepath)
        return
    r = probe(a.paths, a.observers, a.epochs, seed=a.seed, how=a.split)
    table(r)
    if a.out:
        Path(a.out).write_text(json.dumps(r, indent=1), encoding="utf-8")


if __name__ == "__main__":
    main()
