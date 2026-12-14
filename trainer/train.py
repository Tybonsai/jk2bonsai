"""Trains the network that plays an AI Padawan by copying players: from what they saw, what they pressed.

    <venv> trainer/train.py <obs files or folders> --out <file.jkpn> [--minutes 5]
    <venv> trainer/train.py <obs> --out <file.jkpn> --from-bots        (bots' games: to prove the tools)
    <venv> trainer/train.py --data <ai_padawan folder> --out <file.jkpn>   every player the game knows

<venv> is a Python with PyTorch and numpy: the game's own (runtime.txt, in its ai_padawan/runtime folder) or any other.

The observation files are what the engine writes from a recorded game (gamereplay <name> observe, or
sv_ai_padawanObs 1): for every player and every 50 ms, what they saw as it began and what they
pressed in it (observations.py reads them). The network learns to give each choice (moving, turning,
the buttons) the chance the player gave it in the same situation, remembering the seconds before as
the engine's does. It is the engine's network of kind A1, layer for layer (network.py does the same
arithmetic in numpy, and the engine in src/server/sv_ai_padawan.cpp); the file it writes is read by
both. After training it checks that its own answers and network.py's agree on the file it wrote.

--data learns from the player a game knows (corpus.py: this computer's own player, "me", profiles.txt in the
game's ai_padawan folder), all of the play there is each time: the corpus grows with every game and a network is
trained again from all of it. The player gets a style of their own (kind A2, network.py): a row of D numbers the
network is given beside what it sees, learned with the rest, and the style an AI Padawan of the network plays in.
A fifth of the time a stretch is learned with no style at all, so the network also knows how people play in
general. The files given by name are learned with no style.

The last tenth of each stretch is kept back. The network written is the one that did best on it
(looked at every 10 s), not the last: trained long on little play, it learns that play by heart.

By default it learns only from people (the players who are not bots). --from-bots learns from the
stock bots instead: they are not to be learned from for real (a bot's play is not a player's), but a
game between them is a recording anyone can make in seconds, so it proves the tools before there
are recordings of people. A bot a network played is never learned from.

Run by the game (jk2bonsaitrainer.exe, the AI Padawans' tab's REFLECTION): --out-dir names the file by the time
(padawan_<date>_<time>.jkpn); --status writes what it is doing, every 10 s, as "key value" lines
(state: starting, training, paused, writing, done, nothing, stopped, failed; elapsed, the seconds
trained; minutes, the most; batches; right, how often its likeliest choice was the player's on play
kept back, at the best network so far; device; out, the file written; message); --stop-file: when that
file is there it stops and writes nothing (a run cut short is not a network to play with: the one in
use stays); --pause-file: while it is there (renewed in the last 30 s) it waits (the time does not
count). Exit code 0: a network was written; 2: there was nothing to learn from (the message says
why); 3: stopped, nothing written; 1: anything else went wrong.
"""
import argparse
import json
import math
import os
import shutil
import sys
import time
from pathlib import Path

import numpy as np
import torch
from torch import nn

sys.path.insert(0, str(Path(__file__).resolve().parent))
if __name__ == "__main__":
    # practice.py imports this file as "train": the same module, not a second copy, else its Stopped and
    # NothingToLearn are other classes than the ones main() catches (a STOP of practice was reported as failed)
    sys.modules["train"] = sys.modules[__name__]
import corpus  # noqa: E402
import network  # noqa: E402
import observations  # noqa: E402

DIMS = {"weapon": 8, "weaponstate": 4, "sabermove": 16, "saberblocked": 8, "anim": 16, "stance": 4, "forcepower": 8,
        "handextend": 4, "pmtype": 4, "gametype": 4, "team": 2, "forceside": 2, "movedir": 4, "etype": 8, "item": 8, "map": 8}


class Status:
    """--status: what the run is doing, for the game and the helper that started it: "key value" lines, the file
    replaced whole each time (never read half written)."""

    def __init__(self, path, minutes):
        self.path = Path(path) if path else None
        self.v = {"state": "starting", "kind": "copy", "elapsed": "0", "minutes": f"{minutes:g}", "batches": "0", "right": "",
                  "device": "", "out": "", "message": "", "pid": str(os.getpid()), "started": str(int(time.time()))}

        # each round's numbers (a line of JSON each), for the game's live table and the tray icon's chart
        self.rounds = self.path.with_name("rounds.jsonl") if self.path else None
        if self.rounds:
            try:
                self.rounds.unlink(missing_ok=True)
            except OSError:
                pass

    def round(self, **row):
        """A round's numbers onto training/rounds.jsonl (beside the status file), with the seconds since the start."""
        if not self.rounds:
            return
        row.setdefault("t", int(time.time()) - int(self.v["started"]))
        try:
            with open(self.rounds, "a", encoding="utf-8") as f:
                f.write(json.dumps(row) + "\n")
        except OSError:
            pass

    def set(self, **kw):
        self.v.update({k: " ".join(str(v).split()) for k, v in kw.items()})
        if not self.path:
            return
        self.path.parent.mkdir(parents=True, exist_ok=True)
        tmp = self.path.with_name(self.path.name + ".tmp")
        tmp.write_text("".join(f"{k} {v}\n" for k, v in self.v.items()), encoding="utf-8")
        for _ in range(40):
            try:
                os.replace(tmp, self.path)
                return
            except PermissionError:                        # (the game reading it at that moment, on Windows)
                time.sleep(0.05)


class NothingToLearn(Exception):
    """Exit code 2: there is no play to learn from (yet)."""


class Stopped(Exception):
    """Exit code 3: asked to stop (the stop file); nothing is written."""


