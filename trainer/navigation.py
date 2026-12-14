"""NAVIGATION TRAINING's own parts (practice.py runs it, train.py --kind navigation): the navigation specialist begun
from the copy, the steps it chose, its rewards, and its person's own play with the goals it had (hindsight targets).

A padawan's navigation specialist plays while its goal is hunt, escape, item or roam (goals.py; the engine's
Pad_Steps): its copy's network with the way to its target as twelve more inputs (walking.py goal_inputs). It is
begun as its copy with those inputs weighed zero, so it plays as the copy until it learns to use them.

Its rewards, each step it chose (the engine records each step's target: goal, goalto, goalevent):
  progress   0.5 for each second of the way there it saved (the route's seconds left, while the target is the same)
  arrival    +1: a place reached, a thing picked up, an enemy found (hunt), safe away (escape)
  stuck      -0.5: no nearer for 3 s (the engine gives up on that target and chooses another)
  found      +0.3 for each enemy it sees that it had not seen in the last 2 s, while hunting or roaming (so places that
             show much of the map, and high ground, pay)
  explored   +0.2 for each place of the map it reaches that the walking map does not have yet (drills on a map nobody
             walked are all this)
  force height  +1 more for an arrival FORCE_RISE or more above where it was when it chose the place: a height only a
             Force jump reaches (drills send it to such heights: the engine's Nav_ForceHeight)
  a death    -1 (a fall too), damage taken -0.5 per 100
Kills count for nothing here: that is the combat specialist's.

Its person's own play (hindsight): the steps their goal was hunt, escape, item or roam (goals.labels), with the way
to where they went as the goal inputs: where they were 3 s later, or where they picked something up (item); its
copy loss teaches the specialist to follow that way in their style from the first round.
"""
import math
import sys
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import goals  # noqa: E402
import intent  # noqa: E402
import network  # noqa: E402
import observations  # noqa: E402
import train  # noqa: E402
import walking  # noqa: E402

GOAL = len(walking.GOAL_INPUTS)                 # 12
REWARD = {"progress": 0.5, "arrival": 1.0, "stuck": -0.5, "found": 0.3, "explored": 0.2, "death": -1.0, "taken": -0.005,
          "force_height": 1.0, "fall": -1.0}       # (fall: a deadly fall costs this beside the death: section 15)
FORCE_RISE = 100.0                              # (units: the engine's WALK_FORCE_RISE, NAV_LEDGE_MIN)
FOUND_GAP_S = 2.0
WAY_EVERY = 10                                  # the engine finds the route again every 10 steps (0.5 s)


def from_copy(copy, goal=GOAL):
    """A navigation specialist begun as this copy (network.Network): its tensors, the layer that joins it all wider by
    the goal inputs, weighed zero (it answers as the copy does, whatever its goal)."""
    out = network.Network()
    base = copy.part("copy") if copy.parts() != ["copy"] else copy
    out.header = dict(base.header)
    out.header["goal"] = goal
    out.tensors = dict(base.tensors)
    w = base.tensors["trunk.w"]
    out.tensors["trunk.w"] = np.concatenate([w, np.zeros((w.shape[0], goal), np.float32)], 1)
    return out


def goal_of(rows):
    return np.asarray(rows["goal"]) if "goal" in rows.dtype.names else np.full(len(rows), -1)


def chosen(rows, kind):
    """The steps a specialist chose (sv_ai_padawan.cpp Pad_Steps, network.py chooser): kind "navigation" a goal of hunt,
    escape, item or roam; "combat" a goal of combat, or without a goal the intent model's combat."""
    g = goal_of(rows)
    if kind == "navigation":
        return (g >= 0) & (g < 4)
    combat = np.asarray(rows["combat"]) == 1 if "combat" in rows.dtype.names else np.zeros(len(rows), bool)
    return np.where(g >= 0, g == goals.COMBAT, combat)


def positions(rows, spec):
    sf = spec.self_floats
    s = np.asarray(rows["selffloat"], np.float64)
    return s[:, [sf.index("posx"), sf.index("posy"), sf.index("posz")]] * walking.POS_SCALE, s[:, sf.index("placed")] > 0


