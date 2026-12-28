"""Training scenes with town signs and look-alikes, drawn ones and real ones.

Drawn: boards on poles in the street pictures of scene.py, with the same light, dirt and camera errors.
Real:  parts of street pictures in which every town sign was marked by eye (see mine_boards.py).
"""
import math

import cv2
import numpy as np

from boards import ELSE, BoardShop
from scene import SceneMaker


class BoardLabel:
    """Centre, width and height of a board in pixels, class, 1 = neither good nor bad for the finder."""

    def __init__(self, x, y, w, h, cls, ignore=0):
        self.x, self.y, self.w, self.h, self.cls, self.ignore = x, y, w, h, cls, ignore

    def row(self):
        return [self.x, self.y, self.w, self.h, self.cls, self.ignore]


class BoardScenes(SceneMaker):
    """`holes`: real town signs in the backgrounds, as circles around them."""

    def __init__(self, svg_dir, font_dir, background_dirs, seed, holes=None, size=320):
        super().__init__(svg_dir, font_dir, background_dirs, seed, holes, size)
        self.boards = BoardShop(svg_dir, font_dir, seed + 2)
        self.palest = 0.6                                      # without colour nobody can tell the signs of other countries

    def place_board(self, scene, taken, labels, night):
        r, S = self.rng, self.size
        art = self.boards.town() if r.random() < 0.52 else self.boards.other()
        asp = art.rgba.shape[0] / art.rgba.shape[1]
        h = math.exp(r.uniform(math.log(9), math.log(78))) * (1.0 if art.kind != ELSE else min(2.2, max(0.6, art.tall / 0.65)))
        w = h / asp
        if w > 0.85 * S or h > 0.8 * S:
            k = min(0.85 * S / w, 0.8 * S / h)
            w, h = w * k, h * k
        if w < 11:
            return
        for _ in range(12):
            x, y = r.uniform(0.5 * w + 1, S - 0.5 * w - 1), r.uniform(0.5 * h + 1, max(0.5 * h + 2, S - 1.1 * h - 2))
            box = (x - 0.55 * w, y - 0.6 * h, x + 0.55 * w, y + 0.6 * h)
            if all(box[2] + 2 < b[0] or b[2] + 2 < box[0] or box[3] + 2 < b[1] or b[3] + 2 < box[1] for b in taken):
                break
        else:
            return
        taken.append(box)
        turn, roll = math.radians(min(48, abs(r.gauss(0, 17)))), math.radians(r.gauss(0, 2.0))
        c, s = math.cos(roll), math.sin(roll)
        basis = np.array([[c * math.cos(turn), -s], [s * math.cos(turn) + math.sin(turn) * r.uniform(-0.12, 0.12), c]]) * w * 2
        light = self.light(art, night)
        mean = scene.mean()
        if r.random() < 0.85:                                  # one or two poles
            wide = max(1, round(r.uniform(0.05, 0.11) * h * 2))
            grey = tuple(float(v) for v in np.array([1, 1, 1.02]) * r.uniform(60, 200) * light)
            for q in ((0.0,) if r.random() < 0.55 else (-0.33, 0.33)):
                top = 2 * x + q * basis[0, 0], 2 * y + q * basis[1, 0] - (h * r.uniform(0.6, 1.2) if r.random() < 0.6 else 0)
                end = 2 * S if r.random() < 0.8 else 2 * (y + h * r.uniform(0.6, 2.5))
                cv2.line(scene, (int(top[0]), int(top[1])), (int(top[0] - s * (end - top[1])), int(end)), grey, wide)
        veil = (mean, r.uniform(0, 0.3) if r.random() < 0.4 else 0.0)
        centre = np.array([x * 2, y * 2])
        self.paste(scene, art, centre, basis, light, veil)
        if r.random() < 0.3:                                   # something else on the same pole
            extra = self.shop.board() if r.random() < 0.5 else self.shop.limit() if r.random() < 0.7 else self.shop.plate('info')
            d = h * r.uniform(0.6, 1.0)
            up = -1 if r.random() < 0.4 else 1
            gap = 0.5 * h + 0.5 * d * extra.rgba.shape[0] / extra.rgba.shape[1] + h * r.uniform(0.02, 0.15)
            self.paste(scene, extra, centre + np.array([0, 2 * up * gap]), np.eye(2) * d * 2, light, veil)
        shown = abs(basis[0, 0]) / 2, h + abs(basis[1, 0]) / 2 * 0.2
        label = BoardLabel(x - 0.25, y - 0.25, shown[0], shown[1], art.kind)
        if r.random() < 0.12:
            self.cover_board(scene, label)
        labels.append(label)

    def cover_board(self, scene, l):
        """A branch or a post hides a small part."""
        r = self.rng
        H, W = scene.shape[:2]
        if r.random() < 0.35:
            x = 2 * (l.x + r.uniform(-0.6, 0.6) * l.w)
            cv2.line(scene, (int(x), int(2 * l.y - 2 * l.h)), (int(x + r.uniform(-0.3, 0.3) * l.h), int(2 * l.y + 2 * l.h)), (r.uniform(20, 120),) * 3, max(1, round(0.12 * l.h)))
            return
        mask = np.zeros((H, W), np.uint8)
        side = r.choice([-1, 1])
        for _ in range(r.randint(2, 7)):
            c = int(2 * (l.x + side * r.uniform(0.35, 0.6) * l.w)), int(2 * (l.y + r.uniform(-0.6, 0.6) * l.h))
            cv2.circle(mask, c, max(1, int(l.h * r.uniform(0.1, 0.45))), 255, -1)
        other = np.roll(scene, (r.randint(40, H - 40), r.randint(40, W - 40)), (0, 1))
        scene[mask > 0] = other[mask > 0]

    def make(self, signs=None):
        r, S = self.rng, self.size
        back, holes = self.back.crop(S, 2 * S)
        night = r.random() < 0.15
        scene = back.astype(np.float32)
        if night:
            scene *= r.uniform(0.05, 0.45)
        taken = [(x - d / 2, y - d / 2, x + d / 2, y + d / 2) for x, y, d in holes]
        labels = [BoardLabel(x, y, d, 0.65 * d, ELSE, 2) for x, y, d in holes]
        if r.random() < 0.35:                                  # usual signs, nothing to find
            for _ in range(r.randint(1, 3)):
                self.place(scene, taken, [], night)
        for _ in range(signs if signs is not None else r.choice([0, 1, 2, 3, 4, 5])):
            self.place_board(scene, taken, labels, night)
        picture = self.camera(scene, night)
        for l in labels:
            x0, y0 = max(0, int(l.x - l.w / 2)), max(0, int(l.y - l.h / 2))
            if not l.ignore and picture[y0:y0 + int(l.h), x0:x0 + int(l.w)].std() < 8:
                l.ignore = 1
        return picture, labels