class A1(nn.Module):
    """The engine's network, kind A1 (Net_Forward in sv_ai_padawan.cpp), over sequences."""

    def __init__(self, spec, H=256, E=128, heads=4, G=256, styles=(), D=16, goal=0):
        super().__init__()
        self.spec, self.H, self.E, self.heads, self.G = spec, H, E, heads, G
        self.goal_in = goal                                             # a navigation specialist's goal inputs
        self.styles, self.D = list(styles), D if styles else 0        # kind A2: a style per player
        if self.styles:
            self.style = nn.Embedding(len(self.styles), D)
            nn.init.normal_(self.style.weight, std=0.5)
        self.emb = nn.ModuleDict({t: nn.Embedding(size, DIMS[t]) for t, size in spec.tables.items()})
        self.self_tables = [table for _n, table in spec.self_cats]
        self.ent_tables = [table for _n, table in spec.ent_cats]
        self_in = len(spec.self_floats) + sum(DIMS[t] for t in self.self_tables)
        ent_in = len(spec.ent_floats) + sum(DIMS[t] for t in self.ent_tables)
        self.self0, self.self1 = nn.Linear(self_in, H), nn.Linear(H, H)
        self.ent0, self.ent1 = nn.Linear(ent_in, E), nn.Linear(E, E)
        self.query = nn.Linear(H, heads * E)
        self.trunk = nn.Linear(H + heads * E + E + self.D + self.goal_in, H)
        self.gru = nn.GRU(H, G, batch_first=True)
        self.head0, self.head1 = nn.Linear(G + H, H), nn.Linear(H, spec.logits)

    def own_style(self):
        """The style an AI Padawan of this network plays in, as the engine gives it (sv_ai_padawan.cpp Pad_Style):
        its own row, "me" (D numbers, not learned through); zeros where it has none; None for kind A1."""
        if not self.D:
            return None
        if "me" in self.styles:
            return self.style.weight[self.styles.index("me")].detach()
        return torch.zeros(self.D, device=self.style.weight.device)

    def style_of(self, who, keep=None):
        """The style vectors (B,D) of players' rows (B,), -1 none (zeros); keep (B,) 0 where it is left out."""
        v = self.style(who.clamp(min=0)) * (who >= 0).float().unsqueeze(-1)
        return v if keep is None else v * keep.unsqueeze(-1)

    def forward(self, sf, sc, ef, ec, there, hidden=None, style=None, goal=None):
        """sf (B,T,selffloats), sc (B,T,selfcats), ef (B,T,S,entfloats), ec (B,T,S,entcats), there (B,T,S);
        style (B,D) for kind A2 (None: zeros); goal (B,T,goal inputs) for a navigation specialist (None: zeros).
        The logits (B,T,choices) and what it remembers (1,B,G)."""
        z, hidden = self.features(sf, sc, ef, ec, there, hidden, style, goal)
        return self.head1(torch.relu(self.head0(z))), hidden

    @classmethod
    def from_network(cls, path, spec, part="copy", goal=None):
        """A network file (or a network.Network) as a model for this spec: its copy, or another part of a padawan's
        file ("combat", "navigation"). A file made for an older version of what a bot sees (version 2, before its
        place and hearing) gets the numbers that version lacked with weights of zero: it answers as it did, whatever
        they are, until it learns to use them. goal: the goal inputs it takes (a navigation specialist made from a
        copy: those it lacks with weights of zero, so it plays as the copy until it learns to use them)."""
        net = path if isinstance(path, network.Network) else network.Network(path)
        net = net.part(part)
        has_goal = int(net.header.get("goal", 0) or 0)
        goal = has_goal if goal is None else goal
        path = getattr(path, "name", None) or str(path)
        made_for = int(net.header["spec"])
        old = next((sp for sp in [spec] + [spec.older(v) for v in range(spec.version - 1, 1, -1)] if sp.hash == made_for), spec)
        if old.hash != made_for:
            raise ValueError(f"{Path(path).name} was made for another version of what a bot sees")
        s = net.sizes
        styles = net.styles if net.header.get("arch") == "A2" else []
        model = cls(spec, s["H"], s["E"], s["heads"], s["G"], styles, int(net.header.get("D", 16)), goal)
        t = {k: torch.as_tensor(v) for k, v in net.tensors.items()}

        def columns(sp, floats, cats):
            return list(floats) + [f"{name}:{k}" for name, table in cats for k in range(DIMS[table])]

        def widen(layer, name, new_cols, old_cols):
            at = {c: i for i, c in enumerate(old_cols)}
            w = torch.zeros(layer.weight.shape)
            for j, c in enumerate(new_cols):
                if c in at:
                    w[:, j] = t[name + ".w"][:, at[c]]
            layer.weight.data.copy_(w)
            layer.bias.data.copy_(t[name + ".b"])

        with torch.no_grad():
            for table in spec.tables:
                if "emb." + table in t:
                    model.emb[table].weight.copy_(t["emb." + table])
            widen(model.self0, "self.0", columns(spec, spec.self_floats, spec.self_cats), columns(old, old.self_floats, old.self_cats))
            widen(model.ent0, "ent.0", columns(spec, spec.ent_floats, spec.ent_cats), columns(old, old.ent_floats, old.ent_cats))
            for name, layer in (("self.1", model.self1), ("ent.1", model.ent1), ("query", model.query),
                                ("head.0", model.head0), ("head.1", model.head1)):
                layer.weight.copy_(t[name + ".w"])
                layer.bias.copy_(t[name + ".b"])
            # the layer that joins it all: the file's columns, then the goal inputs it lacks with weights of zero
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

    def features(self, sf, sc, ef, ec, there, hidden=None, style=None, goal=None):
        """What the two last layers make the choices of: what it remembers and the layer that joined it all
        (B,T,G+H); and what it remembers after the last step."""
        relu = torch.relu
        own = torch.cat([sf] + [self.emb[t](sc[..., i]) for i, t in enumerate(self.self_tables)], -1)
        hs = relu(self.self1(relu(self.self0(own))))
        thing = torch.cat([ef] + [self.emb[t](ec[..., i]) for i, t in enumerate(self.ent_tables)], -1)
        e = relu(self.ent1(relu(self.ent0(thing))))                                     # (B,T,S,E)
        mask = there > 0
        anything = mask.any(-1, keepdim=True)                                           # (B,T,1)
        q = self.query(hs).view(*hs.shape[:2], self.heads, self.E)                      # (B,T,heads,E)
        score = torch.einsum("bthe,btse->bths", q, e) / math.sqrt(self.E)
        score = score.masked_fill(~mask.unsqueeze(2), -1e9)
        weight = torch.softmax(score, -1) * anything.unsqueeze(-1)
        pooled = torch.einsum("bths,btse->bthe", weight, e).flatten(2)
        most = e.masked_fill(~mask.unsqueeze(-1), -1e9).max(2).values * anything
        joined = [hs, pooled, most]
        if self.D:
            s = torch.zeros(sf.shape[0], self.D, device=sf.device) if style is None else style
            joined.append(s.unsqueeze(1).expand(-1, sf.shape[1], -1))
        if self.goal_in:
            joined.append(torch.zeros(*sf.shape[:2], self.goal_in, device=sf.device) if goal is None else goal)
        x = relu(self.trunk(torch.cat(joined, -1)))
        memory, hidden = self.gru(x, hidden)
        return torch.cat([memory, x], -1), hidden

    def to_file(self, spec_hash):
        """The network as the engine's file (network.Network)."""
        net = network.Network()
        net.header = {"arch": "A2" if self.D else "A1", "spec": spec_hash, "H": self.H, "E": self.E, "heads": self.heads, "G": self.G}
        f = lambda t: t.detach().float().cpu().numpy()      # noqa: E731
        if self.D:
            net.header.update({"D": self.D, "styles": " ".join(self.styles)})
            net.tensors["style"] = f(self.style.weight)
        if self.goal_in:
            net.header["goal"] = self.goal_in
        for t in self.spec.tables:
            net.tensors["emb." + t] = f(self.emb[t].weight)
        for name, layer in (("self.0", self.self0), ("self.1", self.self1), ("ent.0", self.ent0), ("ent.1", self.ent1),
                            ("query", self.query), ("trunk", self.trunk)):
            net.tensors[name + ".w"], net.tensors[name + ".b"] = f(layer.weight), f(layer.bias)
        net.tensors["gru.wih"], net.tensors["gru.whh"] = f(self.gru.weight_ih_l0), f(self.gru.weight_hh_l0)
        net.tensors["gru.bih"], net.tensors["gru.bhh"] = f(self.gru.bias_ih_l0), f(self.gru.bias_hh_l0)
        for name, layer in (("head.0", self.head0), ("head.1", self.head1)):
            net.tensors[name + ".w"], net.tensors[name + ".b"] = f(layer.weight), f(layer.bias)
        return net


