"""From the maps of the users network to clean lists. The same rules as core/src/vision/yolox.cpp and users.cpp."""
import math

import numpy as np

from users_net import BINS, COLOURS, MEAN_SIZE, OUTPUTS

KIND = ('CAR', 'TRUCK', 'BUS', 'MOTORCYCLE', 'BICYCLE', 'PERSON')
LOWEST = dict(CAR=.2, TRUCK=.2, BUS=.25, MOTORCYCLE=.25, BICYCLE=.25, PERSON=.25)
# The training wants every answer 1 / sqrt(12) rad wide; that width says nothing about the error.
TAUGHT, LEAST = 1 / 12, 0.06
GROUP = dict(CAR=0, TRUCK=0, BUS=0, MOTORCYCLE=1, BICYCLE=1, PERSON=2)
VEHICLES, OTHERS = ((2, 'CAR'), (6, 'TRUCK'), (4, 'BUS'), (5, 'BUS')), ((3, 'MOTORCYCLE'), (1, 'BICYCLE'), (0, 'PERSON'))


def sigmoid(x):
    return 1 / (1 + np.exp(-np.clip(x, -60, 60)))


def soft(x):
    e = np.exp(x - x.max())
    return e / e.sum()


def overlap(a, b):
    w, h = min(a[2], b[2]) - max(a[0], b[0]), min(a[3], b[3]) - max(a[1], b[1])
    s = w * h if w > 0 and h > 0 else 0.0
    return s / ((a[2] - a[0]) * (a[3] - a[1]) + (b[2] - b[0]) * (b[3] - b[1]) - s)


def one_light(a, b):
    """The network likes to find a light twice: with its housing, and the lamps alone."""
    w, h = min(a[2], b[2]) - max(a[0], b[0]), min(a[3], b[3]) - max(a[1], b[1])
    smaller = min((a[2] - a[0]) * (a[3] - a[1]), (b[2] - b[0]) * (b[3] - b[1]))
    return w > 0 and h > 0 and (overlap(a, b) > 0.4 or w * h > 0.5 * smaller)


def direction(p):
    """Angle, its uncertainty and how likely it is at all, from the probabilities of the directions.

    Only the best one and two on each side count; what lies elsewhere is another answer, not a part of this one.
    """
    at = 2 * np.pi / BINS
    best = int(np.argmax(p))
    off = np.arange(-2, 3)
    near = p[(best + off) % BINS]
    share = near.sum()
    mean = (near * off).sum() / share
    spread = (near * (off - mean) ** 2).sum() / share * at ** 2
    angle = (best + mean) * at
    return (angle + np.pi) % (2 * np.pi) - np.pi, float(np.sqrt(max(LEAST ** 2, spread - TAUGHT))), float(share)


def place(raw, row, column, step):
    x, y = (raw[0] + column) * step, (raw[1] + row) * step
    w, h = np.exp(raw[2:4]) * step
    return np.array([x - w / 2, y - h / 2, x + w / 2, y + h / 2])


def road_users(maps):
    """[dict(kind, score, box [network pixels, edges], facing, heading, sigma, share, size)]"""
    maps = dict(zip(OUTPUTS, maps))
    found = []
    for step in (8, 16, 32):
        b, s, f = (maps[f'{k}{step}'][0] for k in ('box', 'score', 'face'))
        p = sigmoid(s)
        for r, c in zip(*np.nonzero(p[0] >= 0.12)):
            k = p[1:8, r, c]
            single = [k[i] for i, _ in VEHICLES]
            kind, best = VEHICLES[int(np.argmax(single))][1], 1 - np.prod(1 - np.array(single))
            for i, name in OTHERS:
                if k[i] > best:
                    kind, best = name, k[i]
            score = best * p[0, r, c]
            if score < LOWEST[kind]:
                continue
            q = f[:, r, c]
            found.append(dict(kind=kind, score=score, box=place(b[:, r, c], r, c, step), facing=soft(q[:BINS]),
                              size=np.array(MEAN_SIZE) * np.exp(np.clip(q[BINS:], [-3, -2, -1.5], [2, 1, 1.5]))))
    found.sort(key=lambda d: -d['score'])
    kept = []
    while found:
        d = found.pop(0)
        cells, rest = [d], []
        for o in found:
            same = overlap(o['box'], d['box']) if GROUP[o['kind']] == GROUP[d['kind']] else 0
            if same < 0.5:
                rest.append(o)
            elif same > 0.75:
                cells.append(o)
        found = rest
        s = np.array([c['score'] for c in cells])
        facing = (s[:, None] * [c['facing'] for c in cells]).sum(0) / s.sum()
        angle, sigma, share = direction(facing)
        kept.append(dict(kind=d['kind'], score=d['score'], box=(s[:, None] * [c['box'] for c in cells]).sum(0) / s.sum(), facing=facing,
                         heading=angle, sigma=sigma, share=share, size=(s[:, None] * [c['size'] for c in cells]).sum(0) / s.sum()))
    return kept


