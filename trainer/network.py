"""The network that plays an AI Padawan, as a file and as arithmetic (the engine's is src/server/sv_ai_padawan.cpp).

    python trainer/network.py <file.jkpn>                       what is in it
    python trainer/network.py <file.jkpn> --check <file.obs>    the engine's own answers, worked out again

A network file is "JKPN", a version, a header of text lines (its kind, the version of what a bot sees
and does that it was made for, its sizes), then tensors by name. Network(path) reads one, save()
writes one, and forward() is the same arithmetic the engine does, in numpy: a step's observation and
what the network remembered to a number for each choice. --check takes the steps of an observation
file that a network played (their logits are in it) and works them out again from the observations:
the two agree when the file, the engine and this file mean the same network.

Kind A1: each named number (a weapon, an animation) is a row of a table; the bot's own state goes
through two layers; each thing around it through two of its own; the things are weighed by what the
bot's state asks for (attention, several heads) and the most of each is kept; one layer joins it all;
a gated recurrent unit remembers; two layers give the choices.

Kind A2 is A1 with a style: a table of D numbers for each player it learned from (tensor "style",
the header's "styles" names them: "me" is the player whose AI Padawan the network is), and the layer
that joins it all also takes the AI Padawan's style: its network's own, the row "me"; all zeros
where the network has no such row (how people play in general).

A navigation specialist (a padawan's file's "navigation" part) is its copy's shape with one more thing that
layer takes, after the style: its goal (header "goal": how many numbers, walking.py GOAL_INPUTS), where it is
going and the way there, which the engine works out each step (ai_padawan_goals.cpp) and writes in the
observations file (goalf).

Kind P1 is perception (perception_model.py; the engine's ai_padawan_perception.cpp): what every padawan of version 4
understands of a step, with a memory of each player in the game. Perception here (class Perception) is its arithmetic
step by step, as the engine does it. Kind A4 is a padawan on it: each part (the copy, the specialists) is A1's shape
reading perception's numbers in place of what a bot sees (header "perception": the id of the one it was made with;
perception_model.perceived_spec), and its intent model is of kind I2 (intent.py: I1's inputs and perception's).
--check of an A4 file works each step out through perception first.
"""
import argparse
import struct
import sys
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import observations  # noqa: E402


