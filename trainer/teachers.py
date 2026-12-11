"""Teachers: an AI Padawan learns from other padawans' networks as well as from its person's own play.

    train.py ... --teachers <network>:<share>[,<network>:<share>...] --engine <jk2bonsai.exe> --basepath <game folder>

A teacher is a network (a name in the folder's networks/, or a file): another padawan of the player's, or one
that was downloaded. Its share is how much of what the padawan learns comes from it, in percent; what the shares
leave is its person's own play ("pad_ab12:40" is 40 % that padawan's network, 60 % its person).

REFLECTION (--kind copy): each teacher plays games on servers without a window (as practice's: its network plays two AI
Padawans against two stock bots, on the free-for-all maps), and what its AI Padawans saw and chose there is copied
like a recording, picked as often as its share says. A teacher's games are kept (<ai_padawan>/teachers/<network>/)
and played once: --teach-minutes of them, more only when more is asked for.

COMBAT TRAINING (--kind practice): the pull that keeps a padawan's combat specialist in its style is toward the copy
and toward each teacher, by their shares (practice.py).

How alike two networks play is alike.py's number.
"""
import os
import re
import shutil
import sys
import time
from pathlib import Path

import numpy as np

import corpus
import observations
import practice

GAME_MINUTES = 5.0                                          # a teacher's game
SKILL = 3                                                   # the stock bots a teacher plays with


def parse(text):
    """--teachers: [(network, share 0 to 1)], the shares at most 1 together (cut down alike if more)."""
    out = []
    for part in (text or "").split(","):
        name, _, share = part.strip().rpartition(":")
        if not name:
            name, share = part.strip(), "50"
        try:
            w = float(share) / 100.0
        except ValueError:
            continue
        if name and w > 0 and not any(n == name for n, _w in out):
            out.append((name, min(1.0, w)))
    total = sum(w for _n, w in out)
    return [(n, w / total) for n, w in out] if total > 1 else out


def folder(data, name):
    """Where a teacher's games are kept: by its network's name (a file given by path: its stem)."""
    return Path(data) / "teachers" / re.sub(r"[^A-Za-z0-9_.-]", "_", Path(name).stem)


def minutes_there(where):
    """The minutes of play a teacher's folder holds (its AI Padawans' steps)."""
    total = 0.0
    for path in sorted(Path(where).glob("*.obs")):
        try:
            obs = observations.Observations(path)
            total += sum(len(rows) for rows in obs.by_client().values()) * obs.spec.step / 60000
        except (OSError, ValueError):
            continue
    return total


class NoPlay(RuntimeError):
    """A teacher's games gave none of its play (the game does not play its network, say)."""


def not_played(game):
    """Why a teacher's game has none of its play: what the game said of its network, else how its log ends."""
    if game["log"].exists():
        for line in game["log"].read_text(errors="replace").splitlines():
            m = re.search(r"AI Padawans: the network \S+ is not used: (.+)", line)
            if m:
                return "the game does not play its network: " + m.group(1).strip()
    return practice.server_error(game)


