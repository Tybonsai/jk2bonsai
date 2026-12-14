"""Reads the engine's observation files (src/qcommon/ai_padawan_obs.cpp): .obs files.

    python trainer/observations.py <file.obs>             what is in it
    python trainer/observations.py <file.obs> --step 40   one step, by name

An observation file holds, for every player of a game and every step (50 ms of the game), what the
player saw as the step began and what they pressed in it, as a network is given it and asked for
it. The engine writes one while a recorded game runs (sv_ai_padawanObs 1: <name>.live.obs), from a
recording (gamereplay <name> observe: <name>.obs), and a player's own client writes one of its own
play on any server (me/ of the game's ai_padawan folder). The header says what every number is, so nothing here knows the
engine's structures. Version 2 keeps the records in one zlib stream after the header (version 1:
plain); a file cut off (a game that ended badly) is read as far as it goes.

As a module: Observations(path) has .spec (a Spec: the names, tables and choices), .records (a numpy
array, one row a client's step: time, client, flags, msec, selffloat, selfcat, entfloat, entcat,
there, choice, button, turn, haslogits, logits), .info (the header's other lines: source, map, server,
name) and .by_client() ({client: its rows in order}). flags: 1 a bot, 2 its input was a network's,
4 recorded by the player's own client.
"""
import argparse
import struct
import sys
import zlib
from pathlib import Path

import numpy as np

FLAG_BOT, FLAG_NETWORK, FLAG_OWN = 1, 2, 4
VERSIONS = (1, 2)                           # of the file
TALLIES = ("score", "killed", "hits", "dealt")
# for each slot (since 2026-12-09; not seen by a network): who is there (entity number, -1 none), the damage they did
# to the player since its last step, the player's hits on them since then (an estimate where its own client recorded
# it), the damage the player did to them (-1 unknown: a client's own recording). A file from before has them all -1.
HITS = ("who", "hitby", "hitsto", "dealtto")
# an intent model's score for the player at each step and whether its working setting had it in combat (since
# 2026-12-09, the server's sv_ai_padawanIntent; trainer/intent.py): -1 when none scored it, as in a file from before
INTENT = ("intent", "combat")
# the goal the intent model's goals chose (since 2026-12-10, goals.py: GOALS' rows, 5 combat; -1 none chose), the
# navigation specialist's goal inputs (walking.py GOAL_INPUTS; zeros when none), where it was going and the seconds the
# way there took (goalto: x y z seconds), and what happened to its target (goalevent: 1 arrived, 2 stuck, 4 a new one):
# a file from before has goal -1 and zeros
GOAL = ("goal",)
# how far the player could run each of eight ways round (from where it faces, a fraction of 512 units) before a wall or a
# drop (since 2026-12-11, version 4's files, and version 3's made version 4): what perception learns; -1 unknown
ROOM = ("room",)
EVENT_ARRIVED, EVENT_STUCK, EVENT_NEW = 1, 2, 4
# what version 3 of what a bot sees added to version 2 (its place on the map, which map, hearing): each at the end
# of its part, so a version 2 observation is the first numbers of each part of a version 3 one
ADDED_IN_3 = {"table": ["map"], "selffloat": ["placed", "posx", "posy", "posz", "mapyawsin", "mapyawcos"],
              "selfcat": ["map"], "entfloat": ["heard"]}
# what version 4 added to version 3 (2026-12-11, docs/ai-padawan.md "Version 4"): the depth view and the ground probe,
# at the end of its own numbers (view<n><dist|height|floor|wall|sky|hazard>, probe<n><height|nofloor|blocked>)
VIEW_RAYS, VIEW_NUMS, PROBES, PROBE_NUMS = 84, ("dist", "height", "floor", "wall", "sky", "hazard"), 8, ("height", "nofloor", "blocked")
ADDED_IN_4 = {"selffloat": [f"view{i}{n}" for i in range(VIEW_RAYS) for n in VIEW_NUMS]
              + [f"probe{i}{n}" for i in range(PROBES) for n in PROBE_NUMS]}
