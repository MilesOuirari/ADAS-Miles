"""Traffic lights of A2D2 with colour and arrow. The data only says where they are.

    python lights.py find  A2D2 FINE lights.json            boxes and a guess of the colour from the pixels
    python lights.py sheet A2D2 FINE lights.json sheet.jpg [--scenes a,b]
                                                            numbered pictures, one or two per light, to look at
    python lights.py set   lights.json --left 3,7-9 --right 4 --none 0-2,5 [--ignore 11]
                                                            what was seen there, by number, for all pictures of these lights

The same light in the pictures of a drive is one number. Lights for pedestrians and trams are set to "ignore": they are
neither right nor wrong for the training. "none" includes arrows straight on. `colour` stays "unknown" where the guess is
not clear, `arrow` where nobody could tell.
"""
import argparse
import collections
import json
import os
import sys

import cv2
import numpy as np

FOUR_SECONDS = 4e6
NONE = -10 ** 6                                               # number of a head that is no light for us


def count_of(found):
    return 1 + max((x['light'] for x in found if x['light'] != NONE), default=-1)


def crop(a2d2, fine, f, box, margin=0.25):
    """Housing with a margin in the best resolution there is."""
    x0, y0, x1, y1 = box
    w, h = (x1 - x0) * margin, (y1 - y0) * margin / 2
    x0, x1, y0, y1 = x0 - w, x1 + w, y0 - h, y1 + h
    name, part = f'{fine}/{f["scene"]}/{f["id"]:09d}.jpg', a2d2.CAMERA['fine']
    if os.path.exists(name):
        a, b, c, d = 2 * x0 - part['x'] + .5, 2 * y0 - part['y'] + .5, 2 * x1 - part['x'] + .5, 2 * y1 - part['y'] + .5
        if a >= 0 and b >= 0 and c <= part['width'] and d <= part['height']:
            return cv2.imread(name)[int(b):int(np.ceil(d)), int(a):int(np.ceil(c))]
    return a2d2.picture(f)[max(0, int(y0)):int(np.ceil(y1)), max(0, int(x0)):int(np.ceil(x1))]


def two_lamps(glow, height):
    """Two bright spots one above the other with a dark gap: a single overexposed red lamp shines into the middle third too."""
    if height < 16:
        return False
    p = np.sort(glow, 1)[:, -6:].mean(1)
    n = len(p)
    a = int(p[:int(.36 * n)].argmax())
    b = int(.36 * n) + int(p[int(.36 * n):int(.68 * n)].argmax())
    return b - a > .22 * n and p[a:b + 1].min() < .8 * min(p[a], p[b])


def guess(housing, margin=0.25):
    """Colour and how clear it is, from the coloured glow in the upper, middle and lower third."""
    h, w = housing.shape[:2]
    if h < 8 or w < 4:
        return 'unknown', 0.0
    x = cv2.resize(housing.astype(np.float32), (24, 48), interpolation=cv2.INTER_AREA if h > 48 else cv2.INTER_LINEAR)
    x = cv2.GaussianBlur(x, (0, 0), 1)
    m, n = int(24 * margin / (1 + 2 * margin)) - 1, int(24 * margin / (1 + margin))
    x = x[n:48 - n, m:24 - m]
    blue, green, red = x[..., 0], x[..., 1], x[..., 2]
    bright = x.max(2)
    glow = (np.clip(red - np.maximum(green, blue), 0, None) + .35 * np.clip(red - blue, 0, None),
            np.clip(np.minimum(red, green * 1.35) - blue, 0, None),
            1.6 * np.clip(np.minimum(green, blue * 1.1) - red, 0, None))
    rows = np.array_split(np.arange(x.shape[0]), 3)
    r, y, g = ([float(np.percentile(c[t], 95)) for t in rows] for c in glow)
    lit = [float(np.percentile(bright[t], 97) - np.median(bright)) for t in rows]
    if r[0] > 45 and y[1] > 45 and lit[1] > 30 and lit[0] > 20 and g[2] < 25 and two_lamps(glow[0] + glow[1] + bright - np.median(bright), h):
        return 'red_yellow', min(r[0], y[1])
    clear = dict(red=r[0] + .4 * lit[0] - .4 * max(lit[1:]) - g[2],
                 green=g[2] + .4 * lit[2] - .4 * max(lit[:2]) - r[0],
                 yellow=y[1] + .4 * lit[1] - .5 * max(lit[0], lit[2]) - g[2] - .5 * r[0])
    best = max(clear, key=clear.get)
    return (best, clear[best]) if clear[best] >= 22 else ('unknown', clear[best])


def find(a2d2, fine, scene):
    kinds, out = [k for k, v in enumerate(a2d2.CLASSES) if v.startswith('Traffic signal')], []
    for f in a2d2.frames(scene):
        raw = a2d2.raw_label(f)
        for kind in kinds if np.isin(raw, kinds).any() else ():
            _, _, places, _ = cv2.connectedComponentsWithStats((raw == kind).astype(np.uint8), connectivity=8)
            for x, y, w, h, area in places[1:].tolist():
                if area < 6:
                    continue
                box = [x - .5, y - .5, x + w - .5, y + h - .5]
                colour, clear = guess(crop(a2d2, fine, f, box))
                # Half a housing or one seen from the side: the place of the lamp in it says nothing.
                whole = y > 0 and h > 1.35 * w and y + h < 568 and h >= 8
                needed = 0 if colour == 'red_yellow' else 45 if colour in ('red', 'green') else 60
                out.append(dict(id=f['id'], box=box, colour=colour if whole and clear >= needed else 'unknown', arrow='unknown'))
    return out


