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
the header's "styles" names their profile ids, "me" this computer's player), and the layer that
joins it all also takes the AI Padawan's style, the rows of its blend ("me:60,s3:25,-:15") mixed by
their weights, "-" no player's: all zeros, how people play in general.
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

    def style_vector(self, blend):
        """A blend ("me:60,s3:25") as the D numbers the network is given: its known players' rows mixed by
        their weights; zeros when it names nobody known (or for kind A1, which has no style)."""
        if "style" not in self.tensors:
            return None
        table, rows, total = self.tensors["style"], self.styles, 0.0
        out = np.zeros(table.shape[1], np.float32)
        for part in (blend or "").split(","):
            who, _, weight = part.partition(":")
            try:
                w = float(weight) if weight else 1.0
            except ValueError:
                continue
            if who == "-" and w > 0:                    # no player's style: zeros, weighed in
                total += w
            elif who in rows and w > 0:
                out += w * table[rows.index(who)]
                total += w
        return (out / total).astype(np.float32) if total else out

    @property
    def sizes(self):
        return {k: int(self.header[k]) for k in ("H", "E", "heads", "G")}

    def weights(self):
        return sum(t.size for t in self.tensors.values())

    def _linear(self, name, x, relu):
        y = self.tensors[name + ".w"] @ x + self.tensors[name + ".b"]
        return np.maximum(y, 0) if relu else y

    def forward(self, spec, row, hidden, style=None):
        """One step: a record of an observation file and what was remembered (G numbers) to the logits and
        what is remembered now. style: the D numbers of a blend (style_vector; kind A2 only, zeros if None)."""
        t, f32 = self.tensors, np.float32
        E, G, heads = self.sizes["E"], self.sizes["G"], self.sizes["heads"]
        own = [row["selffloat"].astype(f32)] + [t["emb." + table][int(v)] for (_n, table), v in zip(spec.self_cats, row["selfcat"])]
        hs = self._linear("self.1", self._linear("self.0", np.concatenate(own), True), True)
        ent_f = row["entfloat"].reshape(spec.slots, -1).astype(f32)
        ent_c = row["entcat"].reshape(spec.slots, -1)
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
        x = self._linear("trunk", np.concatenate(joined).astype(f32), True)
        gi = t["gru.wih"] @ x + t["gru.bih"]
        gh = t["gru.whh"] @ hidden + t["gru.bhh"]
        sig = lambda v: 1 / (1 + np.exp(-v))    # noqa: E731
        r, z = sig(gi[:G] + gh[:G]), sig(gi[G:2 * G] + gh[G:2 * G])
        new = np.tanh(gi[2 * G:] + r * gh[2 * G:])
        hidden = ((1 - z) * new + z * hidden).astype(f32)
        logits = self._linear("head.1", self._linear("head.0", np.concatenate([hidden, x]), True), False)
        return logits.astype(f32), hidden

    def check(self, obs, limit=400, blend=""):
        """The steps of an observation file that this network played, worked out again: (steps, the largest
        difference from the engine's logits). A bot's steps are taken from its first, as its memory is.
        blend: the bots' blend (kind A2)."""
        steps, worst, style = 0, 0.0, self.style_vector(blend)
        for _client, rows in obs.by_client().items():
            if not len(rows) or not rows["haslogits"][0]:
                continue
            hidden = np.zeros(self.sizes["G"], np.float32)
            for row in rows[:limit]:
                if not row["haslogits"]:
                    break
                logits, hidden = self.forward(obs.spec, row, hidden, style)
                worst = max(worst, float(np.abs(logits - row["logits"]).max()))
                steps += 1
        return steps, worst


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
    ap.add_argument("--blend", default="", help="with --check: the bots' blend (kind A2)")
    args = ap.parse_args()
    net = Network(args.file)
    print(f"{Path(args.file).name}: kind {net.header.get('arch')}, made for version {net.header.get('spec')}, sizes {net.sizes}, "
          f"{net.weights():,} weights in {len(net.tensors)} tensors" + (f", styles of {' '.join(net.styles)}" if net.styles else ""))
    if args.check:
        steps, worst = net.check(observations.Observations(args.check), blend=args.blend)
        print(f"{steps} steps worked out again: the largest difference from the engine's is {worst:.2g}")