def rewards(rows, spec, known=None, seen=None, pspec=None):
    """Each step's reward (T,) for the navigation specialist (the docstring) and the step's parts, summed, for the
    report. known: the cells of the walking map the game began with (a set of walking.cell keys). seen, pspec: what
    perception made of the steps (a mode of kind A4): a deadly fall's chance as shaping (practice.fall_potential)."""
    import practice                 # (here: practice imports this module)
    sf, ef = spec.self_floats, spec.ent_floats
    T = len(rows)
    per_s = 1000.0 / spec.step
    tally = np.asarray(rows["tally"], np.float64)
    ti = {name: observations.TALLIES.index(name) for name in observations.TALLIES}
    d = np.diff(tally, axis=0)
    s = np.asarray(rows["selffloat"], np.float32)
    life = (s[:, sf.index("health")] + s[:, sf.index("armor")]) * 100.0
    dead = s[:, sf.index("dead")] > 0
    taken = np.where(dead[:-1], 0.0, np.maximum(0.0, life[:-1] - life[1:]))
    deaths = np.clip(d[:, ti["killed"]], 0, 5)
    kills = np.clip(d[:, ti["score"]], -1, 5)
    g = goal_of(rows)
    nav = (g >= 0) & (g < 4)
    ev = np.asarray(rows["goalevent"]) if "goalevent" in rows.dtype.names else np.zeros(T, np.int64)
    secs = np.asarray(rows["goalto"], np.float64)[:, 3] if "goalto" in rows.dtype.names else np.zeros(T)
    new = (ev & observations.EVENT_NEW) > 0
    same = nav[:-1] & nav[1:] & ~new[1:]
    progress = np.where(same, np.clip(secs[:-1] - secs[1:], -1.0, 1.0), 0.0)
    arrived = (ev[1:] & observations.EVENT_ARRIVED) > 0
    stuck = (ev[1:] & observations.EVENT_STUCK) > 0
    falling = s[:, sf.index("fallingtodeath")] > 0 if "fallingtodeath" in sf else np.zeros(T, bool)
    fell = (deaths > 0) & (np.convolve(falling.astype(np.float32), np.ones(int(2 * per_s)), "full")[:T][:-1] > 0)

    # enemies it had not seen for a while, seen while hunting or roaming
    ent = np.asarray(rows["entfloat"], np.float32).reshape(T, spec.slots, -1)
    there = np.asarray(rows["there"]) > 0
    e = lambda n: ent[:, :, ef.index(n)]        # noqa: E731
    enemy = there & (e("player") > 0) & (e("dead") == 0) & (e("seen") > 0)
    if "sameteam" in ef:
        enemy &= e("sameteam") == 0
    who = np.asarray(rows["who"]).reshape(T, -1) if "who" in rows.dtype.names else None
    found = np.zeros(T - 1)
    if who is not None:
        last, gap = {}, int(FOUND_GAP_S * per_s)
        looking = (g == 0) | (g == 3)
        for t in range(T):
            for k in np.nonzero(enemy[t])[0]:
                j = int(who[t, k])
                if t and looking[t - 1] and t - last.get(j, -10 ** 9) > gap:
                    found[t - 1] += 1
                last[j] = t
    # places the walking map did not have
    explored = np.zeros(T - 1)
    pos, placed = positions(rows, spec)
    if known is not None:
        # (a place stood on, as the walking map takes them: a step in the air is no place of its own, or every
        # jump would be new ground)
        ground = s[:, sf.index("onground")] > 0
        if "fallingtodeath" in sf:
            ground &= s[:, sf.index("fallingtodeath")] == 0
        been = set()
        for t in range(1, T):
            if placed[t] and not dead[t] and ground[t]:
                c = walking.cell(*pos[t])
                if c not in known and c not in been:
                    explored[t - 1] = 1
                been.add(c)

    # arrivals at a height only a Force jump reaches: the place FORCE_RISE above where it was when it chose it
    force_up = np.zeros(T - 1)
    chose_z = None
    for t in range(T):
        if not nav[t]:
            chose_z = None
            continue
        if t and ev[t] & observations.EVENT_ARRIVED and chose_z is not None and placed[t] and pos[t, 2] - chose_z >= FORCE_RISE:
            force_up[t - 1] = 1
        if new[t] or chose_z is None:
            chose_z = pos[t, 2] if placed[t] else None

    r = (REWARD["progress"] * progress + REWARD["arrival"] * arrived + REWARD["stuck"] * stuck + REWARD["found"] * found
         + REWARD["explored"] * explored + REWARD["death"] * deaths + REWARD["taken"] * taken + REWARD["fall"] * fell
         + REWARD["force_height"] * force_up)
    # how long each target took (from its choosing to its arrival), and each hunt
    took, hunts, since = [], [], None
    for t in range(T):
        if not nav[t]:
            since = None
            continue
        # (an arrival and the next target's choosing can be one step: the arrival is timed first)
        if ev[t] & observations.EVENT_ARRIVED and since is not None:
            took.append((t - since) / per_s)
            if g[t] == 0:
                hunts.append((t - since) / per_s)
            since = None
        if new[t] or since is None:
            since = t
    parts = {"kills": float(np.maximum(kills, 0).sum()), "deaths": float(deaths.sum()), "suicides": float(np.maximum(-kills, 0).sum()),
             "dealt": 0.0, "taken": float(taken.sum()), "arrivals": float(arrived.sum()), "stucks": float(stuck.sum()),
             "falls": float(fell.sum()), "found": float(found.sum()), "explored": float(explored.sum()),
             "progress": float(progress.sum()), "nav_steps": float(nav.sum()), "took_s": float(sum(took)), "took_n": len(took),
             "hunt_s": float(sum(hunts)), "hunt_n": len(hunts), "force_heights": float(force_up.sum())}
    if seen is not None:
        dead = np.asarray(rows["selffloat"])[:, sf.index("dead")] > 0
        r = r + practice.fall_potential(T, dead, seen, pspec)
    return r.astype(np.float32), parts


def known_cells(path):
    """The cells of a walking map (walking.cell keys): those its games began with."""
    try:
        return set(walking.WalkingMap.load(path).nodes)
    except (OSError, ValueError):
        return set()


