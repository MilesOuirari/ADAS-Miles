"""Measures the scene network on scenes it was not trained with.

usage: measure_scene.py scene.pt --a2d2 FOLDER --cache FOLDER --scenes 20180810_142822,... [--comma FOLDER] [--every 5]
                        [--width 640 --height 384 --focal 500] [--pictures out.jpg]

Prints per surface: IoU, recall, precision; for the edge of the road: error in pixels and metres by distance.
"""
import argparse
import math

import cv2
import numpy as np
import torch
import torch.nn.functional as F

import scene_data as data
from export_scene import HONEST
from scene_net import FAR_FOCAL, SURFACES, SceneNet, quarters
from train_scene import STANDING, WEIGHT

COLOURS = np.array([[120, 60, 60], [255, 255, 255], [0, 220, 255], [200, 120, 200], [200, 160, 80], [80, 200, 80], [20, 100, 20],
                    [60, 90, 190], [40, 40, 200], [0, 255, 255], [0, 0, 255], [255, 160, 0], [180, 0, 0], [230, 200, 150],
                    [0, 0, 0], [255, 0, 255]], np.uint8)
DISTANCES = (5, 10, 20, 30, 50)
FAR = (3, 10, 20, 35, 60, 90)
ROAD = [SURFACES.index(s) for s in ('ROAD', 'MARKING', 'CROSSING')]


def edge(road, blocked, start, way):
    """Column where the road ends, seen from `start`; None if something hides it or it reaches the end of the picture."""
    u = start
    if blocked[u] or road[u] < 0.5:
        return None
    while 0 < u < len(road) - 1:
        n = u + way
        if blocked[n]:
            return None
        if road[n] < 0.5:
            return u + way * (road[u] - 0.5) / max(1e-6, road[u] - road[n])
        u = n
    return None


