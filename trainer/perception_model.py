"""Perception (kind P1): the network every AI Padawan of version 4 sees through (docs/ai-padawan.md, "Version 4").
Step 3 of that plan: made from recordings of version 4 (and version 3 ones made version 4), trained, and measured
on games it never saw.

    python trainer/perception_model.py prepare <folder or .obs> [...] --out <prepared> [--walking <folder>]
    python trainer/perception_model.py train <prepared> --out <perception.jkpn> [--epochs 6]
    python trainer/perception_model.py score <prepared> --net <perception.jkpn>

What it is, each step of the player it sees for (the observer):
    own      its own numbers of version 3 (and its named numbers through tables) -> 128 -> 128
    view     the depth view and the ground probe (528 numbers) -> 128 -> 64
    things   each of the 12 slots (a thing's numbers and names) -> 128 -> 64
    memory   for each client in the game (by client number, never by slot), a GRU of 64 fed every step with that
             player's 64 (if a slot holds it) and whether it is there; emptied when the game starts, never kept
    players  each slot's 64 with its player's memory (zeros for a thing that is not a player): 128 numbers
    predict  for each player slot, from its 128 and the own 128: where it moves in the next half second (8 ways or
             stays), whether it starts an attack, parries, jumps, uses a Force power, damages the observer within
             1 s and 3 s
    world    from own and view: falls to its death within 1 s, height change in 1 s (in 128 units), room to run each
             of 8 ways (of 512 units), a floor in view that only a Force jump reaches

Its labels are what the next steps of the recording show, so any recording teaches it, whoever's presses made it.
A label that cannot be known is left out (-1): a player not seen long enough, the end of a game, a map without a
walking map (the Force-only floor), a recording of version 3 made version 4 has its room measured too.

prepare cuts each observer's play into games and writes each as arrays (float16) in <prepared>/<n>/ with an
index (index.json): what it is, which file, which map, whether it is held out (the newest quarter of each source's
files, and of games gathered on a map, the last of them), so train and score read only what they need.
"""
import argparse
import json
import math
import sys
import time
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import observations  # noqa: E402
import walking  # noqa: E402
from perception import ATTACK, PARRY_ANIMS, games  # noqa: E402

AHEAD = 10                      # steps: the next half second
THREAT = (20, 60)               # steps: 1 s, 3 s
STAY = 50.0                     # units in half a second: less is "stays"
PLAYER_LABELS = ("move", "attack", "block", "jump", "force", "threat1", "threat3")
WORLD_LABELS = ("falldeath", "dz") + tuple(f"room{i}" for i in range(8)) + ("forceonly",)
# (P3) what it foresees of the fight, from version 5's numbers (-1 in older files): it is hurt within 1 s, a saber hits
# its body within half a second, a saber is blocked at its body (its block holds) within half a second, it is thrown
# about within 1 s; and (any version) it dies of a fall within 3 s. Learnt beside the rest; the engine does not run
# these (a mode reads what perception made of the step), the trainer's rewards may
FIGHT_LABELS = ("hurt1", "saberhit05", "blocked05", "knock1", "fall3")
DZ_CHANGE = 16 / 128.0          # (P2) a height change of at least a step's (16 units, in 128s) changes it
CLIENTS = 32
FORCE_RISE = 100.0              # ai_padawan_walk.cpp WALK_FORCE_RISE
FLOAT_PARTS = ("own_f", "view", "ent_f")
EARLY_S, LATE_S = 60, 180


# ---------------------------------------------------------------------------------------------------------------
# what the recordings say

# the depth view and the ground probe (version 4): what P1 and P2 read after their own numbers; a later version's
# numbers come after these and are read apart (version 5's fight: fight_parts)
VIEW_LEN = observations.VIEW_RAYS * len(observations.VIEW_NUMS) + observations.PROBES * len(observations.PROBE_NUMS)


def ent_v4(spec):
    """How many of a thing's numbers version 4 had (those P1 and P2 read): through "heard"."""
    return spec.ent_floats.index("heard") + 1 if "heard" in spec.ent_floats else len(spec.ent_floats)


def fight_parts(selff, entf, spec):
    """Version 5's fight numbers of a stretch, (T, own) and (T, slots, each thing's), by name; zeros where the file is
    older (observations.FIGHT_SELF, FIGHT_ENT)."""
    T = len(selff)
    sf = {n: i for i, n in enumerate(spec.self_floats)}
    ef = {n: i for i, n in enumerate(spec.ent_floats)}
    own = np.zeros((T, len(observations.FIGHT_SELF)), np.float32)
    ent = np.zeros((T, entf.shape[1], len(observations.FIGHT_ENT)), np.float32)
    for j, n in enumerate(observations.FIGHT_SELF):
        if n in sf and sf[n] >= sf.get("view0dist", 0):
            own[:, j] = selff[:, sf[n]]
    for j, n in enumerate(observations.FIGHT_ENT):
        if n in ef and ef[n] > ef.get("heard", 10 ** 9):
            ent[:, :, j] = entf[:, :, ef[n]]
    return own, ent


def force_cells(m):
    """The cells of a walking map only a Force jump reached: the far end of a move through the air rising FORCE_RISE
    or more (ai_padawan_walk.cpp, forceHigh)."""
    def z(k):
        v = m.nodes[k]
        return v[2] / max(v[3], 1e-9)
    out = set()
    for (a, b), (count, _s, air) in m.edges.items():
        if count > 0 and air / count >= 0.5 and a in m.nodes and b in m.nodes and z(b) - z(a) >= FORCE_RISE:
            out.add(b)
    return out


def ray_dirs():
    """The direction of each trace of the depth view against the view (yaw and pitch offsets, degrees), as
    PadObs_View makes them: rows from below, each from its left, then four level ones round it."""
    out = []
    for r in range(5):
        for c in range(16):
            out.append((50.0 - c * 100.0 / 15, -(-35.0 + r * 55.0 / 4), False))
    for yaw in (90, -90, 150, -150):
        out.append((yaw, 10.0, True))
    return out


