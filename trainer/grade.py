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
- its combat rating is on the Bonsai Grade's scale (registry/rating.py): the stock bots of skill 1 to 5 are fixed at
  800, 1000, 1200, 1400 and 1600, and its rating is the one at which the Elo method expects the share of the points it
  took from each skill's bot (combat_rating). The grade is its tier: how many of the five it reaches, 0 none.
  (It beats a skill when it has more points than the bot over that skill's games: "beats", the highest it beats.)

It is one computer's word: nothing checks it but this file. A network that was never tested has no "grade".

The same test also gives two levels, so a run's effect on each skill shows (the padawan's page, the stats tables):

- its combat level: the grade (above), its rating with it, and its kills, deaths and damage dealt a game;
- its navigation level, 0 to 5: NAV_GAMES drills of NAV_MINUTES minutes alone on NAV_MAP (the engine sends it to
  places to reach, sv_ai_padawanDrill; the walking map of the AI Padawans' folder, as navigation training's), its
  "getting about" score: places reached less every fall to its death, a minute of the time it was going places
  (the times it got stuck are reported, not scored: the engine's stuck is a moment's, often); each level a score of
  NAV_LEVELS (set from measured networks, docs/ai-padawan.md). Its navigation points are that score times 100. A network with no goals model chooses no places to
  go: its level is 0, with no score.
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
NAV_RULES = 1                                               # ... and the navigation level's
NAV_MAP, NAV_GAMES, NAV_MINUTES = "ffa_bespin", 10, 3.0
NAV_LEVELS = (-1.0, 0.5, 1.25, 2.5, 4.0)                    # the getting-about score of levels 1 to 5 (measured: docs)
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
    dealt = tally[:, ti["dealt"]]
    return {"kills": int(np.clip(score, 0, 5).sum()), "suicides": int(np.clip(-score, 0, 5).sum()),
            "deaths": int(np.clip(killed, 0, 5).sum()),
            "dealt": int(np.clip(d[:, ti["dealt"]], 0, 500).sum()) if (dealt >= 0).all() else 0}


def nav_level(score):
    """The navigation level of a getting-about score (NAV_LEVELS): 0 to 5."""
    return sum(1 for need in NAV_LEVELS if score >= need)


def nav_points(score):
    """The navigation points of a getting-about score: the number the pages show (levels at -100, 50, 125, 250, 400)."""
    return None if score is None else int(round(score * 100))


# The combat rating's scale is the Bonsai Grade's (registry/rating.py): the stock bots are its fixed points.
ANCHORS = {1: 800.0, 2: 1000.0, 3: 1200.0, 4: 1400.0, 5: 1600.0}


def expected(mine, theirs):
    """The share of the points a rating is expected to take from another (the Elo method)."""
    return 1.0 / (1.0 + 10.0 ** ((theirs - mine) / 400.0))


def combat_rating(skills):
    """The rating each skill's sums say ({skill: {kills, deaths, games}}; deaths count its falls and suicides): the one
    at which the shares of the lives it is expected to take from the stock bots add up to the shares it took, each skill
    weighted by its games. Half a game drawn at 1000 keeps it finite when it takes all or none. None: no lives at all."""
    # (a skill's share: its kills against its kills and every life it lost, to the bot or by its own doing; before
    # section 15 it was its points, kills less suicides, against the bot's, and a skill where the two cancelled out
    # was left out of the rating)
    seen = [(ANCHORS[int(k)], s["kills"] / (s["kills"] + s["deaths"]), s["games"])
            for k, s in skills.items() if s["games"] and s["kills"] + s["deaths"] > 0 and int(k) in ANCHORS]
    if not seen:
        return None
    seen.append((1000.0, 0.5, 0.5))
    lo, hi = 0.0, 2800.0
    for _ in range(60):
        mid = (lo + hi) / 2
        if sum(w * (share - expected(mid, a)) for a, share, w in seen) > 0:
            lo = mid
        else:
            hi = mid
    return int(round((lo + hi) / 2))


def tier(rating):
    """A rating's tier: how many of the stock bots' ratings it reaches (0 to 5: NAMES)."""
    return sum(1 for a in ANCHORS.values() if rating >= a)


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


