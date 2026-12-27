"""Pictures, road users with their direction, and traffic lights for the users network."""
import json
import os
import sys

import cv2
import numpy as np

from users_net import ARROWS, COLOURS, MEAN_SIZE

sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'scene'))
import scene_data  # noqa: E402

VEHICLE, TWO_WHEELS, PERSON = 0, 1, 2
GROUP = dict(Car=VEHICLE, VanSUV=VEHICLE, Truck=VEHICLE, Bus=VEHICLE, CaravanTransporter=VEHICLE, UtilityVehicle=VEHICLE,
             EmergencyVehicle=VEHICLE, Trailer=VEHICLE, Cyclist=TWO_WHEELS, Bicycle=TWO_WHEELS, MotorBiker=TWO_WHEELS,
             Motorcycle=TWO_WHEELS, Pedestrian=PERSON)
SMALLEST_LIGHT = 5.0                                          # height in network pixels that can still be learned


class Users:
    """Frames of A2D2 with boxes or lights.

    `fine` holds the middle of the pictures in full resolution (see fetch_a2d2.py), `lights` the file made by lights.py.
    """

    def __init__(self, a2d2_folder, fine, lights, scenes=None, without=()):
        if a2d2_folder not in sys.path:
            sys.path.insert(0, a2d2_folder)
        import a2d2
        self.a2d2, self.fine = a2d2, fine
        self.part = a2d2.CAMERA['fine']
        self.lights = {}
        for scene, found in json.load(open(lights)).items():
            for x in found:
                self.lights.setdefault((scene, x['id']), []).append(x)
        self.frames = [f for s in a2d2.scenes() if (scenes is None or s in scenes) and s not in without
                       for f in a2d2.frames(s) if f['boxes'] or (s, f['id']) in self.lights]

    def __len__(self):
        return len(self.frames)

    def get(self, i, focal):
        """Picture good enough for a view with this focal length, its matrix [3, 3] from pixels of the stored picture."""
        f = self.frames[i]
        name = f'{self.fine}/{f["scene"]}/{f["id"]:09d}.jpg'
        if focal > 700 and os.path.exists(name):
            picture = cv2.imread(name)
            if picture is not None:
                return f, picture, np.float64([[2, 0, 0.5 - self.part['x']], [0, 2, 0.5 - self.part['y']], [0, 0, 1]])
        return f, self.a2d2.picture(f), np.eye(3)

    def truth(self, f):
        """Road users [group, x0, y0, x1, y1, heading, length, width, height, sharp] and lights [x0, y0, x1, y1, colour, arrow]."""
        w, h = self.a2d2.CAMERA['width'], self.a2d2.CAMERA['height']
        users = []
        for b in f['boxes'] or []:
            if b['cls'] not in GROUP or 'box3d' not in b:
                continue
            x0, y0, x1, y1 = b['box3d']
            cut = x0 < -5 or y0 < -5 or x1 > w + 5 or y1 > h + 5
            box = [max(x0, 0), max(y0, 0), min(x1, w), min(y1, h)]
            if box[2] - box[0] < 2 or box[3] - box[1] < 2:
                continue
            users.append([GROUP[b['cls']], *box, b['heading'], *b['size'], float(not cut and b['occlusion'] <= 1)])
        lights = []
        for x in self.lights.get((f['scene'], f['id']), []):
            colour = COLOURS.index(x['colour']) if x.get('colour') in COLOURS else -2 if x.get('colour') == 'ignore' else -1
            arrow = ARROWS.index(x['arrow']) if x.get('arrow') in ARROWS else -1
            lights.append([*x['box'], colour, arrow])
        return np.float32(users).reshape(-1, 10), np.float32(lights).reshape(-1, 6)


def moved(boxes, m, flip, width):
    """Boxes after the turn and scaling `m` [2, 3]: the upright box around the four corners, a little less than their hull."""
    x0, y0, x1, y1 = boxes.T
    q = np.stack([m @ np.stack([x, y, np.ones_like(x)]) for x, y in ((x0, y0), (x1, y0), (x0, y1), (x1, y1))])    # [4, 2, n]
    lo, hi = np.sort(q, 0)[:2].mean(0), np.sort(q, 0)[2:].mean(0)
    if flip:
        lo[0], hi[0] = width - 1 - hi[0], width - 1 - lo[0]
    return np.stack([lo[0], lo[1], hi[0], hi[1]], 1)


