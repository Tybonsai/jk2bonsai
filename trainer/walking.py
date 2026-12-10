"""Walking maps: where players went on a map, made from play, for finding the way to a place out of sight.

    python trainer/walking.py build <obs files or folders> --out <walking folder>   merge play into the maps
    python trainer/walking.py show <walking folder or file>                          what a map holds
    python trainer/walking.py picture <file.jkpw> --out <file.png>                   the map from above
    python trainer/walking.py route <file.jkpw> x y z  x y z                         a route, as the engine finds it

A map's walking map (walking/<map>.jkpw of the AI Padawans' folder) is made only of play: cells of the map
(64 by 64 units, a layer every 48 units of height) that players stood in, and the moves they made from
one such cell to another, walking, jumping or dropping, with the seconds the move took. A route through a
jump to a ledge exists exactly when somebody made that jump. Stock bots' play is left out (they follow
bot routes); people's play and AI Padawans' (their practice and the servers' games) are kept. A move that
ends in a death within 1.5 s is left out (a fall, or worse), and so is one longer than 4 s.

Each cell also keeps how long people stood there and how many enemies were in sight from it on average:
how much it shows of the map, measured (its sight).

The engine reads the same files (src/qcommon/ai_padawan_walk.cpp) and finds a route the same way: the
cells nearest the start and the target, then A* on seconds, the answer two carrots, the points about 1
and 3 seconds along the route, and the seconds left. Both are written to give the same answer; the
test (game_test.py walking) holds them to it. With no map, or no route, the carrots are on the straight
line to the target and the answer says it found no route.

File: "JKPW", u32 version (1), u32 the map name's length, the name, u32 nodes, u32 edges; each node: i32
cx cy cz, f64 the sums of x y z, f64 steps stood there, f64 of them people's, f64 enemies in sight
summed; each edge: i32 from, to (node rows), f64 times made, f64 seconds summed, f64 of them through
the air. Nodes are in order of (cx, cy, cz); edges in order of (from, to). Merging adds the sums.
"""
import argparse
import heapq
import math
import struct
import sys
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import observations  # noqa: E402

MAGIC, VERSION = b"JKPW", 1
CELL, LAYER = 64.0, 48.0          # units
POS_SCALE = 4096.0                # a recorded place is units / 4096
RUN = 250.0                       # units a second, a run: the cost of a move is at least its length at this
HEUR = 1000.0                     # units a second for A*'s guess (a Force-sped jump is about this)
MAX_MOVE_S = 4.0                  # a move longer than this is not a move
TELEPORT = 160.0                  # units in one step: a respawn or a teleporter, not a move
AIR_S = 0.3                       # a move with this long off the ground is a jump or a drop
DEATH_S = 1.5                     # a move this close before a death is left out
CARROTS = (1.0, 3.0)              # seconds along the route
EXPAND = 50000                    # A* gives up after this many cells
GOAL_KINDS = ("hunt", "escape", "item", "roam")
GOAL_INPUTS = ("goal.hunt", "goal.escape", "goal.item", "goal.roam",
               "carrot1.forward", "carrot1.right", "carrot1.up", "carrot3.forward", "carrot3.right", "carrot3.up",
               "route.seconds", "route.found")
UNIT = 512.0                      # a carrot's place in these units
SECONDS = 10.0                    # the seconds left in these, at most 1


def cell(x, y, z):
    return (int(math.floor(x / CELL)), int(math.floor(y / CELL)), int(math.floor(z / LAYER)))