def network_path(data, name):
    """A network given by name (in the folder's networks/, with or without .jkpn) or as a file; None if there is none."""
    for p in (Path(name), Path(data or ".") / "networks" / name, Path(data or ".") / "networks" / f"{name}.jkpn"):
        if p.is_file():
            return str(p)
    return None


def stretches(rows, spec):
    """A player's unbroken stretches of play (a gap is a death's wait, a spectator's time, another level)."""
    breaks = np.nonzero(np.diff(rows["time"]) > spec.step * 2)[0] + 1
    return [part for part in np.split(rows, breaks) if len(part) >= 16]


def from_data(data, spec):
    """Every player the game whose AI Padawans' folder that is knows: (spec, [(stretch, player)], {player: steps},
    styles). player is a row of the style table, -1 for play of nobody known yet (waiting for an answer)."""
    sessions, players = corpus.read_store(data)
    rows = corpus.sessions_rows(data, sessions.values(), spec)
    out, who, styles = [], {}, []
    for pl in players:
        have = [rows[s] for s in pl.sessions if s in rows]
        if not have:
            continue
        spec = spec or have[0][0]
        row = -1 if pl.waiting else len(styles)
        if row >= 0:
            styles.append(pl.id)
        for _spec, r in have:
            out += [(part, row) for part in stretches(r, spec)]
        who[f"{pl.id} {pl.name}" + (" (waiting for an answer: no style)" if pl.waiting else "")] = sum(len(r) for _s, r in have)
    missing = [s for s in sessions.values() if corpus.obs_of(data, s) is None]
    if missing:
        print(f"  {len(missing)} sessions have no observations yet: corpus.py {data} --make")
    return spec, out, who, styles


def runs(paths, from_bots):
    """The players' unbroken stretches of play: (spec, [record arrays]), from every file, read as the newest
    version among them (an older file's numbers by their names, corpus.sessions_rows)."""
    out, who = [], {}
    files = []
    for p in paths:
        p = Path(p)
        files += sorted(p.glob("*.obs")) if p.is_dir() else [p]
    files = [observations.Observations(path) for path in files]
    spec = corpus.newest(obs.spec for obs in files)
    for obs in files:
        if not corpus.fits(obs.spec, spec):
            print(f"  {obs.path.name}: made by another version of what a bot sees: left out")
            continue
        for client, rows in obs.by_client().items():
            flags = int(rows["flags"][0])
            if flags & observations.FLAG_NETWORK or bool(flags & observations.FLAG_BOT) != from_bots:
                continue
            rows = np.array(observations.conform(rows, obs.spec, spec))
            out += stretches(rows, spec)
            who[f"{obs.path.name}:{client}"] = len(rows)
    return spec, out, who


def tensors(rows, spec, device):
    n, slots = len(rows), spec.slots
    t = lambda a, kind: torch.as_tensor(np.ascontiguousarray(a), dtype=kind, device=device)   # noqa: E731
    # (a mode of kind A4 reads no named numbers: its records have none)
    sc = rows["selfcat"] if spec.self_cats else np.zeros((n, 0), np.int64)
    ec = rows["entcat"].reshape(n, slots, -1) if spec.ent_cats else np.zeros((n, slots, 0), np.int64)
    return (t(rows["selffloat"], torch.float32), t(sc, torch.long),
            t(rows["entfloat"].reshape(n, slots, -1), torch.float32), t(ec, torch.long),
            t(rows["there"], torch.float32), t(rows["choice"], torch.long), t(rows["button"], torch.float32))


def losses(model, logits, choice, button):
    """The cross-entropy of each choice and of the buttons: (total, {name: loss}, {name: right})."""
    spec, at, total, each, right = model.spec, 0, 0, {}, {}
    for i, (name, size, _values) in enumerate(spec.choices):
        part = logits[..., at:at + size].reshape(-1, size)
        target = choice[..., i].reshape(-1).clamp(0, size - 1)
        loss = nn.functional.cross_entropy(part, target)
        each[name] = loss.item()
        right[name] = (part.argmax(-1) == target).float().mean().item()
        total = total + loss
        at += size
    b = logits[..., at:]
    loss = nn.functional.binary_cross_entropy_with_logits(b, button)
    each["buttons"] = loss.item()
    right["buttons"] = ((b > 0).float() == button).float().mean().item()
    return total + loss * len(spec.buttons) / 2, each, right