class Network:
    def __init__(self, path=None):
        self.header, self.tensors = {}, {}
        if path is not None:
            data = Path(path).read_bytes()
            magic, version, length = struct.unpack_from("<4sII", data, 0)
            if magic != b"JKPN" or version != 1:
                raise ValueError(f"{path} is not a network file of this version")
            at = 12
            for line in data[at:at + length].decode("latin-1").splitlines():
                key, _, rest = line.partition(" ")
                self.header[key] = rest
            at += length
            (count,) = struct.unpack_from("<I", data, at)
            at += 4
            for _ in range(count):
                (n,) = struct.unpack_from("<I", data, at)
                name = data[at + 4:at + 4 + n].decode("latin-1")
                at += 4 + n
                (dims,) = struct.unpack_from("<I", data, at)
                shape = struct.unpack_from(f"<{dims}I", data, at + 4)
                at += 4 + 4 * dims
                size = int(np.prod(shape))
                self.tensors[name] = np.frombuffer(data, "<f4", size, at).reshape(shape).copy()
                at += 4 * size

    def save(self, path):
        header = "".join(f"{k} {v}\n" for k, v in self.header.items()).encode("latin-1")
        out = [b"JKPN", struct.pack("<II", 1, len(header)), header, struct.pack("<I", len(self.tensors))]
        for name, t in self.tensors.items():
            raw = name.encode("latin-1")
            out += [struct.pack("<I", len(raw)), raw, struct.pack("<I", t.ndim), struct.pack(f"<{t.ndim}I", *t.shape),
                    np.ascontiguousarray(t, "<f4").tobytes()]
        Path(path).parent.mkdir(parents=True, exist_ok=True)
        Path(path).write_bytes(b"".join(out))

    @property
    def styles(self):
        """The profile ids of the style table's rows, in order (none for kind A1)."""
        return self.header.get("styles", "").split()

    def own_style(self):
        """The D numbers an AI Padawan of this network is given, as the engine gives them (sv_ai_padawan.cpp
        Pad_Style): its own row, "me"; zeros where it has none; None for kind A1, which has no style."""
        if "style" not in self.tensors:
            return None
        table, rows = self.tensors["style"], self.styles
        if "me" in rows:
            return np.array(table[rows.index("me")], np.float32)
        return np.zeros(table.shape[1], np.float32)

    @property
    def sizes(self):
        return {k: int(self.header[k]) for k in ("H", "E", "heads", "G")}

    def weights(self):
        return sum(t.size for t in self.tensors.values())

    def _linear(self, name, x, relu):
        y = self.tensors[name + ".w"] @ x + self.tensors[name + ".b"]
        return np.maximum(y, 0) if relu else y

    def forward(self, spec, row, hidden, style=None, goal=None):
        """One step: a record of an observation file and what was remembered (G numbers) to the logits and
        what is remembered now. style: the D numbers of its style (own_style; kind A2 only, zeros if None);
        goal: a navigation specialist's goal inputs (zeros if None)."""
        t, f32 = self.tensors, np.float32
        E, G, heads = self.sizes["E"], self.sizes["G"], self.sizes["heads"]
        # (a spec without named numbers, a mode's of kind A4: its records' selfcat and entcat hold nothing)
        own = [row["selffloat"].astype(f32)] + ([t["emb." + table][int(v)] for (_n, table), v in zip(spec.self_cats, row["selfcat"])]
                                                if spec.self_cats else [])
        hs = self._linear("self.1", self._linear("self.0", np.concatenate(own), True), True)
        ent_f = row["entfloat"].reshape(spec.slots, -1).astype(f32)
        ent_c = row["entcat"].reshape(spec.slots, -1) if spec.ent_cats else np.zeros((spec.slots, 0), np.int64)
        around = []
        for k in range(spec.slots):
            if row["there"][k]:
                thing = [ent_f[k]] + [t["emb." + table][int(v)] for (_n, table), v in zip(spec.ent_cats, ent_c[k])]
                around.append(self._linear("ent.1", self._linear("ent.0", np.concatenate(thing), True), True))
        pooled, most = np.zeros(heads * E, f32), np.zeros(E, f32)
        if around:
            e = np.stack(around)
            q = self._linear("query", hs, False).reshape(heads, E)
            score = (q @ e.T) / np.sqrt(f32(E))
            score = np.exp(score - score.max(axis=1, keepdims=True))
            pooled = ((score / score.sum(axis=1, keepdims=True)) @ e).reshape(-1)
            most = e.max(axis=0)
        joined = [hs, pooled, most]
        if "style" in t:
            joined.append(np.zeros(t["style"].shape[1], f32) if style is None else style)
        n_goal = int(self.header.get("goal", 0) or 0)
        if n_goal:
            joined.append(np.zeros(n_goal, f32) if goal is None else np.asarray(goal, f32)[:n_goal])
        x = self._linear("trunk", np.concatenate(joined).astype(f32), True)
        gi = t["gru.wih"] @ x + t["gru.bih"]
        gh = t["gru.whh"] @ hidden + t["gru.bhh"]
        sig = lambda v: 1 / (1 + np.exp(-v))    # noqa: E731
        r, z = sig(gi[:G] + gh[:G]), sig(gi[G:2 * G] + gh[G:2 * G])
        new = np.tanh(gi[2 * G:] + r * gh[2 * G:])
        hidden = ((1 - z) * new + z * hidden).astype(f32)
        logits = self._linear("head.1", self._linear("head.0", np.concatenate([hidden, x]), True), False)
        return logits.astype(f32), hidden

    # ---- parts: a padawan's file holds its copy (the tensors without a prefix, what an older game plays), and may
    # hold its combat specialist (PARTS "combat": the same tensors named combat.<name>, header "combat 1"), its
    # intent model (PARTS "intent": intent.<name>, its header's lines as intent.<key>; intent.py), its goals model
    # ("goals": goals.<name>, goals.<key>; goals.py) and its navigation specialist ("navigation": the copy's tensors
    # with a goal, navigation.<name>, header "navigation 1" and "navigation.goal <numbers>")

    def has(self, part):
        return any(k.startswith(part + ".") for k in self.tensors)

    def part(self, name):
        """A part as a network of its own: "copy" (the tensors without a prefix), "combat" (with the copy's header:
        it is the same shape), "navigation" (the copy's header and its goal), "intent" (kind I1) or "goals" (G1)."""
        out = Network()
        plain = lambda: {k: v for k, v in self.header.items() if "." not in k and k not in ("combat", "navigation")}  # noqa: E731
        if name == "copy":
            out.header = plain()
            out.tensors = {k: v for k, v in self.tensors.items() if not k.startswith(tuple(p + "." for p in PARTS))}
            return out
        if not self.has(name):
            raise KeyError(f"the file has no {name} part")
        pre = name + "."
        out.tensors = {k[len(pre):]: v for k, v in self.tensors.items() if k.startswith(pre)}
        if name in ("intent", "goals"):
            out.header = {"arch": "I1" if name == "intent" else "G1", "spec": self.header.get("spec")}
            out.header.update({k[len(pre):]: v for k, v in self.header.items() if k.startswith(pre)})
            if out.header.pop("kind", None) == "I2":
                out.header["arch"] = "I2"
        else:
            out.header = plain()
            if name == "navigation":
                out.header["goal"] = self.header.get("navigation.goal", 0)
        return out

    def parts(self):
        return ["copy"] + [p for p in PARTS if self.has(p)]

    def chooser(self, row):
        """Which part chose a step the engine played with this file (sv_ai_padawan.cpp Pad_Steps): "copy", "combat"
        or "navigation". A step with a goal (its record's goal; a goals model's or a drill's): combat the combat
        specialist, hunt, escape, item or roam the navigation specialist; without one, the combat specialist while
        the intent model says combat. A part the file lacks: the copy."""
        fights = self.has("combat") and self.has("intent")
        goal = int(row["goal"]) if "goal" in row.dtype.names else -1
        if goal >= 0:
            if goal == 5 and fights:
                return "combat"
            if goal < 4 and self.has("navigation"):
                return "navigation"
            return "copy"
        if fights and "combat" in row.dtype.names and row["combat"] > 0:
            return "combat"
        return "copy"

    def check(self, obs, limit=400, counts=None):
        """The steps of an observation file that this network played, worked out again: (steps, the largest
        difference from the engine's logits). A bot's steps are taken from its first, as its memory is. Every
        specialist of the file runs every step with its intent model (each keeps its memory) and a step is
        compared with the part that chose it (chooser()); counts, a dict, gets how many steps each part chose."""
        copy = self.part("copy")
        others = {name: self.part(name) for name in ("combat", "navigation")
                  if self.has(name) and (name == "navigation" or self.has("intent"))}
        steps, worst, style = 0, 0.0, copy.own_style()
        styles = {name: net.own_style() for name, net in others.items()}
        spec, seeing = obs.spec, None
        if copy.header.get("arch") == "A4":
            # kind A4: each step through its perception first (found where perception files are kept, or beside the file)
            import perception_model
            pid = copy.header.get("perception", "")
            path = perception_model.find(pid, *perception_model.FOLDERS, Path(obs.path).parent)
            if path is None:
                raise ValueError(f"the perception {pid} it was made with is not here")
            spec = perception_model.perceived_spec(obs.spec)
        elif str(copy.header.get("spec")) != str(obs.spec.hash):
            # a network of an older version on a newer recording: it read the first numbers of each part, as here
            for v in range(obs.spec.version - 1, 1, -1):
                if str(obs.spec.older(v).hash) == str(copy.header.get("spec")):
                    spec = obs.spec.older(v)
                    break
        for _client, rows in obs.by_client().items():
            if not len(rows) or not rows["haslogits"][0]:
                continue
            if spec is not obs.spec and copy.header.get("arch") != "A4":
                rows = observations.conform(rows[:limit], obs.spec, spec)
            hidden = np.zeros(copy.sizes["G"], np.float32)
            memory = {name: np.zeros(copy.sizes["G"], np.float32) for name in others}
            if copy.header.get("arch") == "A4":
                seeing = Perception(path, obs.spec)
            for row in rows[:limit]:
                if not row["haslogits"]:
                    break
                answers = {}
                seen = seeing.perceived(row) if seeing else row
                answers["copy"], hidden = copy.forward(spec, seen, hidden, style)
                for name, net in others.items():
                    goal = row["goalf"] if name == "navigation" and "goalf" in row.dtype.names else None
                    answers[name], memory[name] = net.forward(spec, seen, memory[name], styles[name], goal)
                who = self.chooser(row)
                if counts is not None:
                    counts[who] = counts.get(who, 0) + 1
                worst = max(worst, float(np.abs(answers[who] - row["logits"]).max()))
                steps += 1
        return steps, worst