class WalkingMap:
    def __init__(self, name=""):
        self.name = name
        self.nodes = {}     # (cx, cy, cz): [sx, sy, sz, steps, people, seen]
        self.edges = {}     # ((cx, cy, cz), (cx, cy, cz)): [count, seconds, air]
        self._ready = False

    # --- reading and writing

    @classmethod
    def load(cls, path):
        data = Path(path).read_bytes()
        if data[:4] != MAGIC:
            raise ValueError(f"{path} is not a walking map")
        version, n = struct.unpack_from("<II", data, 4)
        if version != VERSION:
            raise ValueError(f"{path}: version {version} of a walking map, this reads {VERSION}")
        at = 12
        name = data[at:at + n].decode("latin-1")
        at += n
        nn, ne = struct.unpack_from("<II", data, at)
        at += 8
        out = cls(name)
        keys = []
        for _ in range(nn):
            cx, cy, cz, *v = struct.unpack_from("<3i6d", data, at)
            at += 12 + 48
            keys.append((cx, cy, cz))
            out.nodes[(cx, cy, cz)] = list(v)
        for _ in range(ne):
            a, b, *v = struct.unpack_from("<2i3d", data, at)
            at += 8 + 24
            out.edges[(keys[a], keys[b])] = list(v)
        return out

    def save(self, path):
        keys = sorted(self.nodes)
        row = {k: i for i, k in enumerate(keys)}
        edges = sorted(((row[a], row[b]), v) for (a, b), v in self.edges.items())
        name = self.name.encode("latin-1")
        out = [MAGIC, struct.pack("<II", VERSION, len(name)), name, struct.pack("<II", len(keys), len(edges))]
        out += [struct.pack("<3i6d", *k, *self.nodes[k]) for k in keys]
        out += [struct.pack("<2i3d", a, b, *v) for (a, b), v in edges]
        Path(path).parent.mkdir(parents=True, exist_ok=True)
        tmp = Path(str(path) + ".part")
        tmp.write_bytes(b"".join(out))
        tmp.replace(path)

    def merge(self, other):
        for k, v in other.nodes.items():
            have = self.nodes.setdefault(k, [0.0] * 6)
            for i in range(6):
                have[i] += v[i]
        for k, v in other.edges.items():
            have = self.edges.setdefault(k, [0.0] * 3)
            for i in range(3):
                have[i] += v[i]
        self._ready = False

    # --- made from play

    def add_rows(self, rows, spec, people):
        """One client's records (in order) of this map."""
        sf, ef = spec.self_floats, spec.ent_floats
        if "placed" not in sf or not len(rows):
            return 0
        s = np.asarray(rows["selffloat"], np.float64)
        T = len(rows)
        ent = np.asarray(rows["entfloat"], np.float32).reshape(T, spec.slots, -1)
        there = np.asarray(rows["there"]) > 0
        e = lambda n: ent[:, :, ef.index(n)]        # noqa: E731
        enemy = there & (e("player") > 0) & (e("dead") == 0) & (e("seen") > 0)
        if "sameteam" in ef:
            enemy &= e("sameteam") == 0
        seen = enemy.sum(1)
        placed = s[:, sf.index("placed")] > 0
        pos = s[:, [sf.index("posx"), sf.index("posy"), sf.index("posz")]] * POS_SCALE
        ground = s[:, sf.index("onground")] > 0
        dead = s[:, sf.index("dead")] > 0
        if "fallingtodeath" in sf:
            dead |= s[:, sf.index("fallingtodeath")] > 0
        time = np.asarray(rows["time"], np.int64)
        step_s = spec.step / 1000.0
        moves, deaths, made = [], [], 0
        last = None              # [cell, the step it was last on the ground in it]
        air = 0                  # steps off the ground since
        for t in range(T):
            if t and time[t] - time[t - 1] > spec.step * 2:
                last = None
            if dead[t]:
                if not deaths or deaths[-1] != t - 1:
                    deaths.append(t)
                last = None
                continue
            if not placed[t]:
                last = None
                continue
            if t and placed[t - 1] and float(np.linalg.norm(pos[t] - pos[t - 1])) > TELEPORT:
                last = None
            if not ground[t]:
                air += 1
                continue
            k = cell(*pos[t])
            node = self.nodes.setdefault(k, [0.0] * 6)
            node[0] += pos[t][0]
            node[1] += pos[t][1]
            node[2] += pos[t][2]
            node[3] += 1
            node[4] += 1 if people else 0
            node[5] += float(seen[t])
            made += 1
            if last is not None and k != last[0]:
                secs = (time[t] - time[last[1]]) / 1000.0 if time[t] > time[last[1]] else (t - last[1]) * step_s
                if secs <= MAX_MOVE_S:
                    moves.append((last[0], k, secs, air * step_s >= AIR_S, t))
            if last is None or k != last[0]:
                last = [k, t]
            else:
                last[1] = t
            air = 0
        for a, b, secs, was_air, t in moves:
            if any(0 <= d - t <= DEATH_S / step_s for d in deaths):
                continue
            edge = self.edges.setdefault((a, b), [0.0] * 3)
            edge[0] += 1
            edge[1] += secs
            edge[2] += 1 if was_air else 0
        self._ready = False
        return made

    # --- finding a route

    def _prepare(self):
        if self._ready:
            return
        self.keys = sorted(self.nodes)
        self.row = {k: i for i, k in enumerate(self.keys)}
        self.mean = []
        for k in self.keys:
            v = self.nodes[k]
            n = v[3] if v[3] > 0 else 1.0
            self.mean.append((v[0] / n, v[1] / n, v[2] / n))
        self.out = [[] for _ in self.keys]
        self.cost = {}
        for (a, b), v in sorted(self.edges.items(), key=lambda kv: (self.row[kv[0][0]], self.row[kv[0][1]])):
            i, j = self.row[a], self.row[b]
            gap = v[1] / v[0] if v[0] > 0 else 0.0
            cost = max(gap, dist(self.mean[i], self.mean[j]) / RUN)
            self.out[i].append((j, cost))
            self.cost[(i, j)] = cost
        self._ready = True

    def nearest(self, p):
        """The row of the cell nearest a place (within two cells around and one layer up or down), -1 if none."""
        self._prepare()
        cx, cy, cz = cell(*p)
        best, best_d = -1, 0.0
        for r in (1, 2):
            for dx in range(-r, r + 1):
                for dy in range(-r, r + 1):
                    for dz in (-1, 0, 1):
                        i = self.row.get((cx + dx, cy + dy, cz + dz), -1)
                        if i < 0:
                            continue
                        m = self.mean[i]
                        ex, ey, ez = m[0] - p[0], m[1] - p[1], 2.0 * (m[2] - p[2])
                        d = ex * ex + ey * ey + ez * ez
                        if best < 0 or d < best_d or (d == best_d and i < best):
                            best, best_d = i, d
            if best >= 0:
                return best
        return -1

    def route(self, a, b):
        """The rows from a to b by A* on seconds ([a] when a is b), and the seconds; (None, 0) when none."""
        self._prepare()
        if a < 0 or b < 0:
            return None, 0.0
        if a == b:
            return [a], 0.0
        goal = self.mean[b]
        g = {a: 0.0}
        came = {}
        heap = [(dist(self.mean[a], goal) / HEUR, a)]
        expanded = 0
        while heap:
            f, i = heapq.heappop(heap)
            if f != g[i] + dist(self.mean[i], goal) / HEUR:
                continue
            if i == b:
                path = [b]
                while path[-1] != a:
                    path.append(came[path[-1]])
                return path[::-1], g[b]
            expanded += 1
            if expanded > EXPAND:
                break
            for j, cost in self.out[i]:
                ng = g[i] + cost
                if j not in g or ng < g[j]:
                    g[j] = ng
                    came[j] = i
                    heapq.heappush(heap, (ng + dist(self.mean[j], goal) / HEUR, j))
        return None, 0.0

    def way(self, start, target):
        """(carrot at 1 s, carrot at 3 s, seconds left, found a route) from a place to a place."""
        self._prepare()
        a, b = self.nearest(start), self.nearest(target)
        path, _secs = self.route(a, b)
        if path is None:
            return self.way_straight(start, target)
        return self.carrots(path, start, target)

    def carrots(self, path, start, target):
        # from where it is to the route's second cell at a run, along the route's moves, then from the last
        # cell to the target at a run (one cell: straight to the target)
        points = [tuple(start)] + [self.mean[i] for i in path[1:]] + [tuple(target)]
        times = [dist(points[0], points[1]) / RUN]
        for n in range(1, len(path) - 1):
            times.append(self.cost[(path[n], path[n + 1])])
        if len(path) > 1:
            times.append(dist(points[-2], points[-1]) / RUN)
        total = 0.0
        for t in times:
            total += t
        out = []
        for t in CARROTS:
            out.append(along(points, times, t))
        return out[0], out[1], total, True

    def along_route(self, path, start, target):
        """way() along a route already found, from where it is now (the engine between searches: the nearest of
        the route's first 8 cells, then on along the route)."""
        self._prepare()
        if not path:
            return self.way_straight(start, target)
        best, best_d = 0, 0.0
        for k in range(min(len(path), 8)):
            d = dist(self.mean[path[k]], start)
            if not k or d < best_d:
                best, best_d = k, d
        return self.carrots(path[best:], start, target)

    @staticmethod
    def way_straight(start, target):
        d = dist(start, target)
        out = []
        for t in CARROTS:
            f = min(t * RUN, d) / d if d > 0 else 0.0
            out.append(tuple(start[i] + (target[i] - start[i]) * f for i in range(3)))
        return out[0], out[1], d / RUN, False