def baseline(spec, rows):
    """How often always choosing a choice's most common value is right: what the network must beat."""
    out = {}
    for i, (name, size, _values) in enumerate(spec.choices):
        counts = np.bincount(np.clip(rows["choice"][:, i], 0, size - 1), minlength=size)
        out[name] = counts.max() / max(1, counts.sum())
    b = rows["button"]
    out["buttons"] = float(np.maximum(b.mean(0), 1 - b.mean(0)).mean())
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("obs", nargs="*", help="observation files, or folders of them (learned with no style)")
    ap.add_argument("--data", help="a game's AI Padawans' folder (ai_padawan): every player it knows, a style each (kind A2)")
    ap.add_argument("--style-size", type=int, default=16, help="D, the numbers of a style")
    ap.add_argument("--no-style", type=float, default=0.2, help="how often a stretch is learned with no style")
    ap.add_argument("--client-styles", help="names for the clients of the files given, in client order (a style each: "
                                            "for proofs with the stock bots, whose places are fixed)")
    ap.add_argument("--out", help="the network file to write (networks/<name>.jkpn in a game's ai_padawan folder)")
    ap.add_argument("--out-dir", help="instead of --out: a folder, the file named padawan_<date>_<time>.jkpn")
    ap.add_argument("--status", help="a file that says what the run is doing (see above)")
    ap.add_argument("--stop-file", help="when this file is there, stop and write nothing (exit code 3)")
    ap.add_argument("--pause-file", help="while this file is there and was renewed in the last 30 s, wait")
    ap.add_argument("--from-bots", action="store_true", help="learn from the stock bots (to prove the tools only)")
    ap.add_argument("--minutes", type=float, help="how long to train at most (copy: 5, practice and navigation: 60)")
    ap.add_argument("--kind", choices=("copy", "practice", "navigation", "grade"), default="copy",
                    help="copy: learn from the players' play (the default); practice: COMBAT TRAINING, its combat specialist "
                    "learns from rewards in games (practice.py); navigation: NAVIGATION TRAINING, its navigation specialist "
                    "(practice.py, navigation.py)")
    cu = ap.add_argument_group("a Custom Padawan's own network (the game's padawan page)")
    cu.add_argument("--padawan", help="the run is for this Custom Padawan (its id): the file is named pad_<id>_<date>_<time>.jkpn "
                    "and the status says whose it is")
    cu.add_argument("--person", help="copy: the player the padawan copies (me: the player whose it is): their play is learned from more")
    cu.add_argument("--person-only", action="store_true", help="copy: learn from --person's play alone (none recorded: "
                    "from everyone's)")
    cu.add_argument("--person-weight", type=float, default=4.0,
                    help="how much more the person's play is learned from than another's (1: everyone equally)")
    pr = ap.add_argument_group("practice (--kind practice, practice.py)")
    pr.add_argument("--engine", help="the game's program (jk2bonsai.exe), which runs the practice games")
    pr.add_argument("--basepath", help="the game's folder (its base folder has the maps)")
    pr.add_argument("--from", dest="from_net", help="the network to practise (a name in networks/ or a file; default the newest); "
                    "copy: the network to carry on from (a Custom Padawan's own), else a new one")
    pr.add_argument("--maps", help="the maps to practise on, by commas, or *played (the maps of --person's recorded play) or "
                    "*ffa (every free-for-all map): those two only with bot routes (default ffa_bespin)")
    pr.add_argument("--servers", type=int, default=0, help="games at once (default: by the processor's cores, at most 6)")
    pr.add_argument("--game-minutes", type=float, default=2.0, help="minutes of each game")
    pr.add_argument("--learners", type=int, default=3, help="AI Padawans of the network being learned in each game")
    pr.add_argument("--stock", type=int, default=2, help="stock bots in each game")
    pr.add_argument("--skill", type=int, help="the stock bots' skill to start at (1 to 5; default 2, or the skill a network "
                    "practised already was kept at)")
    pr.add_argument("--skill-fixed", action="store_true", help="the stock bots stay at the skill they start at")
    pr.add_argument("--promote", type=float, default=0.3, help="kills less deaths a minute that raise the stock bots' skill")
    pr.add_argument("--league-every", type=int, default=10, help="rounds between the older versions kept to play against")
    pr.add_argument("--others", type=int, default=1, help="1: the player's other networks (networks/, not those no better "
                    "than guessing, not Custom Padawans') are opponents too")
    pr.add_argument("--vs-padawans", type=int, default=1, help="1: the player's other Custom Padawans (the newest network of "
                    "each) are opponents too")
    pr.add_argument("--older", type=int, default=1, help="1: its older selves are opponents too (its own earlier networks, "
                    "the copies kept every --league-every rounds)")
    pr.add_argument("--public", type=int, default=1, help="1: public AI Padawans downloaded from the registry are opponents too, "
                    "each while the stock bots' skill is within one of its grade")
    pr.add_argument("--force-disable", type=int, default=0, help="the practice games' g_forcePowerDisable (a bit a power off)")
    pr.add_argument("--force-fixed", default="0", help="their g_forcePowerFixed (a digit a power: the level every player has)")
    pr.add_argument("--saber-only", type=int, default=0, help="1: sabers only (g_weaponDisable every weapon but the saber)")
    pr.add_argument("--fp", default="", help="the padawan's own Force powers, as a player's forcepowers (<rank>-<side>-<a "
                    "level a power>): its learners have them, under the games' Force Rules")
    pr.add_argument("--drills", type=float, default=0.3, help="navigation: the share of games that are drills (its learners "
                    "alone, sent to high places, places that show much of the map and the edge of what they see)")
    te = ap.add_argument_group("teachers (teachers.py): other padawans' networks it learns from beside its person's play")
    te.add_argument("--teachers", help="<network>:<share in percent>, by commas (pad_ab12:40 is 40 %% that network, the rest its "
                    "person's own play); copy: their play in games of their own is copied; practice: the pull is toward them too")
    te.add_argument("--teach-minutes", type=float, default=30.0, help="copy: minutes of each teacher's play to learn from "
                    "(played once and kept in the folder's teachers/)")
    gr = ap.add_argument_group("the Self-Reported Grade (grade.py): the standard test at the end of a copy or a practice "
                               "given --engine and --basepath, or of the network --from names (--kind grade)")
    gr.add_argument("--no-grade", action="store_true", help="no test at the end of the run: the network has no grade")
    gr.add_argument("--grade-games", type=int, default=4, help="games against a stock bot at each skill")
    gr.add_argument("--grade-minutes", type=float, default=3.0, help="minutes of each of those games")
    gr.add_argument("--grade-keep", help="a folder to keep the grade's games in (their observations), to study them")
    pr.add_argument("--lr", type=float, default=1e-4)
    pr.add_argument("--epochs", type=int, default=3)
    pr.add_argument("--clip", type=float, default=0.2)
    pr.add_argument("--entropy", type=float, default=0.001)
    pr.add_argument("--kl", type=float, default=0.02, help="the pull toward the copy it started from")
    pr.add_argument("--copy", type=float, default=0.05, help="the weight of copying the players' own play alongside")
    pr.add_argument("--shaping", type=float, help="the help toward opponents at the start (fades by half the run; default 1, "
                    "none for a network practised already)")
    pr.add_argument("--warmup", type=int, default=3, help="passes over the first round that learn only what to expect")
    pr.add_argument("--replay", type=int, default=0, help="its own games of this many earlier rounds learnt from again "
                    "each round (off-policy: each step's pull weighed by how likely the network is now to choose as it did)")
    pr.add_argument("--own-games", nargs="*", default=[], help="folders of games it played before (a grade's kept games, "
                    "--grade-keep): the steps of the network it starts from learnt from alongside each round, as --replay's")
    ap.add_argument("--patience", type=float, default=3.0,
                    help="stop when the play kept back has not been done better for this many minutes (0: never)")
    ap.add_argument("--window", type=int, default=64, help="steps of a stretch learned at once (64: 3.2 s)")
    ap.add_argument("--batch", type=int, default=64)
    ap.add_argument("--size", default="256,128,4,256", help="H,E,heads,G")
    ap.add_argument("--perception", help="a perception file (kind P1): the padawan is of kind A4, its copy a mode on "
                    "perception, its intent model of kind I2 (recordings of version 4 only); with --data, the game's own "
                    "(the perception it ships) unless --no-perception")
    ap.add_argument("--no-perception", action="store_true", help="REFLECTION makes a padawan of the older kind (A1/A2)")
    ap.add_argument("--seed", type=int, default=1)
    args = ap.parse_args()
    if not args.out and not args.out_dir and args.kind != "grade":
        sys.exit("give --out or --out-dir")
    if args.minutes is None:
        args.minutes = 60.0 if args.kind in ("practice", "navigation") else 5.0
    if not args.out and args.kind != "grade":
        prefix = f"pad_{args.padawan}" if args.padawan else args.kind if args.kind in ("practice", "navigation") else "padawan"
        args.out = str(Path(args.out_dir) / time.strftime(prefix + "_%Y%m%d_%H%M%S.jkpn"))
    status = Status(args.status, args.minutes)
    status.v["kind"] = args.kind
    if args.padawan:
        status.v["padawan"] = args.padawan
    if args.stop_file:
        Path(args.stop_file).unlink(missing_ok=True)       # (one left by an earlier run)
    try:
        if args.kind in ("practice", "navigation"):
            import practice
            if not args.data:
                sys.exit("practice needs --data, the game's AI Padawans' folder")
            practice.practice(args, status)
        elif args.kind == "grade":
            import grade
            if not args.data:
                sys.exit("the grade needs --data, the game's AI Padawans' folder")
            grade.grade(args, status)
        else:
            if args.data and not args.obs and not args.perception and not args.no_perception:
                # REFLECTION makes a padawan of version 4 when the game ships its perception
                import perception_model
                found = perception_model.shipped()
                args.perception = str(found) if found else None
            train(args, status)
    except NothingToLearn as e:
        print(e)
        status.set(state="nothing", message=str(e))
        sys.exit(2)
    except Stopped as e:
        print(e)
        status.set(state="stopped", message=str(e))
        sys.exit(3)
    except SystemExit as e:
        if e.code not in (0, None):
            status.set(state="failed", message=str(e.code))
        raise
    except BaseException as e:
        status.set(state="failed", message=f"{type(e).__name__}: {e}")
        raise


