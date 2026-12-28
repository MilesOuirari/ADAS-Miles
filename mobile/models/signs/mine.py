"""Looks for round signs in the background pictures, with a person between the steps.

usage: mine.py find --finder finder.pt --reader reader.pt --back <folder> [--back ...] --out <work folder>
       mine.py sort --back <folder> [--back ...] --out <work folder> --real numbers.txt
       mine.py same --back <folder> [--back ...] --out <work folder> --real misread.txt

find  writes candidates.json and numbered contact sheets sheet_00.png, sheet_01.png ... The most
      likely signs come first, so only the first sheets have to be looked at.
sort  reads the numbers of the real limit and end signs (one per line or "12-15") and writes
      holes.json (places the scenes must not teach as "nothing here") and crops.npz (other
      candidates: things the finder took for a sign, for the training of the reader).
      "12=80": a real sign that a person can read. These go into real.npz with their value.
same  writes same.npz for --same of train.py: everything the finder found, limits several times. Without the
      misread ones from the list, written in the same way. Those with a value go into real.npz.
"""
import argparse
import functools
import glob
import json
import os
import random

import cv2
import numpy as np
import torch

import nets
from artwork import PLATES, VALUES
from scene import CLASSES, OTHER
from train import spots, view

SCALES = (0.7, 1.0, 1.6)
TILE, ACROSS, DOWN = 80, 24, 14
SHEETS, CROPS = 12, 8000
COPIES = 15             # of a real sign, there are few of them
RED = 0.35              # share of red in the ring from which a place may be a real sign that is only blurred


def pictures(folders):
    return sorted(f for d in folders for f in glob.glob(os.path.join(d, '*.jpg')))


@functools.lru_cache(maxsize=8)
def load(path):
    return cv2.cvtColor(cv2.imread(path), cv2.COLOR_BGR2RGB)


def look(finder, reader, picture, limit):
    """Candidates of all scales without doubles -> [[x, y, d, score, class, chance of a limit or end sign], ...]."""
    rows = []
    for k in SCALES:
        m = cv2.resize(picture, None, fx=k, fy=k, interpolation=cv2.INTER_AREA if k < 1 else cv2.INTER_LINEAR)
        found = spots(finder(torch.from_numpy(m).permute(2, 0, 1)[None].float())[0], limit)
        found[:, :3] /= k
        rows += found.tolist()
    keep = []
    for a in sorted(rows, key=lambda q: -q[3]):
        if all(np.hypot(a[0] - b[0], a[1] - b[1]) > 0.5 * max(a[2], b[2]) for b in keep):
            keep.append(a)
    if keep:
        s = torch.from_numpy(np.stack([view(picture, *a[:3], True) for a in keep])).permute(0, 3, 1, 2).float()
        p = torch.from_numpy(np.stack([view(picture, *a[:3], False) for a in keep])).permute(0, 3, 1, 2).float()
        q = reader(s, p)[0].softmax(1)
        keep = [a + [int(c.argmax()), 1 - float(c[OTHER])] for a, c in zip(keep, q)]
    return keep


def find(args):
    finder, reader = nets.Finder(), nets.Reader(CLASSES, len(PLATES))
    finder.load_state_dict(torch.load(args.finder, weights_only=True))
    reader.load_state_dict(torch.load(args.reader, weights_only=True))
    finder.eval(), reader.eval()
    rows = []
    with torch.no_grad():
        for f in pictures(args.back):
            rows += [[os.path.basename(f)] + a for a in look(finder, reader, load(f), args.limit)]
    rows.sort(key=lambda a: -a[4] * a[6])
    json.dump(rows, open(os.path.join(args.out, 'candidates.json'), 'w'))
    print(len(rows), 'candidates')
    sheets(args, rows)


def sheets(args, rows):
    names, path = [str(v) for v in VALUES] + ['end', '-'], {os.path.basename(f): f for f in pictures(args.back)}
    for i in range(0, min(len(rows), SHEETS * ACROSS * DOWN), ACROSS * DOWN):
        sheet = np.zeros((TILE * DOWN, TILE * ACROSS, 3), np.uint8)
        for j, (name, x, y, d, _, cls, _) in enumerate(rows[i:i + ACROSS * DOWN]):
            q = 1.9 * d / TILE
            t = cv2.warpAffine(load(path[name]), np.array([[q, 0, x - 0.95 * d], [0, q, y - 0.75 * d]]), (TILE, TILE),
                               flags=cv2.INTER_LINEAR | cv2.WARP_INVERSE_MAP)
            cv2.putText(t, str(i + j), (1, 10), 0, 0.36, (255, 255, 0), 1)
            cv2.putText(t, f'{names[cls]} {d:.0f}px', (1, TILE - 3), 0, 0.33, (0, 255, 255), 1)
            r, c = divmod(j, ACROSS)
            sheet[r * TILE:(r + 1) * TILE, c * TILE:(c + 1) * TILE] = t
        cv2.imwrite(os.path.join(args.out, f'sheet_{i // (ACROSS * DOWN):02d}.png'), sheet[..., ::-1])