def play(engine, basepath, data, name, net, minutes, servers=0, stopping=None, said=None):
    """Has a teacher play until its folder holds --teach-minutes of its play. Returns the folder; None if stopped.
    NoPlay if a round of its games adds none of its play (they would be played without end)."""
    where = folder(data, name)
    where.mkdir(parents=True, exist_ok=True)
    have = minutes_there(where)
    if have >= minutes:
        return where
    work = Path(data) / "training" / "teach"
    shutil.rmtree(work, ignore_errors=True)
    (work / "networks").mkdir(parents=True)
    shutil.copy2(net, work / "networks" / "current.jkpn")
    import perception_model
    perception_model.place(net, work / "networks")
    bsps, routes, ffa = practice.game_maps(basepath, data)
    maps = sorted(m for m in ffa if m in bsps and m in routes) or ["ffa_bespin"]
    count = servers or max(1, min(6, (os.cpu_count() or 4) // 2 - 1))
    rng = np.random.default_rng(len(list(where.glob("*.obs"))) + 1)
    srv = practice.Servers(engine, basepath, work, maps, count, GAME_MINUTES, rng)
    srv.force = []
    stopping = stopping or (lambda: False)
    B = chr(92)
    n = len(list(where.glob("*.obs")))
    try:
        while have < minutes:
            games = []
            for k in range(count):
                gmap = maps[int(rng.integers(len(maps)))]
                lines = [f"map {gmap}", "wait 20"]
                for j in range(2):
                    line = B.join(["", "n", f"Teacher {j + 1}", "m", "kyle/default", "c1", "4", "c2", "4", "s", "4",
                                   "id", f"teach{j}"])
                    lines.append(f'ai_padawan_add "{line}"')
                for bot in rng.choice(practice.STOCK_BOTS, size=2, replace=False):
                    lines.append(f"addbot {bot} {SKILL}")
                lines += [f"wait {int(GAME_MINUTES * 60 * 20)}", "quit"]
                games.append(srv.game(k, lines, f"rounds/t{n + k}.obs"))
            finished = srv.wait(stopping, timeout=max(120, GAME_MINUTES * 60 * 3))
            if stopping():
                return None
            got = []
            for g in games:
                if g["obs"].exists():
                    shutil.move(str(g["obs"]), str(where / g["obs"].name))
                    got.append(where / g["obs"].name)
                    clients = g["obs"].with_suffix(".clients")
                    if clients.exists():
                        shutil.move(str(clients), str(where / clients.name))
                        got.append(where / clients.name)
            if not got:
                raise RuntimeError(f"the teacher's games wrote nothing: {practice.server_error(games[0])}"
                                   + ("" if finished else " (they did not finish)"))
            n += count
            before, have = have, minutes_there(where)
            if have <= before:
                for path in got:                # (files without its play: not kept)
                    path.unlink(missing_ok=True)
                raise NoPlay(not_played(games[0]) + ("" if finished else " (the games did not finish)"))
            if said:
                said(have, minutes)
    finally:
        srv.kill()
        shutil.rmtree(work, ignore_errors=True)
    return where


def stretches(where, spec):
    """A teacher's play as stretches to copy, read as spec (None: as the files are): (spec, [record arrays])."""
    import train
    files = []
    for path in sorted(Path(where).glob("*.obs")):
        try:
            files.append(observations.Observations(path))
        except (OSError, ValueError):
            continue
    if not files:
        return spec, []
    spec = spec or corpus.newest(obs.spec for obs in files)
    out = []
    for obs in files:
        if not corpus.fits(obs.spec, spec):
            continue
        for _client, rows in obs.by_client().items():
            if not (int(rows["flags"][0]) & observations.FLAG_NETWORK):
                continue
            rows = np.array(observations.conform(rows, obs.spec, spec))
            out += train.stretches(rows, spec)
    return spec, out


def for_copy(args, spec, status):
    """TRAIN's teachers (--teachers): each has played (now, if it had not), and gives its stretches.
    Returns (spec, {network: (share, [stretches])})."""
    import train
    want = parse(args.teachers)
    if not want:
        return spec, {}
    if not args.data:
        sys.exit("teachers need --data, the game's AI Padawans' folder (their games are kept there)")
    stop_file = Path(args.stop_file) if args.stop_file else None
    out = {}
    for name, share in want:
        net = train.network_path(args.data, name)
        where = folder(args.data, name)
        if net and (not args.engine or not Path(args.engine).exists() or not args.basepath):
            if minutes_there(where) <= 0:
                sys.exit("a teacher's games need the game's program and folder (--engine jk2bonsai.exe, --basepath)")
        elif net:
            status.set(state="training", message=f"its teacher {Path(name).stem} plays, to learn from")
            practice.log(f"the teacher {Path(name).stem}: {minutes_there(where):.0f} minutes of its play are there; "
                         f"{args.teach_minutes:g} wanted")
            t0 = time.time()
            try:
                done = play(args.engine, args.basepath, args.data, name, net, args.teach_minutes, servers=args.servers,
                            stopping=lambda: bool(stop_file and stop_file.exists()))
            except NoPlay as e:
                practice.log(f"the teacher {Path(name).stem}: its games gave none of its play ({e}): left out")
                continue
            if done is None:
                raise train.Stopped("stopped while a teacher played: nothing written, the network in use stays")
            if time.time() - t0 > 1:
                practice.log(f"  it played for {time.time() - t0:.0f} s: {minutes_there(where):.0f} minutes of its play now")
        elif minutes_there(where) <= 0:
            practice.log(f"the teacher {name}: no such network, and none of its play is kept: left out")
            continue
        spec, parts = stretches(where, spec)
        parts = [p for p in parts if len(p) >= args.window]
        if not parts:
            practice.log(f"the teacher {name}: its play does not fit what this game's bots see: left out")
            continue
        out[name] = (share, parts)
    return spec, out


def for_practice(args, spec, device, leave_out=()):
    """PRACTICE's teachers (--teachers): [(name, share, network as a model that is not learned)], those that are there."""
    import train
    out = []
    for name, share in parse(args.teachers):
        net = train.network_path(args.data, name)
        if not net or Path(net).name in leave_out:
            practice.log(f"  the teacher {name}: " + ("it is the network practised or its own copy" if net else "no such network") + ": left out")
            continue
        import network
        if network.Network(net).header.get("arch") == "A4":
            practice.log(f"  the teacher {name}: a padawan of version 4 sees through perception, which this one does not: left out")
            continue
        model = train.A1.from_network(net, spec).to(device).eval()
        for p in model.parameters():
            p.requires_grad_(False)
        out.append((Path(net).stem, share, model))
    return out