def dist(p, q):
    dx, dy, dz = p[0] - q[0], p[1] - q[1], p[2] - q[2]
    return math.sqrt(dx * dx + dy * dy + dz * dz)


def along(points, times, t):
    acc = 0.0
    for n in range(len(times)):
        if acc + times[n] >= t and times[n] > 0:
            f = (t - acc) / times[n]
            p, q = points[n], points[n + 1]
            return tuple(p[i] + (q[i] - p[i]) * f for i in range(3))
        acc += times[n]
    return tuple(points[-1])


def goal_inputs(kind, origin, yaw_sin, yaw_cos, way):
    """The navigation specialist's 12 goal inputs (GOAL_INPUTS) for a goal kind (a name of GOAL_KINDS) from
    where it is, which way it faces (its view's yaw), and way()'s answer."""
    c1, c3, secs, found = way
    out = [1.0 if kind == k else 0.0 for k in GOAL_KINDS]
    for c in (c1, c3):
        dx, dy, dz = c[0] - origin[0], c[1] - origin[1], c[2] - origin[2]
        out += [clamp((dx * yaw_cos + dy * yaw_sin) / UNIT, -4, 4), clamp((dx * yaw_sin - dy * yaw_cos) / UNIT, -4, 4),
                clamp(dz / UNIT, -4, 4)]
    out += [min(secs / SECONDS, 1.0), 1.0 if found else 0.0]
    return out


