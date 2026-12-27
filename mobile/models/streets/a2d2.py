"""Reads the reduced copy of A2D2 made by fetch_a2d2.py, which puts this file beside the data.

A2D2: Audi Autonomous Driving Dataset, Audi AG 2020, CC BY-ND 4.0. It must be named, and neither pictures nor changed
copies of it may be passed on.
"""
import json
import os

import cv2
import numpy as np

ROOT = os.path.dirname(os.path.abspath(__file__)) + '/'
CAMERA = json.load(open(ROOT + 'camera.json'))
CLASSES = [v for _, v in json.load(open(ROOT + 'classes.json'))]
SURFACE = ('ROAD MARKING CROSSING SIDEWALK PARKING GREEN TREE BUILDING BARRIER POLE TRAFFIC_LIGHT SIGN MOVING SKY OTHER '
           'LAMP').split()

KIND = {
    'Traffic signal': 'TRAFFIC_LIGHT',       # the side with the lamps
    'Signal corpus': 'LAMP',                 # heads of street lamps; also backs and sides of traffic lights, see surface()
    'Traffic sign': 'SIGN', 'Irrelevant signs': 'SIGN', 'Electronic traffic': 'SIGN',
    'Sidebars': 'POLE', 'Poles': 'POLE',     # Sidebars: the white posts beside country roads
    'Speed bumper': 'ROAD', 'RD restricted area': 'ROAD', 'Drivable cobblestone': 'ROAD', 'RD normal street': 'ROAD',
    'Slow drive area': 'PARKING', 'Parking area': 'PARKING',                                    # yards, ways on private ground
    'Curbstone': 'SIDEWALK', 'Sidewalk': 'SIDEWALK', 'Non-drivable street': 'SIDEWALK',         # kerbs and paved islands
    'Solid line': 'MARKING', 'Dashed line': 'MARKING', 'Painted driv. instr.': 'MARKING', 'Zebra crossing': 'CROSSING',
    'Road blocks': 'BARRIER', 'Grid structure': 'BARRIER', 'Traffic guide obj.': 'BARRIER',     # guard rails, fences, cones
    'Nature object': 'TREE',                 # grass as well: split with nature()
    'Buildings': 'BUILDING', 'Sky': 'SKY',
    **dict.fromkeys(('Car', 'Bicycle', 'Pedestrian', 'Truck', 'Small vehicles', 'Utility vehicle', 'Tractor', 'Animals'), 'MOVING'),
}
TABLE = np.full(256, SURFACE.index('OTHER'), np.uint8)
for j, v in enumerate(CLASSES):
    TABLE[j] = SURFACE.index(KIND.get(v.rstrip(' 1234'), 'OTHER'))
NATURE, CORPUS, LIGHT = CLASSES.index('Nature object'), CLASSES.index('Signal corpus'), SURFACE.index('TRAFFIC_LIGHT')


def scenes():
    return sorted(s for s in os.listdir(ROOT) if s.startswith('20') and os.path.exists(f'{ROOT}{s}/index.json'))


def frames(scene):
    return json.load(open(f'{ROOT}{scene}/index.json'))


def picture(f):
    return cv2.imread(f'{ROOT}{f["scene"]}/{f["picture"]}')


def raw_label(f):
    """Numbers into CLASSES."""
    return cv2.imread(f'{ROOT}{f["scene"]}/{f["label"]}', cv2.IMREAD_GRAYSCALE)


def points(f):
    """Lidar: xyz [m] (x forward, y right, z up, from the lens, along the axes of the camera) and uv [px]."""
    z = np.load(f'{ROOT}{f["scene"]}/{f["lidar"]}')
    return z['xyz'] / 100.0, z['uv'] / 8.0


def surface(f, split_nature=True):
    """Label as numbers of SURFACE. Grass or tree is decided by the height of the nearest lidar point above the road."""
    raw = raw_label(f)
    s = TABLE[raw]
    if split_nature and f.get('lidar'):
        m = raw == NATURE
        if m.any():
            s[m & (nature(f) == 1)] = SURFACE.index('GREEN')
    corpus = (raw == CORPUS).astype(np.uint8)
    if corpus.any() and (s == LIGHT).any():  # next to a traffic light it is the back or side of another one
        near = cv2.dilate((s == LIGHT).astype(np.uint8), np.ones((31, 31), np.uint8))
        n, part = cv2.connectedComponents(corpus)
        for k in range(1, n):
            if near[part == k].any():
                s[part == k] = LIGHT
    return s


def ground(f):
    """Plane of the road below the lens: height z = a + b x + c y, from lidar on road pixels."""
    xyz, uv = points(f)
    raw = raw_label(f)
    u = np.rint(uv[:, 0]).astype(int).clip(0, raw.shape[1] - 1)
    v = np.rint(uv[:, 1]).astype(int).clip(0, raw.shape[0] - 1)
    p = xyz[np.isin(TABLE[raw[v, u]], [0, 1, 2]) & (xyz[:, 0] < 45) & (xyz[:, 2] < -0.8)]
    if len(p) < 50:
        return np.array([-1.65, 0, 0])
    a, keep = np.c_[np.ones(len(p)), p[:, :2]], np.ones(len(p), bool)
    for _ in range(4):
        g = np.linalg.lstsq(a[keep], p[keep, 2], rcond=None)[0]
        e = np.abs(p[:, 2] - a @ g)
        keep = e < max(0.08, 1.5 * np.median(e))
    return g


def nature(f, limit=0.5):
    """0 = not known, 1 = low (grass, earth), 2 = high (bush, tree); spread from the lidar points a few pixels around."""
    xyz, uv = points(f)
    g = ground(f)
    high = xyz[:, 2] - g[0] - g[1] * xyz[:, 0] - g[2] * xyz[:, 1]
    h, w = CAMERA['height'], CAMERA['width']
    u, v = np.rint(uv[:, 0]).astype(int), np.rint(uv[:, 1]).astype(int)
    ok = (u >= 0) & (v >= 0) & (u < w) & (v < h) & (xyz[:, 0] < 70)
    limit = limit + 0.01 * xyz[:, 0]         # the ground rises and falls
    seed = np.zeros((h, w), np.uint8)
    seed[v[ok], u[ok]] = np.where(high[ok] < limit[ok], 1, 2)
    d, nearest = cv2.distanceTransformWithLabels((seed == 0).astype(np.uint8), cv2.DIST_L2, 5, labelType=cv2.DIST_LABEL_PIXEL)
    of = np.zeros(nearest.max() + 1, np.uint8)
    of[nearest[seed > 0]] = seed[seed > 0]
    out = of[nearest]
    out[d > 9] = 0
    return out
