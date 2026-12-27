"""Pictures and labels for the scene network: reading, meaning of the labels, artificial changes.

A label may leave open which of several surfaces a pixel shows (comma10k knows only five kinds, A2D2 does not tell
grass from trees). Such a code stands for a set of surfaces; the training only asks that the network chooses one of them.
A number behind a surface makes it the less likely choice. Without it nothing holds the network back from calling every
road of comma10k a car park: both are allowed, and what it chooses once it chooses more and more.
"""
import glob
import json
import os
import sys

import cv2
import numpy as np

from scene_net import FAR_FOCAL, SURFACES

S = {name: k for k, name in enumerate(SURFACES)}
GRASS_OR_TREE, HATCHED, C_ROAD, C_LINE, C_UNDRIVABLE, C_MOVABLE, C_OWN, GRID = range(16, 24)
NOTHING = 255
SETS = {
    GRASS_OR_TREE: 'GREEN TREE',
    HATCHED: 'ROAD MARKING',
    C_ROAD: 'ROAD MARKING:.1 CROSSING:.1 PARKING:.1',
    C_LINE: 'MARKING',
    C_UNDRIVABLE: 'SIDEWALK GREEN TREE BUILDING BARRIER POLE TRAFFIC_LIGHT SIGN SKY OTHER LAMP',
    C_MOVABLE: 'MOVING',
    C_OWN: 'OTHER',
    GRID: 'BARRIER OTHER',
}
TABLE = np.zeros((256, len(SURFACES)), np.float32)            # [code, surface] = how likely, 0 = not allowed
for k in range(len(SURFACES)):
    TABLE[k, k] = 1
for k, names in SETS.items():
    for n in names.split():
        n, _, likely = n.partition(':')
        TABLE[k, S[n]] = float(likely or 1)

# Thin things win a cell from a quarter of its area on, in this order; they would vanish by majority.
PRIORITY = np.zeros(256, np.uint8)
for p, n in enumerate(('MARKING', 'CROSSING', 'POLE', 'SIGN', 'LAMP', 'TRAFFIC_LIGHT'), 1):
    PRIORITY[S[n]] = p
PRIORITY[C_LINE] = 1

F_A2D2, F_COMMA = 843.7, 910 * 960 / 1164                     # focal lengths of the stored pictures, 960 wide


def a2d2_codes(a2d2, frame):
    """Surface codes of one A2D2 frame; `a2d2` is the loader module of the reduced copy."""
    raw = a2d2.raw_label(frame)
    out = a2d2.surface(frame, split_nature=False)
    out[raw == a2d2.CLASSES.index('RD restricted area')] = HATCHED
    nature = raw == a2d2.NATURE
    out[nature] = GRASS_OR_TREE
    rows = np.arange(raw.shape[0])[:, None]
    slope = 0.0
    if frame['lidar']:
        near = a2d2.nature(frame)
        out[nature & (near == 1)] = S['GREEN']
        out[nature & (near == 2)] = S['TREE']
        slope = a2d2.ground(frame)[1]
    # The lidar does not look up: what stands clearly above the horizon is no grass.
    horizon = a2d2.CAMERA['cy'] - a2d2.CAMERA['fy'] * slope
    out[(out == GRASS_OR_TREE) & (rows < horizon - 30)] = S['TREE']
    # Fences and pylons of power lines are one class. A wall across the field where a pylon stands would be wrong.
    grid = (raw == a2d2.CLASSES.index('Grid structure')).astype(np.uint8)
    if grid.any():
        _, part, places, _ = cv2.connectedComponentsWithStats(grid, connectivity=8)
        for k in np.nonzero(places[:, cv2.CC_STAT_TOP] < horizon - 120)[0]:
            if k:
                out[part == k] = GRID
        out[(grid > 0) & (rows < horizon - 80)] = S['OTHER']
    return out


class Street:
    """All pictures of the finished scenes; codes are worked out once and kept in `cache`."""

    def __init__(self, a2d2_folder, cache, scenes=None, without=()):
        sys.path.insert(0, a2d2_folder)
        import a2d2
        self.a2d2, self.cache = a2d2, cache
        self.frames = [f for s in a2d2.scenes() if (scenes is None or s in scenes) and s not in without
                       for f in a2d2.frames(s) if os.path.exists(f'{a2d2.ROOT}{s}/{f["label"]}')]

    def __len__(self):
        return len(self.frames)

    def get(self, i):
        f = self.frames[i]
        name = f'{self.cache}/{f["scene"]}/{f["id"]:09d}.png'
        codes = cv2.imread(name, cv2.IMREAD_GRAYSCALE) if os.path.exists(name) else None
        if codes is None:
            os.makedirs(os.path.dirname(name), exist_ok=True)
            codes = a2d2_codes(self.a2d2, f)
            cv2.imwrite(name, codes)
        far = None
        if f['lidar']:
            xyz, uv = self.a2d2.points(f)
            far = np.c_[uv, xyz[:, 0]][(xyz[:, 0] > 2) & (xyz[:, 0] < 90)].astype(np.float32)
        return self.a2d2.picture(f), codes, F_A2D2, self.a2d2.CAMERA['cy'], far