class Perception:
    """A perception file (kind P1, P2 or P3, perception_model.py) worked out step by step as the engine does it
    (ai_padawan_perception.cpp): for one player, its memories of the others kept between steps (new_game empties them)."""

    CLIENTS, M = 32, 64

    def __init__(self, net, spec):
        self.net = net if isinstance(net, Network) else Network(net)
        if self.net.header.get("arch") not in ("P1", "P2", "P3"):
            raise ValueError("not a perception network (kind P1, P2 or P3)")
        self.rel = 2 if self.net.header["arch"] != "P1" else 0       # (P2: the memory hears hurt-me, I-hit-it)
        self.fight = self.net.header["arch"] == "P3"                 # (P3: it reads version 5's fight)
        self.t = {k: np.asarray(v, np.float32) for k, v in self.net.tensors.items()}
        self.spec = spec
        import perception_model
        self.view_at = spec.self_floats.index("view0dist")
        self.view_len = perception_model.VIEW_LEN
        self.ent_len = perception_model.ent_v4(spec)
        ef = {n: i for i, n in enumerate(spec.ent_floats)}
        self.player, self.dead, self.same = ef["player"], ef["dead"], ef.get("sameteam")
        self.new_game()

    def new_game(self):
        self.mem = np.zeros((self.CLIENTS, self.M), np.float32)
        self.known = np.zeros(self.CLIENTS, bool)

    def _lin(self, name, x, relu):
        y = self.t[name + ".weight"] @ x + self.t[name + ".bias"]
        return np.maximum(y, 0) if relu else y

    def step(self, row):
        """One step of a record: (s, v, e [12, 64], m [12, 64], pred [12, 15], world [11], player [12] whether a
        slot is a player); the memories move on."""
        t, spec, f32 = self.t, self.spec, np.float32
        sf = row["selffloat"].astype(f32)
        ent_f = row["entfloat"].reshape(spec.slots, -1).astype(f32)
        ent_c = row["entcat"].reshape(spec.slots, -1)
        fight, ent_fight = [], [[] for _ in range(spec.slots)]
        if self.fight:
            import perception_model
            fo, fe = perception_model.fight_parts(sf[None], ent_f[None], spec)
            fight, ent_fight = [fo[0]], [[fe[0, k]] for k in range(spec.slots)]
        own = [sf[:self.view_at]] + fight + [t[f"emb.{table}.weight"][int(v)] for (_n, table), v in zip(spec.self_cats, row["selfcat"])]
        s = self._lin("self1", self._lin("self0", np.concatenate(own), True), True)
        v = self._lin("view1", self._lin("view0", sf[self.view_at:self.view_at + self.view_len], True), True)
        e = np.stack([self._lin("ent1", self._lin("ent0", np.concatenate(
            [ent_f[k][:self.ent_len]] + ent_fight[k]
            + [t[f"emb.{table}.weight"][int(c)] for (_n, table), c in zip(spec.ent_cats, ent_c[k])]), True), True)
            for k in range(spec.slots)])
        player = (row["there"] > 0) & (ent_f[:, self.player] > 0.5)
        who = np.full(spec.slots, -1)
        if "who" in row.dtype.names:
            w = np.asarray(row["who"])
            player &= (w >= 0) & (w < self.CLIENTS)
            who = np.where(player, w, -1)
        x = np.zeros((self.CLIENTS, self.M + self.rel + 1), f32)
        for k in np.nonzero(who >= 0)[0]:
            x[who[k], :self.M], x[who[k], self.M + self.rel] = e[k], 1
            if self.rel:
                x[who[k], self.M] = float(row["hitby"][k] > 0)
                x[who[k], self.M + 1] = float(row["hitsto"][k] > 0)
            self.known[who[k]] = True
        sig = lambda a: 1 / (1 + np.exp(-a))     # noqa: E731
        M = self.M
        for c in np.nonzero(self.known)[0]:
            gi = t["mem.weight_ih"] @ x[c] + t["mem.bias_ih"]
            gh = t["mem.weight_hh"] @ self.mem[c] + t["mem.bias_hh"]
            r, z = sig(gi[:M] + gh[:M]), sig(gi[M:2 * M] + gh[M:2 * M])
            n = np.tanh(gi[2 * M:] + r * gh[2 * M:])
            self.mem[c] = ((1 - z) * n + z * self.mem[c]).astype(f32)
        m = np.stack([self.mem[w] if w >= 0 else np.zeros(M, f32) for w in who])
        if self.rel:
            # (P2) each slot's view of the other slots there, then the depth view
            em = np.concatenate([e, m], 1)
            q, key, val = (np.stack([self._lin(n, em[k], False) for k in range(spec.slots)]) for n in ("att_q", "att_k", "att_v"))
            there = row["there"] > 0
            ctx = np.zeros((spec.slots, 64), f32)
            for k in range(spec.slots):
                others = [j for j in range(spec.slots) if j != k and there[j]]
                if others:
                    sc = np.array([q[k] @ key[j] / 8.0 for j in others], np.float64)
                    a = np.exp(sc - sc.max())
                    a /= a.sum()
                    ctx[k] = (a[:, None] * val[others]).sum(0)
            pred = np.stack([self._lin("pred1", self._lin("pred0", np.concatenate([e[k], m[k], s, ctx[k], v]), True), False)
                             for k in range(spec.slots)])
        else:
            pred = np.stack([self._lin("pred1", self._lin("pred0", np.concatenate([e[k], m[k], s]), True), False)
                             for k in range(spec.slots)])
        world = self._lin("world1", self._lin("world0", np.concatenate([s, v]), True), False)
        if len(world) > 11:
            # (P2) the height change in two: the 12th, whether it changes; the 2nd, how much if it does
            changes = world[11] > 0
            world = world[:11].copy()
            world[1] = world[1] if changes else 0.0
        return s, v, e, m, pred, world, player

    def perceived(self, row):
        """One step as a mode of kind A4 reads it (perception_model.perceive_parts): a record of its own numbers."""
        import perception_model
        s, v, e, m, pred, world, player = self.step(row)
        own, things = perception_model.perceive_parts(s, v, world, e, m, pred, player)
        return {"selffloat": own, "selfcat": np.zeros(0, np.int64), "entfloat": things.reshape(-1),
                "entcat": np.zeros((self.spec.slots, 0), np.int64), "there": row["there"]}