def run(engine, basepath, data, net, games=4, game_minutes=3.0, servers=0, stopping=None, said=None, on_maps=None,
        keep=None):
    """The test of one network (a .jkpn file). Returns the grade's report, or None if it was stopped. said(done, of):
    called as games end. on_maps: the maps of the run that made it (its rotation): its levels are measured on each of
    them (by_map), combat on those with bot routes, navigation on all; without, the duel maps and NAV_MAP. keep: a
    folder the games' observations (and the servers' client lists) are copied to before the work folder goes."""
    data, net = Path(data), Path(net)
    work = data / "training" / "grade"
    shutil.rmtree(work, ignore_errors=True)
    (work / "networks").mkdir(parents=True)
    shutil.copy2(net, work / "networks" / "current.jkpn")
    import perception_model
    perception_model.place(net, work / "networks")          # (kind A4: the perception it sees through)
    bsps, routes, _ffa = practice.game_maps(basepath, data)
    wanted = [m for m in dict.fromkeys(on_maps or []) if m in bsps]
    maps = [m for m in wanted if m in routes] or test_maps(basepath, data)
    nav_maps = wanted or [NAV_MAP]
    count = servers or max(1, min(6, (os.cpu_count() or 4) // 2 - 1))
    nav_games = NAV_GAMES if len(nav_maps) == 1 else max(2, min(NAV_GAMES, count))     # (a map: about one batch, 3 minutes)
    rng = np.random.default_rng(1)
    srv = practice.Servers(engine, basepath, work, maps, count, game_minutes, rng)
    srv.force = ["+set", "g_forcePowerDisable", str(FORCE_DISABLE), "+set", "g_forcePowerFixed", FORCE_FIXED,
                 "+set", "g_weaponDisable", str(practice.SABER_ONLY)]
    # every skill plays game g on the same map against the same bot
    plan = [(skill, g) for g in range(games) for skill in SKILLS]
    skills = {skill: {"games": 0, "minutes": 0.0, "kills": 0, "suicides": 0, "deaths": 0, "dealt": 0} for skill in SKILLS}
    each_map = {m: {skill: {"games": 0, "minutes": 0.0, "kills": 0, "suicides": 0, "deaths": 0, "dealt": 0} for skill in SKILLS}
                for m in maps}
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
                    p = points(np.array(rows))
                    for s in (skills[game["skill"]], each_map[game["map"]][game["skill"]]):
                        s["games"] += 1
                        s["minutes"] = round(s["minutes"] + len(rows) * obs.spec.step / 60000, 1)
                        for key in ("kills", "suicides", "deaths", "dealt"):
                            s[key] += p[key]
            done += len(batch)
            if said:
                said(done, len(plan) + nav_games * len(nav_maps))
        nav_each = {}
        for k, nmap in enumerate(nav_maps):
            got = navigation_test(srv, data, work, count, stopping, errors, basepath, nmap, nav_games)
            if got is None and stopping():
                return None
            if got is not None:
                nav_each[nmap] = got
            if said:
                said(len(plan) + nav_games * (k + 1), len(plan) + nav_games * len(nav_maps))
        nav = overall_navigation(nav_each)
    finally:
        srv.kill()
        if keep:
            shutil.copytree(work / "rounds", Path(keep), dirs_exist_ok=True) if (work / "rounds").exists() else None
        shutil.rmtree(work, ignore_errors=True)
    if not any(s["games"] for s in skills.values()):
        raise RuntimeError("the grade's test games wrote nothing" + (f": {errors[0]}" if errors else ""))
    beats = verdict(skills)
    rating = combat_rating(skills)
    grade = beats if rating is None else tier(rating)
    played = [s for s in skills.values() if s["games"]]
    n_games, n_minutes = sum(s["games"] for s in played), sum(s["minutes"] for s in played)
    combat = {"level": grade, "rating": rating, "beats": beats, "kills_per_game": round(sum(s["kills"] for s in played) / max(1, n_games), 2),
              "deaths_per_game": round(sum(s["deaths"] for s in played) / max(1, n_games), 2),
              "suicides_per_game": round(sum(s["suicides"] for s in played) / max(1, n_games), 2),
              "dealt_per_min": round(sum(s["dealt"] for s in played) / max(1e-6, n_minutes), 1)}
    tested = time.strftime("%Y-%m-%d %H:%M")
    by_map = {}
    for m, sk in each_map.items():
        if any(s["games"] for s in sk.values()):
            b, r = verdict(sk), combat_rating(sk)            # (verdict first: it sums each skill's points)
            by_map.setdefault(m, {})["combat"] = {"level": b if r is None else tier(r), "rating": r,
                                                  "games": sum(s["games"] for s in sk.values())}
    for m, got in nav_each.items():
        by_map.setdefault(m, {})["navigation"] = {"level": got["level"], "score": got.get("score"), "points": nav_points(got.get("score")),
                                                  "force_heights": got.get("force_heights", 0)}
    for m in by_map:
        by_map[m]["tested"] = tested
    return {"grade": grade, "name": NAMES[grade], "rules": RULES, "tested": tested,
            "combat": combat, "navigation": nav, "by_map": by_map,
            "skills": {str(k): v for k, v in skills.items()}, "games": games, "game_minutes": game_minutes, "maps": maps,
            "force_disable": FORCE_DISABLE, "force_fixed": FORCE_FIXED, "saber_only": True,
            "seconds": round(time.time() - began, 1), "errors": errors}


def overall_navigation(each):
    """The navigation level over the maps tested ({map: navigation_test's}): the mean of their levels (rounded), the
    sums of what they counted over all their minutes; None if no map was measured."""
    if not each:
        return None
    got = list(each.values())
    measured = [g for g in got if g.get("score") is not None]
    if not measured:
        return dict(got[0], maps=sorted(each))
    minutes = sum(g["minutes"] for g in measured)
    w = lambda key: sum((g.get(key) or 0) * g["minutes"] for g in measured) / max(minutes, 1e-6)
    took = [g["seconds_to_target"] for g in measured if g.get("seconds_to_target") is not None]
    return {"level": int(round(sum(g["level"] for g in got) / len(got))), "score": round(w("score"), 2),
            "points": nav_points(w("score")), "rules": NAV_RULES,
            "map": measured[0]["map"] if len(each) == 1 else "", "maps": sorted(each),
            "arrivals_per_min": round(w("arrivals_per_min"), 2),
            "seconds_to_target": round(sum(took) / len(took), 1) if took else None,
            "stucks_per_hour": round(w("stucks_per_hour"), 1), "falls_per_hour": round(w("falls_per_hour"), 1),
            "force_heights": sum(g.get("force_heights", 0) for g in measured), "minutes": round(minutes, 1)}


def navigation_test(srv, data, work, count, stopping, errors, basepath, nav_map=NAV_MAP, nav_games=NAV_GAMES):
    """The navigation level's games (the docstring): nav_games drills alone on nav_map, at most count at once.
    Returns {level, score, arrivals_per_min, seconds_to_target, stucks_per_hour, falls_per_hour, force_heights, minutes,
    rules}, or None if it could not be measured (no such map, nothing written, stopped)."""
    import navigation
    NAV_MAP, NAV_GAMES = nav_map, nav_games                 # (this map's test)
    bsps, _routes, _ffa = practice.game_maps(basepath, data)
    if NAV_MAP not in bsps:
        errors.append(f"navigation: the game has no {NAV_MAP}")
        return None
    own = Path(data) / "walking" / f"{NAV_MAP}.jkpw"
    if own.exists():
        (work / "walking").mkdir(parents=True, exist_ok=True)
        shutil.copy2(own, work / "walking" / own.name)
    B = chr(92)
    tot = {"arrivals": 0.0, "stucks": 0.0, "falls": 0.0, "nav_steps": 0.0, "took_s": 0.0, "took_n": 0, "force_heights": 0.0}
    step = None
    for at in range(0, NAV_GAMES, count):
        started = []
        for k, g in enumerate(range(at, min(NAV_GAMES, at + count))):
            line = B.join(["", "n", "Padawan", "m", "kyle/default", "c1", "4", "c2", "4", "s", "4", "id", "grade"])
            lines = [f"map {NAV_MAP}", "wait 20", f'ai_padawan_add "{line}"', f"wait {int(NAV_MINUTES * 60 * 20)}", "quit"]
            game = srv.game(k, lines, f"rounds/nav{g}.obs", ["+set", "sv_ai_padawanDrill", "1"])
            game.update(map=NAV_MAP)
            started.append(game)
        finished = srv.wait(stopping, timeout=max(120, NAV_MINUTES * 60 * 3))
        if stopping():
            return None
        for game in started:
            if not game["obs"].exists():
                errors.append("navigation: " + practice.server_error(game) + ("" if finished else " (it did not finish)"))
                continue
            obs = observations.Observations(game["obs"])
            clients = practice.read_clients(game["obs"].with_suffix(".clients"))
            step = obs.spec.step
            for client, rows in obs.by_client().items():
                if not (rows["flags"][0] & observations.FLAG_NETWORK) or clients.get(client, {}).get("net") != "current" or len(rows) < 80:
                    continue
                _r, parts = navigation.rewards(np.asarray(rows), obs.spec)
                for key in tot:
                    tot[key] += parts.get(key, 0.0)
    if step is None:
        return None
    if tot["nav_steps"] <= 0:                               # (no goals model: it never chose a place to go)
        return {"level": 0, "score": None, "points": None, "rules": NAV_RULES, "map": nav_map, "arrivals_per_min": 0.0,
                "seconds_to_target": None, "stucks_per_hour": None, "falls_per_hour": None, "minutes": 0.0,
                "note": "it has no goals model: it chooses no places to go"}
    minutes = tot["nav_steps"] * step / 60000
    score = (tot["arrivals"] - tot["falls"]) / max(minutes, 1e-6)
    return {"level": nav_level(score), "score": round(score, 2), "points": nav_points(score), "rules": NAV_RULES, "map": nav_map,
            "arrivals_per_min": round(tot["arrivals"] / max(minutes, 1e-6), 2),
            "seconds_to_target": navigation.mean_or_none(tot["took_s"], tot["took_n"]),
            "stucks_per_hour": round(tot["stucks"] / max(minutes / 60, 1e-6), 1),
            "falls_per_hour": round(tot["falls"] / max(minutes / 60, 1e-6), 1), "force_heights": int(tot["force_heights"]),
            "minutes": round(minutes, 1)}


def words(report):
    """A grade's report in a line."""
    each = ", ".join(f"skill {k}: {s['padawan']} to {s['bot']}" for k, s in report["skills"].items() if s["games"])
    rating = (report.get("combat") or {}).get("rating")
    what = (f"combat rating {rating}, " if rating is not None else "") + (
        f"grade {report['grade']} ({report['name']})" if report["grade"] else "grade 0 (below the weakest stock bot)")
    nav = report.get("navigation")
    where = ("; navigation not measured" if not nav else f"; navigation level 0 ({nav['note']})" if nav.get("score") is None
             else f"; navigation {nav_points(nav['score'])} points, level {nav['level']} (getting about {nav['score']:+.2f}/min, {nav['arrivals_per_min']} places "
             f"reached a minute)")
    return f"{what}; its points to the stock bot's, {each}{where}"


def write(net, report):
    """The grade into the network's report (networks/<name>.json, made if there is none)."""
    path = Path(net).with_suffix(".json")
    try:
        whole = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, ValueError):
        whole = {}
    parent = Path(str(whole.get("from") or "")).stem
    if parent and isinstance(report.get("by_map"), dict):
        try:
            before = json.loads((path.parent / f"{parent}.json").read_text(encoding="utf-8")).get("grade") or {}
        except (OSError, ValueError):
            before = {}
        for m, levels in (before.get("by_map") or {}).items():
            if m not in report["by_map"]:                    # (a map this run did not play: its level stays, said as older)
                report["by_map"][m] = dict(levels, carried=True)
    whole["grade"] = report
    tmp = path.with_name(path.name + ".tmp")
    tmp.write_text(json.dumps(whole, indent=1), encoding="utf-8")
    os.replace(tmp, path)


def after_run(args, status, net, maps=None):
    """At the end of a REFLECTION or a COMBAT TRAINING: the test of the network it wrote, if the run was given the game's program
    (--engine, --basepath) and not --no-grade. A test that fails or is stopped leaves the network ungraded, never the
    run failed. Returns the report or None."""
    if getattr(args, "no_grade", False) or not args.engine or not args.basepath or not args.data:
        return None
    if not Path(args.engine).exists() or not (Path(args.basepath) / "base").exists():
        return None
    stop_file = Path(args.stop_file) if args.stop_file else None
    total = len(SKILLS) * args.grade_games + NAV_GAMES * max(1, len(maps or []))
    status.set(state="grading", grading=f"0/{total}", message="testing it against the stock bots")
    practice.log(f"the grade: {args.grade_games} games of {args.grade_minutes:g} minutes against a stock bot at each skill")
    try:
        report = run(args.engine, args.basepath, args.data, net,
                     games=args.grade_games, game_minutes=args.grade_minutes, servers=args.servers,
                     stopping=lambda: bool(stop_file and stop_file.exists()),
                     said=lambda done, of: status.set(state="grading", grading=f"{done}/{of}"), on_maps=maps,
                     keep=getattr(args, "grade_keep", None))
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
