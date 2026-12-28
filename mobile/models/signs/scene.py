"""Training scenes: signs with poles and plates pasted into real street pictures.

A scene is a small RGB picture as the camera would deliver it, plus one label per round
sign. Everything is composed at twice the final size, then blurred and reduced, so that
small signs get the same soft edges as in a real picture.
"""
import glob
import math
import os
import random

import cv2
import numpy as np

from artwork import END_ALL, END_LIMIT, LIMIT, PLATES, VALUES, Shop

END, OTHER = len(VALUES), len(VALUES) + 1       # classes after the limits
CLASSES = len(VALUES) + 2
NO_PLATE_LABEL = -1


class Label:
    """Centre and diameter of a round sign in pixels, its class and the class of its plate."""

    def __init__(self, x, y, d, cls, plate, ignore):
        self.x, self.y, self.d, self.cls, self.plate, self.ignore = x, y, d, cls, plate, ignore

    def row(self):
        return [self.x, self.y, self.d, self.cls, self.plate, self.ignore]


def class_of(art):
    if art.kind == LIMIT:
        return VALUES.index(art.value)
    return END if art.kind in (END_LIMIT, END_ALL) else OTHER


class Backgrounds:
    """Street pictures. `holes` marks real round signs in them: {file name: [[x, y, d], ...]}."""

    def __init__(self, folders, rng, holes=None, keep=60):
        self.rng, self.holes, self.keep = rng, holes or {}, keep
        self.files = sorted(f for d in folders for f in glob.glob(os.path.join(d, '*.jpg')))
        self.cache = []

    def picture(self):
        if len(self.cache) < self.keep or self.rng.random() < 0.2:
            f = self.rng.choice(self.files)
            m = cv2.imread(f)
            if m is not None and min(m.shape[:2]) > 300:
                if len(self.cache) >= self.keep:
                    self.cache.pop(self.rng.randrange(self.keep))
                self.cache.append((cv2.cvtColor(m, cv2.COLOR_BGR2RGB), self.holes.get(os.path.basename(f), [])))
        return self.rng.choice(self.cache)

    def crop(self, size, out):
        """Random part, `size` pixels in the scene -> (picture of out x out, holes in scene pixels)."""
        r = self.rng
        m, holes = self.picture()
        h, w = m.shape[:2]
        s = min(round(size * r.uniform(0.7, 1.3)), h, w)
        x, y = r.randint(0, w - s), r.randint(0, h - s)
        if r.random() < 0.7:                                   # signs stand around and above the horizon
            y = r.randint(0, max(0, min(h - s, round(0.65 * h) - s // 2)))
        c = cv2.resize(m[y:y + s, x:x + s], (out, out), interpolation=cv2.INTER_AREA if s > out else cv2.INTER_LINEAR)
        k = size / s
        found = [((a - x) * k, (b - y) * k, d * k) for a, b, d in holes if -d < a - x < s + d and -d < b - y < s + d]
        if r.random() < 0.5:
            c, found = c[:, ::-1].copy(), [(size - a, b, d) for a, b, d in found]
        return c, found


class SceneMaker:
    def __init__(self, svg_dir, font_dir, background_dirs, seed, holes=None, size=256, lanes=0.2, measures=0.2, zones=0.08, ends=0.14):
        self.rng, self.np = random.Random(seed), np.random.default_rng(seed)
        self.shop = Shop(svg_dir, font_dir, seed + 1, lanes, measures, zones)
        self.back = Backgrounds(background_dirs, self.rng, holes)
        self.size, self.palest = size, 0.3                     # share of the colour that a pale camera leaves
        self.ends = ends                                       # share of the end signs
        self.noise = self.np.standard_normal((1024, 1024, 3), np.float32)

    # -- composition ---------------------------------------------------------------------
    def assembly(self):
        """What hangs on one pole, top to bottom: [(art, width in diameters, gap above)]."""
        r, shop = self.rng, self.shop
        k, limits = r.random(), 0.56 * (1 - self.ends) / 0.86
        main = shop.limit() if k < limits else shop.end() if k < limits + self.ends else shop.other()
        parts = [(main, 1.0 / main.disc[2], 0.0)]
        if main.led:
            return parts, NO_PLATE_LABEL
        if main.name == 'lanes':                               # twice as wide as a round sign, seldom with something below
            parts = [(main, r.uniform(1.5, 2.7), 0.0)]
            if r.random() < 0.8:
                return parts, NO_PLATE_LABEL
        if r.random() < 0.22:                                  # a second sign below, mostly "no overtaking"
            second = shop.other() if r.random() < 0.7 else shop.limit()
            parts.append((second, 1.0 / second.disc[2], r.uniform(0.0, 0.12)))
        elif r.random() < 0.08:
            parts.insert(0, (shop.board(), r.uniform(0.9, 1.3), 0.0))
            parts[1] = (main, 1.0 / main.disc[2], r.uniform(0.02, 0.12))
        plate = 0
        if main.name != 'zone' and r.random() < 0.5:           # a plate below the board of a zone would hang outside of the view: a guess helps nobody
            plate = r.choice([1, 1, 2, 2, 3, 3, 4, 4])
            kinds = [plate]
            if r.random() < 0.2:                               # two plates: the more special one counts
                kinds.insert(r.randint(0, 1), 4)
            for i, p in enumerate(kinds):
                a = shop.plate(PLATES[p])
                width = r.uniform(0.85, 1.1) * min(1.0, 1.5 * a.rgba.shape[1] / a.rgba.shape[0])
                parts.append((a, width, r.uniform(0.0, 0.14) if i == 0 else r.uniform(0.0, 0.06)))
        return parts, plate

    def light(self, art, night):
        """Brightness and tint of a surface."""
        r = self.rng
        if art.led:
            g = r.uniform(0.6, 1.5)
        elif night:                                            # in the full light of the car a sign is brighter than the camera can show
            g = r.uniform(0.25, 1.4) if r.random() < 0.8 else r.uniform(1.4, 3.0)
        else:
            g = r.choice([r.uniform(0.7, 1.12), r.uniform(0.7, 1.12), r.uniform(0.28, 0.7)])
        return np.array([g * r.uniform(0.9, 1.1), g, g * r.uniform(0.88, 1.14)], np.float32)

    def wear(self, rgb, alpha):
        """Shadow edge, dirt and fading on a sign of any size."""
        r = self.rng
        h, w = rgb.shape[:2]
        if r.random() < 0.25:                                  # shadow of a tree or bridge
            a, off, soft = r.uniform(0, 6.28), r.uniform(-0.35, 0.35), r.uniform(0.02, 0.3)
            yy, xx = np.mgrid[0:h, 0:w].astype(np.float32)
            edge = ((xx / w - 0.5) * math.cos(a) + (yy / h - 0.5) * math.sin(a) - off) / soft
            rgb = rgb * (1 - (1 - r.uniform(0.35, 0.8)) / (1 + np.exp(-4 * np.clip(edge, -8, 8))))[..., None]
        if r.random() < 0.2:                                   # dirt
            n = r.choice([3, 5, 9])
            spots = cv2.resize(self.np.random((n, n), np.float32), (w, h), interpolation=cv2.INTER_CUBIC)
            rgb = rgb * (1 - r.uniform(0.1, 0.5) * np.clip(spots * 2 - 0.8, 0, 1))[..., None]
        if r.random() < 0.15:                                  # faded paint
            grey = rgb.mean(2, keepdims=True)
            rgb = rgb + (grey * 0.6 + 80 * alpha - rgb) * r.uniform(0.1, 0.4)
        return rgb

    def paste(self, scene, art, centre, basis, light, veil):
        """`basis`: 2x2 matrix from picture widths of the art to scene pixels; `veil`: grey value, share."""
        area = math.sqrt(abs(np.linalg.det(basis))) * math.sqrt(art.rgba.shape[0] / art.rgba.shape[1])
        level = 0                                              # a direct warp of a large picture would skip pixels
        while level + 1 < len(art.levels) and art.levels[level + 1].shape[1] > 0.8 * area:
            level += 1
        src = art.levels[level]
        h, w = src.shape[:2]
        m = basis / w
        full = np.abs(m) @ np.array([w, h]) / 2 + 2
        x0, y0 = np.floor(centre - full).astype(int)
        x1, y1 = np.ceil(centre + full).astype(int)
        a = np.zeros((2, 3), np.float64)
        a[:, :2] = m
        a[:, 2] = centre - np.array([x0, y0]) - m @ np.array([(w - 1) / 2, (h - 1) / 2])
        out = cv2.warpAffine(src, a, (x1 - x0, y1 - y0), flags=cv2.INTER_LINEAR).astype(np.float32)
        H, W = scene.shape[:2]
        cx0, cy0, cx1, cy1 = max(0, x0), max(0, y0), min(W, x1), min(H, y1)
        if cx1 <= cx0 or cy1 <= cy0:
            return
        out = out[cy0 - y0:cy1 - y0, cx0 - x0:cx1 - x0]
        alpha = out[..., 3:] / 255
        part = scene[cy0:cy1, cx0:cx1]
        rgb = self.wear(out[..., :3], alpha) * light
        rgb = rgb + (veil[0] * alpha - rgb) * veil[1]
        scene[cy0:cy1, cx0:cx1] = part * (1 - alpha) + rgb

    def place(self, scene, taken, labels, night):
        """One pole at a free spot."""
        r, S = self.rng, self.size
        parts, plate = self.assembly()
        d = math.exp(r.uniform(math.log(9), math.log(70))) if r.random() < 0.95 else r.uniform(60, 100)
        heights = [w * a.rgba.shape[0] / a.rgba.shape[1] for a, w, _ in parts]
        total = sum(heights) + sum(g for _, _, g in parts)
        half = 0.5 * max(w for _, w, _ in parts)
        if total * d > S - 6:
            d = (S - 6) / total
        for _ in range(12):
            x, y = r.uniform(half * d + 2, S - half * d - 2), r.uniform(2, max(3, S - total * d - 2))
            box = (x - half * d, y, x + half * d, y + total * d)
            if all(box[2] + 3 < b[0] or b[2] + 3 < box[0] or box[3] + 3 < b[1] or b[3] + 3 < box[1] for b in taken):
                break
        else:
            return
        taken.append(box)
        turn, roll = math.radians(r.gauss(0, 14)), math.radians(r.gauss(0, 2.5))
        c, s = math.cos(roll), math.sin(roll)
        basis = np.array([[c * math.cos(turn), -s], [s * math.cos(turn), c]]) * d * 2
        light = self.light(parts[0][0], night)
        mean = scene.mean()
        if r.random() < 0.85 and not parts[0][0].led:          # pole
            wide = max(1, round(r.uniform(0.06, 0.13) * d * 2))
            g = np.array([1, 1, 1.02]) * (r.uniform(60, 190) if r.random() < 0.7 else r.uniform(10, 60)) * light       # dark ones in front of a bright sky
            top = (int(2 * x), int(2 * (y + 0.1 * d)))
            end = S * 2 if r.random() < 0.8 else int(2 * (y + total * d))
            cv2.line(scene, top, (int(2 * x - s * (end - top[1])), end), tuple(float(v) for v in g), wide)
        veil = (mean, r.uniform(0, 0.3) if r.random() < 0.4 else 0.0)      # haze
        down, new = 0.0, []
        for i, (art, width, gap) in enumerate(parts):
            hgt = heights[i]
            mid = down + gap + hgt / 2
            down += gap + hgt
            centre = np.array([x * 2, y * 2]) + basis @ np.array([0, mid])
            own = light * r.uniform(0.92, 1.08)
            self.paste(scene, art, centre, basis * width, own, veil)
            if art.name == 'plate' or art.name.startswith('Zusatz') or 'board' in art.name or art.disc is None:
                continue
            cls, asp = class_of(art), art.rgba.shape[0] / art.rgba.shape[1]
            below = plate if i + 1 < len(parts) and parts[i + 1][0].name.startswith(('plate', 'Zusatz')) else art.below
            if art.led or art.name == 'lanes':
                below = None
            for *q, plate_there in [(*art.disc, below)] + art.spots:   # other boards are no signs for the finder, and the reader has to know them
                mx, my = centre + basis @ np.array([q[0] - 0.5, q[1] - 0.5 * asp]) * width
                new.append(Label(mx / 2 - 0.25, my / 2 - 0.25, d * q[2] * width, cls, NO_PLATE_LABEL if plate_there is None else plate_there, art.ignore or art.name == 'lanes'))
            if art.led and r.random() < 0.6:                   # glow
                self.glow(scene, mx, my, d * width, r.uniform(0.1, 0.5))
        for l in new:
            if r.random() < (0.10 if l.cls < OTHER else 0.3):
                self.cover(scene, l)
        labels += new

    def glow(self, scene, x, y, d, amount):
        R = int(d * 2)
        H, W = scene.shape[:2]
        x0, y0, x1, y1 = max(0, int(x) - R), max(0, int(y) - R), min(W, int(x) + R), min(H, int(y) + R)
        part = scene[y0:y1, x0:x1]
        small = cv2.resize(np.clip(part - 120, 0, None), (24, 24), interpolation=cv2.INTER_AREA)
        soft = cv2.resize(cv2.GaussianBlur(small, (0, 0), 1.6), (x1 - x0, y1 - y0), interpolation=cv2.INTER_LINEAR)
        scene[y0:y1, x0:x1] = part + amount * soft

    def cover(self, scene, l):
        """A branch, a post or another car hides up to a quarter of the sign, or half of one that is no limit. If that
        half has the unit of a weight in it, only the place of the number shows that it is no speed."""
        r = self.rng
        H, W = scene.shape[:2]
        R = l.d                                                # radius in scene pixels (twice the size)
        a = r.uniform(0, 6.28)
        other = np.roll(scene, (r.randint(40, H - 40), r.randint(40, W - 40)), (0, 1))
        if r.random() < (0.4 if l.cls < OTHER else 0.7):       # a straight edge
            free = R * (1 - 2 * r.uniform(0.08, 0.25 if l.cls < OTHER else 0.5))
            x, y = 2 * l.x, 2 * l.y
            x0, y0, x1, y1 = r.choice([(x + free, y - R, x + R, y + R)] * 3 + [(x - R, y - R, x - free, y + R), (x - R, y + free, x + R, y + R)])
            part = np.s_[max(0, int(y0)):max(0, int(y1) + 2), max(0, int(x0)):max(0, int(x1) + 2)]
            scene[part] = other[part]
            return
        if r.random() < 0.3:                                   # thin line across
            q = r.uniform(-0.6, 0.6) * R
            n, t = np.array([math.cos(a), math.sin(a)]), np.array([-math.sin(a), math.cos(a)])
            c = np.array([2 * l.x, 2 * l.y]) + q * n
            p0, p1 = c - 1.5 * R * t, c + 1.5 * R * t
            cv2.line(scene, tuple(int(v) for v in p0), tuple(int(v) for v in p1), (r.uniform(10, 90),) * 3, max(1, round(0.08 * R)))
            return
        mask = np.zeros((H, W), np.uint8)
        for _ in range(r.randint(1, 6)):
            b = a + r.gauss(0, 0.4)
            c = (int(2 * l.x + 1.05 * R * math.cos(b)), int(2 * l.y + 1.05 * R * math.sin(b)))
            cv2.circle(mask, c, max(1, int(R * r.uniform(0.1, 0.4))), 255, -1)
        scene[mask > 0] = other[mask > 0]

    def grain(self, channels):
        q = self.noise.shape[0] - self.size
        y, x = self.rng.randint(0, q), self.rng.randint(0, q)
        k = self.rng.randint(0, 3 - channels) if channels < 3 else 0
        return self.noise[y:y + self.size, x:x + self.size, k:k + channels]

    # -- camera --------------------------------------------------------------------------
    def camera(self, m, night):
        """Optics, sensor and picture processing of a phone; m is twice the final size."""
        r, S = self.rng, self.size
        if r.random() < 0.08:                                  # drops on the windscreen
            soft = cv2.GaussianBlur(m, (0, 0), r.uniform(3, 7))
            for _ in range(r.randint(1, 6)):
                c, q = (r.randint(0, 2 * S), r.randint(0, 2 * S)), r.randint(8, 50)
                x0, y0, x1, y1 = max(0, c[0] - q), max(0, c[1] - q), min(2 * S, c[0] + q), min(2 * S, c[1] + q)
                yy, xx = np.mgrid[y0:y1, x0:x1]
                w = np.clip(1.4 - np.hypot(xx - c[0], yy - c[1]) / q * 1.4, 0, 1)[..., None].astype(np.float32)
                m[y0:y1, x0:x1] += (soft[y0:y1, x0:x1] - m[y0:y1, x0:x1]) * w
        m = cv2.GaussianBlur(m, (0, 0), 0.35 + r.expovariate(1.1) if r.random() < 0.8 else r.uniform(1.5, 3.2))
        if r.random() < 0.25:                                  # motion
            n, a = r.uniform(2, 11), r.gauss(0, 0.6) if r.random() < 0.7 else r.uniform(0, 3.14)
            q = int(n) // 2 + 1
            k = np.zeros((2 * q + 1, 2 * q + 1), np.float32)
            for t in np.linspace(-0.5, 0.5, 25):
                k[int(round(q + t * (n - 1) * math.sin(a))), int(round(q + t * (n - 1) * math.cos(a)))] += 1
            m = cv2.filter2D(m, -1, k / k.sum())
        m = cv2.resize(m, (S, S), interpolation=cv2.INTER_AREA)
        if r.random() < 0.35:                                  # light on the windscreen
            m = m + (r.uniform(120, 235) - m) * r.uniform(0.02, 0.3)
        noise = r.uniform(0, 5) if not night else r.uniform(3, 16)
        n = self.grain(1) * noise + self.grain(3) * noise * r.uniform(0, 0.7)
        if r.random() < 0.5:
            n = cv2.GaussianBlur(n, (0, 0), r.uniform(0.4, 1.0))
        m = m + n
        if r.random() < 0.6:                                   # sharpening
            m = m + (m - cv2.GaussianBlur(m, (0, 0), r.uniform(0.7, 1.6))) * r.uniform(0.2, 1.4)
        m = np.clip(m, 0, 255) / 255
        m = np.power(m, r.uniform(0.75, 1.35)) * 255
        mean = m.mean()
        m = np.clip((m - mean) * r.uniform(0.75, 1.25) + mean * r.uniform(0.85, 1.15), 0, 255)
        if r.random() < 0.25:
            grey = m.mean(2, keepdims=True)
            m = grey + (m - grey) * r.uniform(self.palest, 1.4)
        return np.clip(m, 0, 255).astype(np.uint8)

    def make(self, signs=None):
        """-> (RGB picture, list of Label). Real signs of the background come back as `ignore`."""
        r, S = self.rng, self.size
        back, holes = self.back.crop(S, 2 * S)
        night = r.random() < 0.15
        scene = back.astype(np.float32)
        if night:
            scene *= r.uniform(0.05, 0.45)
        taken = [(x - d / 2, y - d / 2, x + d / 2, y + d / 2) for x, y, d in holes]
        labels = [Label(x, y, d, OTHER, NO_PLATE_LABEL, 2) for x, y, d in holes]
        n = signs if signs is not None else r.choice([0, 1, 2, 3, 4, 5, 6, 7])
        for _ in range(n):
            self.place(scene, taken, labels, night)
        picture = self.camera(scene, night)
        for l in labels:                                       # nobody could see this one
            x0, y0, q = max(0, int(l.x - l.d / 2)), max(0, int(l.y - l.d / 2)), int(l.d)
            if not l.ignore and picture[y0:y0 + q, x0:x0 + q].std() < 9:
                l.ignore = 1
        return picture, labels

    def jpeg(self, picture):
        q = self.rng.randint(88, 97) if self.rng.random() < 0.5 else self.rng.randint(45, 88)
        return cv2.imencode('.jpg', picture[..., ::-1], [cv2.IMWRITE_JPEG_QUALITY, q])[1]