# what version 5 added to version 4 (2026-12-13, docs/ai-padawan.md section 15): the fight as the game tells a client,
# at the end of its own numbers and of each thing's
FIGHT_SELF = ("hurt", "hurtfromsin", "hurtfromcos", "hurtpitch", "hurtcount", "lockleft", "lockadvance", "knockback",
              "pmtime", "dodge", "blockednow", "saberhitnow", "throwndist", "canthrow", "onmover") \
    + tuple(f"holdable{i}" for i in range(6))
FIGHT_ENT = ("blockednow", "saberhitnow", "thrownsaber", "mine")
ADDED_IN_5 = {"selffloat": list(FIGHT_SELF), "entfloat": list(FIGHT_ENT)}
ADDED = {3: ADDED_IN_3, 4: ADDED_IN_4, 5: ADDED_IN_5}


def fnv(text):
    """The engine's hash of a spec's text (32-bit FNV-1a), what a network names the version it was made for by."""
    h = 2166136261
    for b in text.encode("latin-1"):
        h = ((h ^ b) * 16777619) & 0xFFFFFFFF
    return h


class Spec:
    """What an observation and an action are made of: the text the engine writes in a file's header."""

    def __init__(self, text):
        self.text = text
        self.tables, self.self_floats, self.self_cats, self.ent_floats, self.ent_cats = {}, [], [], [], []
        self.choices, self.buttons = [], []     # (name, size, values or None), (name, bit)
        self.step, self.slots, self.version, self.hash, self.record = 50, 0, 0, 0, ""
        self.info = {}                          # the header's other lines (source, map, server, name, body)
        for line in text.splitlines():
            key, _, rest = line.partition(" ")
            part = rest.split()
            if key == "obs":
                self.version = int(rest)
            elif key == "step":
                self.step = int(rest)
            elif key == "slots":
                self.slots = int(rest)
            elif key == "table":
                self.tables[part[0]] = int(part[1])
            elif key == "selffloat":
                self.self_floats.append(rest)
            elif key == "selfcat":
                self.self_cats.append((part[0], part[1]))
            elif key == "entfloat":
                self.ent_floats.append(rest)
            elif key == "entcat":
                self.ent_cats.append((part[0], part[1]))
            elif key == "choice":
                self.choices.append((part[0], int(part[1]), [float(v) for v in part[2:]] or None))
            elif key == "button":
                self.buttons.append((part[0], int(part[1])))
            elif key == "spec":
                self.hash = int(rest)
            elif key == "record":
                self.record = rest
            elif key:
                self.info[key] = rest

    @property
    def logits(self):
        return sum(size for _name, size, _values in self.choices) + len(self.buttons)

    def description(self):
        """The lines that say what it is made of (the text the engine hashes), without the file's other lines."""
        keys = ("obs", "step", "slots", "table", "selffloat", "selfcat", "entfloat", "entcat", "choice", "button")
        return "".join(line + "\n" for line in self.text.splitlines() if line.partition(" ")[0] in keys)

    def older(self, version):
        """This spec as an older version was (without what each later version added: 3 its place, the map and hearing,
        4 the depth view), with its hash."""
        if version >= self.version:
            return self
        if version < 2 or self.version > max(ADDED):
            raise ValueError(f"no way from version {self.version} to {version}")
        drop = {}
        for v in range(version + 1, self.version + 1):
            for key, names in ADDED[v].items():
                drop.setdefault(key, set()).update(names)
        lines = []
        for line in self.description().splitlines():
            key, _, rest = line.partition(" ")
            if key == "obs":
                line = f"obs {version}"
            elif rest.split()[0] in drop.get(key, ()):
                continue
            lines.append(line)
        text = "".join(line + "\n" for line in lines)
        out = Spec(text + f"spec {fnv(text)}\n")
        # (its records: this one's, with the parts that hold what a bot sees the older version's sizes)
        sizes = {"selffloat": len(out.self_floats), "selfcat": len(out.self_cats),
                 "entfloat": self.slots * len(out.ent_floats), "entcat": self.slots * len(out.ent_cats)}
        parts = []
        for part in self.record.split():
            name, _, kind = part.partition(":")
            parts.append(f"{name}:{kind[0]}{sizes[name]}" if name in sizes else part)
        out.record = " ".join(parts)
        return out

    def names(self, part):
        """The names of a part's numbers: selffloat, selfcat, entfloat, entcat."""
        return {"selffloat": self.self_floats, "entfloat": self.ent_floats,
                "selfcat": [n for n, _t in self.self_cats], "entcat": [n for n, _t in self.ent_cats]}[part]

    def dtype(self):
        fields = []
        for part in self.record.split():
            name, _, kind = part.partition(":")
            count = int(kind[1:] or 1)
            fields.append((name, "<f4" if kind[0] == "f" else "<i4", (count,)) if count > 1 else (name, "<f4" if kind[0] == "f" else "<i4"))
        return np.dtype(fields)