PARTS = ("combat", "intent", "goals", "navigation")


def bundle(copy, combat=None, intent=None, goals=None, navigation=None):
    """A padawan's file of parts (Network.part): its copy, and its combat specialist, intent model, goals model and
    navigation specialist if given (each a Network; a specialist must be the copy's shape, the navigation
    specialist's layer that joins it all wider by its goal)."""
    out = Network()
    base = copy.part("copy") if copy.parts() != ["copy"] else copy
    out.header = dict(base.header)
    out.tensors = dict(base.tensors)
    for name, spec_net in (("combat", combat), ("navigation", navigation)):
        if spec_net is None:
            continue
        goal = int(spec_net.header.get("goal", 0) or 0) if name == "navigation" else 0
        if name == "navigation" and goal <= 0:
            raise ValueError("the navigation specialist has no goal")
        net = spec_net.part("copy") if spec_net.parts() != ["copy"] else spec_net
        for k in ("arch", "spec", "H", "E", "heads", "G", "D"):
            if str(net.header.get(k)) != str(base.header.get(k)):
                raise ValueError(f"the {name} specialist is not the copy's shape ({k})")
        if set(net.tensors) != set(base.tensors):
            raise ValueError(f"the {name} specialist's tensors are not the copy's")
        for k in base.tensors:
            want = base.tensors[k].shape if k != "trunk.w" else (base.tensors[k].shape[0], base.tensors[k].shape[1] + goal)
            if net.tensors[k].shape != want:
                raise ValueError(f"the {name} specialist's {k} is not the copy's shape")
        out.header[name] = 1
        if goal:
            out.header["navigation.goal"] = goal
        out.tensors.update({f"{name}." + k: v for k, v in net.tensors.items()})
    for name, model, arch in (("intent", intent, ("I1", "I2")), ("goals", goals, ("G1",))):
        if model is None:
            continue
        if model.parts() != ["copy"]:
            model = model.part(name)
        if model.header.get("arch") not in arch:
            raise ValueError(f"the {name} model is not kind {' or '.join(arch)}")
        if name == "intent" and (model.header.get("arch") == "I2") != (base.header.get("arch") == "A4"):
            raise ValueError("a padawan of kind A4 has an intent model of kind I2, and only it")
        out.header.update({f"{name}." + k: v for k, v in model.header.items() if k not in ("arch", "spec")})
        if model.header.get("arch") == "I2":
            out.header["intent.kind"] = "I2"
        out.tensors.update({f"{name}." + k: v for k, v in model.tensors.items()})
    return out


