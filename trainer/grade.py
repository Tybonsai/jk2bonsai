"""The Self-Reported Grade: how high a stock bot's skill a network beats, measured by one standard test.

    <venv> trainer/train.py --kind grade --data <ai_padawan folder> --engine <jk2bonsai.exe> --basepath <game folder>
                            --from <network> [--padawan <id>] [--grade-games 4] [--grade-minutes 3]

train.py runs it at the end of every REFLECTION and COMBAT TRAINING that was given the game's program (after_run), and on its
own for a network there already is (--kind grade). The result goes into the network's report (networks/<name>.json,
"grade"): the game shows it on the padawan's page and in the list.

The test is the same for every network, so that grades can be compared:

- one AI Padawan played by the network against one stock bot, on servers without a window (as practice's);
- the stock bot at each skill, 1 to 5, --grade-games games of --grade-minutes minutes at each, the games of all
  skills on the same maps: Jedi Knight II's duel maps with bot routes, in their order, one after the other;
- the rules AI Padawans duel each other under: lightsabers only; Force Jump, Saber Attack and Saber Defend at their
  highest level for both; every other power off;
- the padawan's points are its score (a kill +1, killing itself -1), the bot's are the times it killed the padawan;
- it beats a skill when it has more points than the bot over that skill's games. The grade is the highest skill it
  beats, 0 when it beats none.

It is one computer's word: nothing checks it but this file. A network that was never tested has no "grade".
"""
import json
import os
import shutil
import time
from pathlib import Path

import numpy as np

import observations
import practice

RULES = 1                                                   # the test's version: a grade says which rules gave it
SKILLS = (1, 2, 3, 4, 5)
NAMES = ("", "Initiate", "Padawan", "Jedi", "Jedi Knight", "Jedi Master")     # the stock bots' skills, as the game names them
# forcePowers_t (q_shared.h): Force Jump 1, Saber Attack 15, Saber Defend 16, of 18
KEPT = (1, 15, 16)
FORCE_DISABLE = sum(1 << p for p in range(18) if p not in KEPT)
FORCE_FIXED = "".join("3" if p in KEPT else "0" for p in range(18))


def test_maps(basepath, data=None):
    """The maps of the test: the duel maps with bot routes (the stock bots stand still without them), by name."""
    bsps, routes, _ffa = practice.game_maps(basepath, data)
    maps = sorted(m for m in bsps if m.startswith("duel_") and m in routes)
    return maps or sorted(m for m in bsps if m in routes) or ["ffa_bespin"]


def points(rows):
    """What a game's steps of the network's AI Padawan say: its kills, the times it killed itself, its deaths, the
    minutes it played. (Its score falls by one when it kills itself.)"""
    tally = rows["tally"].astype(np.int64)
    ti = {name: observations.TALLIES.index(name) for name in observations.TALLIES}
    d = np.diff(tally, axis=0)
    score, killed = d[:, ti["score"]], d[:, ti["killed"]]
    return {"kills": int(np.clip(score, 0, 5).sum()), "suicides": int(np.clip(-score, 0, 5).sum()),
            "deaths": int(np.clip(killed, 0, 5).sum())}


def verdict(skills):
    """The grade from each skill's sums ({skill: {kills, suicides, deaths, games}}): each gets its points and whether
    the network beats it; returns the highest skill beaten (0: none)."""
    grade = 0
    for skill, s in skills.items():
        s["padawan"] = s["kills"] - s["suicides"]
        s["bot"] = max(0, s["deaths"] - s["suicides"])
        s["beats"] = bool(s["games"] > 0 and s["padawan"] > s["bot"])
        if s["beats"]:
            grade = max(grade, int(skill))
    return grade