def clamp(v, lo, hi):
    return lo if v < lo else hi if v > hi else v


# --- building from observation files

def files_of(paths):
    out = []
    for p in map(Path, paths):
        out += sorted(p.rglob("*.obs")) if p.is_dir() else [p]
    return out


def build(paths, out_dir, say=print, bots=False, padawans=False):
    """Merges the play of these observation files into out_dir's walking maps: {map: steps stood added}. bots: stock
    bots' play too (only for tests: they follow bot routes); padawans: AI Padawans' (a network chose their input:
    NAVIGATION TRAINING's learners, which find their own ways)."""
    added, maps = {}, {}
    for f in files_of(paths):
        try:
            o = observations.Observations(f)
        except (ValueError, OSError) as e:
            say(f"  {f.name}: {e}")
            continue
        name = o.info.get("map", "").strip().lower()
        if not name or "placed" not in o.spec.self_floats:
            continue
        m = maps.setdefault(name, WalkingMap(name))
        for _c, rows in o.by_client().items():
            flags = int(rows["flags"][0])
            if flags & observations.FLAG_BOT and not bots and not (padawans and flags & observations.FLAG_NETWORK):
                continue
            added[name] = added.get(name, 0) + m.add_rows(rows, o.spec, people=not flags & observations.FLAG_NETWORK)
    out_dir = Path(out_dir)
    for name, m in maps.items():
        if not added.get(name):
            continue
        path = out_dir / f"{name}.jkpw"
        whole = WalkingMap.load(path) if path.exists() else WalkingMap(name)
        whole.merge(m)
        whole.save(path)
        say(f"  {name}: {added[name]} steps of play added; {len(whole.nodes)} cells, {len(whole.edges)} moves")
    return added


