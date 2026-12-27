"""Cut-outs of vehicles, cyclists and people from PandaSet for the facing network. Only used if the owner switches it on.

usage: panda.py list names.txt panda_files.json      once: where the files we need lie in the archive
       (the notebook calls make())

PandaSet: Hesai and Scale AI, CC BY 4.0 with additional terms (https://pandaset.org). Whoever loads it accepts them; the
notebook shows the most important ones beside the switch. 93 drives in San Francisco, five cameras, some at night, every 10th
picture. The other ten drives are kept for a last examination and are not in our list.
"""
import gzip
import io
import json
import os
import pickle
import struct
import sys
import time
import zlib
from concurrent.futures import ThreadPoolExecutor

import cv2
import numpy as np

import paths

URL = 'https://huggingface.co/datasets/georghess/pandaset/resolve/e2e123aea3b3132c67f4b395ec6120f63e190271/pandaset.zip'
FILES = os.path.join(paths.HERE, 'panda_files.json')
CAMERAS = ('front', 'front_left', 'front_right', 'left', 'right')
PICTURES = range(0, 80, 10)
WIDTH, HEIGHT = 1920, 1080
GROUP = {**dict.fromkeys(('Car', 'Pickup Truck', 'Medium-sized Truck', 'Semi-truck', 'Bus', 'Emergency Vehicle',
                          'Other Vehicle - Construction Vehicle', 'Other Vehicle - Uncommon'), 0),
         **dict.fromkeys(('Bicycle', 'Motorcycle', 'Motorized Scooter'), 1), **dict.fromkeys(('Pedestrian', 'Pedestrian with Object'), 2)}


def wanted(scene):
    p = f'pandaset/{scene}/'
    return [f'{p}camera/{c}_camera/{k}.json' for c in CAMERAS for k in ('intrinsics', 'poses')] \
        + [f'{p}camera/{c}_camera/{i:02d}.jpg' for c in CAMERAS for i in PICTURES] + [f'{p}annotations/cuboids/{i:02d}.pkl.gz' for i in PICTURES]


def list_files(names, out):
    """names: lines "name size offset" of all members of the archive."""
    at = {n: int(o) for n, _, o in (line.rstrip('\n').rsplit(' ', 2) for line in open(names))}
    order = sorted(at.values())
    end = dict(zip(order, order[1:]))
    scenes = sorted({n.split('/')[1] for n in at if n.count('/') > 2})
    closed = set(scenes[5::10])
    table = {s: {n: (at[n], end.get(at[n], at[n] + 4_000_000) - at[n]) for n in wanted(s) if n in at} for s in scenes if s not in closed}
    json.dump(table, open(out, 'w'), separators=(',', ':'))
    print(len(table), 'drives,', sum(len(v) for v in table.values()), 'files')


def member(name, start, size):
    from list_a2d2 import read
    d = read(URL, start, size)
    mark, _, _, method, _, _, check, packed, _, n, extra = struct.unpack('<IHHHHHIIIHH', d[:30])
    if mark != 0x04034b50 or d[30:30 + n].decode() != name:
        raise IOError(f'{name} is not where it should be')
    body = d[30 + n + extra:]
    body = zlib.decompressobj(-15).decompress(body) if method == 8 else body[:packed]
    if zlib.crc32(body) != check and check:
        raise IOError(f'{name} is damaged')
    return body


