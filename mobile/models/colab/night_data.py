"""The pictures of data.py as samples for two trainings: road users at night, and holes and bumps in the road.

They stay in their .zip files, copied to the disk of the machine. All boxes are kept as shares of width and height, so it does not
matter how large a picture was when it was labelled.
"""
import collections
import glob
import json
import os
import threading
import xml.etree.ElementTree
import zipfile

import cv2
import numpy as np

from users_net import COLOURS, KINDS

KIND = {name: k for k, name in enumerate(KINDS)}             # place of a kind in the output of the users network
BDD = dict(person='person', rider='person', bike='bicycle', motor='motorcycle', car='car', bus='bus', truck='truck', train='train')
DAMAGE = ('pothole', 'manhole', 'speed_bump')                # as the numbers of the bumps set
OPEN = -2                                                    # colour of a light that is neither right nor wrong
SURE, PERHAPS = 0.45, 0.15                                   # marks of the large network: truth from here on; left open from here on


class Zips:
    """Reads files out of all parts of a set, from several threads."""

    def __init__(self, folder, name):
        self.files, self.own, self.where = sorted(glob.glob(f'{folder}/{name}-*.zip')), threading.local(), {}
        for k, f in enumerate(self.files):
            with zipfile.ZipFile(f) as z:
                self.where.update((n, k) for n in z.namelist() if not n.endswith('labels.jsonl'))

    def _open(self, k):
        if not hasattr(self.own, 'open'):
            self.own.open = {}
        if k not in self.own.open:
            self.own.open[k] = zipfile.ZipFile(self.files[k])
        return self.own.open[k]

    def read(self, name):
        return self._open(self.where[name]).read(name)

    def picture(self, name):
        """B, G, R or None if the file is damaged."""
        try:
            return cv2.imdecode(np.frombuffer(self.read(name), np.uint8), cv2.IMREAD_COLOR)
        except (zipfile.BadZipFile, cv2.error, OSError):
            return None

    def rows(self):
        for k in range(len(self.files)):
            for line in self._open(k).read('labels.jsonl').decode().splitlines():
                if line.strip():
                    yield json.loads(line)


def boxes(rows, width=5):
    return np.array(rows, np.float32).reshape(-1, width)


def item(zips, name, split, targets=(), opened=(), lights=None, **more):
    """targets: x0, y0, x1, y1, kind; opened: boxes to leave alone; lights: x0, y0, x1, y1, colour, arrow, or None if nobody looked for them."""
    return dict(zips=zips, name=name, split=split, targets=boxes(targets), opened=boxes(opened, 4), lights=None if lights is None else boxes(lights, 6), **more)


def night(folder):
    zips, out = Zips(folder, 'night'), []
    size = np.array([1280, 720, 1280, 720], float)
    for r in zips.rows():
        name = f'{r["split"]}/{r["file_name"]}'
        if name not in zips.where:
            continue
        o, targets, lights = r['objects'], [], []
        for (x, y, w, h), kind, colour in zip(o['bbox'], o['category'], o['traffic_light_color']):
            box = np.array([x, y, x + w, y + h]) / size
            if kind == 'traffic light':
                lights.append([*box, COLOURS.index(colour) if colour in COLOURS else -1, -1])
            elif kind in BDD:
                targets.append([*box, KIND[BDD[kind]]])
        out.append(item(zips, name, r['split'], targets, (), lights, dark=r['timeofday'] == 'night', time=r['timeofday']))
    return out


def marked(zips, name, marks):
    """What the large network has found: sure ones as truth, doubtful ones left open."""
    rows = marks.get(name, [])
    return [r[:5] for r in rows if r[5] >= SURE], [r[:4] for r in rows if r[5] < SURE]


