"""Makes a small copy of A2D2 (front camera only) without loading the archives of several hundred GB as a whole.

usage: python -I fetch_a2d2.py OUT --fine FINE [--scenes 20181107_132300,...]

A2D2: Audi Autonomous Driving Dataset, Audi AG 2020, CC BY-ND 4.0, https://www.a2d2.audi. For the training on your own
machine only: pictures, labels and changed copies must not be passed on.

    OUT/<scene>/index.json      frames in order of time: id, picture, label, lidar, t_us, boxes (null = none in this archive)
    OUT/<scene>/<id>.jpg        960 x 570, distortion of the lens taken out, square pixels, see camera.json
    OUT/<scene>/<id>.png        label, number of the A2D2 class (classes.json)
    OUT/<scene>/<id>_lidar.npz  nearest point of every 4 x 4 pixels: xyz [cm] (forward, right, up from the lens), uv [1/8 px]
    FINE/<scene>/<id>.jpg       middle of the picture in full resolution, where people or traffic lights are

A scene is complete when its index.json is there. Started again, the script goes on where it was stopped.
"""
import argparse
import io
import json
import os
import shutil
import threading
import time
from concurrent.futures import ThreadPoolExecutor

import cv2
import numpy as np
import requests

URL = 'https://aev-autonomous-driving-dataset.s3.eu-central-1.amazonaws.com/'
HERE = os.path.dirname(os.path.abspath(__file__))
WITH_BOXES, WITHOUT_BOXES = 'camera_lidar_semantic_bboxes.tar', 'camera_lidar_semantic.tar'
# Never used for the training or for decisions: only for the last examination.
EXAM, EXAM_LATER_HALF = ('20181204_154421', '20181108_123750'), '20180925_135056'
# Scenes of the second archive: other light and weather. Only this share of their frames is kept.
SHARE = {'20181204_170238': .4, '20181204_191844': .45, '20181107_133445': .3, '20181108_141609': .45,
         '20181016_082154': .3, '20181016_095036': .4}
WIDTH, HEIGHT = 960, 570
FINE = dict(x=240, y=150, width=1440, height=672)             # in the picture of 1920 x 1140
BLOCK, OVERLAP = 12 << 20, 8 << 20


class Camera:
    def __init__(self, config):
        c = config['cameras']['front_center']
        original, bent, k = np.array(c['CamMatrixOriginal']), np.array(c['Distortion']), np.array(c['CamMatrix'])
        f = k[0, 0]
        self.full = np.array([[f, 0, k[0, 2]], [0, f, (k[1, 2] + .5) * f / k[1, 1] - .5], [0, 0, 1]])
        self.small = np.array([[f / 2, 0, (self.full[0, 2] + .5) / 2 - .5], [0, f / 2, (self.full[1, 2] + .5) / 2 - .5], [0, 0, 1]])
        self.to_full = cv2.initUndistortRectifyMap(original, bent, None, self.full, (2 * WIDTH, 2 * HEIGHT), cv2.CV_16SC2)
        u, v = cv2.initUndistortRectifyMap(original, bent, None, self.small, (WIDTH, HEIGHT), cv2.CV_32FC1)
        self.label_u, self.label_v = np.rint(u).clip(0, 1919).astype(int), np.rint(v).clip(0, 1207).astype(int)

    def describe(self):
        k = self.small
        return dict(width=WIDTH, height=HEIGHT, fx=k[0, 0], fy=k[1, 1], cx=k[0, 2], cy=k[1, 2], fine=dict(**FINE, K=self.full.tolist()))

    def project(self, p):
        """p: x forward, y left, z up."""
        k = self.small
        return np.stack([k[0, 2] - k[0, 0] * p[:, 1] / p[:, 0], k[1, 2] - k[1, 1] * p[:, 2] / p[:, 0]], 1)


class Archive:
    """Files of a .tar on a server, by requests for parts of it."""

    def __init__(self, name):
        self.name, self.local = name, threading.local()

    def get(self, start, size):
        if not hasattr(self.local, 'session'):
            self.local.session = requests.Session()
        for k in range(8):
            try:
                r = self.local.session.get(URL + self.name, headers={'Range': f'bytes={start}-{start + size - 1}'}, timeout=90)
                r.raise_for_status()
                if len(r.content) == size:
                    return r.content
            except requests.RequestException as e:
                print('again:', type(e).__name__, flush=True)
            time.sleep(1 + 2 * k)
        raise IOError(f'{self.name} at {start}')

    def files(self, start, stop, end):
        """Name and content of every file whose entry begins in [start, stop)."""
        data, p = self.get(start, min(stop + OVERLAP, end) - start), 0
        while p < stop - start and data[p + 257:p + 262] != b'ustar':
            p += 512
        name, first = None, True
        while p < stop - start or name:
            head = data[p:p + 512]
            if head[257:262] != b'ustar':
                break
            size, q = int(head[124:136].strip(b'\0 ') or b'0', 8), p + 512
            if head[156:157] == b'L':                         # the next entry has a long name
                name = data[q:q + size].rstrip(b'\0').decode()
            else:
                short = head[:100].rstrip(b'\0')
                # The first entry may belong to a long name that lies in the block before; that block returns it.
                known = name or (None if first and len(short) == 100 else short.decode())
                name = None
                if known and head[156:157] == b'0' and not known.endswith('class_list.json'):
                    if q + size > len(data):
                        data += self.get(start + len(data), q + size - len(data))
                    yield known, data[q:q + size]
            first = False
            p = q + (size + 511) // 512 * 512


