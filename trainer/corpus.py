"""The play AI Padawans learn from: the player the game knows, and the observations of their sessions.

    python trainer/corpus.py <data>                     the players and what is there of them
    python trainer/corpus.py <data> --make --engine <jk2bonsai.exe> --basepath <game data>
                                                                 makes the observations a hosted game lacks

<data> is the game's AI Padawans' folder (fs_aiPadawanPath: ai_padawan beside the program). The game
keeps there, in profiles.txt (src/client/cl_ai_padawan_play.cpp), each session this computer's player
played and the player worked out from them (its profile line, "me"). A file of an older version can
also hold the players of games the computer hosted; the game writes it without them. A session's file is
named by its place in the folder. Each session's play is in an observation file (observations.py):

  own      this computer's player, on any server: the file the client wrote (me/...)
  hosted   a player of a game this computer hosted and recorded (hosted/...): <recording>.obs, which the engine
           makes from the recording (gamereplay <name> observe), or <recording>.live.obs, written as
           the game ran (sv_ai_padawanObs 1)

A session's rows are its client's between the session's first and last time. The corpus grows with
every game: train.py learns from all of it each time it is run, every player with a style of their
own (a row of the network's style table), the play of a player still waiting for an answer with none.
Nothing here leaves this computer.
"""
import argparse
import json
import subprocess
import sys
from dataclasses import dataclass, field
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import observations  # noqa: E402

STORE = Path("profiles.txt")


@dataclass
class Session:
    id: str
    kind: str
    file: str
    client: int
    start: int
    end: int
    played: int
    real: int
    key: str
    name: str
    model: str


@dataclass
class Player:
    id: str
    name: str
    key: str
    played: int
    trusted: bool
    waiting: bool
    sessions: list = field(default_factory=list)


def tokens(line):
    """A line's words as the game reads them (Pl_Tokens): "..." is one word, // ends the line."""
    out, i = [], 0
    while i < len(line):
        c = line[i]
        if c in " \t\r":
            i += 1
        elif line.startswith("//", i):
            break
        elif c == '"':
            end = line.find('"', i + 1)
            end = len(line) if end < 0 else end
            out.append(line[i + 1:end])
            i = end + 1
        else:
            end = i
            while end < len(line) and line[end] not in " \t\r":
                end += 1
            out.append(line[i:end])
            i = end
    return out


def read_store(data):
    """(sessions by id, players) from <data>/profiles.txt; ({}, []) when there is none."""
    path = Path(data) / STORE
    sessions, players = {}, []
    if not path.exists():
        return sessions, players
    for line in path.read_text(encoding="latin-1").splitlines():
        if line.startswith("//"):
            continue
        t = tokens(line)
        if not t:
            continue
        if t[0] == "session" and len(t) >= 12:
            sessions[t[1]] = Session(t[1], t[2], t[3], int(t[4]), int(t[5]), int(t[6]), int(t[7]), int(t[8]), t[9], t[10], t[11])
        elif t[0] == "profile" and len(t) >= 8 and t[7] == "sessions":
            players.append(Player(t[1], t[2], t[3], int(t[4]), t[5] == "1", t[6] == "1", t[8:]))
    return sessions, players


def obs_of(data, s):
    """The observation file of a session, or None when there is none yet."""
    data = Path(data)
    if s.kind == "own":
        p = data / s.file
        return p if p.exists() else None
    stem = (data / s.file).with_suffix("")
    for p in (stem.with_suffix(".obs"), stem.with_name(stem.name + ".live.obs")):
        if p.exists():
            return p
    return None


def newest(specs):
    """Of the specs of some files, the one of the latest version of what a bot sees (the first of them)."""
    best = None
    for sp in specs:
        # (of the same version, the one whose records hold the most: a file from before who hit whom was recorded
        # is read with those numbers unknown, not the newer files without them)
        if best is None or (sp.version, len(sp.record.split())) > (best.version, len(best.record.split())):
            best = sp
    return best


def fits(spec_from, spec_to):
    """Whether a file's records can be read as spec_to's: the same, or an older version spec_to grew from."""
    if spec_from.hash == spec_to.hash:
        return True
    try:
        return spec_to.older(spec_from.version).hash == spec_from.hash
    except ValueError:
        return False