def lights(folder, marks):
    zips, out = Zips(folder, 'lights'), []
    for name in sorted(n for n in zips.where if n.lower().endswith(('.jpg', '.png'))):
        label = name.rsplit('.', 1)[0] + '.xml'
        if name not in marks or label not in zips.where:
            continue
        root = xml.etree.ElementTree.fromstring(zips.read(label))
        w, h = (float(root.findtext(f'size/{k}') or 0) for k in ('width', 'height'))
        if w < 1 or h < 1:
            h, w = map(float, os.path.dirname(name).split('x'))
        found = []
        for o in root.iter('object'):
            b, colour = [float(o.findtext(f'bndbox/{k}')) for k in ('xmin', 'ymin', 'xmax', 'ymax')], (o.findtext('name') or '').strip().lower()
            found.append([b[0] / w, b[1] / h, b[2] / w, b[3] / h, COLOURS.index(colour) if colour in COLOURS else -1, -1])
        targets, opened = marked(zips, name, marks)
        out.append(item(zips, name, 'train', targets, opened, found, dark=False, time='daytime'))
    for x in out[len(out) * 9 // 10:]:                       # whole drives follow each other: the last ones are kept to measure with
        x['split'] = 'val'
    return out


def tunisia(folder, marks):
    zips = Zips(folder, 'tunisia')
    out = []
    for name in sorted(n for n in zips.where if n in marks):
        targets, opened = marked(zips, name, marks)
        out.append(item(zips, name, 'train', targets, opened, dark=False, time='daytime'))
    return out


def bumps(folder):
    zips, out = Zips(folder, 'bumps'), []
    for name in sorted(n for n in zips.where if n.endswith('.jpg')):
        targets = []
        for line in zips.read(name[:-4] + '.txt').decode().splitlines():
            v = [float(x) for x in line.split()]
            if len(v) == 5:
                k, x, y, w, h = v
                targets.append([x - w / 2, y - h / 2, x + w / 2, y + h / 2, k])
            elif len(v) > 6:                                 # an outline instead of a box
                targets.append([min(v[1::2]), min(v[2::2]), max(v[1::2]), max(v[2::2]), v[0]])
        split = name.split('/')[0]
        out.append(item(zips, name, dict(valid='val').get(split, split), targets, unlabelled=()))
    return out


def holes(folder):
    zips, out = Zips(folder, 'holes'), []
    for r in zips.rows():
        if r['file_name'] not in zips.where or r['country'].startswith('China'):      # there whole crossings and manholes are marked as holes
            continue
        w, h = r['size_of_labels']
        targets = [[x / w, y / h, (x + a) / w, (y + b) / h, 0] for (x, y, a, b), kind in zip(r['objects']['bbox'], r['objects']['category']) if kind == 'pothole']
        out.append(item(zips, r['file_name'], dict(valid='val').get(r['split'], r['split']), targets, unlabelled=(1, 2)))     # nobody marked manholes and bumps here
    return out


def counted(items):
    return dict(collections.Counter(int(k) for x in items for k in x['targets'][:, 4]))


# ---------------------------------------------------------------- views

ROWS, COLUMNS = 736, 1280                                    # of the stock on the card


def stored(x):
    """The picture as it lies in the stock, and its size there. None if it is damaged."""
    p = x['zips'].picture(x['name'])
    if p is None or min(p.shape[:2]) < 32:
        return None
    k = min(1.0, ROWS / p.shape[0], COLUMNS / p.shape[1])
    if k < 1:
        p = cv2.resize(p, (max(1, round(p.shape[1] * k)), max(1, round(p.shape[0] * k))), interpolation=cv2.INTER_AREA)
    full = np.full((ROWS, COLUMNS, 3), 114, np.uint8)
    full[:p.shape[0], :p.shape[1]] = p
    return full, (p.shape[1], p.shape[0])


def view(rng, size, targets, width, height, largest):
    """Shares of the picture -> pixels of a view of it: the whole picture, or enlarged around something. [2, 3], scale."""
    w, h = size
    whole = min(width / w, height / h)
    scale = whole * float(np.exp(rng.uniform(np.log(0.85), np.log(largest)))) if rng.random() < 0.7 else whole
    scale = min(scale, max(whole, 1.6))                      # more only makes it blurred
    if scale > 1.15 * whole and len(targets):
        t = targets[rng.integers(len(targets))]
        x, y = (t[0] + t[2]) / 2 * w, (t[1] + t[3]) / 2 * h
        u, v = rng.uniform(0.15, 0.85) * width, rng.uniform(0.2, 0.8) * height
    else:
        x, y, u, v = w / 2, h / 2, width / 2 + rng.uniform(-0.1, 0.1) * width, height * rng.uniform(0.4, 0.6)
    a = rng.normal(0, 0.015)
    c, s = np.cos(a) * scale, np.sin(a) * scale
    return np.array([[c, -s, u - c * x + s * y], [s, c, v - s * x - c * y]]), scale


def seen_boxes(b, m, size, flip, width, height):
    """Boxes [K, 4] in pixels of the view, cut at its edges, and the share of each that is left."""
    if not len(b):
        return b.reshape(0, 4), np.zeros(0)
    b = b * np.array([*size, *size])
    middle, half = (b[:, :2] + b[:, 2:]) / 2, (b[:, 2:] - b[:, :2]) / 2
    scale = np.hypot(m[0, 0], m[1, 0])                       # so small a turn does not change the size of a box
    middle, half = middle @ m[:, :2].T + m[:, 2], half * scale
    if flip:
        middle[:, 0] = width - middle[:, 0]
    out = np.concatenate([middle - half, middle + half], 1)
    cut = np.clip(out, 0, [width, height, width, height])
    area = lambda v: np.maximum(0, v[:, 2:] - v[:, :2]).prod(1)          # noqa: E731
    return cut.astype(np.float32), area(cut) / np.maximum(area(out), 1e-6)
