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
VERSIONS = (1, 2)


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

    def dtype(self):
        fields = []
        for part in self.record.split():
            name, _, kind = part.partition(":")
            count = int(kind[1:] or 1)
            fields.append((name, "<f4" if kind[0] == "f" else "<i4", (count,)) if count > 1 else (name, "<f4" if kind[0] == "f" else "<i4"))
        return np.dtype(fields)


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