def label_sequence(g, spec, fcells):
    """One observer's game: its arrays and labels."""
    ef = {n: i for i, n in enumerate(spec.ent_floats)}
    ec = {n: i for i, (n, _t) in enumerate(spec.ent_cats)}
    sf = {n: i for i, n in enumerate(spec.self_floats)}
    T, slots, E = len(g), spec.slots, len(spec.ent_floats)
    selff = np.asarray(g["selffloat"], np.float32)
    v3 = sf["view0dist"]
    entf = np.asarray(g["entfloat"], np.float32).reshape(T, slots, E)
    entc = np.asarray(g["entcat"]).reshape(T, slots, len(spec.ent_cats))
    there = np.asarray(g["there"]) > 0
    who = np.asarray(g["who"]).astype(np.int64)
    hitby = np.asarray(g["hitby"])
    hitsto = np.asarray(g["hitsto"]) if "hitsto" in g.dtype.names else np.zeros_like(hitby)
    isplayer = there & (entf[:, :, ef["player"]] > 0.5) & (who >= 0) & (who < CLIENTS)
    plab = np.full((T, slots, len(PLAYER_LABELS)), -1, np.int8)
    known = np.zeros((T, slots), np.int32)          # steps since the observer first had this player in a slot
    # the observer's place and facing, and each thing's place on the map (flat)
    px, py = selff[:, sf["posx"]] * 4096, selff[:, sf["posy"]] * 4096
    ys, yc = selff[:, sf["mapyawsin"]], selff[:, sf["mapyawcos"]]
    fwd = np.stack([yc, ys], 1)
    right = np.stack([ys, -yc], 1)
    powers = [ef[f"poweractive{i}"] for i in range(18) if f"poweractive{i}" in ef]
    for w in np.unique(who[isplayer]):
        slot = np.full(T, -1)
        tt, kk = np.nonzero(isplayer & (who == w))
        slot[tt] = kk
        here = slot >= 0
        s = np.where(here, slot, 0)
        x = entf[np.arange(T), s]
        seen = here & (x[:, ef["seen"]] > 0.5)
        wx = px + x[:, ef["forward"]] * 1024 * fwd[:, 0] + x[:, ef["right"]] * 1024 * right[:, 0]
        wy = py + x[:, ef["forward"]] * 1024 * fwd[:, 1] + x[:, ef["right"]] * 1024 * right[:, 1]
        move = entc[np.arange(T), s, ec["sabermove"]]
        torso = entc[np.arange(T), s, ec["torsoanim"]]
        attacking = np.isin(move, list(ATTACK)) & seen
        blocking = (torso >= PARRY_ANIMS[0]) & (torso <= PARRY_ANIMS[1]) & seen
        onground = (x[:, ef["onground"]] > 0.5) & seen
        vup = (x[:, ef["velup"]] + selff[:, sf["velup"]]) * 300
        jumping = seen & ~onground & (vup > 180)
        active = (x[:, powers] > 0.5) if powers else np.zeros((T, 1), bool)
        hurt = ((who == w) & (hitby > 0)).any(1)

        def ahead(flag, n=AHEAD):
            """Whether flag holds at any of the next n steps."""
            c = np.concatenate([[0], np.cumsum(flag.astype(np.int32))])
            i = np.arange(T)
            j = np.minimum(i + 1 + n, T)
            return (c[j] - c[i + 1]) > 0
        full = np.arange(T) + AHEAD < T
        seen_ahead = np.concatenate([[0], np.cumsum(seen)])
        enough = (seen_ahead[np.minimum(np.arange(T) + 1 + AHEAD, T)] - seen_ahead[np.arange(T) + 1]) >= AHEAD // 2
        ok = seen & full & enough
        lab = np.full((T, len(PLAYER_LABELS)), -1, np.int8)
        # where it moves: its place in half a second against the observer's facing now
        t2 = np.minimum(np.arange(T) + AHEAD, T - 1)
        mv = ok & seen[t2]
        dx, dy = wx[t2] - wx, wy[t2] - wy
        df = dx * fwd[:, 0] + dy * fwd[:, 1]
        dr = dx * right[:, 0] + dy * right[:, 1]
        way = np.round(np.degrees(np.arctan2(-dr, df)) / 45.0).astype(np.int64) % 8
        lab[mv, 0] = np.where(np.hypot(dx, dy)[mv] < STAY, 8, way[mv])
        lab[ok & ~attacking, 1] = ahead(attacking)[ok & ~attacking]
        lab[ok, 2] = ahead(blocking)[ok]
        lab[ok & onground, 3] = ahead(jumping)[ok & onground]
        newp = np.zeros(T, bool)
        newp[:-1] = (active[1:] & ~active[:-1]).any(1) & seen[1:]
        lab[ok, 4] = ahead(newp)[ok]
        for j, n in ((5, THREAT[0]), (6, THREAT[1])):
            k = here & (np.arange(T) + n < T)
            lab[k, j] = ahead(hurt, n)[k]
        plab[tt, kk] = lab[tt]
        known[tt, kk] = tt - tt.min()
    # the world
    wlab = np.full((T, len(WORLD_LABELS)), -1, np.float32)
    ftd = selff[:, sf["fallingtodeath"]] > 0.5
    c = np.concatenate([[0], np.cumsum(ftd)])
    i = np.arange(T)
    k = i + THREAT[0] < T
    wlab[k, 0] = (c[np.minimum(i + 1 + THREAT[0], T)] - c[i + 1])[k] > 0
    pz = selff[:, sf["posz"]] * 4096
    jumped = np.abs(pz[np.minimum(i + THREAT[0], T - 1)] - pz) > 600       # a respawn or a teleporter, not a move
    k2 = k & ~jumped & ~(np.asarray(g["selffloat"])[:, sf["dead"]] > 0.5)
    wlab[k2, 1] = np.clip((pz[np.minimum(i + THREAT[0], T - 1)] - pz)[k2] / 128.0, -8, 8)
    if "room" in g.dtype.names:
        room = np.asarray(g["room"], np.float32)
        wlab[:, 2:10] = np.where(room >= 0, room, -1)
    if fcells is not None:
        dirs = ray_dirs()
        yaw = np.degrees(np.arctan2(ys, yc))
        pitch = selff[:, sf["pitch"]] * 90.0
        ducked = selff[:, sf["ducked"]] > 0.5
        eyez = pz + np.where(ducked, 12.0, 26.0)
        found = np.zeros(T, bool)
        for r, (dyaw, dpitch, level) in enumerate(dirs):
            floor = selff[:, sf[f"view{r}floor"]] > 0.5
            dist = selff[:, sf[f"view{r}dist"]] * 1536.0
            a = np.radians(yaw + dyaw)
            p = np.radians(np.clip(dpitch if level else pitch + dpitch, -89, 89))     # (positive: down, as the game's)
            ex = px + np.cos(a) * np.cos(p) * dist
            ey = py + np.sin(a) * np.cos(p) * dist
            ez = eyez - np.sin(p) * dist
            cells = zip(np.floor(ex / walking.CELL).astype(int), np.floor(ey / walking.CELL).astype(int),
                        np.floor((ez + 24) / walking.LAYER).astype(int))
            hit = np.fromiter(((cx, cy, cz) in fcells or (cx, cy, cz + 1) in fcells for cx, cy, cz in cells), bool, T)
            found |= floor & hit
        wlab[:, 10] = found
    return {
        "own_f": selff[:, :v3].astype(np.float16), "own_c": np.asarray(g["selfcat"]).astype(np.int16),
        "view": selff[:, v3:v3 + VIEW_LEN].astype(np.float16),
        "ent_f": entf[:, :, :ent_v4(spec)].astype(np.float16), "ent_c": entc.astype(np.int16), "there": there.astype(np.uint8),
        # (version 5: the fight, its own and each thing's; zeros in older files)
        "fight": fight_parts(selff, entf, spec)[0].astype(np.float16),
        "ent_fight": fight_parts(selff, entf, spec)[1].astype(np.float16),
        "who": np.where(isplayer, who, -1).astype(np.int8), "plab": plab, "wlab": wlab.astype(np.float16), "known": known,
        # (P2) between this one and each slot's player since the last step: it hurt this one, this one hit it
        "rel": np.stack([isplayer & (hitby > 0), isplayer & (hitsto > 0)], -1).astype(np.uint8),
        "flab": fight_labels(selff, sf, T),
    }


def fight_labels(selff, sf, T):
    """(P3) FIGHT_LABELS of each step of one observer's game; -1 where the file has no fight (before version 5) or
    the game ends too soon to know."""
    out = np.full((T, len(FIGHT_LABELS)), -1, np.int8)
    i = np.arange(T)
    for j, (name, n) in enumerate((("hurt", THREAT[0]), ("saberhitnow", AHEAD), ("blockednow", AHEAD),
                                    ("knockback", THREAT[0]), ("fallingtodeath", THREAT[1]))):
        if name not in sf:
            continue
        flag = selff[:, sf[name]] > 0.5
        c = np.concatenate([[0], np.cumsum(flag)])
        k = i + n < T
        out[k, j] = (c[np.minimum(i + 1 + n, T)] - c[i + 1])[k] > 0
    return out