def conform(rows, spec_from, spec_to):
    """Records of an older version's file as the newer one's: each number by its name, those the older one did not
    have 0 (version 2 to 3: its place unknown, nothing heard). Fields the file lacks are 0 (its tally: dealt -1)."""
    if spec_from.hash == spec_to.hash and spec_from.record == spec_to.record:
        return rows
    out = np.zeros(len(rows), spec_to.dtype())
    n = len(rows)
    for field in out.dtype.names:
        if field not in rows.dtype.names:
            if field == "tally":
                out["tally"][:, TALLIES.index("dealt")] = -1
            elif field in HITS or field in INTENT or field in GOAL or field in ROOM:
                out[field] = -1
            continue
        if field in ("selffloat", "selfcat", "entfloat", "entcat"):
            old, new = spec_from.names(field), spec_to.names(field)
            per = spec_to.slots if field.startswith("ent") else 1
            src = np.asarray(rows[field]).reshape(n, per, len(old))
            dst = np.zeros((n, per, len(new)), src.dtype)
            for j, name in enumerate(new):
                if name in old:
                    dst[:, :, j] = src[:, :, old.index(name)]
            out[field] = dst.reshape(n, -1)
        else:
            out[field] = rows[field]
    return out



PLAYED_KEYS = ["forward", "back", "strafe", "turn>15", "attack", "sees", "closing", "dealt/min", "kills/min", "deaths/min", "score/min"]


def how_it_played(rows, spec):
    """How a player played, from its records (one client's, in order): the share of its steps alive moving forward,
    back, strafing, turning more than 15 degrees, attacking, seeing a living opponent, and (of the steps it knew of one,
    seen or heard) closing in on the nearest; a minute's damage dealt, kills, deaths and score (the tallies)."""
    sf, ef, names = spec.self_floats, spec.ent_floats, [n for n, _s, _v in spec.choices]
    T = len(rows)
    dead = rows["selffloat"][:, sf.index("dead")] > 0
    alive = ~dead
    c, b = rows["choice"], rows["button"]
    ent = rows["entfloat"].reshape(T, spec.slots, -1)
    there = rows["there"] > 0
    foe = there & (ent[:, :, ef.index("player")] > 0) & (ent[:, :, ef.index("dead")] == 0)
    if "sameteam" in ef:
        foe &= ent[:, :, ef.index("sameteam")] == 0
    seen = foe & (ent[:, :, ef.index("seen")] > 0)
    known = seen | (foe & (ent[:, :, ef.index("heard")] > 0)) if "heard" in ef else seen
    dist = np.where(known, ent[:, :, ef.index("distance")], np.inf).min(1)
    both = np.isfinite(dist[1:]) & np.isfinite(dist[:-1]) & alive[1:] & alive[:-1]
    closing = float((dist[1:][both] < dist[:-1][both] - 1e-4).mean()) if both.any() else 0.0
    minutes = T * spec.step / 60000
    tally = rows["tally"].astype(np.float64)
    ti = {n: TALLIES.index(n) for n in TALLIES}
    d = np.diff(tally, axis=0)
    attack = [i for i, (n, _bit) in enumerate(spec.buttons) if n == "attack"][0]
    return {
        "minutes": minutes,
        "forward": float((c[alive, names.index("forward")] == 2).mean()),
        "back": float((c[alive, names.index("forward")] == 0).mean()),
        "strafe": float((c[alive, names.index("right")] != 1).mean()),
        "turn>15": float((abs(rows["turn"][alive, 0]) > 15).mean()),
        "attack": float(b[alive, attack].mean()),
        "sees": float(seen[alive].any(1).mean()),
        "closing": closing,
        "dealt/min": float(np.clip(d[:, ti["dealt"]], 0, 500).sum() / minutes) if (tally[:, ti["dealt"]] >= 0).all() else 0.0,
        "kills/min": float(np.clip(d[:, ti["score"]], 0, 5).sum() / minutes),
        "deaths/min": float(np.clip(d[:, ti["killed"]], 0, 5).sum() / minutes),
        "score/min": float((tally[-1, ti["score"]] - tally[0, ti["score"]]) / minutes),
    }