def hindsight(paths, spec, walk_dir, window, most=600, rng=None, say=print):
    """Its person's own play with the goals they had: [(window of rows, goal inputs (W, GOAL))], windows of `window`
    steps that are half or more hunt, escape, item or roam, at most `most` of them; each step of one of those goals has
    the way (its walking map's, as the engine finds it) to where they went: where they were 3 s later, or where they
    picked something up (item)."""
    rng = rng or np.random.default_rng(1)
    found = []
    maps = {}
    for f in walking.files_of(paths):
        try:
            o = observations.Observations(f)
        except (ValueError, OSError):
            continue
        name = o.info.get("map", "").strip().lower()
        if "placed" not in o.spec.self_floats:
            continue
        for _client, rows in o.by_client().items():
            flags = int(rows["flags"][0])
            if flags & (observations.FLAG_NETWORK | observations.FLAG_BOT):
                continue
            rows = np.array(observations.conform(rows, o.spec, spec))
            for part in train.stretches(rows, spec):
                if len(part) < window:
                    continue
                X, w = intent.inputs(part, spec)
                g, _esc = goals.labels(part, spec, X, w)
                _pos, placed = positions(part, spec)
                nav = ((g >= 0) & (g < 4) & placed).astype(np.int64)
                csum = np.concatenate([[0], np.cumsum(nav)])
                starts = np.nonzero(csum[window:] - csum[:-window] >= window // 2)[0]
                last = -window
                for a in starts:
                    if a - last >= window:
                        found.append((name, part, int(a), g))
                        last = a
    if not found:
        return []
    pick = rng.permutation(len(found))[:most]
    out = []
    per_s = 1000.0 / spec.step
    three = int(round(3 * per_s))
    for k in pick:
        name, part, a, g = found[int(k)]
        if name not in maps:
            p = Path(walk_dir) / f"{name}.jkpw"
            maps[name] = walking.WalkingMap.load(p) if name and p.exists() else None
        m = maps[name]
        rows = part[a:a + window]
        out.append((rows, goal_inputs_of(part, spec, a, window, g, m, three)))
    say(f"  its person's own going places: {len(out)} stretches of {window} steps (of {len(found)}), the way to where they went")
    return out


def goal_inputs_of(part, spec, a, window, g, m, three):
    """The goal inputs (window, GOAL) of a stretch of a person's play from step a: for each step of a goal of the
    navigation specialist's, the way to where they went (3 s later; item: where they next picked something up)."""
    sf = spec.self_floats
    s = np.asarray(part["selffloat"], np.float64)
    pos, placed = positions(part, spec)
    life = (s[:, sf.index("health")] + s[:, sf.index("armor")]) * 100
    gain = np.concatenate([[0.0], life[1:] - life[:-1]])
    pickup = np.nonzero(gain >= goals.PICKUP)[0]
    out = np.zeros((window, GOAL), np.float32)
    path, routed_to = None, None
    for t in range(a, min(a + window, len(part))):
        if not (0 <= g[t] < 4) or not placed[t]:
            path = None
            continue
        end = min(t + three, len(part) - 1)
        if g[t] == 2:
            nxt = pickup[(pickup > t) & (pickup <= t + three)]
            end = int(nxt[0]) if len(nxt) else end
        if not placed[end]:
            continue
        here, there = tuple(pos[t]), tuple(pos[end])
        if m is None:
            way = walking.WalkingMap.way_straight(here, there)
        elif path is None or (t - a) % WAY_EVERY == 0 or routed_to is None:
            m._prepare()
            na, nb = m.nearest(here), m.nearest(there)
            path = m.route(na, nb)[0] if na is not None and nb is not None else None
            routed_to = there
            way = m.carrots(path, here, there) if path else walking.WalkingMap.way_straight(here, there)
            path = path or []
        else:
            way = m.along_route(path, here, there)
        ysin, ycos = s[t, sf.index("mapyawsin")], s[t, sf.index("mapyawcos")]
        out[t - a] = walking.goal_inputs(walking.GOAL_KINDS[int(g[t])], here, ysin, ycos, way)
    return out


def merge_back(added_dir, data_dir, say=print):
    """What a training's games added to the walking maps (its folder's walking_added/: the learners' own moves) merged
    into the AI Padawans' folder's walking/. Returns the places added, by map."""
    added = {}
    for p in sorted(Path(added_dir).glob("*.jkpw")):
        dest = Path(data_dir) / p.name
        whole = walking.WalkingMap.load(dest) if dest.exists() else walking.WalkingMap(p.stem)
        before = len(whole.nodes)
        whole.merge(walking.WalkingMap.load(p))
        dest.parent.mkdir(parents=True, exist_ok=True)
        whole.save(dest)
        added[p.stem] = len(whole.nodes) - before
        say(f"  the walking map of {p.stem}: {added[p.stem]} places added ({len(whole.nodes)} in all)")
    return added


def mean_or_none(total, n):
    return round(total / n, 1) if n else None


def finite(x):
    return x if isinstance(x, (int, float)) and math.isfinite(x) else None