def sessions_rows(data, sessions, spec=None):
    """{session id: (spec, its rows)} of every session whose observations are there, all read as one spec: the one
    given, or the newest of the files'. A file of an older version is read by the numbers' names, those it did not
    have 0 (observations.conform); files of another spec are left out."""
    out, files, picked = {}, {}, []
    for s in sessions:
        path = obs_of(data, s)
        if path is None:
            continue
        if path not in files:
            files[path] = observations.Observations(path)
        obs = files[path]
        r = obs.records
        pick = r[(r["client"] == s.client) & (r["time"] >= s.start) & (r["time"] <= max(s.end, s.start))]
        pick = pick[(pick["flags"] & (observations.FLAG_BOT | observations.FLAG_NETWORK)) == 0]
        if len(pick):
            picked.append((s.id, obs.spec, pick))
    spec = spec or newest(sp for _id, sp, _r in picked)
    for sid, sp, pick in picked:
        if fits(sp, spec):
            out[sid] = (spec, np.array(observations.conform(pick, sp, spec)))
    return out


def make_missing(data, sessions, engine, basepath, timeout=900, run=None, home=None):
    """Replays each hosted recording whose observations are missing, on a dedicated server of this engine
    (gamereplay <name> observe quit), into <recording>.obs. run(cmd, home, timeout): how to run the engine
    (the tests run it on a desktop of its own); by default a plain process. home: the server's home folder
    (its settings and log), by default the folder the AI Padawans' folder is in."""
    data = Path(data).resolve()
    home = Path(home) if home else data.parent
    made = []
    for rec in sorted({s.file for s in sessions if s.kind == "hosted" and obs_of(data, s) is None}):
        name = Path(rec).name[:-len(".svrec")] if rec.endswith(".svrec") else Path(rec).stem
        if not (data / rec).exists():
            print(f"  {rec}: the recording is gone")
            continue
        cmd = [str(engine), "+set", "dedicated", "1", "+set", "fs_basepath", str(basepath), "+set", "fs_homepath", str(home),
               "+set", "fs_aiPadawanPath", str(data), "+set", "sv_master1", "", "+set", "net_port", "29170",
               "+set", "sv_hibernateFps", "0", "+set", "sv_turbo", "1"]
        cmd += ["+gamereplay", name, "observe", "quit"]
        print(f"  {rec}: replaying it for its observations")
        try:
            if run:
                run(cmd, home, timeout)
            else:
                subprocess.run(cmd, cwd=home, timeout=timeout, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        except subprocess.TimeoutExpired:
            print(f"  {rec}: the replay took longer than {timeout} s")
        made.append(rec)
    return made


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("data", help="the AI Padawans' folder (ai_padawan beside the game)")
    ap.add_argument("--make", action="store_true", help="make the observations hosted games lack (needs --engine, --basepath)")
    ap.add_argument("--engine")
    ap.add_argument("--basepath")
    ap.add_argument("--json", action="store_true")
    args = ap.parse_args()
    sessions, players = read_store(args.data)
    if args.make:
        if not args.engine or not args.basepath:
            sys.exit("--make needs --engine and --basepath")
        make_missing(args.data, sessions.values(), args.engine, args.basepath)
    rows = sessions_rows(args.data, sessions.values())
    report = []
    for p in players:
        have = [rows[s][1] for s in p.sessions if s in rows]
        steps = sum(len(r) for r in have)
        report.append({"id": p.id, "name": p.name, "key": p.key, "sessions": len(p.sessions), "with observations": len(have),
                       "minutes": round(steps * 50 / 60000, 1), "waiting for an answer": p.waiting})
    if args.json:
        print(json.dumps(report, indent=1))
        return
    for r in report:
        print(f"{r['id']:6s} {r['name']:24s} {r['sessions']} sessions, {r['with observations']} with observations, "
              f"{r['minutes']} minutes{' (waiting for an answer)' if r['waiting for an answer'] else ''}")
    missing = [s.id for s in sessions.values() if obs_of(args.data, s) is None]
    if missing:
        print(f"{len(missing)} sessions have no observations yet (--make)")


if __name__ == "__main__":
    main()