def shows_lamp(picture, box, colour):
    """Whether a lamp of this colour stands out from the housing: by its colour alone, or by some colour and its brightness.
    `picture` in B, G, R; edges of `box` count from the corner. The network says "green" for some backs of lights."""
    x0, y0, x1, y1 = np.asarray(box) - 0.5
    w, h = x1 - x0, y1 - y0
    c0, c1 = max(0, math.floor(x0 + 0.2 * w + 0.5)), math.ceil(x1 - 0.2 * w - 0.5) + 1
    r0, r1 = max(0, math.floor(y0 + 0.05 * h + 0.5)), math.ceil(y1 - 0.05 * h - 0.5) + 1
    part = picture[r0:max(r0, r1), c0:max(c0, c1)].astype(np.float32)
    if part.shape[0] * part.shape[1] < 4:
        return False
    b, g, r = part[..., 0], part[..., 1], part[..., 2]
    bright, rows, green = part.max(2), len(part), colour == 'green'
    tint = {'green': g - r, 'red': r - g, 'red_yellow': r - np.minimum(g, b), 'yellow': np.minimum(r, g) - b}[colour] / np.maximum(bright, 40)
    if colour == 'yellow' and np.median((r - g) / np.maximum(bright, 40)) > 0.55:      # the middle of a bright red lamp looks yellow at night
        return False
    lamp = slice(2 * rows // 5, rows) if green else slice(0, rows if colour == 'yellow' else (3 * rows + 4) // 5)
    count = max(2, tint.size // 20)
    stands_out = np.sort(tint[lamp].ravel())[-count:].mean() - min(max(np.median(tint), 0.0), 0.3)   # inside a red glow white is not green
    brighter = (np.sort(bright[lamp].ravel())[-count:].mean() - np.median(bright)) / 255
    return bool(stands_out >= 0.35 or (stands_out >= (0.18 if green else 0.12) and brighter >= (0.35 if green else 0.25)))


def check_colours(picture, found, to_picture=None):
    """Takes the colour away where the picture does not show it. `to_picture` [3, 3] leads from the view to `picture`."""
    for d in found:
        box = d['box']
        if to_picture is not None:
            a, b = (to_picture @ np.array([box[k] - 0.5, box[k + 1] - 0.5, 1]) for k in (0, 2))
            box = np.array([a[0], a[1], b[0], b[1]]) + 0.5
        if d['colour'] not in ('unknown', 'off') and not shows_lamp(picture, box, d['colour']):
            d.update(colour='unknown', colour_score=0.0)
    return found


def lights(maps, lowest=0.35):
    """[dict(score, box, colour, colour_score, arrow -1 / 0 / 1)]; check_colours comes after it."""
    b, s = maps[-2][0], maps[-1][0]
    p = sigmoid(s[0])
    found = []
    for r, c in zip(*np.nonzero(p >= lowest)):
        q, a = soft(s[1:6, r, c]), soft(s[6:9, r, c])
        found.append(dict(score=p[r, c], box=place(b[:, r, c], r, c, 8), colour=COLOURS[q.argmax()] if q.max() >= 0.6 else 'unknown',
                          colour_score=q.max(), arrow=int(a.argmax()) - 1 if a.max() >= 0.75 else 0))
    found.sort(key=lambda d: -d['score'])
    kept = []
    for d in found:
        same = next((k for k in kept if one_light(k['box'], d['box'])), None)
        if same is None:
            kept.append(d)
            continue
        a, b = same['box'], d['box']
        if b[0] <= a[0] and b[1] <= a[1] and b[2] >= a[2] and b[3] >= a[3] and d['score'] > 0.7 * same['score']:
            same['box'] = b                                   # with its housing: that is what tells the distance
    return kept
