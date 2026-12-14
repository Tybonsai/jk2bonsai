"""COMBAT TRAINING: an AI Padawan's combat specialist learns from rewards, in games it plays on servers without a window.

A padawan's file holds its copy of its master (train.py, REFLECTION), its intent model (intent.py: when its
master would be fighting) and its combat specialist (network.py, "parts"). In a game the specialist chooses
while the intent model's working setting says combat, the copy otherwise. Combat training changes the
specialist alone: its AI Padawans play with all three parts, as in a game, and only the steps the specialist
chose (the record's combat) teach its choices; the expectations (the critic) and its memory run over every
step. The copy and the intent model are written back as they were (the intent model learns only from its
master's play, never here). A file without a specialist begins one as its copy; one without an intent model
has one learned from its person's play first. What follows says "the network" for the specialist; the copy it
is pulled toward is the file's own (or, for a network whole-network practice made before, the copy that
practice began from); the players' play it copies alongside is their fights only (the windows of their play
the intent model has in combat).

    <venv> trainer/train.py --kind practice --data <ai_padawan folder> --engine <jk2bonsai.exe> --basepath <game folder>
                            [--from <network>] [--minutes 60] [--out-dir <folder>] [--status/--stop-file/--pause-file]

Copying (train.py) gives each choice the chance the player gave it; nothing in it rewards hitting anyone, so a
copy can stand and swing where its player would have turned and come at them. Practice plays the network in
games (free for all, on the maps the player played), and learns from what came of its choices:

1. The network being learned is written to <ai_padawan>/training/practice/networks/current.jkpn.
2. Several servers without a window (the game's own program: dedicated, sv_turbo, many times as fast as the
   game is played) each play a short game: AI Padawans played by it (fighting each other too), the stock bots
   at a skill that rises as it does
   better, and its own older versions (a copy kept every few rounds) and the player's other networks (those in
   networks/ but the one practised, the copy it is held to and any no better than guessing: copies made from other
   recordings and earlier practised ones each fight in their own way), more often those it does worst against.
   A server writes what the network's AI Padawans saw and chose (sv_ai_padawanObs 2) with their tallies.
3. Rewards, each step: a kill +1, damage done +1 per 100, damage taken -0.5 per 100, a death -1; and while it
   learns to get about (fading to nothing by half the run) a little for coming nearer an opponent it sees or
   hears and turning its aim onto one it sees, given as the change of a measure, so it changes nothing of what
   is best in the end.
4. It learns from them by PPO: what each choice brought compared with what was expected (a second output, of
   this file only, never in the network the game reads), its memory at each point as in the game.
5. Throughout, it is pulled toward the player: a cost for choosing differently from the copy it started from
   (KL divergence, the same situation and style), and each round it also copies a batch of the players' own
   play (as train.py does). With teachers (--teachers, teachers.py: other padawans' networks, a share each) the
   pull is toward each of them by its share, and toward the copy by what the shares leave.

At the end the network of the round that did best (`better`: a higher skill of stock bots counts first only where
it held its own there, a score of 0 or more a minute; a run that started too high and went down a skill keeps what
it learnt afterwards) is written to the networks folder (practice_<date>_<time>.jkpn) with its report (.json). It sees version 3 of what a bot sees
(its place on the map, hearing); it starts from the network given (a copy made for version 2 is widened, the new
numbers weighed zero). Exit codes as train.py's.

The options of a Custom Padawan's practice (its page in the game, the engine's Pad_PracticeArgs):
  --maps         the maps, by commas, or *played (the maps of the recorded play of its person, --person) or *ffa (every
                 free-for-all map); for those two only the maps with bot routes (botroutes/<map>.wnt: the stock bots
                 stand still without them), found in the game's own files (game_maps). Maps not there are left out.
  --stock, --skill, --skill-fixed   how many stock bots, their skill to start at, and that it stays there
  --vs-padawans, --older, --others  its partners: the player's other padawans (the newest network of each), its older
                 selves (its own earlier networks and the copies kept as it practises), the player's other networks
  --public       public AI Padawans downloaded from the registry (networks/pub_<id>_v<n>.jkpn) are partners too, each
                 when the stock bots' skill is within one of its grade (public_networks): its Bonsai Grade, the duel
                 server's, if it has one; else its Self-Reported Grade, its owner's word
  --force-disable, --force-fixed, --saber-only   the Force Rules of its games (Host Game's or its own:
                 g_forcePowerDisable, g_forcePowerFixed, g_weaponDisable every weapon but the saber)

Practising a network practice made carries on where that practice ended (carry_on): the stock bots at the skill
it was kept at, no help toward opponents, held to the copy its first practice began from (so runs one after
another stay in its players' style), its practised self the first older version it plays; its report counts the
practices, rounds and hours of play so far. Each run's first round learns what to expect before it changes the
network (--warmup).

NAVIGATION TRAINING (train.py --kind navigation) runs the same way for the navigation specialist (navigation.py): the
steps it chose (a goal of hunt, escape, item or roam: goals.py, the file's goals model, learned from its person's
play first if it has none) teach it, with navigation.py's rewards (the way there shortened, arrivals, enemies found
sooner, new places; stuck and dying cost); the copy, the intent and goals models and the combat specialist are
written back as they were. Some games are drills (--drills, a share): two learners alone, sent by the engine to high
places reached by jumps, places that show much of the map and the edge of what they see (sv_ai_padawanDrill). The
games use the walking maps of the AI Padawans' folder (walking/, walking.py), and what the learners walk is added
round by round, and to the folder's at the end. Its person's own going places is copied alongside, with the way to
where they went as its goal (navigation.hindsight). The stock bots stay at their skill; it keeps the round that
arrived most (less stuck and dying) a minute.
"""
import json
import math
import os
import re
import shutil
import subprocess
import sys
import time
import zipfile
from pathlib import Path

import numpy as np
import torch
from torch import nn

sys.path.insert(0, str(Path(__file__).resolve().parent))
import corpus  # noqa: E402
import goals  # noqa: E402
import intent  # noqa: E402
import navigation  # noqa: E402
import network  # noqa: E402
import observations  # noqa: E402
import perception_model  # noqa: E402
import train  # noqa: E402
import walking  # noqa: E402

STOCK_BOTS = ["Kyle", "Desann", "Tavion", "Lando"]          # Jedi Knight II's own bots
SABER_ONLY = 0xFFFF & ~(1 << 2)                             # g_weaponDisable: every weapon but the saber (WP_SABER 2)
# (fall: a death by a deadly fall costs this more, beside the death and the point it loses: section 15, a padawan
# that walks off the duel maps loses more to that than to the stock bots)
REWARD = {"kill": 1.0, "dealt": 0.01, "taken": -0.005, "death": -1.0, "fall": -1.0,
          # fighting on purpose (docs/ai-padawan.md section 15, milestone 3): a saber blocked at its body (version 5's
          # blockednow); a hit it was warned of (perception gave some player a threat of 0.5 or more within 1 s, between
          # 1 s and 0.3 s before it: time to block or step away); a warning it came through unhurt (the threat rose
          # to 0.5 and no hit came within 1 s: it blocked, stepped out of reach or struck first). Small beside a kill
          # (1) and a hit's damage (a saber hit of 30: dealt 0.3, taken -0.15): they say how, the score says what for
          "block": 0.03, "warned": -0.05, "evaded": 0.03}
FALL_SHAPE = 0.5                # a potential of -FALL_SHAPE times perception's chance of a deadly fall within 1 s:
                                # the fall's -2 (fall and death) begins to tell as the edge comes near (fall_potential)
WARN_ON = 0.5                   # the threat in 1 s that counts as a warning
WARN_FROM, WARN_TO = 1.0, 0.3   # (s before a hit) when the warning must have come
GAMMA, LAMBDA = 0.995, 0.95


def log(*a):
    print(*a, flush=True)


# ---------------------------------------------------------------------------------------------------------------
# the style a network's AI Padawans play in

def own_style(model, device):
    """A network's own style (D numbers), as the engine gives it to its AI Padawans (sv_ai_padawan.cpp Pad_Style):
    its row "me", zeros where it has none; None for kind A1."""
    style = model.own_style()
    return None if style is None else style.to(device)


# ---------------------------------------------------------------------------------------------------------------
# the choices' chances

def heads(spec):
    at, out = 0, []
    for name, size, _values in spec.choices:
        out.append((name, at, size))
        at += size
    return out, at


def log_prob(logits, choice, button, spec):
    """The log of the chance of what was chosen (B,T): every head's choice and every button."""
    hs, at = heads(spec)
    total = 0
    for i, (_name, start, size) in enumerate(hs):
        lp = torch.log_softmax(logits[..., start:start + size], -1)
        total = total + lp.gather(-1, choice[..., i:i + 1].clamp(0, size - 1)).squeeze(-1)
    b = logits[..., at:]
    total = total + (nn.functional.logsigmoid(b) * button + nn.functional.logsigmoid(-b) * (1 - button)).sum(-1)
    return total


def entropy_and_kl(logits, other, spec):
    """The chances' entropy and their KL divergence from another network's (B,T), over every head and button."""
    hs, at = heads(spec)
    ent, kl = 0, 0
    for _name, start, size in hs:
        lp = torch.log_softmax(logits[..., start:start + size], -1)
        lq = torch.log_softmax(other[..., start:start + size], -1)
        p = lp.exp()
        ent = ent - (p * lp).sum(-1)
        kl = kl + (p * (lp - lq)).sum(-1)
    b, c = logits[..., at:], other[..., at:]
    p, lp1, lp0 = torch.sigmoid(b), nn.functional.logsigmoid(b), nn.functional.logsigmoid(-b)
    lq1, lq0 = nn.functional.logsigmoid(c), nn.functional.logsigmoid(-c)
    ent = ent - (p * lp1 + (1 - p) * lp0).sum(-1)
    kl = kl + (p * (lp1 - lq1) + (1 - p) * (lp0 - lq0)).sum(-1)
    return ent, kl