def describe(m):
    air = sum(1 for v in m.edges.values() if v[0] and v[2] / v[0] >= 0.5)
    people = sum(v[4] for v in m.nodes.values())
    steps = sum(v[3] for v in m.nodes.values())
    return (f"{m.name}: {len(m.nodes)} cells, {len(m.edges)} moves ({air} through the air), "
            f"{steps / 20 / 60:.0f} minutes stood ({people / max(steps, 1):.0%} people's)")


def picture(m, out, size=1024):
    """The map from above: cells shaded by height, their sight as their size, moves through the air in red."""
    from PIL import Image, ImageDraw
    m._prepare()
    xs = [p[0] for p in m.mean]
    ys = [p[1] for p in m.mean]
    zs = [p[2] for p in m.mean]
    lo_x, hi_x, lo_y, hi_y = min(xs), max(xs), min(ys), max(ys)
    span = max(hi_x - lo_x, hi_y - lo_y, 1.0)
    k = (size - 40) / span
    to = lambda p: (20 + (p[0] - lo_x) * k, size - 20 - (p[1] - lo_y) * k)     # noqa: E731
    lo_z, hi_z = min(zs), max(zs)
    img = Image.new("RGB", (size, size), (16, 16, 20))
    draw = ImageDraw.Draw(img)
    for through_air in (False, True):
        for i, moves in enumerate(m.out):
            for j, _c in moves:
                v = m.edges[(m.keys[i], m.keys[j])]
                if (v[0] and v[2] / v[0] >= 0.5) == through_air:
                    draw.line([to(m.mean[i]), to(m.mean[j])], fill=(220, 60, 50) if through_air else (70, 70, 80), width=1)
    sights = [m.nodes[key][5] / max(m.nodes[key][3], 1) for key in m.keys]
    top = max(max(sights), 1e-6)
    for i, p in enumerate(m.mean):
        h = (p[2] - lo_z) / max(hi_z - lo_z, 1.0)
        c = (int(60 + 180 * h), int(90 + 150 * h), int(200 - 80 * h))
        r = 1.5 + 4 * sights[i] / top
        x, y = to(p)
        draw.ellipse([x - r, y - r, x + r, y + r], fill=c)
    draw.text((10, 6), f"{m.name} from above: yellow high, blue low; bigger: more enemies in sight; grey: walking; red: jumps and drops",
              fill=(230, 230, 230))
    img.save(out)


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    sub = ap.add_subparsers(dest="what", required=True)
    b = sub.add_parser("build")
    b.add_argument("obs", nargs="+")
    b.add_argument("--out", required=True)
    b.add_argument("--bots", action="store_true", help="stock bots' play too (for tests)")
    s = sub.add_parser("show")
    s.add_argument("path")
    p = sub.add_parser("picture")
    p.add_argument("path")
    p.add_argument("--out", required=True)
    r = sub.add_parser("route")
    r.add_argument("path")
    r.add_argument("xyz", nargs=6, type=float)
    args = ap.parse_args()
    if args.what == "build":
        build(args.obs, args.out, bots=args.bots)
    elif args.what == "show":
        path = Path(args.path)
        for f in sorted(path.glob("*.jkpw")) if path.is_dir() else [path]:
            print(describe(WalkingMap.load(f)))
    elif args.what == "picture":
        picture(WalkingMap.load(args.path), args.out)
        print(args.out)
    else:
        m = WalkingMap.load(args.path)
        a, b = tuple(args.xyz[:3]), tuple(args.xyz[3:])
        path, secs = m.route(m.nearest(a), m.nearest(b))
        print("cells:", None if path is None else len(path), f"seconds {secs:.2f}")
        c1, c3, left, found = m.way(a, b)
        print("carrots:", [round(v, 1) for v in c1], [round(v, 1) for v in c3], f"left {left:.2f} s, route {found}")


if __name__ == "__main__":
    main()