class Copy:
    def __init__(self, out, fine):
        self.out, self.fine = out, fine
        config = requests.get(URL + 'cams_lidars.json', timeout=60)
        config.raise_for_status()
        self.camera_ = Camera(config.json())
        # The list of classes is the first file of the archive.
        classes = list(json.loads(Archive(WITH_BOXES).get(1024, 1704)).items())
        self.table = np.full(1 << 24, 255, np.uint8)
        for k, (colour, _) in enumerate(classes):
            self.table[int(colour[1:], 16)] = k
        self.small_things = [k for k, (_, v) in enumerate(classes)
                             if v.startswith(('Traffic signal', 'Pedestrian', 'Bicycle', 'Signal corpus'))]
        self.has_small, self.time = {}, {}
        os.makedirs(out + '/exam', exist_ok=True)
        json.dump(classes, open(out + '/classes.json', 'w'), indent=0)
        json.dump(self.camera_.describe(), open(out + '/camera.json', 'w'))
        shutil.copy(HERE + '/a2d2.py', out)

    def folder(self, scene):
        return f'{self.out}/exam/{scene}' if scene in EXAM or scene == EXAM_LATER_HALF else f'{self.out}/{scene}'

    def label(self, scene, i, data):
        name = f'{self.folder(scene)}/{i:09d}.png'
        out = cv2.imread(name, cv2.IMREAD_GRAYSCALE) if os.path.exists(name) else None
        if out is None:
            image = cv2.imdecode(np.frombuffer(data, np.uint8), cv2.IMREAD_COLOR)
            s = image[self.camera_.label_v, self.camera_.label_u].astype(np.int32)
            out = self.table[s[..., 2] << 16 | s[..., 1] << 8 | s[..., 0]]
            cv2.imwrite(name, out, [cv2.IMWRITE_PNG_COMPRESSION, 6])
        self.has_small[scene, i] = bool(np.isin(out, self.small_things).sum() > 3)

    def camera(self, scene, i, data):
        name = f'{self.folder(scene)}/{i:09d}.jpg'
        if os.path.exists(name):
            return
        image = cv2.remap(cv2.imdecode(np.frombuffer(data, np.uint8), cv2.IMREAD_COLOR), *self.camera_.to_full, cv2.INTER_LINEAR)
        if scene not in EXAM and (self.has_small.get((scene, i), True) or i % 5 == 0):
            os.makedirs(f'{self.fine}/{scene}', exist_ok=True)
            x, y = FINE['x'], FINE['y']
            cv2.imwrite(f'{self.fine}/{scene}/{i:09d}.jpg', image[y:y + FINE['height'], x:x + FINE['width']], [cv2.IMWRITE_JPEG_QUALITY, 88])
        cv2.imwrite(name, cv2.resize(image, (WIDTH, HEIGHT), interpolation=cv2.INTER_AREA), [cv2.IMWRITE_JPEG_QUALITY, 90])

    def lidar(self, scene, i, data):
        name = f'{self.folder(scene)}/{i:09d}_lidar.npz'
        if os.path.exists(name):
            return
        p = np.load(io.BytesIO(data))['points'].astype(np.float32)
        p = p[p[:, 0] > 1]
        if not len(p):
            return
        uv = self.camera_.project(p)
        cell = (uv[:, 1] // 4).astype(int) * 1000 + (uv[:, 0] // 4).astype(int)
        order = np.argsort(p[:, 0])
        k = order[np.unique(cell[order], return_index=True)[1]]
        np.savez_compressed(name, xyz=np.rint(p[k] * [1, -1, 1] * 100).astype(np.int16), uv=np.rint(uv[k] * 8).astype(np.int16))

    def boxes(self, scene, i, data):
        with open(f'{self.folder(scene)}/{i:09d}_box.json', 'wb') as f:
            f.write(data)

    def road_users(self, path):
        out = []
        for b in json.load(open(path)).values():
            x, y, z = b['axis']
            t = b['rot_angle']
            cross = np.array([[0, -z, y], [z, 0, -x], [-y, x, 0]])
            r = np.cos(t) * np.eye(3) + np.sin(t) * cross + (1 - np.cos(t)) * np.outer(b['axis'], b['axis'])
            c, half = np.array(b['center'], float), np.array(b['size'], float) / 2
            corners = np.array([[i, j, k] for i in (-1, 1) for j in (-1, 1) for k in (-1, 1)]) * half @ r.T + c
            yaw, bearing = float(np.arctan2(-r[1, 0], r[0, 0])), float(np.arctan2(-c[1], c[0]))
            e = dict(cls=b['class'], centre=[round(float(c[0]), 3), round(float(-c[1]), 3), round(float(c[2]), 3)],
                     size=[round(2 * float(v), 3) for v in half], yaw=round(yaw, 4),
                     heading=round((yaw - bearing + np.pi) % (2 * np.pi) - np.pi, 4),
                     occlusion=b['occlusion'], truncation=round(float(b['truncation']), 3), box2d=b['2d_bbox'])
            if (corners[:, 0] > 0.3).all():
                uv = self.camera_.project(corners)
                e['box3d'] = [round(float(v), 1) for v in (*uv.min(0), *uv.max(0))]
            out.append(e)
        return out

    def index(self, scene):
        d, rows = self.folder(scene), []
        for name in sorted(n[:-4] for n in os.listdir(d) if n.endswith('.jpg')):
            box, lidar = f'{d}/{name}_box.json', f'{name}_lidar.npz'
            rows.append(dict(id=int(name), scene=scene, picture=name + '.jpg', label=name + '.png',
                             lidar=lidar if os.path.exists(f'{d}/{lidar}') else None, t_us=self.time.get((scene, int(name))),
                             boxes=self.road_users(box) if os.path.exists(box) else None))
        if scene == EXAM_LATER_HALF:
            early, rows = rows[:len(rows) // 2], rows[len(rows) // 2:]
            os.makedirs(f'{self.out}/{scene}', exist_ok=True)
            for r in early:
                for end in ('.jpg', '.png', '_lidar.npz', '_box.json'):
                    if os.path.exists(f'{d}/{r["id"]:09d}{end}'):
                        os.replace(f'{d}/{r["id"]:09d}{end}', f'{self.out}/{scene}/{r["id"]:09d}{end}')
            for r in rows:
                name = f'{self.fine}/{scene}/{r["id"]:09d}.jpg'
                if os.path.exists(name):
                    os.remove(name)
            json.dump(early, open(f'{self.out}/{scene}/index.json', 'w'))
        json.dump(rows, open(d + '/index.json', 'w'))
        print(scene, len(rows), 'frames', sum(len(r['boxes'] or []) for r in rows), 'boxes', flush=True)

    def fetch(self, archive, scene, places):
        share = SHARE.get(scene, 1.0) if archive.name == WITHOUT_BOXES else 1.0
        os.makedirs(self.folder(scene), exist_ok=True)

        def part(start, stop, end):
            for path, data in archive.files(start, stop, end):
                s, kind, name = path.split('/')[1:3] + [path.rsplit('/', 1)[1]]
                stem, ending = os.path.splitext(name)
                i = int(stem.rsplit('_', 1)[1])
                if s != scene or (i * 2654435761 % (1 << 32)) / (1 << 32) >= share:
                    continue
                if kind == 'camera' and ending == '.json':
                    self.time[s, i] = json.loads(data)['cam_tstamp']
                elif kind == 'label3D' and ending == '.json':
                    self.boxes(s, i, data)
                elif ending in ('.png', '.npz') and kind in ('camera', 'label', 'lidar'):
                    getattr(self, kind)(s, i, data)

        with ThreadPoolExecutor(8) as pool:
            for kind in ('label', 'label3D', 'lidar', 'camera'):              # labels first: they decide about FINE
                if kind in places:
                    a, b = places[kind]                       # known to about 1 MB
                    a = max(0, a - (1 << 20)) // 512 * 512
                    for job in [pool.submit(part, x, min(x + BLOCK, b), b + 1024) for x in range(a, b, BLOCK)]:
                        job.result()


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('out')
    p.add_argument('--fine', required=True)
    p.add_argument('--scenes', help='default: all of them')
    a = p.parse_args()
    cv2.setNumThreads(1)
    copy = Copy(a.out, a.fine)
    parts = {}                                                # one drive lies in both archives
    for name, scenes in json.load(open(HERE + '/a2d2_places.json')).items():
        for scene, places in scenes.items():
            parts.setdefault(scene, []).append((name, places))
    for scene, found in parts.items():
        if (not a.scenes or scene in a.scenes.split(',')) and not os.path.exists(copy.folder(scene) + '/index.json'):
            for name, places in found:
                copy.fetch(Archive(name), scene, places)
            copy.index(scene)


if __name__ == '__main__':
    main()