class Comma10k:
    """Reduced copy: <n>.jpg 960 wide, <n>.png with 0 road, 1 lane line, 2 undrivable, 3 movable, 4 own car."""

    def __init__(self, folder, check=False):
        names = sorted(glob.glob(folder + '/*.png'))
        self.names = [n for n in names if n[:-4].endswith('9') == check]
        self.codes = np.full(256, NOTHING, np.uint8)
        self.codes[:5] = [C_ROAD, C_LINE, C_UNDRIVABLE, C_MOVABLE, C_OWN]

    def __len__(self):
        return len(self.names)

    def get(self, i):
        n = self.names[i]
        picture = cv2.imread(n[:-4] + '.jpg')
        return picture, self.codes[cv2.imread(n, cv2.IMREAD_GRAYSCALE)], F_COMMA, picture.shape[0] * 0.47, None


def view(picture, codes, focal, horizon, width, height, new_focal, u, v, roll):
    """The part of a picture a camera with `new_focal` would show; (u, v) = where the middle of the horizon goes.
    Third result: matrix [2, 3] from pixels of the stored picture to pixels of the view."""
    s = new_focal / focal
    small, scale = picture, 1.0
    if s < 0.8:                                               # reduce first, or thin things fall between the samples
        scale = s * 1.15
        small = cv2.resize(picture, None, fx=scale, fy=scale, interpolation=cv2.INTER_AREA)
    c, n = np.cos(roll), np.sin(roll)

    def matrix(q, k):
        """Turns by roll and scales by q around the horizon; k = size of the source against the stored picture."""
        x0, y0 = (picture.shape[1] - 1) / 2 * k, horizon * k
        return np.float32([[q * c, -q * n, u - q * (c * x0 - n * y0)], [q * n, q * c, v - q * (n * x0 + c * y0)]])

    image = cv2.warpAffine(small, matrix(s / scale, scale), (width, height), flags=cv2.INTER_LINEAR, borderValue=(114, 114, 114))
    place = matrix(s, 1.0)
    m = place.copy()
    m[:] = m / 2                                              # labels: two samples per cell and direction
    m[:, 2] -= 0.25
    label = cv2.warpAffine(codes, m, (width // 2, height // 2), flags=cv2.INTER_NEAREST, borderValue=NOTHING)
    return image, label, place


def distances(far, place, width, height, new_focal, flip=False):
    """Field [H/4, W/4] with ln(distance * FAR_FOCAL / focal length) of the nearest lidar point in the cell, 0 = none."""
    out = np.zeros((height // 4, width // 4), np.float32)
    if far is None:
        return out
    u, v = place @ np.stack([far[:, 0], far[:, 1], np.ones(len(far))])
    if flip:
        u = width - 1 - u
    c, r = np.floor((u + .5) / 4).astype(int), np.floor((v + .5) / 4).astype(int)
    ok = (c >= 0) & (r >= 0) & (c < width // 4) & (r < height // 4)
    order = np.nonzero(ok)[0][np.argsort(-far[ok, 2])]        # the nearest one is written last
    out[r[order], c[order]] = np.log(far[order, 2] * FAR_FOCAL / new_focal)
    return out


def cells(label, pick):
    """Four samples per cell to one: the thin thing if there is one, else sample `pick`."""
    q = np.stack([label[::2, ::2], label[::2, 1::2], label[1::2, ::2], label[1::2, 1::2]])
    p = PRIORITY[q]
    best = p.argmax(0)
    out = q[pick]
    thin = p.max(0) > 0
    out[thin] = np.take_along_axis(q, best[None], 0)[0][thin]
    return out


ROADWAY = np.zeros(256, np.uint8)
ROADWAY[[S['ROAD'], S['MARKING'], S['CROSSING'], HATCHED, C_ROAD, C_LINE]] = 1
BESIDE = np.zeros(256, np.uint8)
BESIDE[[S['SIDEWALK'], S['PARKING'], S['GREEN'], S['TREE'], S['BARRIER'], S['BUILDING'], GRASS_OR_TREE, C_UNDRIVABLE]] = 1


def road_border(label):
    """Cells at the edge of the road, 1 cell to each side."""
    k = np.ones((3, 3), np.uint8)
    road, beside = ROADWAY[label], BESIDE[label]
    return ((cv2.dilate(road, k) & beside) | (cv2.dilate(beside, k) & road)).astype(bool)


def disturb(rng, x, codes):
    """Light, weather, camera and windscreen. x: BGR 0..255 as float32. Without `codes` colours keep their meaning."""
    h, w = x.shape[:2]
    dark = rng.random() < 0.25
    if rng.random() < 0.8:                                    # white balance, exposure, contrast, colourfulness
        x = x * rng.uniform(0.85, 1.18, 3).astype(np.float32)
        x = (x - 128) * rng.uniform(0.6, 1.4) + 128 + rng.uniform(-30, 30)
        grey = x.mean(2, keepdims=True)
        x = grey + (x - grey) * rng.uniform(0.6 if codes is None else 0.2, 1.6)
    x = np.clip(x, 0, 255)
    if dark:                                                  # dusk: little light, coloured, noisy
        x = 255 * (x / 255) ** rng.uniform(1.2, 2.6) * rng.uniform(0.25, 0.8) * rng.uniform(0.75, 1.0, 3).astype(np.float32)
    elif rng.random() < 0.5:
        x = 255 * (x / 255) ** rng.uniform(0.6, 1.7)
    if rng.random() < 0.3:                                    # haze and stray light in the windscreen, stronger at one side
        a, b = rng.uniform(-1, 1, 2)
        veil = np.clip(0.5 + a * np.linspace(-1, 1, w)[None] + b * np.linspace(-1, 1, h)[:, None], 0, 1) * rng.uniform(0.1, 0.5)
        x = x + (rng.uniform(140, 255) - x) * veil[..., None].astype(np.float32)
    if rng.random() < 0.15:                                   # drops and dirt
        spots = np.zeros((h // 4, w // 4), np.float32)
        for _ in range(rng.integers(3, 25)):
            cv2.circle(spots, (int(rng.integers(w // 4)), int(rng.integers(h // 4))), int(rng.integers(1, 7)), 1.0, -1)
        spots = cv2.resize(cv2.GaussianBlur(spots, (0, 0), 1.2), (w, h))[..., None]
        x = x + (cv2.GaussianBlur(x, (0, 0), 6) * rng.uniform(0.7, 1.2) - x) * spots
    r = rng.random()
    if r < 0.2:
        x = cv2.GaussianBlur(x, (0, 0), rng.uniform(0.4, 1.3))
    elif r < 0.3:                                             # shake
        n = int(rng.integers(3, 8))
        k = np.zeros((n, n), np.float32)
        a = rng.uniform(0, np.pi)
        cv2.line(k, *[tuple(int(round(n / 2 - .5 + s * n / 2 * v)) for v in (np.cos(a), np.sin(a))) for s in (-1, 1)], 1.0)
        x = cv2.filter2D(x, -1, k / max(k.sum(), 1))
    if codes is not None and rng.random() < 0.2:              # bonnet or dashboard at the lower edge
        top = h * rng.uniform(0.78, 0.98)
        xs = np.linspace(0, w, 12)
        ys = top + (xs / w - rng.uniform(0.2, 0.8)) ** 2 * rng.uniform(-40, 120)
        mask = np.zeros((h, w), np.uint8)
        cv2.fillPoly(mask, [np.int32(np.r_[np.c_[xs, ys], [[w, h], [0, h]]])], 1)
        shade = rng.uniform(0, 110, 3) * np.linspace(rng.uniform(0.6, 1.4), rng.uniform(0.6, 1.4), h)[:, None]
        x = np.where(mask[..., None] > 0, (0.9 * shade[:, None] + 0.1 * x).astype(np.float32), x)
        codes[cv2.resize(mask, (codes.shape[1], codes.shape[0]), interpolation=cv2.INTER_NEAREST) > 0] = S['OTHER']
    if rng.random() < 0.7:
        noise = np.empty((h, w, 3), np.float32)
        cv2.randn(noise, (0, 0, 0), (float(rng.uniform(1, 14 if dark else 7)),) * 3)     # one number would mean blue only
        x = x + noise
    x = np.clip(x, 0, 255)
    if dark and rng.random() < 0.6 or rng.random() < 0.05:    # the app brightens dark pictures before it looks
        x = 255 * (x / 255) ** rng.uniform(0.5, 0.9)
    if rng.random() < 0.3:
        x = cv2.imdecode(cv2.imencode('.jpg', x.astype(np.uint8), [cv2.IMWRITE_JPEG_QUALITY, int(rng.integers(35, 90))])[1], 1)
    return x


def sample(rng, item, width=640, height=384):
    """One changed picture [3, H, W] with codes, border and distances [H/4, W/4]."""
    picture, codes, focal, horizon, far = item
    new_focal = np.exp(rng.uniform(np.log(385), np.log(900)))
    room = max(0.0, picture.shape[1] * new_focal / focal - width) / 2
    image, label, place = view(picture, codes, focal, horizon, width, height, new_focal,
                               width / 2 + rng.uniform(-1, 1) * (room + 30), height * rng.uniform(0.32, 0.62), rng.normal(0, 0.025))
    flip = rng.random() < 0.5
    far = distances(far, place, width, height, new_focal, flip)
    if flip:
        image, label = image[:, ::-1].copy(), label[:, ::-1].copy()
    image = disturb(rng, image.astype(np.float32), label)
    label = cells(label, rng.integers(4))
    return np.ascontiguousarray(image, np.float32).transpose(2, 0, 1), label, road_border(label), far


def fixed(item, width=640, height=384, new_focal=500.0, middle=0.45):
    """The unchanged view used for measuring: what the app sees with a usual phone."""
    picture, codes, focal, horizon, far = item
    image, label, place = view(picture, codes, focal, horizon, width, height, new_focal, width / 2, height * middle, 0.0)
    return image.astype(np.float32).transpose(2, 0, 1), cells(label, 0), distances(far, place, width, height, new_focal)
