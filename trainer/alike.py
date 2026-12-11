"""How alike two networks play: given the same recorded moments, how often they choose the same.

    <venv> trainer/alike.py --data <ai_padawan folder> <network A> <network B> [--moments 20000] [--from <folder of .obs>]

Both networks are shown the same stretches of play (by default the play the folder holds: its players' own and its
teachers' games; --from: the .obs files of a folder instead), each from its start, and at every moment each one's
likeliest value of every choice (forward or back, left or right, the turn, ...) and of every button is taken. The
number is the share of those that are the same, from 0 to 1: 1 for a network and itself, and what two networks that
choose alike by chance would have is printed beside it (each one's commonest values, compared).

A padawan taught by a teacher should be more alike it than a padawan that was not: the test of teachers.
"""
import argparse
import sys
from pathlib import Path

import numpy as np
import torch

sys.path.insert(0, str(Path(__file__).resolve().parent))
import corpus  # noqa: E402
import observations  # noqa: E402
import train  # noqa: E402


def moments(data=None, folder=None, spec=None, most=20000):
    """Stretches of recorded play to show the networks: (spec, [record arrays]), at most `most` steps."""
    parts = []
    if folder:
        files = [observations.Observations(p) for p in sorted(Path(folder).rglob("*.obs"))]
        spec = spec or (corpus.newest(obs.spec for obs in files) if files else None)
        for obs in files:
            if not corpus.fits(obs.spec, spec):
                continue
            for _client, rows in obs.by_client().items():
                parts += train.stretches(np.array(observations.conform(rows, obs.spec, spec)), spec)
    elif data:
        try:
            spec, own, _who, _styles = train.from_data(str(data), spec)
            parts += [p for p, _row in own]
        except Exception:                                   # (no play of its players' own: the teachers' games alone)
            pass
        import teachers
        root = Path(data) / "teachers"
        for where in sorted(root.iterdir()) if root.is_dir() else []:
            spec, more = teachers.stretches(where, spec)
            parts += more
    out, steps = [], 0
    for p in sorted(parts, key=len, reverse=True):
        if steps >= most:
            break
        p = p[:most - steps]
        if len(p) >= 16:
            out.append(p)
            steps += len(p)
    return spec, out


def likeliest(model, parts, spec, device):
    """Each moment's likeliest value of every choice and button: (steps, choices + buttons) of whole numbers."""
    out = []
    model = model.to(device).eval()
    with torch.no_grad():
        for rows in parts:
            seen = model.perceiver.rows(rows) if getattr(model, "perceiver", None) else rows   # (kind A4: as perception sees it)
            t = train.tensors(seen, model.spec, device)
            style = model.own_style()                # (each as it plays: in its own style)
            logits, _ = model(*(x.unsqueeze(0) for x in t[:5]), style=None if style is None else style.unsqueeze(0))
            logits, at, cols = logits[0], 0, []
            for _name, size, _values in spec.choices:
                cols.append(logits[:, at:at + size].argmax(-1))
                at += size
            cols += list((logits[:, at:] > 0).long().T)
            out.append(torch.stack(cols, 1).cpu().numpy())
    return np.concatenate(out) if out else np.zeros((0, len(spec.choices) + len(spec.buttons)), np.int64)


def alike(net_a, net_b, parts, spec, device="cpu"):
    """{alike: the share of likeliest values that are the same; chance: what their commonest values alone would
    give; each: by choice; moments}. net_a, net_b: network files."""
    names = [name for name, _size, _values in spec.choices] + [f"button {b[0] if isinstance(b, (tuple, list)) else b}" for b in spec.buttons]
    import perception_model
    a = likeliest(perception_model.model_of(net_a, spec, device), parts, spec, device)
    b = likeliest(perception_model.model_of(net_b, spec, device), parts, spec, device)
    if not len(a):
        return {"alike": None, "chance": None, "each": {}, "moments": 0}
    same = (a == b).mean(0)
    chance = []
    for j in range(a.shape[1]):                             # (two that each chose as often as they did, with no regard to the moment)
        values = np.union1d(a[:, j], b[:, j])
        chance.append(sum((a[:, j] == v).mean() * (b[:, j] == v).mean() for v in values))
    return {"alike": float(same.mean()), "chance": float(np.mean(chance)), "each": {n: float(s) for n, s in zip(names, same)},
            "moments": int(len(a))}


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("a", help="a network: a name in the folder's networks/, or a file")
    ap.add_argument("b", help="the other")
    ap.add_argument("--data", help="the game's AI Padawans' folder (ai_padawan)")
    ap.add_argument("--from", dest="folder", help="the moments: the .obs files of this folder instead of the folder's play")
    ap.add_argument("--moments", type=int, default=20000, help="how many moments at most")
    args = ap.parse_args()
    nets = [train.network_path(args.data, n) for n in (args.a, args.b)]
    if not all(nets):
        sys.exit(f"no such network: {args.a if not nets[0] else args.b}")
    spec, parts = moments(args.data, args.folder, most=args.moments)
    if not parts:
        sys.exit("no recorded play to show them (give --data with play in it, or --from a folder of .obs files)")
    r = alike(nets[0], nets[1], parts, spec, "cuda" if torch.cuda.is_available() else "cpu")
    print(f"alike {r['alike']:.3f} over {r['moments']} moments (by chance {r['chance']:.3f})")
    for name, share in r["each"].items():
        print(f"  {name:16s} {share:.3f}")


if __name__ == "__main__":
    main()
