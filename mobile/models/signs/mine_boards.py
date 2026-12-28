"""Finds town signs and look-alikes in real pictures for the training, with a person who tells them apart.

usage: mine_boards.py find --first finder.pt --finder board_finder.pt --reader board_reader.pt --back <folder> --out <work folder>
       mine_boards.py sort --back <folder> --out <work folder> --town a.txt --end b.txt --unclear c.txt

find  writes candidates.json and numbered contact sheets sheet_00.jpg ... with the most likely town signs
      first. Green frame: read as entry, red: as end, blue: as something else.
sort  reads the numbers of the entries, the ends and of what nobody can tell (one per line or "12-15"),
      takes the rest for look-alikes and writes real.npz (scenes like those of make_scenes.py --boards) and
      holes.json (where real town signs stand in the backgrounds of the drawn scenes).
"""
import argparse
import json
import math
import os
import random

import cv2
import numpy as np
import torch

import nets
from boards import ELSE, END, ENTRY
from make_scenes import save
from mine import load, pictures
from train_boards import spots, view

TILE_W, TILE_H, ACROSS, DOWN = 120, 96, 16, 11
SHEETS = 14
UNCLEAR = 3
SIZE = 320


def look(first, finder, reader, picture, limit, scales):
    """Candidates of all scales without doubles -> [[x, y, width, height, score, chance of entry, of end], ...]."""
    rows = []
    for k in scales:
        m = cv2.resize(picture, None, fx=k, fy=k, interpolation=cv2.INTER_AREA if k < 1 else cv2.INTER_LINEAR)
        x = torch.from_numpy(m).permute(2, 0, 1)[None].float()
        x = x[..., :x.shape[2] // 16 * 16, :x.shape[3] // 16 * 16]
        found = spots(finder(x, first(x / 128 - 1))[0], limit)
        found[:, :4] /= k
        rows += found.tolist()
    keep = []
    for a in sorted(rows, key=lambda q: -q[4]):
        if all(abs(a[0] - b[0]) > 0.5 * max(a[2], b[2]) or abs(a[1] - b[1]) > 0.5 * max(a[3], b[3]) for b in keep):
            keep.append(a)
    for _ in range(2):                                         # the second look starts where the first one saw the board
        if not keep:
            break
        kind, fit = reader(torch.from_numpy(np.stack([view(picture, *a[:3]) for a in keep])).permute(0, 3, 1, 2).float())
        chance, fit = kind.softmax(1).tolist(), fit.clamp(-0.35, 0.35).tolist()
        keep = [[a[0] + f[0] * a[2], a[1] + f[1] * a[2], a[2] * math.exp(f[2]), a[3] * math.exp(f[3]), a[4], p[ENTRY], p[END]]
                for a, f, p in zip(keep, fit, chance)]
    return keep


def find(args):
    whole, finder, reader = nets.Finder(), nets.BoardFinder(), nets.BoardReader()
    for net, path in ((whole, args.first), (finder, args.finder), (reader, args.reader)):
        net.load_state_dict(torch.load(path, weights_only=True))
        net.eval()
    rows = []
    with torch.no_grad():
        for f in pictures(args.back):
            rows += [[os.path.basename(f)] + a for a in look(whole.body[0], finder, reader, load(f), args.limit, args.scale or [1.0])]
    rows.sort(key=lambda a: -a[5] * (a[6] + a[7]))
    json.dump(rows, open(os.path.join(args.out, 'candidates.json'), 'w'))
    print(len(rows), 'candidates')
    path = {os.path.basename(f): f for f in pictures(args.back)}
    for i in range(0, min(len(rows), SHEETS * ACROSS * DOWN), ACROSS * DOWN):
        tiles = [tile(load(path[r[0]]), r, i + j) for j, r in enumerate(rows[i:i + ACROSS * DOWN])]
        tiles += [np.zeros_like(tiles[0])] * (ACROSS * DOWN - len(tiles))
        sheet = np.vstack([np.hstack(tiles[j:j + ACROSS]) for j in range(0, len(tiles), ACROSS)])
        cv2.imwrite(os.path.join(args.out, f'sheet_{i // (ACROSS * DOWN):02d}.jpg'), sheet[..., ::-1])


def tile(picture, row, number):
    _, x, y, w, h, score, town, end = row
    q = max(1.35 * w / TILE_W, 1.35 * h / TILE_H)
    x0, y0 = x - TILE_W * q / 2, y - TILE_H * q / 2
    t = cv2.warpAffine(picture, np.array([[q, 0, x0], [0, q, y0]]), (TILE_W, TILE_H), flags=cv2.INTER_LINEAR | cv2.WARP_INVERSE_MAP)
    colour = (60, 90, 255) if max(town, end) < 0.5 else (0, 255, 0) if town > end else (255, 0, 0)
    a, b = (x - w / 2 - x0) / q, (y - h / 2 - y0) / q
    cv2.rectangle(t, (int(a), int(b)), (int(a + w / q), int(b + h / q)), colour, 1)
    cv2.putText(t, f'{number}', (1, 10), 0, 0.38, (255, 0, 255), 1)
    cv2.putText(t, f'{h:.0f}px', (TILE_W - 32, 10), 0, 0.33, (0, 255, 255), 1)
    return t


def numbers(path):
    out = set()
    for part in open(path).read().split():
        a, b = (part.split('-') * 2)[:2]
        out |= set(range(int(a), int(b) + 1))
    return out


def cut(picture, labels, centre, zoom, rng):
    """A scene around a point and its labels."""
    side = SIZE / zoom
    x0 = min(max(0, centre[0] - rng.uniform(0.15, 0.85) * side), max(0, picture.shape[1] - side))
    y0 = min(max(0, centre[1] - rng.uniform(0.15, 0.85) * side), max(0, picture.shape[0] - side))
    m = cv2.warpAffine(picture, np.array([[zoom, 0, -x0 * zoom], [0, zoom, -y0 * zoom]]), (SIZE, SIZE),
                       flags=cv2.INTER_LINEAR if zoom > 0.7 else cv2.INTER_AREA, borderMode=cv2.BORDER_REFLECT)
    rows = []
    for x, y, w, h, cls, _ in labels:
        x, y, w, h = (x - x0) * zoom, (y - y0) * zoom, w * zoom, h * zoom
        if -0.4 * w < x < SIZE + 0.4 * w and -0.4 * h < y < SIZE + 0.4 * h:
            whole = 0.42 * w < x < SIZE - 0.42 * w and 0.42 * h < y < SIZE - 0.42 * h
            rows.append([x, y, w, h, ELSE if cls == UNCLEAR else cls, int(cls == UNCLEAR or not whole)])
    return cv2.imencode('.jpg', cv2.cvtColor(m, cv2.COLOR_RGB2BGR), [cv2.IMWRITE_JPEG_QUALITY, 92])[1], rows


def sort(args):
    rng = random.Random(1)
    rows = json.load(open(os.path.join(args.out, 'candidates.json')))
    town, end, unclear = numbers(args.town), numbers(args.end), numbers(args.unclear)
    by = {}
    for i, (name, x, y, w, h, *_) in enumerate(rows):
        cls = ENTRY if i in town else END if i in end else UNCLEAR if i in unclear else ELSE
        by.setdefault(name, []).append((x, y, w, h, cls, i))
    others = set(range(args.likely)) | set(rng.sample(range(len(rows)), min(len(rows), args.any)))
    holes, scenes = {}, []
    for f in pictures(args.back):
        own, m = by.get(os.path.basename(f), []), load(f)
        holes[os.path.basename(f)] = [(x, y, 1.2 * w) for x, y, w, h, cls, _ in own if cls != ELSE]
        for x, y, w, h, cls, i in own:
            most = min(2.0, 0.8 * SIZE / w, 0.8 * SIZE / h)
            for _ in range(args.copies if cls in (ENTRY, END) else int(cls == ELSE and i in others)):
                scenes.append(cut(m, own, (x, y), min(most, math.exp(rng.uniform(math.log(0.6), math.log(1.6)))), rng))
        if rng.random() < args.places:                         # any other place
            scenes.append(cut(m, own, (rng.uniform(0, m.shape[1]), rng.uniform(0.1, 0.65) * m.shape[0]), rng.uniform(0.7, 1.4), rng))
    rng.shuffle(scenes)
    save(scenes, os.path.join(args.out, 'real.npz'))
    json.dump({k: v for k, v in holes.items() if v}, open(os.path.join(args.out, 'holes.json'), 'w'))
    print(len(town), 'entries', len(end), 'ends', len(unclear), 'unclear', len(rows) - len(town | end | unclear), 'other boards', len(scenes), 'scenes')


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('step', choices=['find', 'sort'])
    ap.add_argument('--back', action='append', required=True)
    ap.add_argument('--out', required=True)
    ap.add_argument('--first')
    ap.add_argument('--finder')
    ap.add_argument('--reader')
    ap.add_argument('--limit', type=float, default=0.2)
    ap.add_argument('--scale', type=float, action='append', help='the pictures are looked at in these sizes, default 1')
    ap.add_argument('--town')
    ap.add_argument('--end')
    ap.add_argument('--unclear')
    ap.add_argument('--copies', type=int, default=6, help='scenes with every town sign')
    ap.add_argument('--likely', type=int, default=3000, help='the most likely look-alikes, all used')
    ap.add_argument('--any', type=int, default=2500, help='further ones by chance')
    ap.add_argument('--places', type=float, default=0.2, help='share of the pictures of which any other part is used too')
    args = ap.parse_args()
    torch.set_num_threads(1)
    cv2.setNumThreads(1)
    os.makedirs(args.out, exist_ok=True)
    find(args) if args.step == 'find' else sort(args)


if __name__ == '__main__':
    main()