def train(args, status):
    torch.manual_seed(args.seed)
    rng = np.random.default_rng(args.seed)
    device = "cuda" if torch.cuda.is_available() else "cpu"
    if not args.obs and not args.data:
        sys.exit("give observation files or --data")
    if getattr(args, "perception", None) and args.data and not args.obs and args.engine and args.basepath:
        # a padawan of version 4 learns from recordings of version 4: its person's older ones get the depth view first
        import perception
        status.set(state="training", message="adding the depth view to older recordings")
        perception.upgrade(Path(args.data) / "me", args.engine, args.basepath)
    spec, parts, who = runs(args.obs, args.from_bots) if args.obs else (None, [], {})
    styles = args.client_styles.split(",") if args.client_styles else []
    parts = [(p, int(p["client"][0]) if int(p["client"][0]) < len(styles) else -1) for p in parts]
    if args.data:
        spec, more, more_who, styles = from_data(args.data, spec)
        parts += more
        who.update(more_who)
    # its teachers (--teachers): what each one's AI Padawans saw and chose in games of their own, copied like a
    # recording, with no style
    src, taught = [None] * len(parts), {}
    if args.teachers:
        import teachers
        spec, taught = teachers.for_copy(args, spec, status)
        for name, (_share, theirs) in taught.items():
            parts += [(p, -1) for p in theirs]
            src += [name] * len(theirs)
            who[f"teacher {Path(name).stem}"] = sum(len(p) for p in theirs)
    if not parts:
        raise NothingToLearn("nobody to learn from yet" + (" in these files" if args.obs else "")
                             + ("" if args.from_bots or not args.obs else " (only bots? --from-bots, to prove the tools)"))
    # kind A4 (--perception): the copy is a mode on perception (perception_model.py), learnt from its answers on
    # recordings of version 4 (a version 3 one made so by ai_padawan_reobserve; others are left out)
    perceiver = None
    if getattr(args, "perception", None):
        import perception_model
        if spec.version < 4:
            raise NothingToLearn("a padawan of version 4 learns from recordings of version 4 "
                                 "(trainer/perception.py reobserve makes version 3 ones so)")
        perceiver = perception_model.Perceiver(args.perception, spec, device)
        kept = [(perceiver.rows(p), row) for p, row in parts if perception_model.has_view(p, spec)]
        if len(kept) < len(parts):
            print(f"  {len(parts) - len(kept)} stretches have no depth view (recordings before version 4): left out")
        parts, src = kept, [None] * len(kept)
        if not parts:
            raise NothingToLearn("no recordings of version 4 to learn from")
        spec = perceiver.pspec
    steps = sum(len(p) for p, _row in parts)
    print(f"learning from {len(who)} players, {steps} steps ({steps * spec.step / 60000:.1f} minutes of play), on {device}"
          + (f"; a style for each of {', '.join(styles)}" if styles else ""))

    # the last tenth of each stretch is kept back, to see how well it does on what it has not learned from
    learn, held, learn_who, held_who, learn_src = [], [], [], [], []
    for (p, row), whose in zip(parts, src):
        cut = int(len(p) * 0.9)
        if cut >= args.window:
            learn.append(p[:cut])
            learn_who.append(row)
            learn_src.append(whose or "")
        if len(p) - cut >= 16:
            held.append(p[cut:])
            held_who.append(row)
    if not learn:
        raise NothingToLearn(f"no stretch of play is long enough ({args.window} steps) yet")
    data = [tensors(p, spec, device) for p in learn]
    held_t = [tensors(p, spec, device) for p in held]
    lengths = np.array([len(p) for p in learn], dtype=float)
    learn_who_t = torch.as_tensor(learn_who, dtype=torch.long, device=device)

    H, E, heads, G = (int(v) for v in args.size.split(","))
    start = network_path(args.data, args.from_net) if args.from_net else None
    if start and perceiver and network.Network(start).header.get("arch") != "A4":
        print(f"{Path(start).name} is of an older kind: the copy of version 4 starts afresh (its specialists are kept "
              f"only if they are of version 4 too)")
        start_old, start = start, None
    if start:
        # carrying on from a network (a Custom Padawan's own): its weights, and its styles of the players it knew
        # (a player new since gets a style of their own to learn)
        old = perception_model.a4_model(start, spec) if perceiver else A1.from_network(start, spec)
        H, E, heads, G = old.H, old.E, old.heads, old.G
        model = A1(spec, H, E, heads, G, styles, old.D or args.style_size)
        mine = model.state_dict()
        mine.update({k: v for k, v in old.state_dict().items() if k != "style.weight" and k in mine and mine[k].shape == v.shape})
        model.load_state_dict(mine)
        if model.D and old.D == model.D:
            with torch.no_grad():
                for i, s in enumerate(model.styles):
                    if s in old.styles:
                        model.style.weight[i] = old.style.weight[old.styles.index(s)]
        print(f"carrying on from {Path(start).name}" + (f" (styles of {len(set(old.styles) & set(styles))} players known)" if styles else ""))
        model = model.to(device)
    else:
        model = A1(spec, H, E, heads, G, styles, args.style_size).to(device)
    if args.person and args.person in styles and args.person_only:
        # its person's play alone
        row = styles.index(args.person)
        lengths = lengths * (np.array(learn_who) == row)
        if lengths.sum() <= 0:
            raise NothingToLearn(f"{args.person} has no stretch of play long enough to learn from alone yet")
        print(f"  {args.person}'s play alone is learned from")
    elif args.person and args.person in styles and args.person_weight != 1:
        # its person's play is learned from more (each stretch is picked by its length times this)
        row = styles.index(args.person)
        lengths = lengths * np.where(np.array(learn_who) == row, args.person_weight, 1.0)
        print(f"  {args.person}'s play is learned from {args.person_weight:g} times as much")
    elif args.person:
        print(f"  {args.person} has no play recorded yet: learning from everyone alike")
    if taught:
        # each teacher's play is picked as often as its share says; what the shares leave is the players' own play
        # (none of that: the teachers share it all)
        whose = np.array(learn_src)
        raw = np.array([len(p) for p in learn], dtype=float)
        own, shares = lengths[whose == ""].sum(), sum(share for share, _p in taught.values())
        for name, (share, _p) in taught.items():
            mine = whose == name
            if raw[mine].sum() <= 0:
                continue
            want = share / max(1e-6, 1.0 - shares) * own if own > 0 and shares < 1 else share
            lengths[mine] = raw[mine] * want / raw[mine].sum()
        if shares >= 1:
            lengths[whose == ""] = 0
        if lengths.sum() <= 0:
            raise NothingToLearn("neither its person nor its teachers have play long enough to learn from yet")
        total = lengths.sum()
        print("  it learns from: " + ", ".join(
            [f"{Path(name).stem} {lengths[whose == name].sum() / total:.0%}" for name in taught]
            + [f"its players' own play {lengths[whose == ''].sum() / total:.0%}"]))
    opt = torch.optim.AdamW(model.parameters(), lr=3e-4, weight_decay=1e-4)
    print(f"the network: {sum(p.numel() for p in model.parameters()):,} weights")

    def batch():
        picks = rng.choice(len(data), size=args.batch, p=lengths / lengths.sum())
        out = [[] for _ in range(7)]
        for k in picks:
            start = rng.integers(0, len(learn[k]) - args.window + 1)
            for j, t in enumerate(data[k]):
                out[j].append(t[start:start + args.window])
        style = None
        if model.D:
            keep = torch.as_tensor(rng.random(len(picks)) >= args.no_style, dtype=torch.float32, device=device)
            style = model.style_of(learn_who_t[torch.as_tensor(picks, device=device)], keep)
        return [torch.stack(o) for o in out], style

    def evaluate(own=True, steps=None):
        """The loss and how often it is right on play it did not learn from; own: each player with their style,
        False: every stretch with none, None: each player with the next player's style. steps: only each stretch's
        first steps (before what it saw tells it whom it is watching)."""
        model.eval()
        totals, rights, n = {}, {}, 0
        with torch.no_grad():
            for t, row in zip(held_t, held_who):
                pick = row if own else (-1 if own is False or row < 0 else (row + 1) % len(styles))
                style = model.style_of(torch.as_tensor([pick], device=device)) if model.D else None
                t = [x[:steps] for x in t] if steps else t
                logits, _ = model(*(x.unsqueeze(0) for x in t[:5]), style=style)
                _, each, right = losses(model, logits, t[5].unsqueeze(0), t[6].unsqueeze(0))
                w = len(t[0])
                for k in each:
                    totals[k] = totals.get(k, 0) + each[k] * w
                    rights[k] = rights.get(k, 0) + right[k] * w
                n += w
        model.train()
        return {k: totals[k] / n for k in totals}, {k: rights[k] / n for k in rights}

    # it learns the same play over and over: past a point it learns that play by heart and grows sure of
    # choices it gets wrong on play it has not seen. The network kept is the one that did best on the
    # play kept back, looked at every 10 s, not the last; it stops when that has not got better for --patience.
    best, best_step, best_time, best_right = None, 0, time.time(), None
    stop_file = Path(args.stop_file) if args.stop_file else None
    # (right: of the choices that vary, those the most common choice does not already get nearly always)
    varied = [k for k, v in (baseline(spec, np.concatenate(held)) if held else {}).items() if v < 0.99]
    pause_file = Path(args.pause_file) if args.pause_file else None

    def pausing():
        """The pause file is there and was renewed lately (the game renews it every 10 s while it is played: one
        left by a game that closed without removing it holds nothing up)."""
        try:
            return time.time() - pause_file.stat().st_mtime < 30
        except OSError:
            return False

    latest = {}                                             # (the last look's: the live table's numbers)

    def look():
        nonlocal best, best_step, best_time, best_right
        if not held:
            return ""
        loss_of, right_of = evaluate()
        total = sum(loss_of.values())
        keys_now = [k for k in right_of if k in varied] or list(right_of)
        latest.update(right=sum(right_of[k] for k in keys_now) / max(1, len(keys_now)), loss=total)
        if best is None or total < best[0]:
            best, best_step, best_time = (total, {k: v.detach().clone() for k, v in model.state_dict().items()}), step, time.time()
            keys = [k for k in right_of if k in varied] or list(right_of)
            best_right = sum(right_of[k] for k in keys) / max(1, len(keys))
        return f", on play kept back {total:.3f}" + ("" if best_step == step else f" (best {best[0]:.3f} at {best_step})")

    end, started, step, last, said = time.time() + args.minutes * 60, time.time(), 0, time.time(), time.time()
    status.set(state="training", device=device, message=f"{len(who)} players, {steps * spec.step / 60000:.1f} minutes of play")
    while time.time() < end:
        if held and args.patience and time.time() - best_time > args.patience * 60:
            print(f"  stopped: no better on play kept back for {args.patience:g} minutes")
            break
        if stop_file and stop_file.exists():
            raise Stopped(f"stopped after {time.time() - started:.0f} s: nothing written, the network in use stays")
        if pause_file and pausing():
            status.set(state="paused")
            paused = time.time()
            while pausing() and not (stop_file and stop_file.exists()):
                time.sleep(1)
            paused = time.time() - paused                   # (the time paused does not count)
            end, started, best_time, last, said = end + paused, started + paused, best_time + paused, last + paused, said + paused
            print(f"  paused for {paused:.0f} s", flush=True)
            status.set(state="training")
            continue
        (sf, sc, ef, ec, there, choice, button), style = batch()
        logits, _ = model(sf, sc, ef, ec, there, style=style)
        loss, _each, _right = losses(model, logits, choice, button)
        opt.zero_grad()
        loss.backward()
        nn.utils.clip_grad_norm_(model.parameters(), 1.0)
        opt.step()
        step += 1
        if time.time() - last > 10:
            last = time.time()
            seen = look()
            status.set(state="training", elapsed=int(time.time() - started), batches=step,
                       right="" if best_right is None else f"{best_right:.3f}")
            if latest:
                status.round(kind="copy", right=round(latest["right"], 4), loss=round(latest["loss"], 4), batches=step,
                             best_right=None if best_right is None else round(best_right, 4),
                             since_best=int(time.time() - best_time))
            if time.time() - said > 30:
                said = time.time()
                print(f"  {step} batches, {time.time() - started:.0f} s: loss {loss.item():.3f}{seen}", flush=True)
    look()
    status.set(state="writing", elapsed=int(time.time() - started), batches=step,
               right="" if best_right is None else f"{best_right:.3f}")
    if best is not None and best_step != step:
        model.load_state_dict(best[1])
        print(f"kept the network of batch {best_step} of {step}: after it, it did worse on play it had not learned from")

    base = baseline(spec, np.concatenate(held)) if held else {}
    held_loss, held_right = evaluate() if held else ({}, {})
    styled = any(row >= 0 for row in held_who) and model.D
    plain_loss, plain_right = evaluate(own=False) if styled else ({}, {})
    other_loss, _other_right = evaluate(own=None) if styled and len(styles) > 1 else ({}, {})
    first = {name: evaluate(own=how, steps=40)[0] for name, how in (("own style", True), ("no style", False), ("another's style", None))
             } if styled and len(styles) > 1 else {}
    print(f"trained: {step} batches of {args.batch} x {args.window} steps in {time.time() - started:.0f} s")
    print("on play it did not learn from, how often its likeliest choice is the player's (always the most common choice)"
          + ("; with no style" if styled else "") + ":")
    for k in held_right:
        print(f"  {k:10s} {held_right[k]:.3f}  ({base.get(k, 0):.3f})" + (f"  {plain_right[k]:.3f}" if styled else ""))
    if styled:
        own_total, plain_total = sum(held_loss.values()), sum(plain_loss.values())
        print(f"each player's own style: loss {own_total:.3f}, no style {plain_total:.3f}"
              + (f", another player's style {sum(other_loss.values()):.3f}" if other_loss else ""))

    net = model.to_file(spec.hash) if not perceiver else perception_model.a4_file(model, spec.source.hash, perceiver.id)
    net, parts = reflect(args, net, start, status)
    net.save(args.out)
    # the file, worked out again by network.py, gives the trainer's answers (on the processor, in full precision:
    # the graphics card's own arithmetic rounds more)
    model = model.cpu().eval()
    rows = held[0] if held else learn[0]
    t = tensors(rows[:64], spec, "cpu")
    # in its own style, as the engine would give it
    saved, again, hidden = network.Network(args.out), [], np.zeros(G, np.float32)
    mixed = saved.own_style()
    with torch.no_grad():
        logits, _ = model(*(x.unsqueeze(0) for x in t[:5]), style=None if mixed is None else torch.as_tensor(mixed).unsqueeze(0))
    for row in rows[:64]:
        out, hidden = saved.forward(spec, row, hidden, mixed)
        again.append(out)
    worst = float(np.abs(np.stack(again) - logits[0].numpy()).max())
    print(f"wrote {args.out}: {net.weights():,} weights; network.py gives its answers to within {worst:.1g}")
    report = {"players": who, "steps": steps, "batches": step, "kept_batch": best_step if best is not None else step, "held_right": held_right, "always_most_common": base,
              "held_loss": held_loss, "file_agrees": worst, "device": device, "styles": styles,
              "held_right_no_style": plain_right, "held_loss_no_style": plain_loss, "held_loss_other_style": other_loss,
              "held_loss_first": first, "kind": "copy", "from": Path(start).stem if start else None,
              "teachers": {Path(name).stem: round(share, 3) for name, (share, _p) in taught.items()},
              "padawan": args.padawan, "person": args.person,
              "person_weight": args.person_weight, "person_only": bool(args.person_only), "patience": args.patience}
    report.update(parts)
    Path(args.out).with_suffix(".json").write_text(json.dumps(report, indent=1))
    if worst > 1e-3:
        sys.exit("the file does not give the trainer's answers")
    import grade                                            # (the Self-Reported Grade: the standard test, grade.py)
    graded = grade.after_run(args, status, args.out)
    status.set(state="done", out=Path(args.out).name, grade="" if graded is None else str(graded["grade"]),
               message=f"{len(who)} players")