# ---------------------------------------------------------------------------------------------------------------
# the servers

def server_error(game):
    """Why a practice server wrote nothing: its error log's error, else the end of its console log."""
    for f in sorted(game["home"].glob("errorlog-*.txt")):
        for line in f.read_text(errors="replace").splitlines():
            if line.startswith("Error:"):
                return line[len("Error:"):].strip()
    if game["log"].exists():
        lines = [x for x in game["log"].read_text(errors="replace").splitlines() if x.strip()]
        return " / ".join(lines[-3:])
    return "no log"


class Servers:
    """Games on servers without a window, a round of them at once."""

    def __init__(self, engine, basepath, work, maps, count, game_minutes, rng):
        self.engine, self.basepath, self.work = Path(engine).resolve(), Path(basepath).resolve(), Path(work).resolve()
        self.maps, self.count, self.game_minutes, self.rng = maps, count, game_minutes, rng
        self.procs = []
        self.force = []                                     # (the Force Rules of its games: "+set" lines)
        self.fp = ""                                        # (the padawan's own Force powers, its learners')

    def start(self, rnd, learners, stock, skill, league, drills=None):
        """Starts a round: count servers, each a game. learners: how many AI Padawans of the network being learned
        each server has; league: [network name or None] per server; drills: [True: a drill, its learners alone, sent
        where drills go (NAVIGATION TRAINING)] per server; returns what each plays."""
        games = []
        (self.work / "rounds").mkdir(parents=True, exist_ok=True)
        frames = int(self.game_minutes * 60 * 20)
        B = chr(92)
        fp = ["fp", self.fp] if self.fp else []           # (its own Force powers: the games' Force Rules apply over them)
        for k in range(self.count):
            gmap = self.maps[int(self.rng.integers(len(self.maps)))]
            lines = [f"map {gmap}", "wait 20"]
            for j in range(learners[k]):
                line = B.join(["", "n", f"Padawan {j + 1}", "m", "kyle/default", "c1", "4", "c2", "4", "s", "4",
                               "id", f"learn{j}", *fp])
                lines.append(f'ai_padawan_add "{line}"')
            if league[k]:                                   # (an older version of it, or another network of the player's)
                line = B.join(["", "n", "Older Self" if league[k].startswith(("league_", "older_")) else "Public Padawan"
                               if league[k].startswith("public_") else "Other Padawan", "m", "kyle/default",
                               "c1", "1", "c2", "1", "s", "4", "id", "league", "net", league[k], *fp])
                lines.append(f'ai_padawan_add "{line}"')
            # each of the game's own bots once, in a random order; more than there are: round again
            drill = bool(drills and drills[k])
            names = [n for _ in range(-(-stock // len(STOCK_BOTS))) for n in self.rng.permutation(STOCK_BOTS)][:0 if drill else stock]
            for name in names:
                lines.append(f"addbot {name} {skill}")
            lines += [f"wait {frames}", "quit"]
            game = self.game(k, lines, f"rounds/r{rnd}_s{k}.obs", ["+set", "sv_ai_padawanDrill", "1"] if drill else [])
            game.update(map=gmap, league=league[k], skill=skill, drill=drill)
            games.append(game)
        return games

    def game(self, k, lines, obs, extra=()):
        """Starts server k on a game: lines, the commands it runs (its map first: what the command line gives after
        +exec runs after all of the file); obs, the file its AI Padawans' steps go to (in the work folder). Returns
        where its files are: {obs, log, home}."""
        home = self.work / "servers" / f"s{k}"
        (home / "base").mkdir(parents=True, exist_ok=True)
        (self.work / Path(obs).parent).mkdir(parents=True, exist_ok=True)
        (home / "base" / "practice.cfg").write_text("\n".join(lines) + "\n")
        cmd = [str(self.engine), "+set", "dedicated", "1", "+set", "com_consoleWindow", "0", "+set", "fs_aiPadawanMigrate", "0",
               "+set", "fs_basepath", str(self.basepath), "+set", "fs_homepath", str(home),
               "+set", "fs_aiPadawanPath", str(self.work), "+set", "logfile", "2", "+set", "net_port", str(29300 + k),
               "+set", "sv_master1", "", "+set", "sv_turbo", "1", "+set", "bot_enable", "1", "+set", "sv_maxclients", "20",
               "+set", "g_gametype", "0", "+set", "fraglimit", "0", "+set", "timelimit", "0", "+set", "sv_gameRecord", "0",
               "+set", "sv_ai_padawanNet", "current", "+set", "sv_ai_padawanTemp", "1", "+set", "sv_ai_padawanObs", "2",
               "+set", "sv_ai_padawanObsFile", obs, *self.force, *extra, "+exec", "practice"]
        flags = 0
        if os.name == "nt":
            flags = subprocess.CREATE_NO_WINDOW | subprocess.BELOW_NORMAL_PRIORITY_CLASS
        log_file = home / "base" / "qconsole.log"
        log_file.unlink(missing_ok=True)
        self.procs.append(subprocess.Popen(cmd, cwd=str(home), stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                                           stdin=subprocess.DEVNULL, creationflags=flags))
        for old in home.glob("errorlog-*.txt"):
            old.unlink(missing_ok=True)
        return {"obs": self.work / obs, "log": log_file, "home": home}

    def wait(self, stop, timeout):
        """Waits for the round's servers; stop() True ends them (and the run). False if one did not finish."""
        end = time.time() + timeout
        while any(p.poll() is None for p in self.procs):
            if stop() or time.time() > end:
                self.kill()
                return False
            time.sleep(0.2)
        self.procs = []
        return True

    def kill(self):
        for p in self.procs:
            if p.poll() is None:
                p.kill()
        for p in self.procs:
            try:
                p.wait(timeout=10)
            except subprocess.TimeoutExpired:
                pass
        self.procs = []


def earlier_games(folders, net, spec, perceiver=None):
    """(--own-games) Its own steps in games before the run: of every game in these folders (and below), the
    players the network net played (their .clients say so), recorded in the run's version, as a round's stretches
    (marked old: they teach, they are not the round's play). Their logits are what it chose with then, so learning
    from them is off-policy: PPO's ratio to those logits (clipped) weighs each step."""
    out = []
    for folder in folders:
        for f in sorted(Path(folder).rglob("*.obs")):
            clients = read_clients(f.with_suffix(".clients"))
            # (a grade and a practice play the network they test as "current": a kept grade's folder is of one network)
            mine = [c for c, info in clients.items() if info.get("net") in (net, "current")]
            if not mine:
                continue
            try:
                obs = observations.Observations(f)
            except Exception:
                continue
            if obs.spec.hash != spec.hash:
                continue
            for client, rows in obs.by_client().items():
                if client in mine and len(rows) >= 80 and (rows["flags"][0] & observations.FLAG_NETWORK):
                    s = {"rows": np.array(rows), "league": None, "spec": obs.spec, "known": None, "old": True}
                    if perceiver:
                        s["seen"] = perceiver.rows(s["rows"])
                    out.append(s)
    return out


def read_clients(path):
    """<obs>.clients: {client: {name, bot, padawan, net}}."""
    out = {}
    if not path.exists():
        return out
    for line in path.read_text(encoding="latin-1").splitlines():
        m = re.match(r'(\d+) "(.*)" bot (\d) padawan (\S+) net (\S+)', line)
        if m:
            out[int(m.group(1))] = {"name": m.group(2), "bot": m.group(3) == "1", "padawan": m.group(4), "net": m.group(5)}
    return out


# ---------------------------------------------------------------------------------------------------------------
# rewards

def better(best, skill, perf):
    """Whether a round's network (at this skill of the stock bots, this average score a minute) is better than the best
    so far ({"skill", "avg"} or None). A higher skill comes first only where the network held its own at it (a score of
    0 or more): a run that began at skill 2, did badly and went down to 1 kept its fourth round over the 49 after it
    that learnt to stop falling (docs/ai-padawan.md section 15)."""
    if best is None:
        return True
    rank = lambda s, a: (s if a >= 0 else 0, a)
    return rank(skill, perf) > rank(best["skill"], best["avg"])


def rewards(rows, spec, shaping, seen=None, pspec=None):
    """Each step's reward (T,) from the tallies and what it saw; the last step has none (nothing came of it yet).
    Also the step's parts, summed, for the report. seen, pspec: what perception made of the steps (a mode of kind A4),
    for the warnings (without them, none)."""
    sf, ef = spec.self_floats, spec.ent_floats
    T = len(rows)
    tally = rows["tally"].astype(np.float64)
    ti = {name: observations.TALLIES.index(name) for name in observations.TALLIES}
    d = np.diff(tally, axis=0)                                                   # (T-1, tallies)
    life = (rows["selffloat"][:, sf.index("health")] + rows["selffloat"][:, sf.index("armor")]) * 100.0
    dead = rows["selffloat"][:, sf.index("dead")] > 0
    taken = np.where(dead[:-1], 0.0, np.maximum(0.0, life[:-1] - life[1:]))
    kills = np.clip(d[:, ti["score"]], -1, 5)
    deaths = np.clip(d[:, ti["killed"]], 0, 5)
    dealt = np.clip(d[:, ti["dealt"]], 0, 500) if (tally[:, ti["dealt"]] >= 0).all() else np.zeros(T - 1)
    fell = fell_at(rows, spec, deaths)
    blocks, warned, evaded = on_purpose(rows, spec, taken, dead, seen, pspec)
    near_fall = fall_potential(T, dead, seen, pspec)
    r = (REWARD["kill"] * kills + REWARD["death"] * deaths + REWARD["dealt"] * dealt + REWARD["taken"] * taken
         + REWARD["fall"] * fell + REWARD["block"] * blocks + REWARD["warned"] * warned + REWARD["evaded"] * evaded
         + near_fall)
    if shaping > 0:
        ent = rows["entfloat"].reshape(T, spec.slots, -1)
        there = rows["there"] > 0
        player = ent[:, :, ef.index("player")] > 0
        known = there & player & ((ent[:, :, ef.index("seen")] > 0) | (ent[:, :, ef.index("heard")] > 0)) & (ent[:, :, ef.index("dead")] == 0)
        if "sameteam" in ef:
            known &= ent[:, :, ef.index("sameteam")] == 0
        dist = np.where(known, ent[:, :, ef.index("distance")], 4.0).min(1)       # (in 1024s of units)
        seen = known & (ent[:, :, ef.index("seen")] > 0)
        aim = np.where(seen, ent[:, :, ef.index("bearingcos")], -1.0).max(1)
        phi = -0.5 * np.minimum(dist, 2.0) + 0.25 * np.maximum(aim, 0.0)
        phi = np.where(dead, 0.0, phi)
        r = r + shaping * (GAMMA * phi[1:] - phi[:-1]) * (~dead[:-1])
    parts = {"kills": float(np.maximum(kills, 0).sum()), "deaths": float(deaths.sum()), "dealt": float(dealt.sum()),
             "taken": float(taken.sum()), "suicides": float(np.maximum(-kills, 0).sum()), "falls": float(fell.sum()),
             "blocks": float(blocks.sum()), "warned": float(warned.sum()), "evaded": float(evaded.sum())}
    return r.astype(np.float32), parts


def fall_potential(T, dead, seen=None, pspec=None):
    """(T-1,) the shaping of a deadly fall's chance (perception's falldeath, within 1 s, as a mode of kind A4 reads
    it): GAMMA * phi(next) - phi(now), phi = -FALL_SHAPE * the chance; nothing across a death. Zeros without perception."""
    if seen is None or pspec is None or "p.world.falldeath" not in pspec.self_floats:
        return np.zeros(T - 1)
    p = np.asarray(seen["selffloat"])[:, pspec.self_floats.index("p.world.falldeath")].astype(np.float64)
    phi = np.where(dead, 0.0, -FALL_SHAPE * p)
    return (GAMMA * phi[1:] - phi[:-1]) * (~dead[:-1])


def on_purpose(rows, spec, taken, dead, seen=None, pspec=None):
    """(T-1,) each: a saber blocked at its body between a step and the next (version 5), a hit then that it was
    warned of, and a warning it came through (given where the second ends); zeros where the file or perception
    cannot tell."""
    T = len(rows)
    sf = spec.self_floats
    S = np.asarray(rows["selffloat"])
    zero = np.zeros(T - 1)
    blocks = (S[1:, sf.index("blockednow")] > 0.5).astype(np.float64) if "blockednow" in sf else zero
    hurt = (S[1:, sf.index("hurt")] > 0.5) if "hurt" in sf else (taken > 0)
    if seen is None or pspec is None or "p.threat1" not in pspec.ent_floats:
        return blocks, zero, zero
    E = np.asarray(seen["entfloat"]).reshape(T, pspec.slots, -1)
    threat = E[:, :, pspec.ent_floats.index("p.threat1")].max(1)
    warn = threat >= WARN_ON
    a, b = int(round(WARN_FROM * 1000 / spec.step)), int(round(WARN_TO * 1000 / spec.step))
    c = np.concatenate([[0], np.cumsum(warn)])
    i = np.arange(T - 1) + 1                                      # (the step the hit shows in)
    lo, hi = np.maximum(i - a, 0), np.maximum(i - b, 0)
    warned = (hurt & ((c[hi + 1] - c[lo]) > 0) & ~dead[:-1]).astype(np.float64)
    # a warning's start (the threat rising through WARN_ON); came through if no hit and no death within the second
    rise = np.nonzero(warn[1:] & ~warn[:-1])[0] + 1
    h = np.concatenate([[0], np.cumsum(hurt | dead[1:])])
    evaded = np.zeros(T - 1)
    for t in rise:
        end = t + a
        if end < T - 1 and h[end] - h[t] == 0 and not dead[t]:
            evaded[end - 1] += 1
    return blocks, warned, evaded


def fell_at(rows, spec, deaths):
    """(T-1,) 1 where a death of these steps came of a deadly fall: the game had it falling to its death within the
    2 s before (its fallingtodeath flag)."""
    sf = spec.self_floats
    T = len(rows)
    if "fallingtodeath" not in sf:
        return np.zeros(T - 1)
    falling = (np.asarray(rows["selffloat"])[:, sf.index("fallingtodeath")] > 0).astype(np.float32)
    recent = np.convolve(falling, np.ones(int(2 * 1000 / spec.step)), "full")[:T][:-1] > 0
    return ((deaths > 0) & recent).astype(np.float64)


# ---------------------------------------------------------------------------------------------------------------
# the run

def carry_on(start, nets, args):
    """Where a run from this network starts. A network combat training made carries on where it ended: the
    stock bots at the skill it was kept at, no help toward opponents (it learned that), its training so far
    counted on; its copy, which it is held to, is its file's own (combat training never changes it). A network
    whole-network practice made (before COMBAT TRAINING: kind "practice") is held to the copy that practice began
    from. A network another kind of run made (REFLECTION, the other training) carries on from the last run of
    this kind in its line (each report's "from", back through its parents), so combat training after a
    navigation training is not a new start. One with no such run starts afresh: skill 2, the help. --skill and
    --shaping given win."""
    prev = None
    kinds = ("navigation",) if getattr(args, "kind", "") == "navigation" else ("practice", "combat")
    at, seen = start, set()
    while at is not None and at.name not in seen and len(seen) < 64:
        seen.add(at.name)
        try:
            report = json.loads(at.with_suffix(".json").read_text(encoding="utf-8"))
        except (OSError, ValueError):
            break
        if report.get("kind") in kinds:
            prev = report
            break
        parent = Path(str(report.get("from") or "")).stem
        at = nets / f"{parent}.jkpn" if parent else None
    if prev is not None and at != start:
        log(f"  carrying on from its last {prev.get('kind')} run ({at.stem}), {len(seen) - 1} run(s) of other kinds since")
    teacher = start
    if prev and prev.get("kind") == "practice" and at == start:
        root = prev.get("teacher") or prev.get("from") or ""
        if root and (nets / root).exists():
            teacher = nets / root
        else:
            log(f"  the copy its practice began from ({root or '?'}) is not in networks/: it is held to {start.name} instead")
    return {"prev": prev, "teacher": teacher,
            "skill": args.skill if args.skill is not None else int(prev.get("kept_skill", 2)) if prev else 2,
            "shaping": args.shaping if args.shaping is not None else 0.0 if prev else 1.0,
            "runs": int(prev.get("runs", 1)) if prev else 0,
            "rounds": int(prev.get("total_rounds", len(prev.get("rounds", [])))) if prev else 0,
            "steps": int(prev.get("total_steps", prev.get("steps", 0))) if prev else 0}


CHOICES = ("forward", "right", "up", "yaw", "pitch", "gencmd", "weapon", "forcesel", "buttons")


def no_better_than_guessing(report):
    """The networks list's test (Net_Report and Net_Poor, src/client/cl_ai_padawan_nets.cpp): how often it was right on
    play it did not learn from, over the choices that are not nearly always the same, no more than always choosing the
    commonest would be."""
    held, guess = report.get("held_right"), report.get("always_most_common")
    if not isinstance(held, dict) or not isinstance(guess, dict):
        return False
    pairs = [(held[k], guess[k]) for k in CHOICES if k in held and k in guess and held[k] >= 0 and 0 <= guess[k] < 0.99]
    if not pairs:
        return False
    return int(sum(r for r, _ in pairs) / len(pairs) * 100 + 0.5) <= int(sum(b for _, b in pairs) / len(pairs) * 100 + 0.5)


def game_maps(basepath, data=None):
    """What the game's own files have: (the maps, the maps with bot routes, the free-for-all maps of the arenas'
    files), names in lower case. The game writes them for a practice it starts (<data>/training/maps.txt, the
    engine's Pad_WriteMaps: it knows where Jedi Knight II's own data is); else base/*.pk3 and loose files in base/."""
    listed = Path(data) / "training" / "maps.txt" if data else None
    if listed and listed.exists():
        bsps, routes, ffa = set(), set(), set()
        for line in listed.read_text(encoding="latin-1").splitlines():
            t = line.split()
            if len(t) == 3:
                bsps.add(t[0].lower())
                if t[1] == "1":
                    routes.add(t[0].lower())
                if t[2] == "1":
                    ffa.add(t[0].lower())
        return bsps, routes, ffa
    base = Path(basepath) / "base"
    names, texts = [], []
    for pk3 in sorted(base.glob("*.pk3")):
        try:
            with zipfile.ZipFile(pk3) as z:
                for n in z.namelist():
                    low = n.lower()
                    names.append(low)
                    if low.startswith("scripts/") and (low.endswith(".arena") or low == "scripts/arenas.txt"):
                        texts.append(z.read(n).decode("latin-1"))
        except (OSError, zipfile.BadZipFile):
            continue
    for folder in ("maps", "botroutes", "scripts"):
        for f in (base / folder).glob("*") if (base / folder).is_dir() else []:
            low = f"{folder}/{f.name.lower()}"
            names.append(low)
            if folder == "scripts" and (low.endswith(".arena") or low == "scripts/arenas.txt"):
                texts.append(f.read_text(encoding="latin-1"))
    bsps = {n[5:-4] for n in names if n.startswith("maps/") and n.endswith(".bsp") and "/" not in n[5:]}
    routes = {n[10:-4] for n in names if n.startswith("botroutes/") and n.endswith(".wnt")}
    ffa = set()
    for text in texts:
        for entry in re.findall(r"\{([^}]*)\}", text):
            m = re.search(r'\bmap\s+"([^"]+)"', entry, re.I)
            t = re.search(r'\btype\s+"([^"]*)"', entry, re.I)
            if m and (not t or "ffa" in t.group(1).lower().split()):
                ffa.add(m.group(1).lower())
    return bsps, routes, ffa


def played_maps(data, person):
    """The maps of the recorded play of a player ("me": this computer's player, the one there is), the most played
    first; everyone's when there is none of theirs."""
    sessions, players = corpus.read_store(data)
    mine = [sessions[s] for p in players if p.id == person for s in p.sessions if s in sessions]
    if person == "me":
        mine += [s for s in sessions.values() if s.kind == "own" and s not in mine]
    played = {}
    for s in mine or list(sessions.values()):
        path = corpus.obs_of(data, s)
        try:
            m = observations.Observations(path).info.get("map", "").lower() if path else ""
        except (OSError, ValueError):
            m = ""
        if m:
            played[m] = played.get(m, 0) + max(1, s.played)
    return sorted(played, key=lambda m: -played[m])


def practice_maps(args, data):
    """The maps a practice plays on (--maps, the docstring above): (maps, a line for the log)."""
    want = (args.maps or "ffa_bespin").lower()
    bsps, routes, ffa = game_maps(args.basepath, data) if args.basepath else (set(), set(), set())
    if want in ("*played", "*ffa"):
        found = played_maps(data, args.person or "me") if want == "*played" else sorted(ffa)
        maps = [m for m in found if m in bsps and m in routes]
        left = [m for m in found if m not in maps]
        what = "the maps of its person's play" if want == "*played" else "the free-for-all maps"
        if not maps:
            maps = ["ffa_bespin"]
            return maps, f"{what}: none with bot routes{' (' + ', '.join(left) + ')' if left else ''}, so ffa_bespin"
        return maps, f"{what}{'; left out, no bot routes: ' + ', '.join(left) if left else ''}"
    maps = [m.strip() for m in want.split(",") if m.strip()]
    gone = [m for m in maps if bsps and m not in bsps]
    maps = [m for m in maps if m not in gone] or ["ffa_bespin"]
    no_routes = [m for m in maps if bsps and m not in routes]
    return maps, ("; not found, left out: " + ", ".join(gone) if gone else "") + \
        ("; no bot routes (the stock bots stand still there): " + ", ".join(no_routes) if no_routes else "")


def other_networks(nets, leave_out, most=8, padawan="", pads=True, older=True, others=True):
    """The player's other networks (the NETWORKS list), to play against: copies made from other recordings and earlier
    practised ones each fight in their own way, where the network's own AI Padawans are near clones of it. Left out: the
    ones in leave_out (the network practised and the copy it is held to) and those no better than guessing; a practised
    one counts (its report has nothing to be right about). The newest few; any version of what a bot sees (the server
    plays a network made for an older one as it was made). Returns ([path], {name: why left out}).
    The partners of a Custom Padawan's practice choose among them: its own older networks (pad_<padawan>_..., older),
    the other padawans' (pad_<id>_..., the newest of each, pads) and the player's other networks (others)."""
    keep, out, pad_seen = [], {}, set()
    for path in sorted(nets.glob("*.jkpn"), key=lambda p: p.stat().st_mtime, reverse=True):
        if path.name in leave_out or path.stem.startswith("pub_"):      # (pub_: a public AI Padawan's, public_networks)
            continue
        stem = path.stem
        own = bool(padawan) and stem.startswith(f"pad_{padawan}_")
        pad = stem.startswith("pad_") and not own
        if (own and not older) or (pad and not pads) or (not own and not pad and not others):
            continue
        if pad:
            who = stem.split("_")[1] if stem.count("_") >= 2 else stem
            if who in pad_seen:
                continue                                    # (another padawan: its newest network only)
            pad_seen.add(who)
        try:
            report = json.loads(path.with_suffix(".json").read_text(encoding="utf-8"))
        except (OSError, ValueError):
            report = {}
        if report.get("kind") not in ("practice", "combat", "navigation") and no_better_than_guessing(report):
            out[path.stem] = "no better than guessing"
        elif len(keep) >= most:
            out[path.stem] = f"past the newest {most}"
        else:
            keep.append(path)
    return keep, out


def public_grade(report):
    """Where a downloaded public AI Padawan stands, from its report (the game writes it beside the file): (its grade 0 to
    5, whether the duel server gave it). Its Bonsai Grade if it has one, else its Self-Reported Grade; (None, False)
    with neither."""
    bonsai = (report.get("bonsai") or {}).get("bonsai_grade")
    if isinstance(bonsai, int) and bonsai >= 0:
        return min(bonsai, 5), True
    own = (report.get("grade") or {}).get("grade") if isinstance(report.get("grade"), dict) else None
    if isinstance(own, int) and own >= 0:
        return min(own, 5), False
    return None, False


def public_networks(nets, most=16):
    """The public AI Padawans downloaded from the registry: [(path, its name, its grade, whether the duel server gave
    it)], the newest version of each, and {name: why left out}. One with no grade at all has no place yet."""
    keep, out, seen = [], {}, set()
    for path in sorted(nets.glob("pub_*.jkpn"), key=lambda p: p.stat().st_mtime, reverse=True):
        try:
            report = json.loads(path.with_suffix(".json").read_text(encoding="utf-8"))
        except (OSError, ValueError):
            report = {}
        pid = str(report.get("pid") or path.stem.split("_")[1] if path.stem.count("_") >= 1 else path.stem)
        if report.get("kind") != "public" or pid in seen:
            continue
        seen.add(pid)
        name = re.sub(r"[^A-Za-z0-9 _.-]", "", str(report.get("name") or pid))[:24] or pid
        grade, checked = public_grade(report)
        if report.get("playable") is False:     # (the game wrote it: made for a version of what a bot sees it does not play)
            out[name] = "incompatible with this game"
        elif grade is None:
            out[name] = "no grade yet"
        elif len(keep) >= most:
            out[name] = f"past the newest {most}"
        else:
            keep.append((path, name, grade, checked))
    return keep, out


def public_near(publics, skill):
    """The public AI Padawans that fit the stock bots' skill of a round: those whose grade is within one of it (a grade
    of 0, below the weakest stock bot, stands with skill 1)."""
    return [name for name, grade in publics.items() if abs(max(1, grade) - skill) <= 1]


def practice(args, status):
    """train.py --kind practice."""
    torch.manual_seed(args.seed)
    rng = np.random.default_rng(args.seed)
    device = "cuda" if torch.cuda.is_available() else "cpu"
    data = Path(args.data)
    if not args.engine or not Path(args.engine).exists():
        sys.exit("practice needs the game's program (--engine jk2bonsai.exe)")
    if not args.basepath or not (Path(args.basepath) / "base").exists():
        sys.exit("practice needs the game's folder (--basepath, with its base folder)")
    nets = data / "networks"
    start = Path(args.from_net) if args.from_net and Path(args.from_net).suffix == ".jkpn" else (
        nets / f"{args.from_net}.jkpn" if args.from_net else None)
    if start is None or not start.exists():
        have = sorted(nets.glob("*.jkpn"), key=lambda p: p.stat().st_mtime)
        if not have:
            raise train.NothingToLearn("there is no network to train yet: REFLECTION makes one from your play first")
        start = have[-1]
    was = carry_on(start, nets, args)
    # COMBAT TRAINING learns its combat specialist alone: its copy and its intent model are kept as they are, and
    # its AI Padawans play with all three (the specialist while the intent model says combat), as in a game
    whole = network.Network(start)
    copy_net = whole.part("copy")
    # a padawan of kind A4: its specialist is a mode on perception, which sees each step first (the file it was made with)
    a4 = copy_net.header.get("arch") == "A4"
    pid, ppath, perceiver = copy_net.header.get("perception", ""), None, None
    if a4:
        ppath = perception_model.find(pid, *perception_model.FOLDERS, nets)
        if ppath is None:
            raise train.NothingToLearn(f"the perception {pid} it was made with is not here")
    intent_net, intent_said = (whole.part("intent"), "its own") if whole.has("intent") else (None, "")
    if intent_net is None:
        try:
            intent_net, _said = intent.learn([data / "me"], False, getattr(args, "person", None) or "me", say=log,
                                             perception=ppath)
            intent_said = "learned first, from its person's play"
            log("  it had no intent model: one was learned from its person's play first (REFLECTION learns it too)")
        except intent.TooLittle as e:
            raise train.NothingToLearn(f"combat training needs to know when it fights, and {e}")
    nav = getattr(args, "kind", "") == "navigation"
    word = "navigation training" if nav else "combat training"
    goals_net, goals_said = (whole.part("goals"), "its own") if whole.has("goals") else (None, "")
    if nav and goals_net is None:
        try:
            goals_net, _r = goals.learn([data / "me"], intent_net, person=getattr(args, "person", None) or "me", say=log)
            goals_said = "learned first, from its person's play"
            log("  it had no goals model: one was learned from its person's play first (REFLECTION learns it too)")
        except intent.TooLittle as e:
            raise train.NothingToLearn(f"navigation training needs to know where its person goes, and {e}")
    fighter_kept = whole.part("combat") if whole.has("combat") else None
    navigator_kept = whole.part("navigation") if whole.has("navigation") else None
    # the specialist it learns (the other parts are written back as they were)
    if nav:
        fighter_start = navigator_kept if navigator_kept is not None else navigation.from_copy(copy_net)
    else:
        fighter_start = fighter_kept if fighter_kept is not None else copy_net

    def bundled(learned):
        if nav:
            return network.bundle(copy_net, fighter_kept, intent_net, goals_net, learned)
        return network.bundle(copy_net, learned, intent_net, goals_net, navigator_kept)

    def as_file(m):
        """The specialist as a part of its file: of kind A4 on perception, else as it is."""
        # (one of kind A4 keeps the version its copy was made for: it reads perception's numbers, not the step's)
        return perception_model.a4_file(m, int(copy_net.header["spec"]), pid) if a4 else m.to_file(spec.hash)

    work = data / "training" / "practice"
    shutil.rmtree(work, ignore_errors=True)
    (work / "networks").mkdir(parents=True)
    if a4:                                              # (its practice servers' padawans see through it too)
        shutil.copyfile(ppath, work / "networks" / f"perception_{pid}.jkpn")
    stop_file = Path(args.stop_file) if args.stop_file else None
    pause_file = Path(args.pause_file) if args.pause_file else None
    maps, maps_why = practice_maps(args, data)
    count = args.servers or max(1, min(6, (os.cpu_count() or 4) // 2 - 1))
    fixed = args.force_fixed if args.force_fixed and set(args.force_fixed) <= set("0123") else "0"

    def stopping():
        return bool(stop_file and stop_file.exists())

    def pausing():
        try:
            return time.time() - pause_file.stat().st_mtime < 30
        except (OSError, AttributeError):
            return False

    if nav:
        log(f"navigation training: from {start.name} ({'its navigation specialist' if navigator_kept is not None else 'a navigation specialist begun as its copy'}; "
            f"intent model {intent_said}, goals {goals_said}), {count} servers at once, {args.game_minutes:g} minutes a game, "
            f"{args.drills:.0%} of them drills, on {', '.join(maps)}, learning on {device}")
    else:
        log(f"combat training: from {start.name} ({'its combat specialist' if whole.has('combat') else 'a combat specialist begun as its copy'}; "
            f"intent model {intent_said}), {count} servers at once, {args.game_minutes:g} minutes a game, on {', '.join(maps)}, "
            f"learning on {device}")
    if maps_why:
        log(f"  the maps: {maps_why.lstrip('; ')}")
    if args.force_disable or fixed.strip("0") or args.saber_only or args.skill_fixed:
        log(f"  Force Rules: powers off {args.force_disable}, fixed {fixed}{', sabers only' if args.saber_only else ''}"
            + (f"; the stock bots stay at skill {was['skill']}" if args.skill_fixed else ""))
    if was["prev"]:
        log(f"  carrying on: {was['runs']} practice{'' if was['runs'] == 1 else 's'} before, {was['rounds']} rounds; "
            f"the stock bots at skill {was['skill']}; held to {was['teacher'].name}")
    status.set(state="training", kind="navigation" if nav else "practice", device=device, message=f"{word} {start.stem}")

    # round 0 plays the network as it is; its files give the version of what a bot sees this engine makes, and the
    # model is made for that
    bundled(fighter_start).save(work / "networks" / "current.jkpn")
    # the walking maps its games use (the folder's own: fs_aiPadawanPath is the work folder), grown round by round with
    # what its learners walk (walking_added: what goes back to the folder's at the end)
    walk_dir, added_dir = work / "walking", work / "walking_added"
    walk_dir.mkdir()
    for wm in sorted((data / "walking").glob("*.jkpw")) if (data / "walking").is_dir() else []:
        shutil.copy2(wm, walk_dir / wm.name)
    servers = Servers(args.engine, args.basepath, work, maps, count, args.game_minutes, rng)
    servers.force = ["+set", "g_forcePowerDisable", str(args.force_disable), "+set", "g_forcePowerFixed", fixed,
                     "+set", "g_weaponDisable", str(SABER_ONLY if args.saber_only else 0),
                     "+set", "g_maxForceRank", "7"]       # (a Jedi Master's points: what a padawan's own Force powers have)
    fp = getattr(args, "fp", "") or ""
    servers.fp = fp if re.fullmatch(r"[0-7]-[12]-[0-3]{18}", fp) else ""
    status.set(rotation=", ".join(servers.maps), map="")   # (the maps its games are picked from; the game shows them)
    model = teacher = critic = opt = spec = None
    past, own_games = [], []                            # (--replay: earlier rounds' games; --own-games: games before the run)
    human, taught = [], []
    skill, perf = was["skill"], None
    league, league_score = [], {}
    if was["prev"] and args.older:                          # (its trained self: the first older version it plays)
        bundled(fighter_start).save(work / "networks" / "league_0.jkpn")
        league.append("league_0")
    # the player's other networks: opponents too, met more often the more they beat it, as its older versions are
    # (a padawan's own earlier networks are its older selves too: older_<name>)
    others, left_out = other_networks(nets, {start.name, was["teacher"].name}, padawan=args.padawan or "",
                                      pads=bool(args.vs_padawans), older=bool(args.older), others=bool(args.others))
    mine = f"pad_{args.padawan}_" if args.padawan else None
    for path in others:
        shutil.copy2(path, work / "networks" / f"{'older' if mine and path.stem.startswith(mine) else 'other'}_{path.stem}.jkpn")
        perception_model.place(path, work / "networks")
    others = [f"{'older' if mine and path.stem.startswith(mine) else 'other'}_{path.stem}" for path in others]
    met = {}
    # public AI Padawans downloaded from the registry: opponents while the stock bots' skill is near their grade
    publics, public_said, public_out = {}, {}, {}
    if getattr(args, "public", 1):
        found, public_out = public_networks(nets)
        for path, name, pgrade, checked in found:
            key = f"public_{path.stem}"
            shutil.copy2(path, work / "networks" / f"{key}.jkpn")
            perception_model.place(path, work / "networks")
            publics[key] = pgrade
            public_said[key] = {"name": name, "grade": pgrade, "checked": checked}
        if found or public_out:
            log("  the public AI Padawans it plays: "
                + (", ".join(f"{n} (grade {g}{'' if c else ', self-reported'})" for _p, n, g, c in found) or "none")
                + (f"; left out: {', '.join(f'{n} ({why})' for n, why in public_out.items())}" if public_out else ""))
    if others or left_out:
        log(f"  the other networks it plays: {', '.join(o.split('_', 1)[1] for o in others) or 'none'}"
            + (f"; left out: {', '.join(f'{n} ({why})' for n, why in left_out.items())}" if left_out else ""))
    best, report_rounds = None, []
    versus, first_score = {}, None                         # (for the padawan's page: how it does against each, at the start)
    began, paused_for, rnd, steps_total, combat_steps = time.time(), 0.0, 0, 0, 0
    nav_tot = {k: 0.0 for k in ("arrivals", "stucks", "falls", "found", "explored", "nav_steps", "took_s", "took_n",
                                "hunt_s", "hunt_n", "deaths", "force_heights")}

    def elapsed():
        return time.time() - began - paused_for

    while elapsed() < args.minutes * 60:
        if stopping():
            raise train.Stopped(f"stopped after {elapsed():.0f} s: nothing written, the network in use stays")
        if pausing():
            status.set(state="paused")
            t0 = time.time()
            while pausing() and not stopping():
                time.sleep(1)
            paused_for += time.time() - t0
            status.set(state="training")
            continue
        # a round of games
        learners, leagues, drills = [], [], []
        for k in range(count):
            n_learn = args.learners
            pick = None
            pool = league + others + public_near(publics, skill)
            drills.append(bool(nav and rng.random() < args.drills))
            if drills[-1]:
                learners.append(2)                      # (a drill: two learners alone)
                leagues.append(None)
                continue
            if pool and rng.random() < 0.5:
                weights = np.array([math.exp(-league_score.get(name, 0.0)) for name in pool])
                pick = pool[int(rng.choice(len(pool), p=weights / weights.sum()))]
            else:
                n_learn += 1
            learners.append(n_learn)
            leagues.append(pick)
        t0 = time.time()
        known = {}                                      # (the places of each map's walking map as the round began)
        for gmap in servers.maps:
            known[gmap] = navigation.known_cells(walk_dir / f"{gmap}.jkpw") if nav else None
        games = servers.start(rnd, learners, args.stock, skill, leagues, drills)
        finished = servers.wait(stopping, timeout=max(120, args.game_minutes * 60 * 3))
        if stopping():
            raise train.Stopped(f"stopped after {elapsed():.0f} s: nothing written, the network in use stays")
        took_games = time.time() - t0
        seqs, errors = [], []
        for g in games:
            if not g["obs"].exists():
                why = server_error(g)
                log(f"  round {rnd}: a server wrote nothing ({g['map']}): {why}")
                errors.append(why)
                continue
            obs = observations.Observations(g["obs"])
            clients = read_clients(g["obs"].with_suffix(".clients"))
            for client, rows in obs.by_client().items():
                info = clients.get(client, {})
                if not (rows["flags"][0] & observations.FLAG_NETWORK) or info.get("net") != "current" or len(rows) < 80:
                    continue
                seqs.append({"rows": np.array(rows), "league": g["league"], "spec": obs.spec, "known": known.get(g["map"])})
            if nav:                                     # (where its learners walked: the walking maps grow)
                for folder in (walk_dir, added_dir):
                    walking.build([g["obs"]], folder, say=lambda *_a: None, padawans=True)
            g["obs"].unlink(missing_ok=True)
            g["obs"].with_suffix(".clients").unlink(missing_ok=True)
        if not seqs:
            if errors:
                raise RuntimeError(f"a practice server failed: {errors[0]}")
            if not finished:
                raise RuntimeError("the practice servers did not finish their games")
            raise RuntimeError("the practice servers wrote no steps of the network's AI Padawans")

        if model is None:
            spec = seqs[0]["spec"]
            made_for = int(copy_net.header["spec"])
            # (one of kind A4 reads only perception's numbers: one made for version 4 trains on a newer game's steps,
            # perception taking what it reads of them)
            if made_for != spec.hash and not (a4 and any(made_for == spec.older(v).hash for v in range(4, spec.version))):
                raise train.NothingToLearn("its copy was made for an older version of what a bot sees: REFLECTION makes it "
                                           "again first")
            if a4:
                perceiver = perception_model.Perceiver(ppath, spec, device)
                model = perception_model.a4_model(fighter_start, perceiver.pspec, goal=navigation.GOAL if nav else None).to(device)
                teacher = perception_model.a4_model(network.Network(was["teacher"]), perceiver.pspec).to(device).eval()
            else:
                model = train.A1.from_network(fighter_start, spec, goal=navigation.GOAL if nav else None).to(device)
                teacher = train.A1.from_network(was["teacher"], spec).to(device).eval()
            for p in teacher.parameters():
                p.requires_grad_(False)
            if args.teachers and a4:
                log("  its teachers are of an older kind than a padawan of version 4: it is held to its copy alone")
            elif args.teachers:                          # (its teachers: it is held to them too, by their shares)
                import teachers
                taught = teachers.for_practice(args, spec, device, leave_out={was["teacher"].name})
                if taught:
                    log("  held to its teachers too: " + ", ".join(f"{n} {w:.0%}" for n, w, _m in taught)
                        + f", the copy {max(0.0, 1 - sum(w for _n, w, _m in taught)):.0%}")
            if model.D:
                model.style.weight.requires_grad_(False)
            critic = nn.Sequential(nn.Linear(model.G + model.H, model.H), nn.ReLU(), nn.Linear(model.H, 1)).to(device)
            opt = torch.optim.AdamW([p for p in model.parameters() if p.requires_grad] + list(critic.parameters()),
                                    lr=args.lr, weight_decay=0)
            try:
                if nav:
                    # its person's own going places, with the way to where they went (hindsight goals)
                    me = model.styles.index("me") if "me" in model.styles else -1
                    human = [(w, me, None, gi) for w, gi in navigation.hindsight([data / "me"], spec, walk_dir, args.window,
                                                                                 rng=rng, say=log)]
                    if perceiver:                       # (as perception sees them; recordings before version 4 have no view)
                        human = [(perceiver.rows(w), me, s, gi) for w, me, s, gi in human
                                 if perception_model.has_view(w, spec)]
                    raise StopIteration
                # the players' own fights: the windows of their play its intent model has in combat (half or more)
                _spec, parts, _who, styles_c = train.from_data(str(data), spec)
                for p, row in parts:
                    if len(p) < args.window:
                        continue
                    fight = np.concatenate([[0], np.cumsum(intent.marks(intent_net, p, spec))])
                    starts = np.nonzero(fight[args.window:] - fight[:-args.window] >= args.window / 2)[0]
                    if len(starts) and (not perceiver or perception_model.has_view(p, spec)):
                        human.append((perceiver.rows(p) if perceiver else p,
                                      model.styles.index(styles_c[row]) if row >= 0 and styles_c[row] in model.styles
                                      else -1, starts, None))
            except StopIteration:
                pass
            except Exception as e:                       # (no corpus: practice without copying alongside)
                log(f"  the players' own play is not copied alongside: {e}")
            log(f"  the {'navigation' if nav else 'combat'} specialist: {sum(p.numel() for p in model.parameters()):,} weights, "
                f"made for version {spec.version}; {len(human)} stretches of the players' own "
                f"{'going places' if nav else 'fights'} to copy alongside")
        seqs = [s for s in seqs if s["spec"].hash == spec.hash]
        for s in seqs if perceiver else ():             # (what perception made of its steps: what the mode reads)
            s["seen"] = perceiver.rows(s["rows"])
        if rnd == 0 and getattr(args, "own_games", None):
            own_games = earlier_games(args.own_games, start.stem, spec, perceiver)
            log(f"  its own earlier games: {len(own_games)} stretches, "
                f"{sum(len(s['rows']) for s in own_games) * spec.step / 60000:.0f} min, learnt from alongside each round")
        again = [s for r_ in past for s in r_]
        if own_games:
            # as many of its earlier steps as this round has of its own, at random
            pick = rng.permutation(len(own_games))
            want, got = sum(len(s["rows"]) for s in seqs), 0
            for i in pick:
                if got >= want:
                    break
                again.append(own_games[i])
                got += len(own_games[i]["rows"])
        shaping = 0.0 if nav else was["shaping"] * max(0.0, 1.0 - elapsed() / (args.minutes * 60 * 0.5))
        stats = learn(model, teacher, critic, opt, seqs + again, spec, device, shaping, human, rng, args,
                      warm=args.warmup if rnd == 0 else 0, stopping=stopping, taught=taught)
        if getattr(args, "replay", 0) > 0:
            past = (past + [[dict(s, old=True) for s in seqs]])[-args.replay:]
        if stats is None:
            raise train.Stopped(f"stopped after {elapsed():.0f} s: nothing written, the network in use stays")
        steps_total += stats["steps"]
        combat_steps += stats["combat_steps"]
        rnd += 1

        # how it did: kills less deaths a minute, of the network's AI Padawans (navigation: arrivals less stuck and
        # dying a minute of the steps it chose)
        minutes = stats["steps"] * spec.step / 60000
        score = (stats["kills"] - stats["deaths"] - stats["suicides"]) / max(minutes, 1e-6)
        if nav:
            for k in nav_tot:
                nav_tot[k] += stats.get(k, 0.0)
            nav_min = stats.get("nav_steps", 0.0) * spec.step / 60000
            score = (stats["arrivals"] - 0.5 * stats["stucks"] - stats["deaths"]) / max(nav_min, 1e-6)
        perf = score if perf is None else 0.8 * perf + 0.2 * score
        for name in set(g["league"] for g in games if g["league"]):
            mine = [s for s in stats["per_seq"] if s["league"] == name]
            if mine:
                sc = sum(s["kills"] - s["deaths"] for s in mine) / max(sum(s["minutes"] for s in mine), 1e-6)
                league_score[name] = 0.7 * league_score.get(name, sc) + 0.3 * sc
                if name.startswith(("other_", "older_", "public_")):
                    met[name.split("_", 1)[1]] = met.get(name.split("_", 1)[1], 0.0) + sum(s["minutes"] for s in mine)
        row = {"round": rnd, "skill": skill, "score": round(score, 3), "avg": round(perf, 3), "minutes": round(minutes, 1),
               "kills": stats["kills"], "deaths": stats["deaths"], "dealt_per_min": round(stats["dealt"] / max(minutes, 1e-6), 1),
               "kl": round(stats["kl"], 4), "entropy": round(stats["entropy"], 3), "value_loss": round(stats["value_loss"], 4),
               "games_s": round(took_games, 1), "learn_s": round(stats["seconds"], 1), "shaping": round(shaping, 3),
               "combat": round(stats["combat_steps"] / max(1, stats["steps"]), 3),
               "maps": sorted({g["map"] for g in games if g.get("map")})}     # (the maps this round's games were on)
        if nav:
            row.update({"navigation": row.pop("combat"), "drills": sum(1 for g in games if g.get("drill")),
                        "arrivals": stats["arrivals"], "stucks": stats["stucks"], "falls": stats["falls"],
                        "found": stats["found"], "explored": stats["explored"], "force_heights": stats.get("force_heights", 0.0)})
            log(f"  round {rnd}: {minutes:.0f} min of play ({row['navigation']:.0%} going places, learned from; "
                f"{row['drills']} drill{'' if row['drills'] == 1 else 's'}), arrivals {stats['arrivals']:.0f}, stuck "
                f"{stats['stucks']:.0f}, falls {stats['falls']:.0f}, enemies found {stats['found']:.0f}, new places "
                f"{stats['explored']:.0f} (score {score:+.2f}/min, avg {perf:+.2f}), KL {stats['kl']:.3f}, "
                f"games {took_games:.0f} s, learning {stats['seconds']:.0f} s")
        else:
            log(f"  round {rnd}: skill {skill}, {minutes:.0f} min of play ({row['combat']:.0%} in combat, learned from), "
                f"kills {stats['kills']:.0f} deaths {stats['deaths']:.0f} (falls {stats.get('falls', 0):.0f}; blocks "
                f"{stats.get('blocks', 0):.0f}, hits warned of {stats.get('warned', 0):.0f}, warnings come through "
                f"{stats.get('evaded', 0):.0f}) "
                f"(score {score:+.2f}/min, avg {perf:+.2f}), dealt {row['dealt_per_min']}/min, KL {stats['kl']:.3f}, "
                f"games {took_games:.0f} s, learning {stats['seconds']:.0f} s")
        report_rounds.append(row)
        status.round(kind="navigation" if nav else "combat", **row)
        # the best so far (after a few rounds at its skill): see better
        at_skill = [r for r in report_rounds if r["skill"] == skill]
        if len(at_skill) >= 3 and perf is not None and better(best, skill, perf):
            best = {"skill": skill, "avg": perf, "round": rnd, "state": {k: v.detach().clone() for k, v in model.state_dict().items()}}
        # the stock bots' skill follows how it does (unless it is to stay: --skill-fixed)
        if args.skill_fixed or nav:
            pass
        elif len(at_skill) >= 4 and perf > args.promote and skill < 5:
            skill += 1
            perf = None
        elif len(at_skill) >= 4 and perf is not None and perf < -args.promote * 2 and skill > 1 and (best is None or skill > 1):
            skill -= 1
            perf = None
        # its older versions
        if args.older and rnd % args.league_every == 0:
            name = f"league_{rnd}"
            bundled(as_file(model)).save(work / "networks" / f"{name}.jkpn")
            league.append(name)
            if len(league) > 5:
                old = league.pop(0)
                (work / "networks" / f"{old}.jkpn").unlink(missing_ok=True)
                league_score.pop(old, None)
        bundled(as_file(model)).save(work / "networks" / "current.jkpn")
        # for the padawan's page (the game's Pad_ShowPage): the maps of the round, the score at the start, the best so far
        # and how it does against each opponent: the stock bots, its older selves, the player's other networks by name
        if first_score is None:
            first_score = score
        for seq in stats["per_seq"]:
            lg = seq["league"] or ""
            who = ("its older selves" if lg.startswith(("league_", "older_")) else lg[6:] if lg.startswith("other_")
                   else public_said[lg]["name"] if lg in public_said else lg) or "the stock bots"
            sc = (seq["kills"] - seq["deaths"]) / max(seq["minutes"], 1e-6)
            versus[who] = sc if who not in versus else 0.7 * versus[who] + 0.3 * sc
        maps = ", ".join(sorted({g["map"] for g in games if g.get("map")}))
        status.set(state="training", elapsed=int(elapsed()), batches=rnd, rounds=rnd, skill=skill,
                   score=f"{perf if perf is not None else score:+.2f}", right="", map=maps, rotation=", ".join(servers.maps),
                   first=f"{first_score:+.2f}",
                   best=f"{best['avg']:+.2f} at skill {best['skill']} (round {best['round']})" if best is not None else "",
                   versus=", ".join(f"{who} {sc:+.2f}" for who, sc in sorted(versus.items(), key=lambda kv: kv[0] != "the stock bots")))

    if model is None:
        raise RuntimeError("no round finished in the time given")
    status.set(state="writing", elapsed=int(elapsed()))
    if best is not None:
        model.load_state_dict(best["state"])
        log(f"kept the network of round {best['round']}: " + ("the most arrivals a minute" if nav else
                                                             f"the best at skill {best['skill']} of the stock bots"))
    out = Path(args.out)
    net = bundled(as_file(model))
    total_steps = was["steps"] + steps_total
    net.header["practised"] = f"{was['rounds'] + rnd}"
    net.save(out)
    report = {"kind": "navigation" if nav else "combat", "from": start.name, "teacher": was["teacher"].name, "rounds": report_rounds,
              "parts": net.parts(), "intent": intent_said, "combat_share": round(combat_steps / max(1, steps_total), 3),
              "steps": steps_total, "start_skill": was["skill"], "shaping": 0.0 if nav else was["shaping"], "skill": skill,
              "kept_round": best["round"] if best else rnd, "kept_skill": best["skill"] if best else skill,
              "kept_score": round(best["avg"], 3) if best else None, "device": device, "styles": model.styles,
              "servers": count, "maps": maps, "minutes": round(elapsed() / 60, 1),
              "runs": was["runs"] + 1, "total_rounds": was["rounds"] + rnd, "total_steps": total_steps,
              "total_hours": round(total_steps * spec.step / 3600000, 1),
              # the player's other networks it played: minutes of its AI Padawans' play in games with each, and how it did
              # against them at the end (kills less deaths a minute); those left out and why
              "others": {o.split("_", 1)[1]: {"minutes": round(met.get(o.split("_", 1)[1], 0.0), 1),
                                              "score": round(league_score[o], 3) if o in league_score else None} for o in others},
              "others_left_out": left_out,
              # the public AI Padawans it played, each while the stock bots' skill was within one of its grade (checked:
              # the duel server's grade, not its owner's word)
              "public": {v["name"]: dict(v, minutes=round(met.get(k.split("_", 1)[1], 0.0), 1),
                                         score=round(league_score[k], 3) if k in league_score else None) for k, v in public_said.items()},
              "public_left_out": public_out,
              "teachers": {n: round(w, 3) for n, w, _m in taught},
              # the options it practised with (the padawan's page: Pad_PracticeArgs)
              "options": {"maps": servers.maps, "stock": args.stock, "skill_fixed": bool(args.skill_fixed),
                          "vs_padawans": bool(args.vs_padawans), "older": bool(args.older), "others": bool(args.others),
                          "public": bool(getattr(args, "public", 1)),
                          "force_disable": args.force_disable, "force_fixed": fixed, "saber_only": bool(args.saber_only),
                          "fp": servers.fp}}
    if nav:
        hours = nav_tot["nav_steps"] * spec.step / 3600000
        report.pop("combat_share", None)
        report.update({"goals": goals_said, "navigation_share": round(combat_steps / max(1, steps_total), 3),
                       "drills": args.drills,
                       "arrivals_per_min": round(nav_tot["arrivals"] / max(hours * 60, 1e-6), 2),
                       "seconds_to_target": navigation.mean_or_none(nav_tot["took_s"], nav_tot["took_n"]),
                       "seconds_to_find": navigation.mean_or_none(nav_tot["hunt_s"], nav_tot["hunt_n"]),
                       "stucks_per_hour": round(nav_tot["stucks"] / max(hours, 1e-6), 1),
                       "falls_per_hour": round(nav_tot["falls"] / max(hours, 1e-6), 1),
                       "enemies_found": int(nav_tot["found"]), "new_places": int(nav_tot["explored"]),
                       "force_heights": int(nav_tot["force_heights"]),
                       "walking_maps": navigation.merge_back(added_dir, data / "walking", say=log) if added_dir.is_dir() else {}})
        if added_dir.is_dir():                          # (kept apart too: REFLECTION makes walking/ again from its
            navigation.merge_back(added_dir, data / "walking_added", say=lambda *_a: None)   # person's play and these)
    out.with_suffix(".json").write_text(json.dumps(report, indent=1))
    log(f"wrote {out}: practised {rnd} rounds, {steps_total * spec.step / 3600000:.1f} hours of play"
        + (f" ({report['total_rounds']} rounds, {report['total_hours']:g} hours in {report['runs']} practices)" if was["prev"] else ""))
    shutil.rmtree(work, ignore_errors=True)                 # (its servers, games and older versions: done with)
    import grade                                            # (the Self-Reported Grade: the standard test, grade.py)
    graded = grade.after_run(args, status, out, maps=servers.maps)
    status.set(state="done", out=out.name, grade="" if graded is None else str(graded["grade"]),
               message=f"practised {rnd} rounds, up to skill {report['kept_skill']} of the stock bots")


def learn(model, teacher, critic, opt, seqs, spec, device, shaping, human, rng, args, warm=0, stopping=None, taught=()):
    """One round's learning (PPO) from the network's own steps; returns what happened, for the report. warm: passes
    first that learn only what to expect (a run's first round: the critic starts knowing nothing, and its guesses
    would push the network about at random). None: stopping() said stop (asked between batches: on a processor a round's
    learning takes minutes). taught: its teachers, [(name, share, network)]: the pull is toward each by its share and
    toward teacher (the copy) by what the shares leave; a teacher is asked in its own style (it is another network)."""
    t0 = time.time()
    W = args.window
    data, per_seq = [], []
    mine = own_style(model, device)                      # (every AI Padawan of the network plays in its own style)
    theirs = [own_style(m, device) for _n, _w, m in taught]
    kind = "navigation" if model.goal_in else "combat"
    tot = {"kills": 0.0, "deaths": 0.0, "dealt": 0.0, "taken": 0.0, "suicides": 0.0}
    fights = 0
    for s in seqs:
        rows = s["rows"]
        old = bool(s.get("old"))
        r, parts = navigation.rewards(rows, spec, s.get("known"), s.get("seen"), getattr(model, "spec", None) if "seen" in s else None) \
            if kind == "navigation" \
            else rewards(rows, spec, shaping, s.get("seen"), getattr(model, "spec", None) if "seen" in s else None)
        for k in parts if not old else ():           # (an earlier game teaches; it is not this round's play)
            tot[k] = tot.get(k, 0.0) + parts[k]
        if not old:
            per_seq.append(dict(parts, league=s["league"], minutes=len(rows) * spec.step / 60000))
        t = train.tensors(s["seen"] if "seen" in s else rows, model.spec, device)
        logits_old = torch.as_tensor(np.ascontiguousarray(rows["logits"]), dtype=torch.float32, device=device)
        dead = torch.as_tensor(rows["selffloat"][:, spec.self_floats.index("dead")] > 0, device=device)
        # the steps the specialist chose (its goals, or the intent model's combat): the only ones its choices learn from
        fight = navigation.chosen(rows, kind)
        fights += int(fight.sum()) if not old else 0
        goal = None
        if model.goal_in:
            gf = rows["goalf"] if "goalf" in rows.dtype.names else np.zeros((len(rows), model.goal_in), np.float32)
            goal = torch.as_tensor(np.ascontiguousarray(gf, np.float32), device=device)
        data.append({"t": t, "r": torch.as_tensor(r, device=device), "logits_old": logits_old, "dead": dead, "style": mine,
                     "fight": torch.as_tensor(fight, device=device), "T": len(rows), "goal": goal, "old": old})

    def run_full(net, d, with_value):
        """The whole sequence, a window at a time: what it remembered at each window's start, its logits, values."""
        h, starts, logits, values = None, [], [], []
        x = [v.unsqueeze(0) for v in d["t"][:5]]
        style = None if d["style"] is None else d["style"].unsqueeze(0)
        goal = d["goal"].unsqueeze(0) if net.goal_in and d.get("goal") is not None else None
        with torch.no_grad():
            for a in range(0, d["T"], W):
                starts.append(torch.zeros(1, 1, net.G, device=device) if h is None else h.clone())
                z, h = net.features(*(v[:, a:a + W] for v in x), hidden=h, style=style,
                                    goal=None if goal is None else goal[:, a:a + W])
                logits.append(net.head1(torch.relu(net.head0(z))))
                if with_value:
                    values.append(critic(z).squeeze(-1))
        return starts, torch.cat(logits, 1)[0], (torch.cat(values, 1)[0] if with_value else None)

    chunks = []
    for i, d in enumerate(data):
        d["teacher_h"], _tl, _ = run_full(teacher, d, False)
        d["taught_h"] = [run_full(m, dict(d, style=theirs[q]), False)[0] for q, (_n, _w, m) in enumerate(taught)]
        old_lp = log_prob(d["logits_old"], d["t"][5], d["t"][6], spec)
        d["old_lp"] = old_lp
        for c, a in enumerate(range(0, d["T"] - 1, W)):
            chunks.append((i, a, c))

    stats = {"kl": 0.0, "entropy": 0.0, "value_loss": 0.0, "n": 0}
    model.train()
    for epoch in range(warm + args.epochs):
        value_only = epoch < warm
        # what it remembers and expects, by the network as it is now
        for d in data:
            d["h"], _l, v = run_full(model, d, True)
            r, vv, T = d["r"].cpu().numpy(), v.cpu().numpy(), d["T"]
            adv = np.zeros(T, np.float32)
            last = 0.0
            for t in range(T - 2, -1, -1):
                last = r[t] + GAMMA * vv[t + 1] - vv[t] + GAMMA * LAMBDA * last
                adv[t] = last
            d["adv"] = torch.as_tensor(adv, device=device)
            d["ret"] = d["adv"] + v
        order = rng.permutation(len(chunks))
        for b0 in range(0, len(order), args.batch):
            if stopping and stopping():
                return None
            pick = [chunks[j] for j in order[b0:b0 + args.batch]]
            L = W
            xs = [[] for _ in range(5)]
            ch, bt, olp, adv, ret, mask, h0, th0, sty, gl = [], [], [], [], [], [], [], [], [], []
            qh0 = [[] for _ in taught]
            for i, a, c in pick:
                d = data[i]
                end = min(a + L, d["T"])
                n = end - a

                def padded(v, n=n):
                    if n == L:
                        return v
                    shape = (L - n,) + tuple(v.shape[1:])
                    return torch.cat([v, torch.zeros(shape, dtype=v.dtype, device=device)])
                for j in range(5):
                    xs[j].append(padded(d["t"][j][a:end]))
                ch.append(padded(d["t"][5][a:end]))
                if d.get("goal") is not None:
                    gl.append(padded(d["goal"][a:end]))
                bt.append(padded(d["t"][6][a:end]))
                olp.append(padded(d["old_lp"][a:end]))
                adv.append(padded(d["adv"][a:end]))
                ret.append(padded(d["ret"][a:end]))
                m = torch.ones(n, device=device)
                if a + n >= d["T"]:
                    m[-1] = 0                            # (the last step: nothing came of it yet)
                mask.append(padded(m * (~d["dead"][a:end]).float() * d["fight"][a:end].float()))
                h0.append(d["h"][c])
                th0.append(d["teacher_h"][c])
                for q in range(len(taught)):
                    qh0[q].append(d["taught_h"][q][c])
                sty.append(d["style"])
            x = [torch.stack(v) for v in xs]
            choice, button = torch.stack(ch), torch.stack(bt)
            olp, adv, ret, mask = torch.stack(olp), torch.stack(adv), torch.stack(ret), torch.stack(mask)
            h0, th0 = torch.cat(h0, 1), torch.cat(th0, 1)
            style = None if sty[0] is None else torch.stack(sty)
            z, _ = model.features(*x, hidden=h0, style=style, goal=torch.stack(gl) if gl else None)
            logits = model.head1(torch.relu(model.head0(z)))
            value = critic(z.detach()).squeeze(-1)
            with torch.no_grad():
                tz, _ = teacher.features(*x, hidden=th0, style=style)
                tlogits = teacher.head1(torch.relu(teacher.head0(tz)))
            lp = log_prob(logits, choice, button, spec)
            ratio = torch.exp(torch.clamp(lp - olp, -20, 20))
            msum = mask.sum().clamp(min=1)
            a_n = (adv - (adv * mask).sum() / msum) / (((adv - (adv * mask).sum() / msum) ** 2 * mask).sum() / msum).sqrt().clamp(min=1e-6)
            pg = -(torch.min(ratio * a_n, torch.clamp(ratio, 1 - args.clip, 1 + args.clip) * a_n) * mask).sum() / msum
            ent, kl = entropy_and_kl(logits, tlogits, spec)
            if taught:
                kl = kl * max(0.0, 1.0 - sum(w for _n, w, _m in taught))
                for q, (_n, w, m) in enumerate(taught):
                    with torch.no_grad():
                        qz, _ = m.features(*x, hidden=torch.cat(qh0[q], 1),
                                           style=None if theirs[q] is None else theirs[q].unsqueeze(0).expand(x[0].shape[0], -1))
                        qlogits = m.head1(torch.relu(m.head0(qz)))
                    kl = kl + w * entropy_and_kl(logits, qlogits, spec)[1]
            ent_m, kl_m = (ent * mask).sum() / msum, (kl * mask).sum() / msum
            vmask = (torch.arange(L, device=device).unsqueeze(0) < torch.tensor([min(L, data[i]["T"] - a) for i, a, _c in pick],
                                                                                 device=device).unsqueeze(1)).float()
            v_loss = (((value - ret) ** 2) * vmask).sum() / vmask.sum().clamp(min=1)
            loss = pg + 0.5 * v_loss - args.entropy * ent_m + args.kl * kl_m
            if value_only:
                loss = 0.5 * v_loss                     # (the critic only: it reads the network's features detached)
            elif human and args.copy > 0:
                loss = loss + args.copy * copy_loss(model, human, spec, device, rng, args)
            opt.zero_grad()
            loss.backward()
            nn.utils.clip_grad_norm_(list(model.parameters()) + list(critic.parameters()), 1.0)
            opt.step()
            if value_only:
                continue
            stats["kl"] += kl_m.item()
            stats["entropy"] += ent_m.item()
            stats["value_loss"] += v_loss.item()
            stats["n"] += 1
    n = max(1, stats["n"])
    return {**tot, "steps": sum(d["T"] for d in data if not d["old"]), "combat_steps": fights, "kl": stats["kl"] / n, "entropy": stats["entropy"] / n,
            "value_loss": stats["value_loss"] / n, "seconds": time.time() - t0, "per_seq": per_seq}


def copy_loss(model, human, spec, device, rng, args):
    """Copying a batch of the players' own play (train.py's loss), with their styles: windows of their fights (the
    intent model has them in combat), or of their going places with the way to where they went (navigation.hindsight).
    human: [(stretch, style row, where such windows start (None: the stretch is one), goal inputs or None)]."""
    picks = rng.integers(0, len(human), size=min(16, len(human)))
    out = [[] for _ in range(7)]
    rows_who, gl = [], []
    for k in picks:
        p, who, starts, gi = human[int(k)]
        a = 0 if starts is None else int(starts[int(rng.integers(0, len(starts)))])
        t = train.tensors(p[a:a + args.window], model.spec, device)
        for j in range(7):
            out[j].append(t[j])
        rows_who.append(who)
        if gi is not None:
            gl.append(torch.as_tensor(gi[:len(t[0])], device=device))
    if len({len(o) for o in out[0]}) > 1:          # (windows of different lengths: the shortest)
        n = min(len(o) for o in out[0])
        out = [[v[:n] for v in o] for o in out]
        gl = [g[:n] for g in gl]
    x = [torch.stack(o) for o in out]
    style = model.style_of(torch.as_tensor(rows_who, device=device)) if model.D else None
    logits, _ = model(*x[:5], style=style, goal=torch.stack(gl) if gl and model.goal_in else None)
    loss, _each, _right = train.losses(model, logits, x[5], x[6])
    return loss
