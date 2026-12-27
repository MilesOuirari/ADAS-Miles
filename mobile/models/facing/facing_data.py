"""Cut-outs of road users with their direction and size.

usage: facing_data.py A2D2_FOLDER FINE_FOLDER OUT.npz        makes the collection once; the training loads it into memory
"""
import os
import sys

import cv2
import numpy as np

from facing_net import ROOM, SIDE

sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'users'))
from users_data import GROUP, scene_data  # noqa: E402

KEPT = 1.7                                                    # side of the stored cut-out / longer side of the box
LARGEST = 208                                                 # stored pixels


def collect(a2d2_folder, fine, out):
    sys.path.insert(0, a2d2_folder)
    import a2d2
    w, h, part = a2d2.CAMERA['width'], a2d2.CAMERA['height'], a2d2.CAMERA['fine']
    pictures, rows, scenes = [], [], a2d2.scenes()
    for number, scene in enumerate(scenes):
        for f in a2d2.frames(scene):
            seen = [b for b in f['boxes'] or [] if b['cls'] in GROUP and 'box3d' in b and b['occlusion'] <= 1]
            if not seen:
                continue
            normal, sharp = a2d2.picture(f), None
            name = f'{fine}/{scene}/{f["id"]:09d}.jpg'
            if os.path.exists(name):
                sharp = cv2.imread(name)
            for b in seen:
                x0, y0, x1, y1 = b['box3d']
                box = np.array([max(x0, 0), max(y0, 0), min(x1, w), min(y1, h)])
                bw, bh = box[2] - box[0], box[3] - box[1]
                if bh < 9 or bw < 4 or bw * bh < 0.35 * (x1 - x0) * (y1 - y0):
                    continue
                side, cx, cy = KEPT * max(bw, bh), (box[0] + box[2]) / 2, (box[1] + box[3]) / 2
                picture, k, dx, dy = normal, 1.0, 0.0, 0.0
                if sharp is not None and part['x'] <= 2 * (cx - side / 2) and 2 * (cx + side / 2) <= part['x'] + sharp.shape[1] \
                        and part['y'] <= 2 * (cy - side / 2) and 2 * (cy + side / 2) <= part['y'] + sharp.shape[0]:
                    picture, k, dx, dy = sharp, 2.0, part['x'], part['y']
                ax, ay = int(max(0, k * (cx - side / 2) - dx)), int(max(0, k * (cy - side / 2) - dy))
                ex, ey = int(min(picture.shape[1], k * (cx + side / 2) - dx)), int(min(picture.shape[0], k * (cy + side / 2) - dy))
                cut = picture[ay:ey, ax:ex]
                s = min(1.0, LARGEST / max(cut.shape[:2]))
                if s < 1:
                    cut = cv2.resize(cut, None, fx=s, fy=s, interpolation=cv2.INTER_AREA)
                place = (box * k - [dx, dy, dx, dy] - [ax, ay, ax, ay]) * s
                pictures.append(cv2.imencode('.jpg', cut, [cv2.IMWRITE_JPEG_QUALITY, 93])[1].ravel())
                whole = float(bw * bh > 0.97 * (x1 - x0) * (y1 - y0))
                rows.append([number, f['id'], GROUP[b['cls']], b['heading'], *b['size'], *place, k * s, b['centre'][0], whole, b['occlusion']])
        print(scene, len(rows), flush=True)
    ends = np.cumsum([len(p) for p in pictures])
    np.savez(out, bytes=np.concatenate(pictures), ends=ends, rows=np.float64(rows), scenes=np.array(scenes))


