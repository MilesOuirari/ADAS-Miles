"""The largest YOLOX marks road users in pictures that have no such marks: roads in Tunisia and the set of traffic lights.

usage: night_marks.py --work FOLDER --drive FOLDER [--mini]
"""
import argparse
import json
import os
import time
from concurrent import futures

import cv2
import numpy as np
import torch

import paths  # noqa: F401
import night_data as data
import yolox
from keep import Keeper
from places import Places
from users_net import KINDS

WIDTH, HEIGHT = 960, 576
OF_COCO = list(KINDS.values())[:7]                           # without the lights


def fitted(picture, width=WIDTH, height=HEIGHT):
    """The whole picture in the upper left corner, and its size there."""
    k = min(width / picture.shape[1], height / picture.shape[0])
    w, h = round(picture.shape[1] * k), round(picture.shape[0] * k)
    full = np.full((height, width, 3), 114, np.uint8)
    full[:h, :w] = cv2.resize(picture, (w, h), interpolation=cv2.INTER_AREA if k < 1 else cv2.INTER_LINEAR)
    return full, (w, h)


def separate(boxes, scores, most=0.6):
    """Numbers of the boxes that stay when each one takes away those that show the same thing."""
    order, kept = np.argsort(-scores), []
    area = (boxes[:, 2] - boxes[:, 0]) * (boxes[:, 3] - boxes[:, 1])
    while len(order):
        i, order = order[0], order[1:]
        kept.append(int(i))
        size = np.minimum(boxes[i, 2:], boxes[order, 2:]) - np.maximum(boxes[i, :2], boxes[order, :2])
        both = np.maximum(size, 0).prod(1)
        order = order[both <= most * (area[i] + area[order] - both)]
    return kept


def boxes_of(out, step):
    """[N, 4 + 1 + kinds, H, W] of a YOLOX head -> corners and the rest, [N, H * W, ...]."""
    n, c, h, w = out.shape
    y, x = torch.meshgrid(torch.arange(h, device=out.device), torch.arange(w, device=out.device), indexing='ij')
    v = out.flatten(2).permute(0, 2, 1).float()
    middle = (v[..., :2] + torch.stack((x, y), -1).view(1, -1, 2)) * step
    half = v[..., 2:4].clamp(max=7).exp() * step / 2
    return torch.cat((middle - half, middle + half), 2), v[..., 4:]


@torch.no_grad()
def marks_of(net, pictures, sizes, half):
    x = torch.from_numpy(np.stack(pictures)).to(next(net.parameters()).device).permute(0, 3, 1, 2).float().contiguous(memory_format=torch.channels_last)
    with torch.autocast(x.device.type, dtype=half):
        maps = net(x)
    parts = [boxes_of(m, s) for m, s in zip(maps, (8, 16, 32))]
    box, p = torch.cat([b for b, _ in parts], 1), torch.cat([v[..., :1] * v[..., 1:][..., OF_COCO] for _, v in parts], 1)
    score, kind = p.max(2)
    out = []
    for b, s, k, (w, h) in zip(box, score, kind, sizes):
        good = s >= data.PERHAPS
        b, s, k = (v[good].cpu().numpy() for v in (b, s, k))
        rows = []
        for group in ((2, 4, 5, 6), (0,), (1, 3)):             # a car is not a truck as well, but a rider sits on a bicycle
            i = np.nonzero(np.isin(k, group))[0]
            rows += [[*(np.clip(b[j] / [w, h, w, h], 0, 1)).round(5).tolist(), int(k[j]), round(float(s[j]), 3)] for j in i[separate(b[i], s[i])]]
        out.append([r for r in rows if r[2] > r[0] and r[3] > r[1]])
    return out


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--work', required=True)
    p.add_argument('--drive', required=True)
    p.add_argument('--mini', action='store_true')
    a = p.parse_args()
    places = Places(a.work, a.drive)
    device = torch.device('cuda' if torch.cuda.is_available() else 'cpu')
    stored, done = Keeper(places.states), {}
    old = stored.read('marks')
    if old:
        done = json.loads(old)
    todo = []
    for name in ('tunisia', 'lights'):
        zips = data.Zips(places.pictures, name)
        todo += [(zips, n) for n in sorted(zips.where) if n.lower().endswith(('.jpg', '.png')) and n not in done]
    if a.mini:
        todo = todo[:6]
    if todo:
        net = yolox.load('x', places.largest).to(device).to(memory_format=torch.channels_last)
        half = torch.float16 if device.type == 'cuda' else torch.bfloat16

        def load(x):
            picture = x[0].picture(x[1])
            return x[1], picture is not None and fitted(picture)

        size, began, told = (16 if device.type == 'cuda' else 2), time.time(), time.time()
        with futures.ThreadPoolExecutor(3) as pool:
            for k in range(0, len(todo), size):
                got = [x for x in pool.map(load, todo[k:k + size]) if x[1]]
                if got:
                    found = marks_of(net, [x[1][0] for x in got], [x[1][1] for x in got], half)
                    done.update((x[0], f) for x, f in zip(got, found))
                if time.time() - told > 60:
                    told, share = time.time(), (k + size) / len(todo)
                    print(f'marks: {100 * share:3.0f} % done, {max(1, round((told - began) * (1 / share - 1) / 60))} min left', flush=True)
                    stored.write('marks', json.dumps(done).encode())
        stored.write('marks', json.dumps(done).encode())
    with open(places.marks + '.new', 'w') as f:
        json.dump(done, f)
    os.replace(places.marks + '.new', places.marks)
    print(f'marks: {sum(r[5] >= data.SURE for v in done.values() for r in v)} road users in {len(done)} pictures', flush=True)


if __name__ == '__main__':
    main()