def prepare(paths, out, walking_dir=None, hold=0.25, say=print, learn_only=()):
    """Each observer's games of these recordings (version 4) as arrays in out/<n>/, and out/index.json. learn_only:
    folders whose games are only learnt from (none held out: the held-out games stay those of the others)."""
    out = Path(out)
    out.mkdir(parents=True, exist_ok=True)
    files = []
    for p in map(Path, paths):
        files += sorted(p.rglob("*.obs")) if p.is_dir() else [p]
    cells = {}
    index, n = [], 0
    for f in files:
        try:
            o = observations.Observations(f)
        except Exception as e:
            say(f"  {f.name}: not read ({e})")
            continue
        if o.spec.version < 4 or not len(o.records) or "who" not in o.records.dtype.names:
            say(f"  {f.name}: not of version 4 with who is who, left")
            continue
        gmap = o.info.get("map", "").strip().lower()
        if gmap not in cells:
            wm = Path(walking_dir) / f"{gmap}.jkpw" if walking_dir else None
            cells[gmap] = force_cells(walking.WalkingMap.load(wm)) if wm and wm.exists() else None
        t = time.time()
        steps = 0
        for client, rows in o.by_client().items():
            flags = int(rows["flags"][0])
            for k, g in enumerate(games(rows, o.spec.step)):
                arrays = label_sequence(g, o.spec, cells[gmap])
                d = out / str(n)
                d.mkdir(exist_ok=True)
                for name, a in arrays.items():
                    np.save(d / f"{name}.npy", a)
                # (a gathered folder is named by the folder above it too: two gathers are two sources)
                source = f.parent.name if f.parent.name != "gather" or f.parent.parent.name == "sim" \
                    else f"{f.parent.parent.name}_gather"
                index.append({"n": n, "file": f.name, "source": source, "map": gmap, "client": int(client),
                              "flags": flags, "game": k, "steps": len(g)})
                n += 1
                steps += len(g)
        say(f"  {f.name}: {steps} steps ({time.time() - t:.0f} s){'' if cells[gmap] is not None else ' (no walking map)'}")
    # held out: of each source folder, its newest files (a quarter of its steps); of gathered games (<map>_<n>.obs),
    # the last game of each map
    for source in sorted({e["source"] for e in index}):
        es = [e for e in index if e["source"] == source]
        names = sorted({e["file"] for e in es})
        gathered = source.endswith("gather")
        held = set()
        if gathered:
            last = {}
            for nm in names:
                m, g = nm[:-4].rsplit("_", 1)
                last[m] = max(last.get(m, -1), int(g))
            held = {f"{m}_{g}.obs" for m, g in last.items()}
        else:
            total = sum(e["steps"] for e in es)
            acc = 0
            for nm in reversed(names):
                if acc >= hold * total:
                    break
                held.add(nm)
                acc += sum(e["steps"] for e in es if e["file"] == nm)
        only = any((Path(lo).parent.name + "_gather" if Path(lo).name == "gather" and Path(lo).parent.name != "sim"
                    else Path(lo).name) == source for lo in learn_only)
        for e in es:
            e["held"] = e["file"] in held and not only
    meta = {"spec": None, "index": index}
    if files:
        o = observations.Observations(next(f for f in files if observations.Observations(f).spec.version >= 4))
        meta["spec"] = o.spec.description() + f"spec {o.spec.hash}\n"
    (out / "index.json").write_text(json.dumps(meta, indent=0), encoding="utf-8")
    say(f"{len(index)} games of an observer, {sum(e['steps'] for e in index)} steps, "
        f"{sum(e['steps'] for e in index if e['held'])} held out")
    return index


# ---------------------------------------------------------------------------------------------------------------
# the network

ARCHS = ("P1", "P2", "P3")
REL = 2                         # (P2) what the memory hears of a player besides its encoding: hurt this one, was hit by it


def build_model(spec, memory=True, arch="P1", dz_split=None):
    """P1: as shipped in 0.9.0. P2 (the perception goal, docs/ai-padawan.md "Version 4" section 14): each player's
    memory also hears whether that player hurt this one and whether this one hit it since the last step; each player's
    predictions also see the other players (attention over the slots) and the depth view. P3 (section 15): P2 that
    also reads version 5's fight (its own after its numbers, each thing's after the thing's) and foresees FIGHT_LABELS
    from what it makes of itself and the view (fight_out, after heads())."""
    later = arch in ("P2", "P3")
    import torch
    from torch import nn
    from train import DIMS

    class Perception(nn.Module):
        def __init__(self):
            super().__init__()
            self.self_cats = [t for _n, t in spec.self_cats]
            self.ent_cats = [t for _n, t in spec.ent_cats]
            self.emb = nn.ModuleDict({t: nn.Embedding(spec.tables[t], DIMS[t]) for t in sorted(set(self.self_cats + self.ent_cats))})
            n3 = spec.self_floats.index("view0dist")
            self.fight = arch == "P3"
            own_in = n3 + sum(DIMS[t] for t in self.self_cats) + (len(observations.FIGHT_SELF) if self.fight else 0)
            ent_in = ent_v4(spec) + sum(DIMS[t] for t in self.ent_cats) + (len(observations.FIGHT_ENT) if self.fight else 0)
            view_in = VIEW_LEN                      # (version 4's depth view and probe; version 5's fight is apart)
            self.self0, self.self1 = nn.Linear(own_in, 128), nn.Linear(128, 128)
            self.view0, self.view1 = nn.Linear(view_in, 128), nn.Linear(128, 64)
            self.ent0, self.ent1 = nn.Linear(ent_in, 128), nn.Linear(128, 64)
            self.arch = arch
            self.rel = REL if later else 0
            self.mem = nn.GRUCell(65 + self.rel, 64)
            self.use_memory = memory               # (False: the comparison without it, never shipped)
            if later:
                self.att_q, self.att_k, self.att_v = nn.Linear(128, 64), nn.Linear(128, 64), nn.Linear(128, 64)
                self.pred0 = nn.Linear(64 + 64 + 128 + 64 + 64, 64)
            else:
                self.pred0 = nn.Linear(256, 64)
            self.pred1 = nn.Linear(64, 9 + 6)
            # (P2) the height change in two: a 12th answer, whether it changes (by DZ_CHANGE or more), and the 2nd
            # how much if it does; answers() makes them the one answer the rest reads
            self.dz_split = later if dz_split is None else dz_split
            self.world0, self.world1 = nn.Linear(192, 64), nn.Linear(64, len(WORLD_LABELS) + int(self.dz_split))
            if self.fight:
                self.fight0, self.fight1 = nn.Linear(192, 64), nn.Linear(64, len(FIGHT_LABELS))
            self.fight_out = None

        def encode(self, own_f, own_c, view, ent_f, ent_c, fight=None, ent_fight=None):
            relu = torch.relu
            extra, ent_extra = [], []
            if self.fight:
                if fight is None:
                    fight = own_f.new_zeros(own_f.shape[:-1] + (len(observations.FIGHT_SELF),))
                if ent_fight is None:
                    ent_fight = ent_f.new_zeros(ent_f.shape[:-1] + (len(observations.FIGHT_ENT),))
                extra, ent_extra = [fight.to(own_f.dtype)], [ent_fight.to(ent_f.dtype)]
            own = torch.cat([own_f] + extra + [self.emb[t](own_c[..., i]) for i, t in enumerate(self.self_cats)], -1)
            s = relu(self.self1(relu(self.self0(own))))
            v = relu(self.view1(relu(self.view0(view))))
            ent = torch.cat([ent_f] + ent_extra + [self.emb[t](ent_c[..., i]) for i, t in enumerate(self.ent_cats)], -1)
            e = relu(self.ent1(relu(self.ent0(ent))))
            return s, v, e

        def remember(self, e, who, mem, known, rel=None):
            """Over a chunk's steps: e [B, T, 12, 64], who [B, T, 12] (-1 none); mem [B, 32, 64], known [B, 32]: the
            memories so far and whether each client has been seen in this game; rel [B, T, 12, 2] (P2). Returns each
            slot's memory after its step [B, T, 12, 64] and the memories after the chunk."""
            B, T, K, _ = e.shape
            out = []
            ar = torch.arange(B, device=e.device)[:, None].expand(B, K)
            for t in range(T):
                w = who[:, t]
                ok = w >= 0
                wc = w.clamp(min=0)
                x = torch.zeros(B, CLIENTS, 65 + self.rel, device=e.device, dtype=e.dtype)
                x[ar[ok], wc[ok], :64] = e[:, t][ok]
                if self.rel and rel is not None:
                    x[ar[ok], wc[ok], 64:64 + self.rel] = rel[:, t][ok].to(e.dtype)
                x[ar[ok], wc[ok], 64 + self.rel] = 1.0
                known = known.clone()
                known[ar[ok], wc[ok]] = True
                new = self.mem(x.reshape(B * CLIENTS, 65 + self.rel), mem.reshape(B * CLIENTS, 64)).reshape(B, CLIENTS, 64)
                mem = torch.where(known[..., None], new, mem)
                m = mem[ar, wc] * ok[..., None]
                out.append(m)
            return torch.stack(out, 1), mem, known

        def heads(self, s, v, e, m, there=None):
            relu = torch.relu
            K = e.shape[-2]
            if self.rel:
                # each player's slot looks at the others there (not itself): what it makes of them
                em = torch.cat([e, m], -1)
                q, k, val = self.att_q(em), self.att_k(em), self.att_v(em)
                sc = q @ k.transpose(-1, -2) / 8.0
                ok = there.bool()[..., None, :] & ~torch.eye(K, dtype=torch.bool, device=e.device)
                a = torch.softmax(sc.masked_fill(~ok, -1e9), -1) * ok.any(-1, keepdim=True)
                ctx = a @ val
                p = torch.cat([e, m, s.unsqueeze(-2).expand(*e.shape[:-1], s.shape[-1]), ctx,
                               v.unsqueeze(-2).expand(*e.shape[:-1], v.shape[-1])], -1)
            else:
                p = torch.cat([e, m, s.unsqueeze(-2).expand(*e.shape[:-1], s.shape[-1])], -1)
            pred = self.pred1(relu(self.pred0(p)))
            world = self.world1(relu(self.world0(torch.cat([s, v], -1))))
            if self.fight:
                self.fight_out = self.fight1(relu(self.fight0(torch.cat([s, v], -1))))
            return pred, world

    return Perception()