def red_ring(sign):
    """Share of red where a limit sign has its ring."""
    n = nets.SIGN_SIZE
    y, x = np.mgrid[:n, :n] - (n - 1) / 2
    r = np.hypot(x, y) / n
    c = sign[(r > 0.26) & (r < 0.41)].astype(int)
    return np.mean((c[:, 0] - c[:, 1] > 22) & (c[:, 0] - c[:, 2] > 12))


def numbers(path):
    """All numbers of the list, and the values of those that have one."""
    real, taught = set(), {}
    for part in open(path).read().split():
        part, _, value = part.partition('=')
        a, b = (part.split('-') * 2)[:2]
        real |= set(range(int(a), int(b) + 1))
        if value:
            taught[int(a)] = VALUES.index(int(value))
    return real, taught


def write_real(args, rows, path, taught):
    if taught:
        views = [[view(load(path[rows[i][0]]), *rows[i][1:4], sign) for i in taught] for sign in (True, False)]
        sign, plate, label = (np.repeat(np.stack(q), COPIES, 0) for q in (*views, list(taught.values())))
        np.savez_compressed(os.path.join(args.out, 'real.npz'), sign=sign, plate=plate, label=label)


def same(args):
    rows = json.load(open(os.path.join(args.out, 'candidates.json')))
    wrong, taught = numbers(args.real)
    path = {os.path.basename(f): f for f in pictures(args.back)}
    use = sorted((i for i in range(len(rows)) if i not in wrong), key=lambda i: rows[i][0])           # picture by picture
    sign, plate = ([view(load(path[rows[i][0]]), *rows[i][1:4], part) for i in use] for part in (True, False))
    often = [COPIES if rows[i][5] < len(VALUES) else 1 for i in use]
    np.savez_compressed(os.path.join(args.out, 'same.npz'), sign=np.repeat(np.stack(sign), often, 0), plate=np.repeat(np.stack(plate), often, 0))
    write_real(args, rows, path, taught)
    print(len(use), 'places,', sum(n > 1 for n in often), 'of them limits')


def sort(args):
    rows = json.load(open(os.path.join(args.out, 'candidates.json')))
    real, taught = numbers(args.real)
    path = {os.path.basename(f): f for f in pictures(args.back)}
    holes, signs, plates = {}, [], []
    for i in real:
        name, x, y, d = rows[i][:4]
        holes.setdefault(name, []).append([x, y, d])
    others = [i for i in range(len(rows)) if i not in real]
    some = others[:CROPS // 2] + random.Random(1).sample(others[CROPS // 2:], min(CROPS // 2, max(0, len(others) - CROPS // 2)))
    for i in sorted(some, key=lambda i: rows[i][0]):           # picture by picture
        name, x, y, d = rows[i][:4]
        m = load(path[name])
        sign = view(m, x, y, d, True)
        if rows[i][5] == OTHER and red_ring(sign) > RED:
            continue
        signs.append(sign)
        plates.append(view(m, x, y, d, False))
    json.dump(holes, open(os.path.join(args.out, 'holes.json'), 'w'))
    np.savez_compressed(os.path.join(args.out, 'crops.npz'), sign=np.stack(signs), plate=np.stack(plates))
    write_real(args, rows, path, taught)
    print(len(real), 'real signs in', len(holes), 'pictures,', len(signs), 'other things')


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('step', choices=['find', 'sort', 'same'])
    ap.add_argument('--back', action='append', required=True)
    ap.add_argument('--out', required=True)
    ap.add_argument('--finder')
    ap.add_argument('--reader')
    ap.add_argument('--limit', type=float, default=0.25)
    ap.add_argument('--real')
    args = ap.parse_args()
    torch.set_num_threads(1)
    cv2.setNumThreads(1)
    os.makedirs(args.out, exist_ok=True)
    {'find': find, 'sort': sort, 'same': same}[args.step](args)


if __name__ == '__main__':
    main()