class Tables(pickle.Unpickler):
    """Data frames only: a file that wants anything else is refused."""
    KNOWN = {('pandas.core.frame', 'DataFrame'), ('pandas.core.internals.managers', 'BlockManager'), ('pandas.core.indexes.base', 'Index'),
             ('pandas.core.indexes.base', '_new_Index'), ('pandas.core.indexes.range', 'RangeIndex'), ('pandas.core.indexes.numeric', 'Int64Index'),
             ('pandas._libs.internals', '_unpickle_block'), ('pandas.core.internals.blocks', 'new_block'), ('builtins', 'slice'), ('numpy', 'ndarray'),
             ('numpy', 'dtype'), ('numpy.core.multiarray', '_reconstruct'), ('numpy._core.multiarray', '_reconstruct'),
             ('numpy.core.multiarray', 'scalar'), ('numpy._core.multiarray', 'scalar'), ('numpy.core.numeric', '_frombuffer'), ('numpy._core.numeric', '_frombuffer')}

    def find_class(self, module, name):
        if (module, name) not in self.KNOWN:
            raise pickle.UnpicklingError(f'refused: {module}.{name}')
        if name == 'Int64Index':
            import pandas
            return pandas.Index
        return super().find_class(module.replace('numpy.core', 'numpy._core'), name)


def turn(q):
    w, x, y, z = (q[k] for k in 'wxyz')
    return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)], [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                     [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])


def road_users(table, pose, k):
    """[group, heading, length, width, height, distance, box x0 y0 x1 y1, whole] of everything this camera sees well.

    heading: relative to the line of sight, clockwise, 0 = away from us, as in A2D2.
    """
    r, place = turn(pose['heading']), np.array([pose['position'][a] for a in 'xyz'])
    up, out = r.T @ [0, 0, 1], []
    for t in table.to_dict('records'):
        if t['label'] not in GROUP:
            continue
        c = r.T @ (np.array([t['position.x'], t['position.y'], t['position.z']]) - place)      # x right, y down, z forward
        if not 1 < c[2] < 90:
            continue
        length, width, height, yaw = t['dimensions.y'], t['dimensions.x'], t['dimensions.z'], t['yaw']
        ahead = r.T @ np.array([-np.sin(yaw), np.cos(yaw), 0])
        aside = np.cross(ahead, up)
        p = np.array([c + ahead * a * length / 2 + aside * b * width / 2 + up * h * height / 2 for a in (1, -1) for b in (1, -1) for h in (1, -1)])
        if (p[:, 2] < 0.3).any():
            continue
        uv = p[:, :2] / p[:, 2:] * [k['fx'], k['fy']] + [k['cx'], k['cy']]
        full = np.r_[uv.min(0), uv.max(0)]
        box = np.clip(full, 0, [WIDTH, HEIGHT, WIDTH, HEIGHT])
        area, whole = np.prod(box[2:] - box[:2]), np.prod(full[2:] - full[:2])
        heading = np.arctan2(ahead[0], ahead[2]) - np.arctan2(c[0], c[2])
        out.append([GROUP[t['label']], (heading + np.pi) % (2 * np.pi) - np.pi, length, width, height, c[2], *box, area / max(1, whole)])
    out.sort(key=lambda o: o[5])
    good = []
    for n, o in enumerate(out):
        x0, y0, x1, y1 = o[6:10]
        if y1 - y0 < 18 or x1 - x0 < 8 or o[10] < 0.35:
            continue
        gx, gy = np.meshgrid(x0 + (np.arange(16) + .5) * (x1 - x0) / 16, y0 + (np.arange(16) + .5) * (y1 - y0) / 16)
        hidden = np.zeros((16, 16), bool)                     # by nearer ones; walls are not known, see seen_by_detector
        for q in out[:n]:
            hidden |= (gx > q[6]) & (gx < q[8]) & (gy > q[7]) & (gy < q[9])
        if hidden.mean() < 0.4:
            good.append([*o[:10], float(o[10] > 0.97), float(hidden.mean() > 0.1)])
    return good