def practised_copy(start):
    """Whether the copy of the network `start` (a path) holds fighting COMBAT TRAINING put into it before there were
    specialists (a report of kind "practice": the whole network was practised): the reports are followed back through
    the runs that leave the copy as it was (combat and navigation training) to the run that made it. A REFLECTION
    ("copy") made it again from its person's play, so it holds none."""
    at, seen = Path(start), set()
    while at and str(at) not in seen:
        seen.add(str(at))
        try:
            report = json.loads(at.with_suffix(".json").read_text(encoding="utf-8"))
        except (OSError, ValueError):
            return False
        kind = report.get("kind")
        if kind == "practice":
            return True
        if kind not in ("combat", "navigation") or not report.get("from"):
            return False
        at = at.parent / Path(str(report["from"])).with_suffix(".jkpn").name
    return False


def reflect(args, copy, start, status):
    """REFLECTION's other part: the master's intent model (when they fight, intent.py) and goals model (what they are
    doing out of a fight, goals.py), learned again from their recordings beside the copy; the walking maps of the maps
    they played, grown with their play (walking.py: the AI Padawans' folder's walking/); and the specialists of the
    network it carried on from, kept (COMBAT and NAVIGATION TRAINING held them close to that copy, which this one
    carries on from). The padawan's file of parts (network.bundle) and what the report says of them."""
    import goals
    import intent
    import walking
    status.set(state="training", message="when it fights")
    if args.obs:
        paths, bots = args.obs, bool(args.from_bots)
    else:
        paths, bots = [Path(args.data) / "me"], False
    said = {}
    try:
        model, said["intent"] = intent.learn(paths, bots, args.person or "me",
                                             perception=args.perception if copy.header.get("arch") == "A4" else None)
    except (intent.TooLittle, FileNotFoundError, ValueError) as e:
        model, said["intent"] = None, {"none": str(e)}
        print(f"intent: none ({e})")
    goals_net = None
    if model is not None:
        status.set(state="training", message="where it goes")
        try:
            goals_net, said["goals"] = goals.learn(paths, model, bots, args.person or "me")
        except (intent.TooLittle, FileNotFoundError, ValueError) as e:
            said["goals"] = {"none": str(e)}
            print(f"goals: none ({e})")
    if args.data and not args.obs:
        # the walking maps: where its person went, made again from all their recordings (merged with what padawans
        # walked in training and on servers: walking_added/ is that, kept apart so it is not counted twice)
        try:
            folder = Path(args.data) / "walking"
            people = Path(args.data) / "walking_people"
            if people.exists():
                shutil.rmtree(people)
            added = walking.build(paths, people, say=print)
            for f in sorted(people.glob("*.jkpw")):
                whole = walking.WalkingMap.load(f)
                own = Path(args.data) / "walking_added" / f.name
                if own.exists():
                    whole.merge(walking.WalkingMap.load(own))
                folder.mkdir(parents=True, exist_ok=True)
                whole.save(folder / f.name)
            said["walking"] = {m: len(walking.WalkingMap.load(folder / f"{m}.jkpw").nodes) for m in added if added[m]}
            shutil.rmtree(people, ignore_errors=True)
        except (OSError, ValueError) as e:
            said["walking"] = {"none": str(e)}
            print(f"walking maps: none ({e})")
    kept = {}
    if start:
        was = network.Network(start)
        for name in ("combat", "navigation"):
            fought = name == "combat" and not was.has("combat") and practised_copy(start)
            if not was.has(name) and not fought:
                continue
            # (a copy practised whole, before there were specialists, holds its fighting: it becomes its combat
            # specialist, so REFLECTION, which makes the copy again from its person's play, does not lose it)
            part = was.part("copy") if fought else was.part(name)
            if fought:
                said["combat_from_copy"] = True
                print("its copy was practised whole (combat training before specialists): it is kept as its combat specialist")
            if "style" in copy.tensors:                 # (its style table as the copy's now: rows for new players)
                part.tensors["style"], part.header["styles"] = copy.tensors["style"], copy.header.get("styles", "")
            try:
                network.bundle(copy, **{name: part})
                kept[name] = part
            except ValueError as e:
                print(f"its {name} specialist is not kept: {e}")
    said["parts"] = (["copy"] + (["combat"] if "combat" in kept else []) + (["intent"] if model is not None else [])
                     + (["goals"] if goals_net is not None else []) + (["navigation"] if "navigation" in kept else []))
    print(f"its parts: {', '.join(said['parts'])}")
    return network.bundle(copy, kept.get("combat"), model, goals_net, kept.get("navigation")), said


if __name__ == "__main__":
    main()
