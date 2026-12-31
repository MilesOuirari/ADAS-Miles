"""Numbers of a finished network on pictures that no training saw, beside those of the network in the app; and pictures to look at.

usage: night_measure.py night|holes --work FOLDER --drive FOLDER [--mini]
"""
import argparse
import json
from concurrent import futures

import cv2
import numpy as np
import torch

import paths  # noqa: F401
import night_data as data
import users_decode
from keep import Keeper
from night_marks import boxes_of, fitted, separate
from night_tasks import HolesNet, users_net
from places import Places
from users_net import COLOURS, UsersNet

INPUTS = ((480, 352), (960, 576))
GROUPS = ('cars, trucks, buses', 'two-wheelers', 'people')
GROUP = {data.KIND[k]: g for g, kinds in enumerate((('car', 'bus', 'truck', 'train'), ('bicycle', 'motorcycle'), ('person',))) for k in kinds}
HEIGHTS = ((10, 20), (20, 40), (40, 1000))                   # pixels of the input
FINDING = 0.35                                               # of a hole, for the pictures to look at


def evenly(items, most):
    return items[::max(1, -(-len(items) // most))]


def answers(net, items, width, height, device):
    """(item, size, maps, picture) one after the other."""
    size = 24 if device.type == 'cuda' else 2

    def load(x):
        p = x['zips'].picture(x['name'])
        return x, p is not None and fitted(p, width, height)
    with futures.ThreadPoolExecutor(3) as pool, torch.no_grad():
        for k in range(0, len(items), size):
            got = [x for x in pool.map(load, items[k:k + size]) if x[1]]
            if not got:
                continue
            x = torch.from_numpy(np.stack([g[1][0] for g in got])).to(device).permute(0, 3, 1, 2).float()
            maps = [m.float().cpu().numpy() for m in net(x)]
            for i, (one, (picture, seen)) in enumerate(got):
                yield one, seen, [m[i:i + 1] for m in maps], picture


def matched(found, truth, opened, least=0.5):
    """found: [(score, box)], the best first. For each one: the number of its truth, -1 nothing there, -2 left open. Boxes of truth are used once."""
    out, free = [], set(range(len(truth)))
    for _, b in found:
        best, at = max(((users_decode.overlap(b, truth[i]), i) for i in free), default=(0, -1))
        if best >= least:
            free.discard(at)
            out.append(at)
            continue
        area = max(1e-6, (b[2] - b[0]) * (b[3] - b[1]))
        common = [max(0, min(b[2], o[2]) - max(b[0], o[0])) * max(0, min(b[3], o[3]) - max(b[1], o[1])) for o in opened]
        out.append(-2 if any(c > 0.5 * area for c in common) else -1)
    return out


class Count:
    """Collects what was found right and wrong for one group; asks for shares at any score afterwards."""

    def __init__(self):
        self.pictures, self.scores, self.right, self.high, self.all = 0, [], [], [], []

    def add(self, found, truth, opened):
        self.pictures += 1
        small = [t for t in truth if t[3] - t[1] < HEIGHTS[0][0]]
        truth = [t for t in truth if t[3] - t[1] >= HEIGHTS[0][0]]
        self.all += [t[3] - t[1] for t in truth]
        found = sorted(((s, b) for s, b in found), key=lambda x: -x[0])
        for (s, _), m in zip(found, matched(found, truth, [*opened, *small])):
            if m != -2:
                self.scores.append(s)
                self.right.append(m >= 0)
                self.high.append(truth[m][3] - truth[m][1] if m >= 0 else 0)

    def at(self, lowest=0.0):
        """Shares found by height, and wrong ones per picture."""
        s, r, h, a = np.array(self.scores), np.array(self.right, bool), np.array(self.high), np.array(self.all)
        use = s >= lowest if len(s) else np.zeros(0, bool)
        part = [((h[use & r] >= lo) & (h[use & r] < hi)).sum() / max(1, ((a >= lo) & (a < hi)).sum()) if len(s) else 0.0 for lo, hi in HEIGHTS]
        return part, (use & ~r).sum() / max(1, self.pictures)

    def equal(self, wrong):
        """The lowest score at which no more is wrong than `wrong` per picture."""
        s = np.sort(np.array(self.scores)[~np.array(self.right, bool)])[::-1] if self.scores else []
        k = int(round(wrong * self.pictures))
        return 0.0 if len(s) <= k else float(s[k]) + 1e-6


def line(name, count, lowest=0.0):
    part, wrong = count.at(lowest)
    return f'  {name:34s}' + ''.join(f'{100 * p:7.1f} %' for p in part) + f'{wrong:10.3f}'


def night(places, weights, device, mini):
    new = UsersNet('s')
    new.load_state_dict(weights)
    nets = [('app', users_net(places.weights).to(device).eval()), ('new', new.to(device).eval())]
    marks = json.load(open(places.marks))
    held = [x for x in data.night(places.pictures) if x['split'] == 'val']
    sets = [(f'BDD100K, {t}', evenly([x for x in held if x['time'] == t], 6 if mini else n)) for t, n in (('night', 900), ('dawn/dusk', 250), ('daytime', 250))]
    sets.append(('Traffic lights by day (road users: marks of the large network)', evenly([x for x in data.lights(places.pictures, marks) if x['split'] == 'val'], 4 if mini else 250)))
    out = []
    for title, items in (s for s in sets if s[1]):
        for w, h in INPUTS[:1] if mini else INPUTS:
            out.append(f'\n######## {title}: {len(items)} pictures, input {w} x {h}\n  {"found, by height in pixels":34s}' + ''.join(f'{f"{a}-{b}" if b < 999 else f"{a}+":>9s}' for a, b in HEIGHTS) + '   wrong per picture')
            counts, lamps = {}, {}
            for name, net in nets:
                count, lamp, right = [Count() for _ in GROUPS], Count(), []
                for x, seen, maps, picture in answers(net, items, w, h, device):
                    size = np.array([*seen, *seen])
                    t = [(GROUP[int(k)], b) for k, b in zip(x['targets'][:, 4], x['targets'][:, :4] * size)]
                    users = users_decode.road_users(maps)
                    for g, c in enumerate(count):
                        kinds = [k for k, v in users_decode.GROUP.items() if v == g]
                        c.add([(d['score'], d['box']) for d in users if d['kind'] in kinds], [b for q, b in t if q == g], x['opened'] * size)
                    if x['lights'] is not None:
                        truth = x['lights'][:, :4] * size
                        found = users_decode.check_colours(picture, users_decode.lights(maps, 0.52))
                        lamp.add([(d['score'], d['box']) for d in found], truth, [])
                        for d in found:
                            i = max(range(len(truth)), key=lambda i: users_decode.overlap(d['box'], truth[i]), default=None)
                            if i is not None and users_decode.overlap(d['box'], truth[i]) >= 0.4 and x['lights'][i, 4] >= 0 and d['colour'] != 'unknown':
                                right.append(d['colour'] == COLOURS[int(x['lights'][i, 4])])
                counts[name], lamps[name] = count, (lamp, right)
            for g, group in enumerate(GROUPS):
                a, b = counts['app'][g], counts['new'][g]
                equal = b.equal(a.at()[1])
                out += [line(f'{group}: app', a), line(f'{group}: new', b), line(f'  new, as few wrong ({equal:.2f})', b, equal)]
            for name in ('app', 'new'):
                lamp, right = lamps[name]
                out.append(line(f'traffic lights: {name}', lamp) + f'   colour right {sum(right)} of {len(right)}')
    return '\n'.join(out)


def things(maps, lowest=0.1):
    """[(kind, score, box)] of the network for holes."""
    parts = [boxes_of(torch.from_numpy(np.concatenate((maps[k], maps[k + 3]), 1)), s) for k, s in enumerate((8, 16, 32))]
    box, v = torch.cat([b for b, _ in parts], 1)[0].numpy(), torch.cat([v for _, v in parts], 1)[0].sigmoid().numpy()
    p = v[:, :1] * v[:, 1:]
    out = []
    for k in range(len(data.DAMAGE)):
        i = np.nonzero(p[:, k] >= lowest)[0]
        out += [(k, float(p[j, k]), box[j]) for j in i[separate(box[i], p[i, k], 0.45)]]
    return out


def holes(places, weights, device, mini):
    net = HolesNet()
    net.load_state_dict(weights)
    net = net.to(device).eval()
    out = []
    for title, items in (('Bumps, holes and manholes', data.bumps(places.pictures)), ('Holes in several countries', data.holes(places.pictures))):
        items = evenly([x for x in items if x['split'] == 'test'] or [x for x in items if x['split'] == 'val'] or (items if mini else []), 6 if mini else 700)
        for w, h in INPUTS[:1]:
            out.append(f'\n######## {title}: {len(items)} pictures, input {w} x {h}\n  {"found, by height in pixels":34s}' + ''.join(f'{f"{a}-{b}" if b < 999 else f"{a}+":>9s}' for a, b in HEIGHTS) + '   wrong per picture')
            count = [Count() for _ in data.DAMAGE]
            for x, seen, maps, _ in answers(net, items, w, h, device):
                size, found = np.array([*seen, *seen]), things(maps)
                for k, c in enumerate(count):
                    if k not in x['unlabelled']:
                        c.add([(s, b) for q, s, b in found if q == k], [t[:4] * size for t in x['targets'] if t[4] == k], [])
            for k, c in enumerate(count):
                if c.all:
                    out += [line(f'{data.DAMAGE[k]} ({len(c.all)}), from {s:.2f}', c, s) for s in (0.2, 0.35, 0.5)]
    look(places, net, device, mini)
    return '\n'.join(out)


def look(places, net, device, mini):
    """The roads around Tunis with what the new network finds there. Nobody has marked these pictures: this is for the eye."""
    zips = data.Zips(places.pictures, 'tunisia')
    items = evenly([dict(zips=zips, name=n) for n in sorted(zips.where)], 8 if mini else 1200)
    best = []
    for x, seen, maps, picture in answers(net, items, 960, 576, device):
        found = [f for f in things(maps, FINDING) if f[2][3] < seen[1] + 2]
        best.append((max((s for _, s, _ in found), default=0), x['name'], picture[:seen[1], :seen[0]], found))
        best = sorted(best, key=lambda b: -b[0])[:12]
    if not best:
        return
    with_, tiles = {0: (60, 60, 255), 1: (255, 180, 60), 2: (60, 220, 255)}, []
    for _, _, picture, found in best:
        width = picture.shape[1]
        picture = cv2.resize(picture, (640, round(640 * picture.shape[0] / picture.shape[1])), interpolation=cv2.INTER_AREA)
        k = 640 / width
        for kind, s, b in found:
            a = [int(v * k) for v in b]
            cv2.rectangle(picture, a[:2], a[2:], with_[kind], 2)
            cv2.putText(picture, f'{data.DAMAGE[kind]} {100 * s:.0f}', (a[0], max(12, a[1] - 5)), cv2.FONT_HERSHEY_SIMPLEX, 0.45, with_[kind], 1, cv2.LINE_AA)
        tiles.append(cv2.copyMakeBorder(picture[-480:], 0, max(0, 480 - picture.shape[0]), 0, 0, cv2.BORDER_CONSTANT))
    tiles += [np.zeros_like(tiles[0])] * (-len(tiles) % 3)
    sheet = np.concatenate([np.concatenate(tiles[i:i + 3], 1) for i in range(0, len(tiles), 3)])
    foot = np.zeros((30, sheet.shape[1], 3), np.uint8)
    cv2.putText(foot, 'Pictures: Panoramax (OpenStreetMap France), CC BY-SA 4.0, authors in labels.jsonl. Boxes: found by the network, not checked.', (8, 20), cv2.FONT_HERSHEY_SIMPLEX, 0.5, (220,) * 3, 1, cv2.LINE_AA)
    _, data_ = cv2.imencode('.jpg', np.concatenate([sheet, foot]), [cv2.IMWRITE_JPEG_QUALITY, 85])
    with open(places.drive + '/tunisia_look.jpg', 'wb') as f:
        f.write(data_.tobytes())


def main():
    p = argparse.ArgumentParser()
    p.add_argument('name', choices=('night', 'holes'))
    p.add_argument('--work', required=True)
    p.add_argument('--drive', required=True)
    p.add_argument('--mini', action='store_true')
    a = p.parse_args()
    cv2.setNumThreads(1)
    places, device = Places(a.work, a.drive), torch.device('cuda' if torch.cuda.is_available() else 'cpu')
    finished = Keeper(places.finished)
    if finished.read(a.name + '_numbers') is None:
        text = dict(night=night, holes=holes)[a.name](places, finished.load(a.name)['weights'], device, a.mini)
        finished.write(a.name + '_numbers', text.encode())
        print(text, flush=True)
    print(f'{a.name}: measured', flush=True)


if __name__ == '__main__':
    main()