class Detector:
    """YOLOX as published. What it does not see at all is behind a wall or a hedge and teaches nothing."""

    def __init__(self, weights):
        import torch
        from yolox import load
        self.torch, self.device = torch, 'cuda' if torch.cuda.is_available() else 'cpu'
        self.net = load('s', weights).to(self.device)

    def sees(self, picture, boxes):
        """For every box whether something is found there."""
        torch = self.torch
        x = np.full((576, 960, 3), 114, np.uint8)
        x[:540] = cv2.resize(picture, (960, 540), interpolation=cv2.INTER_AREA)
        with torch.no_grad():
            maps = [m[0].float().cpu().numpy() for m in self.net(torch.from_numpy(x).permute(2, 0, 1)[None].float().to(self.device))]
        found = []
        for m, step in zip(maps, (8, 16, 32)):
            r, c = np.nonzero(m[4] * m[5:13].max(0) > 0.1)
            v = m[:4, r, c]
            centre, half = (v[:2] + [c, r]) * step, np.exp(v[2:]) * step / 2
            found.append(np.concatenate([centre - half, centre + half]).T * 2)
        found, out = np.concatenate(found), []
        for b in np.asarray(boxes):
            wh = np.clip(np.minimum(found[:, 2:], b[2:]) - np.maximum(found[:, :2], b[:2]), 0, None)
            both = wh.prod(1)
            out.append(bool((both / (np.prod(b[2:] - b[:2]) + (found[:, 2:] - found[:, :2]).prod(1) - both) > 0.4).any()))
        return out


def cuts_of(picture, rows, number, i):
    """As facing_data.collect: the surroundings of every road user as small JPEG file, with the box in it."""
    from facing_data import KEPT, LARGEST
    out = []
    for o in rows:
        box = np.array(o[6:10])
        half, middle = KEPT * max(box[2] - box[0], box[3] - box[1]) / 2, (box[:2] + box[2:]) / 2
        a = np.maximum(0, middle - half).astype(int)
        b = np.minimum([WIDTH, HEIGHT], middle + half).astype(int)
        cut = picture[a[1]:b[1], a[0]:b[0]]
        s = min(1.0, LARGEST / max(cut.shape[:2]))
        if s < 1:
            cut = cv2.resize(cut, None, fx=s, fy=s, interpolation=cv2.INTER_AREA)
        place = (box - np.tile(a, 2)) * s
        out.append((cv2.imencode('.jpg', cut, [cv2.IMWRITE_JPEG_QUALITY, 93])[1].ravel(), [number, i, *o[:5], *place, 2 * s, o[5], *o[10:12]]))
    return out


def make(places, mini=False):
    """Writes cuts_panda.npz in the form of facing_data.collect."""
    files, detector = json.load(open(FILES)), Detector(places.weights)
    scenes = list(files)[:1] if mini else list(files)
    pictures, rows, began = [], [], time.time()
    with ThreadPoolExecutor(12) as pool:
        for number, scene in enumerate(scenes):
            got = dict(zip(files[scene], pool.map(lambda n: member(n, *files[scene][n]), files[scene])))
            for c in CAMERAS:
                p = f'pandaset/{scene}/camera/{c}_camera/'
                k, poses = json.loads(got[p + 'intrinsics.json']), json.loads(got[p + 'poses.json'])
                for i in PICTURES:
                    table = Tables(io.BytesIO(gzip.decompress(got[f'pandaset/{scene}/annotations/cuboids/{i:02d}.pkl.gz']))).load()
                    seen = road_users(table, poses[i], k)
                    if not seen:
                        continue
                    picture = cv2.imdecode(np.frombuffer(got[f'{p}{i:02d}.jpg'], np.uint8), cv2.IMREAD_COLOR)
                    seen = [o for o, there in zip(seen, detector.sees(picture, [o[6:10] for o in seen])) if there]
                    for data, row in cuts_of(picture, seen, number, i):
                        pictures.append(data)
                        rows.append(row)
            print(f'PandaSet {scene}: {len(rows)} cut-outs, {time.time() - began:.0f} s', flush=True)
    new = places.work + '/cuts_panda_new.npz'
    np.savez(new, bytes=np.concatenate(pictures), ends=np.cumsum([len(p) for p in pictures]), rows=np.float64(rows), scenes=np.array([f'panda{s}' for s in scenes]))
    os.replace(new, places.panda_cuts)


if __name__ == '__main__':
    if sys.argv[1:2] == ['list']:
        list_files(*sys.argv[2:4])
    else:
        sys.exit(__doc__)