class Data:
    """The prepared games, read a chunk at a time."""

    def __init__(self, folder):
        self.folder = Path(folder)
        meta = json.loads((self.folder / "index.json").read_text(encoding="utf-8"))
        self.index = meta["index"]
        self.spec = observations.Spec(meta["spec"])
        self.cache = {}

    def arrays(self, n):
        if n not in self.cache:
            if len(self.cache) > 64:
                self.cache.pop(next(iter(self.cache)))
            d = self.folder / str(n)
            self.cache[n] = {p.stem: np.load(p, mmap_mode="r") for p in d.glob("*.npy")}
        return self.cache[n]


def to_torch(batch, device):
    import torch
    out = {}
    for k, v in batch.items():
        if k in ("own_f", "view", "ent_f", "wlab", "rel", "fight", "ent_fight"):
            out[k] = torch.as_tensor(np.asarray(v, np.float32), device=device)
        else:
            out[k] = torch.as_tensor(np.asarray(v, np.int64), device=device)
    return out


def batches(data, entries, B, rng):
    """Groups of B games of about the same length (shortest first after a shuffle within lengths)."""
    es = sorted(entries, key=lambda e: e["steps"] + rng.random())
    groups = [es[i:i + B] for i in range(0, len(es), B)]
    rng.shuffle(groups)
    return groups


def chunk(data, group, at, T):
    """Steps at..at+T of each game of the group (padded; mask where a game has steps)."""
    keys = ("own_f", "own_c", "view", "ent_f", "ent_c", "there", "who", "plab", "wlab", "known")
    have = data.arrays(group[0]["n"])
    keys += tuple(k for k in ("rel", "fight", "ent_fight", "flab") if k in have)
    out = {k: [] for k in keys}
    mask = []
    for e in group:
        a = data.arrays(e["n"])
        n = max(0, min(T, e["steps"] - at))
        for k in keys:
            x = np.asarray(a[k][at:at + n])
            pad = np.zeros((T - n,) + x.shape[1:], x.dtype)
            if k in ("plab", "wlab", "flab"):
                pad = pad - 1
            if k == "who":
                pad = pad - 1
            out[k].append(np.concatenate([x, pad]))
        mask.append(np.arange(T) < n)
    out = {k: np.stack(v) for k, v in out.items()}
    out["mask"] = np.stack(mask)
    return out


def answers(world):
    """The world's answers as the rest reads them (11): with the height change in two (P2's 12th, whether it
    changes), the height change is how much where it changes, else none. Torch or numpy."""
    if world.shape[-1] == len(WORLD_LABELS):
        return world
    w = world[..., :len(WORLD_LABELS)]
    w = w.clone() if hasattr(w, "clone") else w.copy()
    changes = world[..., len(WORLD_LABELS)] > 0
    w[..., 1] = w[..., 1] * changes
    return w


def losses(pred, world, b, fight=None):
    import torch
    from torch.nn import functional as F
    plab, wlab = b["plab"], b["wlab"]
    out = {}
    if fight is not None and "flab" in b:
        for j, name in enumerate(FIGHT_LABELS):
            y = b["flab"][..., j]
            k = (y >= 0) & b["mask"]
            if k.any():
                yy = y[k].float()
                pw = ((1 - yy).sum() / yy.sum().clamp(min=1)).clamp(1, 30)
                out[name] = F.binary_cross_entropy_with_logits(fight[..., j][k], yy, pos_weight=pw)
    mv = plab[..., 0]
    k = mv >= 0
    out["move"] = F.cross_entropy(pred[..., :9][k], mv[k]) if k.any() else pred.sum() * 0
    for j, name in enumerate(PLAYER_LABELS[1:]):
        y = plab[..., j + 1]
        k = y >= 0
        if k.any():
            yy = y[k].float()
            pw = ((1 - yy).sum() / yy.sum().clamp(min=1)).clamp(1, 30)
            out[name] = F.binary_cross_entropy_with_logits(pred[..., 9 + j][k], yy, pos_weight=pw)
    for j, name in ((0, "falldeath"), (10, "forceonly")):
        y = wlab[..., j]
        k = y >= 0
        if k.any():
            yy = y[k]
            pw = ((1 - yy).sum() / yy.sum().clamp(min=1)).clamp(1, 30)
            out[name] = F.binary_cross_entropy_with_logits(world[..., j][k], yy, pos_weight=pw)
    y = wlab[..., 1]
    k = (y > -8) & b["mask"]
    k = k & (wlab[..., 1] != -1)
    if world.shape[-1] > len(WORLD_LABELS):
        if k.any():
            ch = (y[k].abs() >= DZ_CHANGE).float()
            pw = ((1 - ch).sum() / ch.sum().clamp(min=1)).clamp(1, 30)
            out["dzc"] = F.binary_cross_entropy_with_logits(world[..., len(WORLD_LABELS)][k], ch, pos_weight=pw)
        k = k & (y.abs() >= DZ_CHANGE)
    if k.any():
        out["dz"] = F.smooth_l1_loss(world[..., 1][k], y[k])
    y = wlab[..., 2:10]
    k = (y >= 0) & b["mask"][..., None]
    if k.any():
        out["room"] = F.mse_loss(torch.sigmoid(world[..., 2:10][k]), y[k]) * 10
    return out


def run_games(model, data, entries, device, T=200, B=128, train=False, opt=None, rng=None, collect=None):
    """One pass over these games: training (opt given) or collecting answers and labels."""
    import torch
    rng = rng or np.random.default_rng(0)
    total, count = 0.0, 0
    for group in batches(data, entries, B, rng):
        longest = max(e["steps"] for e in group)
        mem = torch.zeros(len(group), CLIENTS, 64, device=device)
        known = torch.zeros(len(group), CLIENTS, dtype=torch.bool, device=device)
        for at in range(0, longest, T):
            b = to_torch(chunk(data, group, at, T), device)
            b["mask"] = b["mask"].bool()
            with torch.set_grad_enabled(train):
                s, v, e = model.encode(b["own_f"], b["own_c"], b["view"], b["ent_f"], b["ent_c"], b.get("fight"), b.get("ent_fight"))
                if model.use_memory:
                    m, mem, known = model.remember(e, b["who"], mem, known, b.get("rel"))
                else:
                    m = torch.zeros_like(e)
                pred, world = model.heads(s, v, e, m, b["there"])
                if train:
                    ls = losses(pred, world, b, model.fight_out)
                    loss = sum(ls.values())
                    opt.zero_grad()
                    loss.backward()
                    torch.nn.utils.clip_grad_norm_(model.parameters(), 1.0)
                    opt.step()
                    total += loss.item()
                    count += 1
                    mem, known = mem.detach(), known.detach()
                elif collect is not None:
                    steps_in = at + torch.arange(T, device=device)
                    collect(pred.float(), world.float(), b, steps_in)
    return total / max(count, 1)