def main():
    p = argparse.ArgumentParser()
    p.add_argument('weights')
    for a in ('a2d2', 'cache', 'scenes', 'comma', 'pictures'):
        p.add_argument('--' + a, default='')
    p.add_argument('--every', type=int, default=5)
    p.add_argument('--width', type=int, default=640)
    p.add_argument('--height', type=int, default=384)
    p.add_argument('--focal', type=float, default=500)
    p.add_argument('--size', default='s')
    a = p.parse_args()
    torch.set_num_threads(1)
    net = SceneNet(a.size)
    net.load_state_dict(torch.load(a.weights, map_location='cpu', weights_only=True))
    net.eval().to(memory_format=torch.channels_last)
    shift = HONEST * torch.tensor([math.log(WEIGHT[s]) for s in SURFACES])[:, None, None]
    n = len(SURFACES)

    def look(item):
        x, label, far = data.fixed(item, a.width, a.height, a.focal)
        with torch.no_grad(), torch.autocast('cpu', dtype=torch.bfloat16):
            raw, raw_far = net(torch.from_numpy(x)[None].to(memory_format=torch.channels_last))
        return x, label, torch.softmax(quarters(raw.float())[0] - shift, 0).numpy(), F.pixel_shuffle(raw_far.float(), 2)[0, 0].numpy(), far

    street = data.Street(a.a2d2, a.cache, scenes=a.scenes.split(','))
    shown = []
    for scene in a.scenes.split(','):
        table, right_sure, sure, off = np.zeros((n, n)), 0, 0, []
        errors = {(d, w): [] for d in DISTANCES for w in (-1, 1)}
        missed = dict.fromkeys(DISTANCES, 0)
        index = [i for i, f in enumerate(street.frames) if f['scene'] == scene][::a.every]
        for count, i in enumerate(index):
            item = street.get(i)
            x, label, prob, guess, far = look(item)
            m = (far > 0) & (label < n)
            off.append(np.c_[label[m], np.exp(far[m]) * a.focal / FAR_FOCAL, guess[m] - far[m]])
            best = prob.argmax(0)
            known = label < n
            np.add.at(table, (label[known], best[known]), 1)
            s = prob.max(0) > 0.8
            sure += (s & known).sum()
            right_sure += (s & known & (best == label)).sum()
            # Edge of the road, against the label in full resolution of the input.
            f = street.frames[i]
            if f['lidar']:
                g = street.a2d2.ground(f)
                full = data.view(item[0], item[1], item[2], item[3], a.width, a.height, a.focal, a.width / 2, a.height * 0.45, 0.0)[1]
                on = np.isin(full, ROAD + [data.HATCHED]).astype(np.float32)
                hidden = np.isin(full, [SURFACES.index('MOVING'), data.NOTHING])
                p_on = prob[ROAD].sum(0)
                for d in DISTANCES:
                    row = a.height * 0.45 - a.focal * (g[0] + g[1] * d) / d
                    if row >= a.height - 2:
                        continue
                    for w in (-1, 1):
                        t = edge(on[int(row / 2)], hidden[int(row / 2)], full.shape[1] // 2, w)
                        if t is None:
                            continue
                        m = edge(p_on[int(row / 4)], np.zeros(p_on.shape[1], bool), p_on.shape[1] // 2, w)
                        if m is None:
                            missed[d] += 1
                        else:
                            errors[d, w].append((m * 4 + 1.5) - (t * 2 + 0.5))
            if a.pictures and count % max(1, len(index) // 6) == 3 % max(1, len(index) // 6) and len(shown) < 16:
                im = x.transpose(1, 2, 0).astype(np.uint8)
                big = lambda c: cv2.resize(c, (a.width, a.height), interpolation=cv2.INTER_NEAREST)    # noqa: E731
                truth = np.where(label[..., None] < n, COLOURS[np.minimum(label, n - 1)], 90).astype(np.uint8)
                pale = (COLOURS[best] * (0.35 + 0.65 * prob.max(0))[..., None]).astype(np.uint8)
                shown.append(np.hstack([im, big(truth), cv2.addWeighted(big(pale), 0.75, im, 0.25, 0)]))
        hit = np.diag(table)
        print(f'\n{scene}: {len(index)} pictures, right {hit.sum() / table.sum():.3f}, '
              f'where surer than 0.8 ({sure / table.sum():.2f} of all): {right_sure / max(1, sure):.3f}')
        print(f'{"surface":>14} {"share %":>8} {"IoU":>6} {"recall":>7} {"precision":>9}   taken for')
        for k in range(n):
            if table[k].sum() < 20:
                continue
            wrong = table[k].copy()
            wrong[k] = 0
            most = ', '.join(f'{SURFACES[j]} {wrong[j] / table[k].sum():.2f}' for j in wrong.argsort()[::-1][:2] if wrong[j])
            print(f'{SURFACES[k]:>14} {100 * table[k].sum() / table.sum():8.3f} {hit[k] / (table[k].sum() + table[:, k].sum() - hit[k]):6.3f} '
                  f'{hit[k] / table[k].sum():7.3f} {hit[k] / max(1, table[:, k].sum()):9.3f}   {most}')
        for d in DISTANCES:
            e = np.abs(np.array(errors[d, -1] + errors[d, 1]))
            if len(e):
                m = e * d / a.focal
                print(f'edge of the road at {d:2} m: {len(e)} times, median {np.median(e):.1f} px = {np.median(m):.2f} m, 90 % {np.percentile(e, 90):.1f} px '
                      f'= {np.percentile(m, 90):.2f} m; not found {missed[d]}')
        off = np.concatenate(off)
        print('distance, middle error (bias) in %:  ' + ''.join(f'{b0:>9}-{b1} m' for b0, b1 in zip(FAR[:-1], FAR[1:])))
        for name, kinds in dict(ROAD=ROAD, STANDING=STANDING, MOVING=[SURFACES.index('MOVING')]).items():
            line = []
            for b0, b1 in zip(FAR[:-1], FAR[1:]):
                e = off[np.isin(off[:, 0], kinds) & (off[:, 1] >= b0) & (off[:, 1] < b1), 2]
                line.append(f'{100 * np.median(np.abs(e)):6.1f} ({100 * np.median(e):+.0f})' if len(e) > 30 else '-')
            print(f'{name:>14} ' + ' '.join(f'{v:>14}' for v in line))
    if a.comma:
        comma = data.Comma10k(a.comma, check=True)
        tables = {'by day': np.zeros((2, 2)), 'dark': np.zeros((2, 2))}
        for i in range(len(comma)):
            item = comma.get(i)
            t = tables['dark' if item[0][:item[0].shape[0] // 2].mean() < 60 else 'by day']
            _, label, prob, _, _ = look(item)
            on = prob[ROAD + [SURFACES.index('PARKING')]].sum(0) > 0.5
            for k, codes in ((1, (data.C_ROAD, data.C_LINE)), (0, (data.C_UNDRIVABLE,))):
                m = np.isin(label, codes)
                t[k] += [(~on[m]).sum(), on[m].sum()]
        for name, t in tables.items():
            print(f'comma10k {name}: road IoU {t[1, 1] / (t[1].sum() + t[0, 1]):.3f}, recall {t[1, 1] / t[1].sum():.3f}')
    if shown:
        cv2.imwrite(a.pictures, np.vstack(shown))


if __name__ == '__main__':
    main()