class Observations:
    def __init__(self, path):
        self.path = Path(path)
        with open(self.path, "rb") as f:
            magic, version, length = struct.unpack("<4sII", f.read(12))
            if magic != b"JKPO" or version not in VERSIONS:
                raise ValueError(f"{self.path.name} is not an observation file of a version this reads")
            self.spec = Spec(f.read(length).decode("latin-1"))
            self.start = 12 + length
            body = f.read() if self.spec.info.get("body") == "zlib" else None
        self.version = version
        self.info = self.spec.info
        dtype = self.spec.dtype()
        if body is None:
            count = (self.path.stat().st_size - self.start) // dtype.itemsize
            self.records = np.memmap(self.path, dtype=dtype, mode="r", offset=self.start, shape=(count,)) if count else np.zeros(0, dtype)
        else:
            z = zlib.decompressobj()
            try:
                data = z.decompress(body)
            except zlib.error:                  # cut off in the middle of a block: what came before it
                data = b""
            count = len(data) // dtype.itemsize
            self.records = np.frombuffer(data, dtype=dtype, count=count) if count else np.zeros(0, dtype)

    def by_client(self):
        return {int(c): self.records[self.records["client"] == c] for c in np.unique(self.records["client"])}

    def summary(self):
        out = {"steps": len(self.records), "bytes": self.path.stat().st_size, "spec": self.spec.hash, "version": self.version,
               "info": self.info, "clients": {}}
        for client, rows in self.by_client().items():
            flags = int(rows["flags"][0])
            choice = rows["choice"]
            names = [name for name, _size, _values in self.spec.choices]
            out["clients"][client] = {
                "who": "a network's bot" if flags & FLAG_NETWORK else ("a bot" if flags & FLAG_BOT else
                                                                    "this computer's player" if flags & FLAG_OWN else "a player"),
                "steps": len(rows), "seconds": round(float(rows["msec"].sum()) / 1000, 1),
                "moved": round(float((choice[:, names.index("forward")] != 1).mean()), 2),
                "turned": round(float((np.abs(rows["turn"][:, 0]) > 0.15).mean()), 2),
                "buttons": {name: round(float(rows["button"][:, i].mean()), 3) for i, (name, _bit) in enumerate(self.spec.buttons)},
                "others seen": round(float(rows["there"].sum(axis=1).mean()), 2),
            }
        return out

    def step(self, n):
        """One record with every number by its name."""
        row, spec = self.records[n], self.spec
        out = {"time": int(row["time"]), "client": int(row["client"]), "flags": int(row["flags"]), "msec": int(row["msec"])}
        out["self"] = {name: round(float(v), 3) for name, v in zip(spec.self_floats, row["selffloat"])}
        out["self"].update({name: int(v) for (name, _table), v in zip(spec.self_cats, row["selfcat"])})
        ent_f = row["entfloat"].reshape(spec.slots, -1)
        ent_c = row["entcat"].reshape(spec.slots, -1)
        out["around"] = []
        for k in range(spec.slots):
            if row["there"][k]:
                thing = {name: round(float(v), 3) for name, v in zip(spec.ent_floats, ent_f[k]) if v}
                thing.update({name: int(v) for (name, _table), v in zip(spec.ent_cats, ent_c[k]) if v})
                thing.update({name: int(row[name][k]) for name in HITS if name in row.dtype.names})
                out["around"].append(thing)
        out["pressed"] = {name: int(v) for (name, _size, _values), v in zip(spec.choices, row["choice"])}
        out["pressed"].update({name: int(v) for (name, _bit), v in zip(spec.buttons, row["button"]) if v})
        out["pressed"]["turn"] = [round(float(v), 2) for v in row["turn"]]
        return out


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("file")
    ap.add_argument("--step", type=int)
    args = ap.parse_args()
    obs = Observations(args.file)
    import json
    json.dump(obs.step(args.step) if args.step is not None else obs.summary(), sys.stdout, indent=1)
    print()