def run(engine, basepath, data, net, games=4, game_minutes=3.0, servers=0, stopping=None, said=None):
    """The test of one network (a .jkpn file). Returns the grade's report, or None if it was stopped. said(done, of):
    called as games end."""
    data, net = Path(data), Path(net)
    work = data / "training" / "grade"
    shutil.rmtree(work, ignore_errors=True)
    (work / "networks").mkdir(parents=True)
    shutil.copy2(net, work / "networks" / "current.jkpn")
    maps = test_maps(basepath, data)
    count = servers or max(1, min(6, (os.cpu_count() or 4) // 2 - 1))
    rng = np.random.default_rng(1)
    srv = practice.Servers(engine, basepath, work, maps, count, game_minutes, rng)
    srv.force = ["+set", "g_forcePowerDisable", str(FORCE_DISABLE), "+set", "g_forcePowerFixed", FORCE_FIXED,
                 "+set", "g_weaponDisable", str(practice.SABER_ONLY)]
    # every skill plays game g on the same map against the same bot
    plan = [(skill, g) for g in range(games) for skill in SKILLS]
    skills = {skill: {"games": 0, "minutes": 0.0, "kills": 0, "suicides": 0, "deaths": 0} for skill in SKILLS}
    errors, began, done = [], time.time(), 0
    stopping = stopping or (lambda: False)
    B = chr(92)
    try:
        for at in range(0, len(plan), count):
            batch = plan[at:at + count]
            started = []
            for k, (skill, g) in enumerate(batch):
                gmap = maps[g % len(maps)]
                bot = practice.STOCK_BOTS[g % len(practice.STOCK_BOTS)]
                line = B.join(["", "n", "Padawan", "m", "kyle/default", "c1", "4", "c2", "4", "s", "4", "id", "grade"])
                lines = [f"map {gmap}", "wait 20", f'ai_padawan_add "{line}"', f"addbot {bot} {skill}",
                         f"wait {int(game_minutes * 60 * 20)}", "quit"]
                game = srv.game(k, lines, f"rounds/g{g}_skill{skill}.obs")
                game.update(skill=skill, map=gmap)
                started.append(game)
            finished = srv.wait(stopping, timeout=max(120, game_minutes * 60 * 3))
            if stopping():
                return None
            for game in started:
                if not game["obs"].exists():
                    errors.append(f"skill {game['skill']} on {game['map']}: " + practice.server_error(game)
                                  + ("" if finished else " (it did not finish)"))
                    continue
                obs = observations.Observations(game["obs"])
                clients = practice.read_clients(game["obs"].with_suffix(".clients"))
                for client, rows in obs.by_client().items():
                    if not (rows["flags"][0] & observations.FLAG_NETWORK) or clients.get(client, {}).get("net") != "current" or len(rows) < 80:
                        continue
                    s, p = skills[game["skill"]], points(np.array(rows))
                    s["games"] += 1
                    s["minutes"] = round(s["minutes"] + len(rows) * obs.spec.step / 60000, 1)
                    for key in ("kills", "suicides", "deaths"):
                        s[key] += p[key]
            done += len(batch)
            if said:
                said(done, len(plan))
    finally:
        srv.kill()
        shutil.rmtree(work, ignore_errors=True)
    if not any(s["games"] for s in skills.values()):
        raise RuntimeError("the grade's test games wrote nothing" + (f": {errors[0]}" if errors else ""))
    grade = verdict(skills)
    return {"grade": grade, "name": NAMES[grade], "rules": RULES, "tested": time.strftime("%Y-%m-%d %H:%M"),
            "skills": {str(k): v for k, v in skills.items()}, "games": games, "game_minutes": game_minutes, "maps": maps,
            "force_disable": FORCE_DISABLE, "force_fixed": FORCE_FIXED, "saber_only": True,
            "seconds": round(time.time() - began, 1), "errors": errors}


def words(report):
    """A grade's report in a line."""
    each = ", ".join(f"skill {k}: {s['padawan']} to {s['bot']}" for k, s in report["skills"].items() if s["games"])
    what = f"grade {report['grade']} ({report['name']})" if report["grade"] else "grade 0 (it beats no stock bot yet)"
    return f"{what}; its points to the stock bot's, {each}"


def write(net, report):
    """The grade into the network's report (networks/<name>.json, made if there is none)."""
    path = Path(net).with_suffix(".json")
    try:
        whole = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, ValueError):
        whole = {}
    whole["grade"] = report
    tmp = path.with_name(path.name + ".tmp")
    tmp.write_text(json.dumps(whole, indent=1), encoding="utf-8")
    os.replace(tmp, path)


def after_run(args, status, net):
    """At the end of a REFLECTION or a COMBAT TRAINING: the test of the network it wrote, if the run was given the game's program
    (--engine, --basepath) and not --no-grade. A test that fails or is stopped leaves the network ungraded, never the
    run failed. Returns the report or None."""
    if getattr(args, "no_grade", False) or not args.engine or not args.basepath or not args.data:
        return None
    if not Path(args.engine).exists() or not (Path(args.basepath) / "base").exists():
        return None
    stop_file = Path(args.stop_file) if args.stop_file else None
    total = len(SKILLS) * args.grade_games
    status.set(state="grading", grading=f"0/{total}", message="testing it against the stock bots")
    practice.log(f"the grade: {args.grade_games} games of {args.grade_minutes:g} minutes against a stock bot at each skill")
    try:
        report = run(args.engine, args.basepath, args.data, net,
                     games=args.grade_games, game_minutes=args.grade_minutes, servers=args.servers,
                     stopping=lambda: bool(stop_file and stop_file.exists()),
                     said=lambda done, of: status.set(state="grading", grading=f"{done}/{of}"))
    except Exception as e:                                  # (the network is written: the run did what it was asked)
        practice.log(f"the grade: not tested ({type(e).__name__}: {e})")
        return None
    if report is None:
        practice.log("the grade: stopped before the test ended; the network is not graded")
        return None
    write(net, report)
    practice.log(f"the grade: {words(report)} ({report['seconds']:.0f} s)")
    for e in report["errors"]:
        practice.log(f"  a test game wrote nothing: {e}")
    return report


def grade(args, status):
    """train.py --kind grade: the test of a network there already is (--from)."""
    import train
    net = train.network_path(args.data, args.from_net) if args.from_net else None
    if not net:
        raise SystemExit("--kind grade needs --from, a network in the folder's networks/ or a file")
    if not args.engine or not Path(args.engine).exists():
        raise SystemExit("the grade needs the game's program (--engine jk2bonsai.exe)")
    if not args.basepath or not (Path(args.basepath) / "base").exists():
        raise SystemExit("the grade needs the game's folder (--basepath, with its base folder)")
    args.no_grade = False
    report = after_run(args, status, net)
    if report is None:
        stopped = bool(args.stop_file and Path(args.stop_file).exists())
        status.set(state="stopped" if stopped else "failed", message="the network is not graded")
        raise SystemExit(3 if stopped else 1)
    status.set(state="done", out=Path(net).name, grade=str(report["grade"]), message=words(report))