def backs(a2d2, scene):
    """Heads seen from behind or from the side (the data has one word for them and for heads of street lamps): neither right
    nor wrong for the training."""
    out = []
    for f in a2d2.frames(scene):
        raw = a2d2.raw_label(f)
        corpus = (raw == a2d2.CORPUS).astype(np.uint8) if raw is not None else np.zeros((2, 2), np.uint8)
        for x, y, w, h, area in cv2.connectedComponentsWithStats(corpus, connectivity=8)[2][1:].tolist():
            if area >= 6:
                out.append(dict(id=f['id'], box=[x - .5, y - .5, x + w - .5, y + h - .5], colour='ignore', arrow='unknown', light=NONE))
    return out


def follow(a2d2, scene, lights):
    """Adds `light`: the same number for the same light in one picture after the other."""
    time, open_, count = {f['id']: f['t_us'] or 0 for f in a2d2.frames(scene)}, [], 0
    for x in sorted(lights, key=lambda x: time[x['id']]):
        t, b = time[x['id']], np.array(x['box'])
        centre, h = (b[:2] + b[2:]) / 2, b[3] - b[1]
        fits = [(float(np.abs(centre - o['centre']).max() / max(h, o['h'])), o['light'], o) for o in open_
                if o['id'] != x['id'] and t - o['t'] <= FOUR_SECONDS and max(h, o['h']) < 1.6 * min(h, o['h'])]
        fits = [q for q in fits if q[0] < 1.2]
        if fits:
            o = min(fits, key=lambda q: q[:2])[2]
        else:
            o = dict(light=count)
            count += 1
            open_.append(o)
        o.update(id=x['id'], t=t, centre=centre, h=h)
        x['light'] = o['light']


def sheet(a2d2, fine, lights, scenes, columns=16, width=114, height=190):
    tiles, first = [], 0
    for scene, found in lights.items():
        if scenes and scene not in scenes:
            first += count_of(found)
            continue
        groups = collections.defaultdict(list)
        for x in found:
            if x['box'][3] - x['box'][1] >= 18 and x['colour'] != 'unknown':
                groups[x['light'], x['colour'] == 'green'].append(x)
        for (light, _), seen in sorted(groups.items()):
            x = max(seen, key=lambda x: x['box'][3] - x['box'][1])
            c, t = crop(a2d2, fine, dict(scene=scene, id=x['id'], picture=f'{x["id"]:09d}.jpg'), x['box'], .5), np.zeros((height, width, 3), np.uint8)
            s = min((width - 2) / c.shape[1], (height - 14) / c.shape[0])
            c = cv2.resize(c, (max(1, int(c.shape[1] * s)), max(1, int(c.shape[0] * s))), interpolation=cv2.INTER_CUBIC)
            t[14:14 + c.shape[0], :c.shape[1]] = c
            cv2.putText(t, str(first + light), (1, 10), cv2.FONT_HERSHEY_SIMPLEX, .33, (0, 255, 255), 1, cv2.LINE_AA)
            tiles.append(t)
        first += count_of(found)
    while len(tiles) % columns:
        tiles.append(np.zeros((height, width, 3), np.uint8))
    return np.vstack([np.hstack(tiles[k:k + columns]) for k in range(0, len(tiles), columns)])


def numbers(text):
    out = set()
    for part in filter(None, (text or '').split(',')):
        a, _, b = part.partition('-')
        out |= set(range(int(a), int(b or a) + 1))
    return out


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    todo = p.add_subparsers(dest='todo', required=True)
    for name in ('find', 'sheet'):
        q = todo.add_parser(name)
        for a in ('a2d2', 'fine', 'lights') + (('picture',) if name == 'sheet' else ()):
            q.add_argument(a)
        q.add_argument('--scenes', default='')
    q = todo.add_parser('set')
    q.add_argument('lights')
    for a in ('left', 'right', 'none', 'ignore'):
        q.add_argument('--' + a)
    a = p.parse_args()
    lights = json.load(open(a.lights)) if os.path.exists(a.lights) else {}
    if a.todo == 'set':
        chosen, first = {k: numbers(getattr(a, k)) for k in ('left', 'right', 'none', 'ignore')}, 0
        for found in lights.values():
            for x in found:
                for name, which in chosen.items():
                    if first + x['light'] in which:
                        x['colour' if name == 'ignore' else 'arrow'] = name
            first += count_of(found)
    else:
        sys.path.insert(0, a.a2d2)
        import a2d2
        cv2.setNumThreads(1)
        scenes = [s for s in a.scenes.split(',') if s]
        if a.todo == 'sheet':
            cv2.imwrite(a.picture, sheet(a2d2, a.fine, lights, scenes))
            return
        for scene in a2d2.scenes():
            if scene not in lights and (not scenes or scene in scenes):
                lights[scene] = find(a2d2, a.fine, scene)
                follow(a2d2, scene, lights[scene])
                lights[scene] += backs(a2d2, scene)
                print(scene, len(lights[scene]), dict(collections.Counter(x['colour'] for x in lights[scene])), flush=True)
    json.dump(lights, open(a.lights, 'w'))


if __name__ == '__main__':
    main()