class Cuts:
    """rows: scene, picture, group, heading, length, width, height, box x0 y0 x1 y1 in the cut-out, stored pixels per pixel of the
    picture (960 wide), distance, box complete, occlusion."""

    def __init__(self, file, scenes=None, without=()):
        z = np.load(file)
        names = [str(s) for s in z['scenes']]
        self.bytes, ends, rows = z['bytes'], z['ends'], z['rows']
        ok = np.array([(scenes is None or names[int(r[0])] in scenes) and names[int(r[0])] not in without for r in rows])
        ok &= (rows[:, 4:7] > 0.1).all(1)                     # a few boxes of the data have a negative height
        self.begin, self.end, self.rows = np.r_[0, ends[:-1]][ok], ends[ok], rows[ok]
        self.names = names
        # Every group and direction gets its turn: cars seen from the side are rare on the road and dangerous.
        kind = np.where((self.rows[:, 2] == 0) & (self.rows[:, 4] > 6), 3, self.rows[:, 2])
        turn = np.floor((self.rows[:, 3] + np.pi / 8) / (np.pi / 4)).astype(int) % 8
        key = (kind * 8 + turn).astype(int)
        many = np.bincount(key, minlength=32)
        share = np.array([1.0, 0.45, 0.5, 0.35])              # vehicles, two wheels, people, long vehicles
        weight = share[kind.astype(int)] * many[key] ** 0.4 / many[key]
        for g in range(4):
            m = kind == g
            weight[m] *= share[g] / max(1e-9, weight[m].sum())
        self.weight = weight / weight.sum()

    def __len__(self):
        return len(self.rows)

    def picture(self, i):
        return cv2.imdecode(self.bytes[self.begin[i]:self.end[i]], 1)


def cut_out(picture, box, reduced=1.0):
    """What the app cuts out: a square around the box, clipped at the edge of the picture, enlarged, upper left, rest grey."""
    side = ROOM * max(box[2] - box[0], box[3] - box[1])
    cx, cy = (box[0] + box[2]) / 2, (box[1] + box[3]) / 2
    x0, y0 = max(0, int(round(cx - side / 2))), max(0, int(round(cy - side / 2)))
    x1, y1 = min(picture.shape[1], int(round(cx + side / 2))), min(picture.shape[0], int(round(cy + side / 2)))
    part = picture[y0:max(y1, y0 + 2), x0:max(x1, x0 + 2)]
    k = SIDE / max(part.shape[:2])
    if reduced < 1:                                           # as if it were farther away
        part = cv2.resize(part, None, fx=reduced, fy=reduced, interpolation=cv2.INTER_AREA)
        k /= reduced
    h, w = min(SIDE, max(2, round(part.shape[0] * k))), min(SIDE, max(2, round(part.shape[1] * k)))
    out = np.full((SIDE, SIDE, 3), 114, np.uint8)
    out[:h, :w] = cv2.resize(part, (w, h), interpolation=cv2.INTER_AREA if k < 1 else cv2.INTER_LINEAR)
    return out


def sample(rng, cuts, i):
    """Changed cut-out [3, SIDE, SIDE], heading, three logarithms of the size, box complete."""
    r = cuts.rows[i]
    picture, box, heading = cuts.picture(i), r[7:11].copy(), r[3]
    if rng.random() < 0.5:
        picture = picture[:, ::-1].copy()
        box[[0, 2]] = picture.shape[1] - box[[2, 0]]
        heading = -heading
    if rng.random() < 0.5:                                    # tilt of the phone and of the road
        m = cv2.getRotationMatrix2D(((box[0] + box[2]) / 2, (box[1] + box[3]) / 2), rng.normal(0, 2.0), 1.0)
        picture = cv2.warpAffine(picture, m, picture.shape[1::-1], borderMode=cv2.BORDER_REPLICATE)
    w, h = box[2] - box[0], box[3] - box[1]
    box = box + rng.normal(0, 0.045, 4) * [w, h, w, h] + np.tile(rng.normal(0, 0.03, 2) * [w, h], 2)
    longest = max(w, h)
    reduced = float(np.exp(rng.uniform(np.log(min(1.0, 14 / longest)), 0))) if rng.random() < 0.5 else 1.0
    x = scene_data.disturb(rng, cut_out(picture, box, reduced).astype(np.float32), None)
    return np.ascontiguousarray(x, np.float32).transpose(2, 0, 1), np.float32(heading), np.float32(r[4:7]), np.float32(r[13])


if __name__ == '__main__':
    collect(*sys.argv[1:4])