def view_matrix(focal, new_focal, x0, y0, u, v, roll):
    """Turns and scales around (x0, y0), which goes to (u, v)."""
    s, c, n = new_focal / focal, np.cos(roll), np.sin(roll)
    return np.float64([[s * c, -s * n, u - s * (c * x0 - n * y0)], [s * n, s * c, v - s * (n * x0 + c * y0)], [0, 0, 1]])


def draw(picture, m, width, height):
    """Warps with enough reduction before it."""
    s = np.hypot(m[0, 0], m[1, 0])
    if s < 0.8:
        k = s * 1.15
        picture = cv2.resize(picture, None, fx=k, fy=k, interpolation=cv2.INTER_AREA)
        m = m @ np.float64([[1 / k, 0, 0.5 / k - 0.5], [0, 1 / k, 0.5 / k - 0.5], [0, 0, 1]])
    return cv2.warpAffine(picture, m[:2], (width, height), flags=cv2.INTER_LINEAR, borderValue=(114, 114, 114))


def other_state(rng, image, box):
    """Makes a red light yellow or red and yellow by moving its lamp to the middle and changing the hue: both states last
    only seconds and are rare in the data. Returns the new colour."""
    x0, y0, x1, y1 = np.rint(box).astype(int)
    t = (y1 - y0) // 3
    if x0 < 0 or y0 < 0 or x1 > image.shape[1] or y1 > image.shape[0] or t < 3 or x1 - x0 < 3:
        return COLOURS.index('red')
    top, middle = image[y0:y0 + t, x0:x1].copy(), image[y0 + t:y0 + 2 * t, x0:x1].copy()
    lamp = top.astype(np.float32)
    blue, green, red = lamp[..., 0], lamp[..., 1], lamp[..., 2]
    glow = np.clip((red - np.maximum(green, blue)) / 50, 0, 1)
    lamp[..., 1] = np.maximum(green, glow * red * rng.uniform(0.55, 0.85))
    lamp[..., 0] = blue * (1 - 0.6 * glow)
    y, x = np.mgrid[:t, :x1 - x0]
    r = np.hypot((x + .5) / (x1 - x0) * 2 - 1, (y + .5) / t * 2 - 1)
    soft = np.clip(1.7 - 1.4 * r, 0, 1)[..., None]            # no seams at the edge of the lamp
    image[y0 + t:y0 + 2 * t, x0:x1] = np.clip(lamp * soft + middle * (1 - soft), 0, 255).astype(np.uint8)
    if rng.random() < 0.5:
        return COLOURS.index('red_yellow')
    image[y0:y0 + t, x0:x1] = (middle * soft + top * (1 - soft)).astype(np.uint8)
    return COLOURS.index('yellow')


def sample(rng, users, i, width=480, height=352):
    """Changed picture [3, H, W], road users and lights in its pixels."""
    a = users.a2d2.CAMERA
    new_focal = float(np.exp(rng.uniform(np.log(300), np.log(1250))))
    f, picture, to_picture = users.get(i, new_focal)
    people, lights = users.truth(f)
    # Look at something: far views are useless where nothing is.
    targets = np.concatenate([people[:, 1:5], lights[:, :4], lights[:, :4]])
    x0, y0 = a['cx'], a['cy']
    u, v = width / 2 + rng.uniform(-1, 1) * width * 0.2, height * rng.uniform(0.35, 0.65)
    if new_focal > 450 and len(targets):
        t = targets[rng.integers(len(targets))]
        x0, y0 = (t[0] + t[2]) / 2, (t[1] + t[3]) / 2
        u, v = rng.uniform(0.15, 0.85) * width, rng.uniform(0.2, 0.8) * height
    m = view_matrix(a['fx'], new_focal, x0, y0, u, v, rng.normal(0, 0.02))
    image = draw(picture, m @ np.linalg.inv(to_picture), width, height)
    flip = rng.random() < 0.5
    if flip:
        image = image[:, ::-1].copy()
    people[:, 1:5] = moved(people[:, 1:5], m[:2], flip, width)
    lights[:, :4] = moved(lights[:, :4], m[:2], flip, width)
    if flip:
        people[:, 5] *= -1
        known = lights[:, 5] >= 0
        lights[known, 5] = 2 - lights[known, 5]
    for light in lights:
        if light[4] == COLOURS.index('red') and rng.random() < 0.2:
            light[4] = other_state(rng, image, light[:4])
    image = scene_data.disturb(rng, image.astype(np.float32), None)
    return np.ascontiguousarray(image, np.float32).transpose(2, 0, 1), people, lights