def run_streams(model, data, entries, device, opt, rng, B=16, T=200):
    """One training pass in B streams of games: each stream plays its games one after another (its memory emptied
    when a game begins), so every update sees B games at once whatever their lengths. (run_games groups whole games
    by length: with few, long games that is a few hundred updates a pass, most of them on the longest games.)"""
    import torch
    es = sorted(entries, key=lambda e: -(e["steps"] + rng.random() * 1000))
    streams = [[] for _ in range(B)]
    load = [0] * B
    for e in es:
        b = int(np.argmin(load))
        streams[b].append(e)
        load[b] += -(-e["steps"] // T) * T
    for s in streams:
        rng.shuffle(s)
    pos = [[0, 0] for _ in range(B)]                 # each stream: which of its games, where in it
    mem = torch.zeros(B, CLIENTS, 64, device=device)
    known = torch.zeros(B, CLIENTS, dtype=torch.bool, device=device)
    blank = entries[0]
    total, count = 0.0, 0
    while any(p[0] < len(s) for p, s in zip(pos, streams)):
        parts, fresh = [], []
        for b in range(B):
            gi, at = pos[b]
            if gi < len(streams[b]):
                parts.append(chunk(data, [streams[b][gi]], at, T))
                fresh.append(at == 0)
            else:
                parts.append(chunk(data, [blank], 1 << 30, T))
                fresh.append(True)
        b_np = {k: np.concatenate([p[k] for p in parts]) for k in parts[0]}
        batch = to_torch({k: v for k, v in b_np.items() if k != "mask"}, device)
        batch["mask"] = torch.as_tensor(b_np["mask"], device=device).bool()
        reset = torch.as_tensor(fresh, device=device)
        mem = torch.where(reset[:, None, None], torch.zeros_like(mem), mem)
        known = known & ~reset[:, None]
        s, v, e = model.encode(batch["own_f"], batch["own_c"], batch["view"], batch["ent_f"], batch["ent_c"],
                               batch.get("fight"), batch.get("ent_fight"))
        if model.use_memory:
            m, mem, known = model.remember(e, batch["who"], mem, known, batch.get("rel"))
        else:
            m = torch.zeros_like(e)
        pred, world = model.heads(s, v, e, m, batch["there"])
        ls = losses(pred, world, batch, model.fight_out)
        loss = sum(ls.values())
        opt.zero_grad()
        loss.backward()
        torch.nn.utils.clip_grad_norm_(model.parameters(), 1.0)
        opt.step()
        total += loss.item()
        count += 1
        mem, known = mem.detach(), known.detach()
        for b in range(B):
            gi, at = pos[b]
            if gi < len(streams[b]):
                at += T
                pos[b] = [gi + 1, 0] if at >= streams[b][gi]["steps"] else [gi, at]
    return total / max(count, 1), count


def auc(y, p):
    y = np.asarray(y, bool)
    if y.sum() < 20 or (~y).sum() < 20:
        return None
    order = np.argsort(p, kind="mergesort")
    ranks = np.empty(len(p))
    ranks[order] = np.arange(1, len(p) + 1)
    return float((ranks[y].sum() - y.sum() * (y.sum() + 1) / 2) / (y.sum() * (~y).sum()))


def score(model, data, entries, device):
    """Answers on these games against their labels: AUC of each yes-or-no, the move's accuracy, the errors of
    height and room; the predictions also for players known under a minute (early) and over three (late)."""
    import torch
    got = {name: ([], [], []) for name in PLAYER_LABELS[1:] + ("threat1.first", "falldeath", "forceonly", "dzchange") + FIGHT_LABELS}
    last = {}
    moves, dz, room = [[], []], [[], []], [[], []]
    first = {}

    def collect(pred, world, b, steps_in):
        # threat1.first: the threat in 1 s only where the slot's player has not hurt this one in the last second
        # (the first hit of a run, the one worth foreseeing; a player that has just hit is likely to again)
        who = b["who"]
        Bn, Tn, Kn = who.shape
        at = int(steps_in[0])
        if at == 0 or last.get("B") != Bn:
            last["t"] = torch.full((Bn, CLIENTS + 1), -10 ** 6, dtype=torch.long, device=who.device)
            last["B"] = Bn
        lt = last["t"]
        recent = torch.zeros(Bn, Tn, Kn, dtype=torch.bool, device=who.device)
        hurtme = b["rel"][..., 0] > 0 if "rel" in b else torch.zeros_like(recent)
        for t in range(Tn):
            w = who[:, t]
            idx = torch.where((w >= 0) & hurtme[:, t], w, torch.full_like(w, CLIENTS))
            lt.scatter_(1, idx, at + t)
            recent[:, t] = (w >= 0) & (at + t - lt.gather(1, w.clamp(min=0)) <= THREAT[0])
        jt = PLAYER_LABELS.index("threat1")
        y = b["plab"][..., jt]
        k = (y >= 0) & b["mask"][..., None].expand(Bn, Tn, Kn) & ~recent
        got["threat1.first"][0].append(y[k].cpu().numpy())
        got["threat1.first"][1].append(torch.sigmoid(pred[..., 9 + jt - 1][k]).cpu().numpy())
        got["threat1.first"][2].append(b["known"].float()[k].cpu().numpy())
        if world.shape[-1] > len(WORLD_LABELS):
            y = b["wlab"][..., 1]
            k = (y != -1) & b["mask"]
            got["dzchange"][0].append((y[k].abs() >= DZ_CHANGE).float().cpu().numpy())
            got["dzchange"][1].append(torch.sigmoid(world[..., len(WORLD_LABELS)][k]).cpu().numpy())
            got["dzchange"][2].append(np.zeros(int(k.sum())))
        if getattr(model, "fight_out", None) is not None and "flab" in b:
            for j, name in enumerate(FIGHT_LABELS):
                y = b["flab"][..., j]
                k = (y >= 0) & b["mask"]
                got[name][0].append(y[k].cpu().numpy())
                got[name][1].append(torch.sigmoid(model.fight_out[..., j].float()[k]).cpu().numpy())
                got[name][2].append(np.zeros(int(k.sum())))
        world = answers(world)
        # how long each slot's player had been known: steps since the observer first had it in a slot this game
        known_for = b["known"].float()
        Bn, T, K = known_for.shape
        mask = b["mask"][..., None].expand(Bn, T, K)
        pl = b["plab"]
        for j, name in enumerate(PLAYER_LABELS[1:]):
            y = pl[..., j + 1]
            k = (y >= 0) & mask
            got[name][0].append(y[k].cpu().numpy())
            got[name][1].append(torch.sigmoid(pred[..., 9 + j][k]).cpu().numpy())
            got[name][2].append(known_for[k].cpu().numpy())
        y = pl[..., 0]
        k = (y >= 0) & mask
        moves[0].append(y[k].cpu().numpy())
        moves[1].append(pred[..., :9][k].argmax(-1).cpu().numpy())
        wl = b["wlab"]
        for j, name in ((0, "falldeath"), (10, "forceonly")):
            y = wl[..., j]
            k = (y >= 0) & b["mask"]
            got[name][0].append(y[k].cpu().numpy())
            got[name][1].append(torch.sigmoid(world[..., j][k]).cpu().numpy())
            got[name][2].append(np.zeros(int(k.sum())))
        y = wl[..., 1]
        k = (y != -1) & b["mask"]
        dz[0].append(y[k].cpu().numpy())
        dz[1].append(world[..., 1][k].cpu().numpy())
        y = wl[..., 2:10]
        k = (y >= 0) & b["mask"][..., None]
        room[0].append(y[k].cpu().numpy())
        room[1].append(torch.sigmoid(world[..., 2:10])[k].cpu().numpy())

    model.eval()
    with torch.no_grad():
        run_games(model, data, entries, device, collect=collect)
    out = {}
    for name, (ys, ps, ks) in got.items():
        if not ys:
            continue
        y, p, kf = np.concatenate(ys), np.concatenate(ps), np.concatenate(ks)
        if not len(y):
            continue
        r = {"all": auc(y, p), "positives": int(y.sum()), "n": int(len(y))}
        if name in PLAYER_LABELS or name == "threat1.first":
            secs = kf * 0.05
            r["early"] = auc(y[secs < EARLY_S], p[secs < EARLY_S])
            r["late"] = auc(y[secs > LATE_S], p[secs > LATE_S])
        out[name] = r
    if moves[0]:
        y, p = np.concatenate(moves[0]), np.concatenate(moves[1])
        out["move"] = {"accuracy": float((y == p).mean()), "always_stay": float((y == 8).mean()), "n": int(len(y))}
    if dz[0]:
        y, p = np.concatenate(dz[0]), np.concatenate(dz[1])
        out["dz"] = {"mae_units": float(np.abs(y - p).mean() * 128), "mae_if_zero": float(np.abs(y).mean() * 128),
                     "corr": float(np.corrcoef(y, p)[0, 1]) if len(y) > 1 else None, "n": int(len(y))}
    if room[0]:
        y, p = np.concatenate(room[0]), np.concatenate(room[1])
        out["room"] = {"mae_units": float(np.abs(y - p).mean() * 512), "mae_if_mean": float(np.abs(y - y.mean()).mean() * 512), "n": int(len(y))}
    return out


# ---------------------------------------------------------------------------------------------------------------
# the file (kind P1): the tensors by their torch names, as network.py writes a network

def save(model, spec, path, note=""):
    import hashlib
    import network
    net = network.Network()
    tensors = {name: t.detach().float().cpu().numpy() for name, t in model.state_dict().items()}
    digest = hashlib.sha1(b"".join(np.ascontiguousarray(t, "<f4").tobytes() for t in tensors.values())).hexdigest()[:12]
    net.header = {"arch": getattr(model, "arch", "P1"), "id": digest, "spec": str(spec.hash), "S": "128", "V": "64", "E": "64", "M": "64",
                  "clients": str(CLIENTS), "predict": ",".join(PLAYER_LABELS), "world": ",".join(WORLD_LABELS)}
    if note:
        net.header["note"] = note
    net.tensors = tensors
    net.save(path)


# ---------------------------------------------------------------------------------------------------------------
# what perception tells an intent model (kind I2, intent.py), each step: the engine works the same out

PERCEPTION_INPUTS = (
    "threat1.max", "threat3.max",       # the highest chance any enemy player damages it within 1 s / 3 s
    "threat3.count",                    # how many enemies are more likely than not to, within 3 s
    "top.attack", "top.block", "top.jump", "top.force",   # the most threatening one (by threat3): what it does next
    "top.toward",                       # ... how much it moves toward it in the next half second (0 to 1)
    "top.stays",                        # ... the chance it stays where it is
    "top.distance",                     # ... how far (in 1024 units; 4 when there is none)
    "falldeath",                        # the chance it dies falling within 1 s
) + tuple(f"room{i}" for i in range(8)) + ("forceonly",)    # room to run 8 ways round (of 512), a Force-only floor in view


def arrays_of(rows, spec):
    """A stretch of records as perception's inputs (what prepare keeps, without labels)."""
    T = len(rows)
    selff = np.asarray(rows["selffloat"], np.float32)
    v3 = spec.self_floats.index("view0dist")
    ef = {n: i for i, n in enumerate(spec.ent_floats)}
    entf = np.asarray(rows["entfloat"], np.float32).reshape(T, spec.slots, -1)
    there = np.asarray(rows["there"]) > 0
    player = there & (entf[:, :, ef["player"]] > 0.5)
    # who is who (the client of each slot) keys each player's memory; a recording made on a client before it was
    # written has none: its players are seen, never remembered (memories stay empty)
    if "who" in rows.dtype.names:
        who = np.asarray(rows["who"]).astype(np.int64)
        player &= (who >= 0) & (who < CLIENTS)
        who = np.where(player, who, -1)
    else:
        who = np.full(player.shape, -1, np.int64)
    names = rows.dtype.names
    hitby = np.asarray(rows["hitby"]) > 0 if "hitby" in names else np.zeros(player.shape, bool)
    hitsto = np.asarray(rows["hitsto"]) > 0 if "hitsto" in names else np.zeros(player.shape, bool)
    fight, ent_fight = fight_parts(selff, entf, spec)
    return {"own_f": selff[:, :v3], "own_c": np.asarray(rows["selfcat"]), "view": selff[:, v3:v3 + VIEW_LEN],
            "ent_f": entf[:, :, :ent_v4(spec)], "fight": fight, "ent_fight": ent_fight,
            "ent_c": np.asarray(rows["entcat"]).reshape(T, spec.slots, -1), "who": who, "player": player,
            "there": there.astype(np.int64), "rel": np.stack([player & hitby, player & hitsto], -1).astype(np.float32)}


def seen(model, b, who, mem, known, rel=None):
    """A chunk of one player's steps through perception without learning (b: its tensors [1, T, ...]; who [T, 12]):
    (s, v, e, m, pred, world) as numpy arrays [T, ...], and the memories after it (mem [32, 64], known [32], numpy).
    The memory's steps are worked out in numpy, the same arithmetic as the model's remember(): one step at a time on
    the graphics card costs ten times the arithmetic."""
    import torch
    s, v, e = model.encode(b["own_f"], b["own_c"], b["view"], b["ent_f"], b["ent_c"], b.get("fight"), b.get("ent_fight"))
    if not model.use_memory:
        m = torch.zeros_like(e)
    else:
        if not hasattr(model, "_mem_np"):
            g = model.mem
            model._mem_np = tuple(x.detach().float().cpu().numpy() for x in (g.weight_ih.T, g.weight_hh.T, g.bias_ih, g.bias_hh))
        wih, whh, bih, bhh = model._mem_np
        en = e[0].float().cpu().numpy()
        T, K = en.shape[:2]
        R = getattr(model, "rel", 0)
        mn = np.zeros((T, K, 64), np.float32)
        x = np.zeros((CLIENTS, 65 + R), np.float32)
        for t in range(T):
            w = who[t]
            ok = w >= 0
            x[:] = 0
            if ok.any():
                x[w[ok], :64] = en[t][ok]
                if R and rel is not None:
                    x[w[ok], 64:64 + R] = rel[t][ok]
                x[w[ok], 64 + R] = 1.0
                known[w[ok]] = True
            if known.any():
                gi, gh = x @ wih + bih, mem @ whh + bhh
                r = 1 / (1 + np.exp(-(gi[:, :64] + gh[:, :64])))
                z = 1 / (1 + np.exp(-(gi[:, 64:128] + gh[:, 64:128])))
                new = (1 - z) * np.tanh(gi[:, 128:] + r * gh[:, 128:]) + z * mem
                mem = np.where(known[:, None], new, mem).astype(np.float32)
            if ok.any():
                mn[t][ok] = mem[w[ok]]
        m = torch.as_tensor(mn, device=e.device, dtype=e.dtype)[None]
    pred, world = model.heads(s, v, e, m, b.get("there"))
    f = lambda t: t[0].float().cpu().numpy()     # noqa: E731
    return f(s), f(v), f(e), f(m), f(pred), answers(f(world)), mem, known


def features(model, spec, rows, device, T=2000):
    """PERCEPTION_INPUTS for each step of a stretch of one player's records (its memories from the stretch's start)."""
    import torch
    a = arrays_of(rows, spec)
    ef = {n: i for i, n in enumerate(spec.ent_floats)}
    n = len(rows)
    out = np.zeros((n, len(PERCEPTION_INPUTS)), np.float32)
    mem, known = np.zeros((CLIENTS, 64), np.float32), np.zeros(CLIENTS, bool)
    way = np.radians(np.arange(8) * 45.0)
    model.eval()
    with torch.no_grad():
        for at in range(0, n, T):
            b = {k: torch.as_tensor(np.asarray(v[at:at + T]), device=device)[None] for k, v in a.items() if k not in ("player", "who")}
            b = {k: (v.float() if k in ("own_f", "view", "ent_f") else v.long()) for k, v in b.items()}
            _s, _v, _e, _m, pred, world, mem, known = seen(model, b, np.asarray(a["who"][at:at + T]), mem, known, np.asarray(a["rel"][at:at + T]))
            sig = lambda x: 1 / (1 + np.exp(-x))     # noqa: E731
            entf = a["ent_f"][at:at + T]
            foe = a["player"][at:at + T] & (entf[:, :, ef["dead"]] < 0.5)
            if "sameteam" in ef:
                foe &= entf[:, :, ef["sameteam"]] < 0.5
            t1 = np.where(foe, sig(pred[..., 9 + 4]), 0)
            t3 = np.where(foe, sig(pred[..., 9 + 5]), 0)
            k = t3.argmax(1)
            r = np.arange(len(k))
            has = foe[r, k]
            mv = np.exp(pred[r, k, :9] - pred[r, k, :9].max(1, keepdims=True))
            mv /= mv.sum(1, keepdims=True)
            f, rt = entf[r, k, ef["forward"]], entf[r, k, ef["right"]]
            me = np.arctan2(rt, -f)                     # the way from it to the observer, as a move's way is measured
            toward = (mv[:, :8] * np.maximum(0, np.cos(way[None, :] - me[:, None]))).sum(1)
            o = out[at:at + T]
            o[:, 0], o[:, 1] = t1.max(1), t3.max(1)
            o[:, 2] = (t3 > 0.5).sum(1)
            for j in range(4):
                o[:, 3 + j] = np.where(has, sig(pred[r, k, 9 + j]), 0)
            o[:, 7] = np.where(has, toward, 0)
            o[:, 8] = np.where(has, mv[:, 8], 0)
            o[:, 9] = np.where(has, entf[r, k, ef["distance"]], 4.0)
            o[:, 10] = sig(world[:, 0])
            o[:, 11:19] = sig(world[:, 2:10])
            o[:, 19] = sig(world[:, 10])
    return out


# ---------------------------------------------------------------------------------------------------------------
# what a mode of a padawan of kind A4 sees: perception's answers in place of the observation (docs/ai-padawan.md
# "Version 4", 6). A mode is a network of kind A1's shape (train.A1, the engine's Net_Forward) whose own numbers are
# perception's of its own state (s 128, the depth view v 64, the world's answers 11: chances, the height change as it
# is) and whose things' numbers are each thing's encoding (64), its player's memory (64) and what that player does next
# (15: the chance of each way, of each yes-or-no; zeros for a thing that is not a player); no named numbers (no tables).
# The engine does the same (sv_ai_padawan.cpp, Pad_Perceived).

PERCEIVED_SELF = [f"p.s{i}" for i in range(128)] + [f"p.v{i}" for i in range(64)] + [f"p.world.{n}" for n in WORLD_LABELS]
PERCEIVED_ENT = [f"p.e{i}" for i in range(64)] + [f"p.m{i}" for i in range(64)] + \
    [f"p.move{i}" for i in range(9)] + [f"p.{n}" for n in PLAYER_LABELS[1:]]


def perceived_spec(spec):
    """The spec a mode of kind A4 is trained with: spec's choices and buttons, perception's numbers in place of what a
    bot sees; its record as spec's with those parts resized."""
    lines = [f"obs {spec.version}", f"step {spec.step}", f"slots {spec.slots}"]
    lines += [f"selffloat {n}" for n in PERCEIVED_SELF] + [f"entfloat {n}" for n in PERCEIVED_ENT]
    for name, size, values in spec.choices:
        lines.append(f"choice {name} {size}" + ("".join(f" {v:g}" for v in values) if values else ""))
    lines += [f"button {name} {bit}" for name, bit in spec.buttons]
    text = "".join(line + "\n" for line in lines)
    out = observations.Spec(text + f"spec {observations.fnv(text)}\n")
    parts = []
    for part in spec.record.split():
        name, _, kind = part.partition(":")
        if name == "selffloat":
            part = f"selffloat:f{len(PERCEIVED_SELF)}"
        elif name == "entfloat":
            part = f"entfloat:f{spec.slots * len(PERCEIVED_ENT)}"
        elif name in ("selfcat", "entcat"):
            part = f"{name}:i0"
        parts.append(part)
    out.record = " ".join(parts)
    out.info = dict(spec.info)
    out.source = spec                         # (the spec of what a bot sees it stands for)
    return out


def perceive_parts(s, v, world, e, m, pred, player):
    """Perception's answers (numpy, a stretch) as a mode's numbers: (self [T, 203], things [T, 12, 143])."""
    sig = lambda x: 1 / (1 + np.exp(-x))     # noqa: E731
    wp = sig(world)
    wp[..., 1] = world[..., 1]
    own = np.concatenate([s, v, wp], -1)
    mv = np.exp(pred[..., :9] - pred[..., :9].max(-1, keepdims=True))
    mv /= mv.sum(-1, keepdims=True)
    pp = np.concatenate([mv, sig(pred[..., 9:])], -1) * player[..., None]
    return own.astype(np.float32), np.concatenate([e, m, pp], -1).astype(np.float32)


def perceive_rows(model, spec, pspec, rows, device, T=2000):
    """A stretch of one player's records (spec) as records of pspec (perceived_spec): its own and its things' numbers
    are perception's, everything else (choices, buttons, tallies, ...) as they were. Memories from the stretch's start."""
    import torch
    a = arrays_of(rows, spec)
    n = len(rows)
    out = np.zeros(n, pspec.dtype())
    for name in out.dtype.names:
        if name not in ("selffloat", "entfloat", "selfcat", "entcat") and name in rows.dtype.names:
            out[name] = rows[name]
    mem, known = np.zeros((CLIENTS, 64), np.float32), np.zeros(CLIENTS, bool)
    model.eval()
    with torch.no_grad():
        for at in range(0, n, T):
            b = {k: torch.as_tensor(np.asarray(v[at:at + T]), device=device)[None] for k, v in a.items() if k not in ("player", "who")}
            b = {k: (v.float() if k in ("own_f", "view", "ent_f") else v.long()) for k, v in b.items()}
            s, v, e, m, pred, world, mem, known = seen(model, b, np.asarray(a["who"][at:at + T]), mem, known, np.asarray(a["rel"][at:at + T]))
            own, things = perceive_parts(s, v, world, e, m, pred, a["player"][at:at + T])
            out["selffloat"][at:at + T] = own
            out["entfloat"][at:at + T] = things.reshape(len(own), -1)
    return out


class Perceiver:
    """A perception file, ready to make records perceived (for the trainer's modes of kind A4)."""

    def __init__(self, path, spec, device=None):
        import torch
        import network
        self.device = device or ("cuda" if torch.cuda.is_available() else "cpu")
        self.path = Path(path)
        self.id = network.Network(path).header.get("id") or self.path.stem
        self.spec = spec
        self.model = load(path, spec, self.device)
        self.pspec = perceived_spec(spec)

    def rows(self, rows):
        return perceive_rows(self.model, self.spec, self.pspec, rows, self.device)


# ---------------------------------------------------------------------------------------------------------------
# a padawan's file of kind A4: each part (the copy, the combat and navigation modes) a network of kind A1's shape on
# perceived numbers (train.A1 with perceived_spec); header arch A4, the version of what a bot sees it plays from
# (spec: version 4's), and the perception it was made with (perception: its id). Its intent model is of kind I2.

# where perception files are kept: beside these scripts (as the game installs them), what the game ships (assets/
# ai_padawan, in assetsmv.pk3), the trainer's own
FOLDERS = [Path(__file__).resolve().parent, Path(__file__).resolve().parents[1] / "assets" / "ai_padawan",
           Path(__file__).resolve().parents[1] / ".local" / "out" / "perception"]


def shipped():
    """The perception the game ships (beside these scripts, or in assets/ai_padawan): the latest kind (ARCHS' order),
    the newest file of it; None if none. (By kind first: a checkout or an unpacked game gives every file a new time.)"""
    import network
    found = []
    for folder in FOLDERS[:2]:
        for f in sorted(folder.glob("perception_*.jkpn")) if folder.is_dir() else []:
            try:
                arch = network.Network(f).header.get("arch")
            except (ValueError, OSError):
                continue
            if arch in ARCHS:
                found.append((ARCHS.index(arch), f.stat().st_mtime, f))
    return max(found, key=lambda t: t[:2])[2] if found else None


def find(pid, *folders):
    """The perception file (kind P1) of this id in these folders (its name perception_<id>.jkpn, or any P1 there)."""
    import network
    for folder in folders:
        if not folder:
            continue
        folder = Path(folder)
        named = folder / f"perception_{pid}.jkpn"
        if named.exists():
            return named
        for f in sorted(folder.glob("*.jkpn")) if folder.is_dir() else []:
            try:
                h = network.Network(f).header
            except (ValueError, OSError):
                continue
            if h.get("arch") in ARCHS and h.get("id") == pid:
                return f
    return None


def a4_file(model, spec_hash, pid):
    """A mode (train.A1 on perceived numbers) as a part of a padawan's file of kind A4 (network.Network)."""
    net = model.to_file(spec_hash)
    net.header["arch"] = "A4"
    net.header["perception"] = pid
    return net


def a4_model(path, pspec, part="copy", goal=None):
    """A part of a file of kind A4 as a train.A1 on perceived numbers (pspec). goal: as train.A1.from_network."""
    import torch
    import network
    from train import A1
    net = path if isinstance(path, network.Network) else network.Network(path)
    net = net.part(part)
    if net.header.get("arch") != "A4":
        raise ValueError("not a network of kind A4")
    has_goal = int(net.header.get("goal", 0) or 0)
    goal = has_goal if goal is None else goal
    s = net.sizes
    styles = net.header.get("styles", "").split() if "style" in net.tensors else []
    model = A1(pspec, s["H"], s["E"], s["heads"], s["G"], styles, int(net.header.get("D", 16)), goal)
    t = {k: torch.as_tensor(v) for k, v in net.tensors.items()}
    with torch.no_grad():
        for name, layer in (("self.0", model.self0), ("self.1", model.self1), ("ent.0", model.ent0), ("ent.1", model.ent1),
                            ("query", model.query), ("head.0", model.head0), ("head.1", model.head1)):
            layer.weight.copy_(t[name + ".w"])
            layer.bias.copy_(t[name + ".b"])
        w = torch.zeros(model.trunk.weight.shape)
        keep = min(t["trunk.w"].shape[1], w.shape[1])
        w[:, :keep] = t["trunk.w"][:, :keep]
        model.trunk.weight.copy_(w)
        model.trunk.bias.copy_(t["trunk.b"])
        model.gru.weight_ih_l0.copy_(t["gru.wih"])
        model.gru.weight_hh_l0.copy_(t["gru.whh"])
        model.gru.bias_ih_l0.copy_(t["gru.bih"])
        model.gru.bias_hh_l0.copy_(t["gru.bhh"])
        if model.D:
            model.style.weight.copy_(t["style"])
    return model


def place(net, folder):
    """A game server's networks folder gets the perception a network of kind A4 was made with (the engine looks there
    first, then in the game's own packages): copied beside it as perception_<id>.jkpn. Nothing for another kind.
    Returns the id, or None."""
    import shutil
    import network
    net, folder = Path(net), Path(folder)
    try:
        header = network.Network(net).header
    except (ValueError, OSError):
        return None
    if header.get("arch") != "A4":
        return None
    pid = header.get("perception", "")
    to = folder / f"perception_{pid}.jkpn"
    if not to.exists():
        where = find(pid, net.parent, *FOLDERS)
        if where is not None:
            shutil.copyfile(where, to)
    return pid


def model_of(path, spec, device="cpu"):
    """A network file's copy as a model that plays recorded steps of spec, whatever its kind: kind A4's on perception
    (its .perceiver makes records what it reads; .spec is then the perceived spec), else train.A1's (.perceiver None)."""
    import network
    from train import A1
    net = path if isinstance(path, network.Network) else network.Network(path)
    if net.part("copy").header.get("arch") != "A4":
        model = A1.from_network(net, spec)
        model.perceiver = None
        return model
    pid = net.header.get("perception", "")
    where = find(pid, *FOLDERS, Path(getattr(path, "name", "") or str(path)).parent if not isinstance(path, network.Network) else None)
    if where is None:
        raise ValueError(f"the perception {pid} it was made with is not here")
    perceiver = Perceiver(where, spec, device)
    model = a4_model(net, perceiver.pspec)
    model.perceiver = perceiver
    return model


def has_view(rows, spec):
    """Whether these records hold a depth view (version 4, or made so): a recording of version 3 read as version 4
    without being made so has none (all zeros)."""
    if spec.version < 4:
        return False
    v = spec.self_floats.index("view0dist")
    return bool(np.abs(np.asarray(rows["selffloat"][:, v:v + 84 * 6:6])).sum() > 0)


def load(path, spec, device):
    import torch
    import network
    net = network.Network(path)
    if net.header.get("arch") not in ARCHS:
        raise ValueError(f"{path} is not a perception network (kind {' or '.join(ARCHS)})")
    model = build_model(spec, arch=net.header["arch"],
                        dz_split=net.tensors["world1.weight"].shape[0] > len(WORLD_LABELS)).to(device)
    model.load_state_dict({k: torch.as_tensor(v) for k, v in net.tensors.items()})
    return model


def train(folder, out, epochs=6, lr=1e-3, seed=0, memory=True, say=print, streams=16, T=200, grouped=False, arch="P1",
          skip=(), resume=False):
    """grouped: P1's way (whole games grouped by length, run_games); otherwise streams of games (run_streams), the
    learning rate falling to a tenth over the epochs. resume: go on from out as the last epoch saved it (the
    optimiser's state beside it, out.opt.pt, if there is one)."""
    import torch
    torch.manual_seed(seed)
    device = "cuda" if torch.cuda.is_available() else "cpu"
    data = Data(folder)
    learn = [e for e in data.index if not e["held"] and e.get("source") not in skip]
    held = [e for e in data.index if e["held"]]
    model = build_model(data.spec, memory, arch).to(device)
    opt = torch.optim.Adam(model.parameters(), lr=lr)
    rng = np.random.default_rng(seed)
    say(f"perception ({arch}): {sum(p.numel() for p in model.parameters())} numbers; {sum(e['steps'] for e in learn)} steps to "
        f"learn from, {sum(e['steps'] for e in held)} held out; {device}; "
        + ("grouped games" if grouped else f"{streams} streams, chunks of {T} steps"))
    start, opt_path = 0, Path(str(out) + ".opt.pt")
    if resume and Path(out).exists():
        import network
        net = network.Network(out)
        note = net.header.get("note", "")
        if note.startswith("epoch "):
            start = int(note.split()[1])
            model.load_state_dict({k: torch.as_tensor(v) for k, v in net.tensors.items()})
            if opt_path.exists():
                opt.load_state_dict(torch.load(opt_path, map_location=device))
            rng = np.random.default_rng(seed + start)
            say(f"  going on after epoch {start}" + ("" if opt_path.exists() else " (the optimiser's moments start afresh)"))
    for ep in range(start, epochs):
        t = time.time()
        model.train()
        if grouped:
            loss = run_games(model, data, learn, device, train=True, opt=opt, rng=rng)
            n = 0
        else:
            for g in opt.param_groups:
                g["lr"] = lr * (0.1 + 0.9 * 0.5 * (1 + math.cos(math.pi * ep / max(epochs, 1))))
            loss, n = run_streams(model, data, learn, device, opt, rng, streams, T)
        say(f"  epoch {ep + 1}: loss {loss:.3f}{f', {n} updates' if n else ''} ({time.time() - t:.0f} s)")
        save(model, data.spec, out, note=f"epoch {ep + 1}")
        torch.save(opt.state_dict(), opt_path)
    r = score(model, data, held, device)
    Path(str(out) + ".score.json").write_text(json.dumps(r, indent=1), encoding="utf-8")
    return r


def table(r, say=print):
    for name in PLAYER_LABELS[1:] + ("threat1.first", "falldeath", "forceonly", "dzchange"):
        if name in r:
            x = r[name]
            f = lambda v: "  -  " if v is None else f"{v:.3f}"   # noqa: E731
            say(f"  {name:10} AUC all {f(x['all'])}  early {f(x.get('early'))}  late {f(x.get('late'))}  "
                f"({x['positives']} of {x['n']})")
    if "move" in r:
        say(f"  move       right way {r['move']['accuracy']:.3f} (always 'stays' {r['move']['always_stay']:.3f}; {r['move']['n']})")
    if "dz" in r:
        say(f"  dz         off by {r['dz']['mae_units']:.1f} units (saying 'no change': {r['dz']['mae_if_zero']:.1f})"
            + (f", correlation {r['dz']['corr']:.2f}" if r["dz"].get("corr") is not None else ""))
    if "room" in r:
        say(f"  room       off by {r['room']['mae_units']:.1f} units (saying the mean: {r['room']['mae_if_mean']:.1f})")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("prepare")
    p.add_argument("paths", nargs="+")
    p.add_argument("--out", required=True)
    p.add_argument("--walking")
    p.add_argument("--learn-only", nargs="*", default=[], help="folders among the paths only learnt from")
    p = sub.add_parser("train")
    p.add_argument("prepared")
    p.add_argument("--out", required=True)
    p.add_argument("--epochs", type=int, default=6)
    p.add_argument("--seed", type=int, default=0)
    p.add_argument("--no-memory", action="store_true", help="the comparison: no memory of each player")
    p.add_argument("--lr", type=float, default=1e-3)
    p.add_argument("--streams", type=int, default=16, help="games learnt from side by side")
    p.add_argument("--chunk", type=int, default=200, help="steps a memory is learnt over before it is cut off")
    p.add_argument("--grouped", action="store_true", help="P1's way: whole games grouped by length")
    p.add_argument("--arch", choices=ARCHS, default="P1")
    p.add_argument("--skip", action="append", default=[], help="a source not to learn from (index.json's source)")
    p.add_argument("--resume", action="store_true", help="go on from --out as its last epoch saved it")
    p = sub.add_parser("score")
    p.add_argument("prepared")
    p.add_argument("--net", required=True)
    a = ap.parse_args()
    if a.cmd == "prepare":
        prepare(a.paths, a.out, a.walking, learn_only=a.learn_only)
    elif a.cmd == "train":
        table(train(a.prepared, a.out, a.epochs, a.lr, seed=a.seed, memory=not a.no_memory, streams=a.streams,
                    T=a.chunk, grouped=a.grouped, arch=a.arch, skip=a.skip, resume=a.resume))
    else:
        import torch
        device = "cuda" if torch.cuda.is_available() else "cpu"
        data = Data(a.prepared)
        model = load(a.net, data.spec, device)
        table(score(model, data, [e for e in data.index if e["held"]], device))


if __name__ == "__main__":
    main()
