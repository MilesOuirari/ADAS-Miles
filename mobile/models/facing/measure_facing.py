"""Measures the facing network on scenes it was not trained with.

usage: measure_facing.py facing.pt cuts.npz --scenes 20180810_142822,... [--every 1] [--shift 0.05] [--pictures out.jpg]

The box is moved a little (`shift`), as a detector would. `reversed` = more than 135 degrees wrong.
"""
import argparse
import math

import cv2
import numpy as np
import torch

import facing_data as data
from facing_net import BINS, MEAN_SIZE, FacingNet

GROUPS = ('vehicle', 'two wheels', 'person')


def answer(raw):
    """Angle and share of the best direction with two neighbours on each side; same rule as in the app."""
    p = torch.softmax(raw[:, :BINS].float(), 1).numpy()
    best = p.argmax(1)
    at = (best[:, None] + np.arange(-2, 3)) % BINS
    q = np.take_along_axis(p, at, 1)
    a = at * 2 * np.pi / BINS
    return np.arctan2((q * np.sin(a)).sum(1), (q * np.cos(a)).sum(1)), q.sum(1), p


def line(name, e, sure):
    if len(e) < 8:
        return f'{name:>34}: {len(e):5}'
    s = f'{name:>34}: {len(e):5}  median {np.median(e):5.1f}  90 % {np.percentile(e, 90):5.1f}  reversed {(e > 135).mean():.3f}'
    k = sure > 0.8
    if k.sum() >= 8:
        s += f' | surer than 0.8: {k.mean():.2f} of them, median {np.median(e[k]):5.1f}  90 % {np.percentile(e[k], 90):5.1f}  reversed {(e[k] > 135).mean():.3f}'
    return s


def main():
    p = argparse.ArgumentParser()
    p.add_argument('weights')
    p.add_argument('cuts')
    p.add_argument('--scenes', default='')
    p.add_argument('--every', type=int, default=1)
    p.add_argument('--shift', type=float, default=0.05)
    p.add_argument('--pictures', default='')
    a = p.parse_args()
    torch.set_num_threads(1)
    net = FacingNet().eval()
    net.load_state_dict(torch.load(a.weights, map_location='cpu', weights_only=True))
    cuts = data.Cuts(a.cuts, scenes=a.scenes.split(',') if a.scenes else None)
    rng = np.random.default_rng(0)
    index = np.arange(0, len(cuts), a.every)
    x, rows = [], cuts.rows[index]
    for i in index:
        r = cuts.rows[i]
        box = r[7:11].copy()
        w, h = box[2] - box[0], box[3] - box[1]
        x.append(data.cut_out(cuts.picture(i), box + rng.normal(0, a.shift, 4) * [w, h, w, h]))
    raw = []
    with torch.no_grad():
        for k in range(0, len(x), 64):
            raw.append(net(torch.from_numpy(np.stack(x[k:k + 64]).astype(np.float32).transpose(0, 3, 1, 2))))
    raw = torch.cat(raw)
    angle, sure, _ = answer(raw)
    error = np.degrees(np.abs((angle - rows[:, 3] + np.pi) % (2 * np.pi) - np.pi))
    high = (rows[:, 10] - rows[:, 8]) / rows[:, 11]
    side = np.abs(np.sin(rows[:, 3])) > 0.5
    for g, name in enumerate(GROUPS):
        m = rows[:, 2] == g
        if not m.any():
            continue
        print(line(name, error[m], sure[m]))
        for lo, hi in ((0, 20), (20, 40), (40, 80), (80, 999)):
            q = m & (high >= lo) & (high < hi)
            print(line(f'{lo}-{hi} px high', error[q], sure[q]))
        for lo, hi in ((0, 15), (15, 30), (30, 60), (60, 200)):
            q = m & (rows[:, 12] >= lo) & (rows[:, 12] < hi)
            print(line(f'{lo}-{hi} m', error[q], sure[q]))
        print(line('seen from the side', error[m & side], sure[m & side]))
        long = m & (rows[:, 4] > 6)
        if long.any():
            print(line('longer than 6 m', error[long], sure[long]))
        q = m & (rows[:, 13] > 0) & (rows[:, 14] == 0)
        if q.sum() > 8:
            size = np.exp(raw[torch.from_numpy(q), BINS:].numpy()) * np.array(MEAN_SIZE)
            e = np.abs(size / rows[q][:, 4:7] - 1)
            print(f'{"size, whole ones":>34}: {q.sum():5}  median error length {np.median(e[:, 0]):.3f} width {np.median(e[:, 1]):.3f} height {np.median(e[:, 2]):.3f}')
    if a.pictures:                                            # the sure ones that are wrong first, then a fair sample
        wrong = np.argsort(-(error * (sure > 0.6)))[:40]
        fair = rng.permutation(len(x))[:40]
        tiles = []
        for k in np.r_[wrong, fair]:
            t = x[k].copy()
            for v, c in ((rows[k, 3], (0, 255, 0)), (angle[k], (0, 0, 255))):      # seen from above, up = away from us
                cv2.arrowedLine(t, (64, 100), (int(64 + 26 * math.sin(v)), int(100 - 26 * math.cos(v))), c, 2, tipLength=0.4)
            tiles.append(t)
        cv2.imwrite(a.pictures, np.vstack([np.hstack(tiles[k:k + 10]) for k in range(0, 80, 10)]))


if __name__ == '__main__':
    main()