def random_network(spec, H=256, E=128, heads=4, G=256, seed=1, dims=None):
    """A network of random weights for this spec (as the engine's ai_padawan_net random; not the same numbers)."""
    rng = np.random.default_rng(seed)
    dims = dims or {"weapon": 8, "weaponstate": 4, "sabermove": 16, "saberblocked": 8, "anim": 16, "stance": 4, "forcepower": 8,
                    "handextend": 4, "pmtype": 4, "gametype": 4, "team": 2, "forceside": 2, "movedir": 4, "etype": 8, "item": 8, "map": 8}
    net = Network()
    net.header = {"arch": "A1", "spec": spec.hash, "H": H, "E": E, "heads": heads, "G": G}
    for table, size in spec.tables.items():
        net.tensors["emb." + table] = rng.uniform(-1, 1, (size, dims[table])).astype(np.float32)
    self_in = len(spec.self_floats) + sum(dims[table] for _n, table in spec.self_cats)
    ent_in = len(spec.ent_floats) + sum(dims[table] for _n, table in spec.ent_cats)

    def linear(name, n_in, n_out):
        s = 1 / np.sqrt(n_in)
        net.tensors[name + ".w"] = rng.uniform(-s, s, (n_out, n_in)).astype(np.float32)
        net.tensors[name + ".b"] = rng.uniform(-s, s, n_out).astype(np.float32)

    linear("self.0", self_in, H)
    linear("self.1", H, H)
    linear("ent.0", ent_in, E)
    linear("ent.1", E, E)
    linear("query", H, heads * E)
    linear("trunk", H + heads * E + E, H)
    s = 1 / np.sqrt(G)
    for name, shape in (("gru.wih", (3 * G, H)), ("gru.whh", (3 * G, G)), ("gru.bih", (3 * G,)), ("gru.bhh", (3 * G,))):
        net.tensors[name] = rng.uniform(-s, s, shape).astype(np.float32)
    linear("head.0", G + H, H)
    linear("head.1", H, spec.logits)
    return net


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("file")
    ap.add_argument("--check", help="an observation file a network played: its logits worked out again")
    args = ap.parse_args()
    net = Network(args.file)
    if net.header.get("arch") == "G1":          # a goals model (goals.py)
        h = net.header
        print(f"{Path(args.file).name}: kind G1, a goals model of {h.get('person')} from {h.get('minutes')} minutes: "
              f"{h.get('goals')}; {len(h.get('inputs', '').split())} inputs, {net.weights():,} weights; breaks off a fight "
              f"at {h.get('escape_on')}, holds a goal at least {h.get('hold')} s")
        sys.exit(0)
    if net.header.get("arch") in ("P1", "P2", "P3"):    # perception (perception_model.py)
        h = net.header
        print(f"{Path(args.file).name}: kind {h.get('arch')}, perception {h.get('id', '(no id)')}, made for version {h.get('spec')}, "
              f"{net.weights():,} weights; predicts {h.get('predict', '')}; the world: {h.get('world', '')}")
        sys.exit(0)
    if net.header.get("arch") in ("I1", "I2"):  # an intent model (intent.py)
        h = net.header
        print(f"{Path(args.file).name}: kind {h.get('arch')}, an intent model of {h.get('person')} from {h.get('minutes')} minutes, made for "
              f"version {h.get('spec')}, {len(h.get('inputs', '').split())} inputs, {net.weights():,} weights; combat on at "
              f"{h.get('on')}, off under {h.get('off')} for {h.get('release')} s, held at least {h.get('hold')} s")
        sys.exit(0)
    print(f"{Path(args.file).name}: kind {net.header.get('arch')}, made for version {net.header.get('spec')}, sizes {net.sizes}, "
          f"{net.weights():,} weights in {len(net.tensors)} tensors" + (f", styles of {' '.join(net.styles)}" if net.styles else "")
          + (f", on perception {net.header.get('perception')}" if net.header.get("arch") == "A4" else "")
          + f"; parts: {', '.join(net.parts())}")
    if args.check:
        counts = {}
        steps, worst = net.check(observations.Observations(args.check), counts=counts)
        print(f"{steps} steps worked out again: the largest difference from the engine's is {worst:.2g}"
              + (f" (chosen by {', '.join(f'{k} {v}' for k, v in sorted(counts.items()))})" if len(counts) > 1 else ""))
