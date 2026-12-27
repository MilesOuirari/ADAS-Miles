"""Trains the finder or the reader on scenes from make_scenes.py.

usage: train.py finder|reader|plate --scenes a.npz [--scenes b.npz] --check c.npz --steps 6000 --out finder.pt [--start old.pt]
                [--extra crops.npz]

plate: goes on with a finished reader (--start) and changes only the part that reads the plates.
--extra (reader): views of things that are no sign but were taken for one, see mine.py.
"""
import argparse
import math
import time

import cv2
import numpy as np
import torch
import torch.nn.functional as F

import nets
from artwork import PLATES
from scene import CLASSES, NO_PLATE_LABEL, OTHER


class Scenes:
    def __init__(self, files):
        self.jpeg, self.labels = [], []
        for f in files:
            z = np.load(f)
            data, ends, labels = z['data'], z['ends'], z['labels']
            own = np.split(labels, np.searchsorted(labels[:, 0], np.arange(1, len(ends) - 1)))
            self.jpeg += [data[a:b] for a, b in zip(ends[:-1], ends[1:])]
            self.labels += [x[:, 1:] for x in own]

    def __len__(self):
        return len(self.jpeg)

    def picture(self, i):
        return cv2.cvtColor(cv2.imdecode(self.jpeg[i], cv2.IMREAD_COLOR), cv2.COLOR_BGR2RGB)


def view(picture, x, y, d, sign):
    """Same sampling as in the app: mean of n x n interpolated points per pixel."""
    if sign:
        w, h, step = nets.SIGN_SIZE, nets.SIGN_SIZE, nets.SIGN_VIEW * d / nets.SIGN_SIZE
        x0, y0 = x - w * step / 2, y - h * step / 2
    else:
        w, h, step = nets.PLATE_W, nets.PLATE_H, nets.PLATE_VIEW * d / nets.PLATE_W
        x0, y0 = x - w * step / 2, y + d / 2
    n = max(1, math.ceil(step - 0.25))
    a = np.array([[step / n, 0, x0 + step / n / 2], [0, step / n, y0 + step / n / 2]], np.float64)
    m = cv2.warpAffine(picture, a, (w * n, h * n), flags=cv2.INTER_LINEAR | cv2.WARP_INVERSE_MAP, borderMode=cv2.BORDER_REPLICATE)
    return cv2.resize(m, (w, h), interpolation=cv2.INTER_AREA) if n > 1 else m


def recolour(x, rng):
    """Small changes of brightness, contrast and tint for a batch of pictures."""
    n = len(x)
    gain = torch.tensor(rng.uniform(0.8, 1.2, (n, 1, 1, 1)) * rng.uniform(0.93, 1.07, (n, 3, 1, 1)), dtype=torch.float32)
    return (x * gain + torch.tensor(rng.uniform(-12, 12, (n, 1, 1, 1)), dtype=torch.float32)).clamp(0, 255)


# -- finder ------------------------------------------------------------------------------
def finder_batch(scenes, index, rng, augment):
    S = nets.STRIDE
    pictures, target, weight, place, where = [], [], [], [], []
    for b, i in enumerate(index):
        m, L = scenes.picture(i), scenes.labels[i]
        if augment and rng.random() < 0.5:                     # mirrored digits do no harm here: only the ring counts
            m = m[:, ::-1]
            L = L.copy()
            L[:, 0] = m.shape[1] - 1 - L[:, 0]
        if augment:                                            # move by a few pixels against the grid
            sx, sy = rng.integers(0, S, 2)
            m = np.pad(m, ((sy, S - sy), (sx, S - sx), (0, 0)), 'reflect')[:m.shape[0], :m.shape[1]]
            L = L + np.array([sx, sy, 0, 0, 0, 0], np.float32)
        h, w = m.shape[0] // S, m.shape[1] // S
        t, q = np.zeros((h, w), np.float32), np.ones((h, w), np.float32)
        yy, xx = np.mgrid[0:h, 0:w]
        cx, cy = xx * S + (S - 1) / 2, yy * S + (S - 1) / 2
        for x, y, d, cls, _, ignore in L:
            dist = np.hypot(cx - x, cy - y)
            if ignore:
                q[dist < max(0.75 * d, 0.8 * S)] = 0
            elif cls != OTHER:
                r = max(0.16 * d, 0.5 * S)
                t = np.maximum(t, np.exp(-0.5 * (dist / r) ** 2) * (dist < 2.2 * r))
                u, v = int(np.clip((x + 0.5) // S, 0, w - 1)), int(np.clip((y + 0.5) // S, 0, h - 1))
                t[v, u] = 1
                for j in range(max(0, v - 1), min(h, v + 2)):  # neighbours also learn place and size
                    for k in range(max(0, u - 1), min(w, u + 2)):
                        if dist[j, k] < max(0.45 * d, 0.71 * S):
                            where.append((b, j, k))
                            place.append(((x - cx[j, k]) / S, (y - cy[j, k]) / S, math.log2(d / 16)))
        pictures.append(np.ascontiguousarray(m))
        target.append(t)
        weight.append(q)
    x = torch.from_numpy(np.stack(pictures)).permute(0, 3, 1, 2).float()
    return (x, torch.from_numpy(np.stack(target)), torch.from_numpy(np.stack(weight)),
            torch.tensor(np.array(where).reshape(-1, 3), dtype=torch.long), torch.tensor(np.array(place, np.float32).reshape(-1, 3)))


def finder_loss(out, target, weight, where, place):
    p = out[:, 0].sigmoid().clamp(1e-5, 1 - 1e-5)
    hit = target > 0.999
    loss = -torch.where(hit, (1 - p) ** 2 * p.log(), (1 - target) ** 4 * p ** 2 * (1 - p).log() * weight)
    loss = loss.sum() / hit.sum().clamp(min=1)
    if len(where):
        got = out[where[:, 0], 1:, where[:, 1], where[:, 2]]
        loss = loss + 0.6 * F.smooth_l1_loss(got, place, beta=0.1)
    return loss


def spots(out, limit):
    """Local maxima of one answer map -> rows of x, y, d, score."""
    s = out[0].sigmoid()
    top = F.max_pool2d(s[None, None], 3, 1, 1)[0, 0]
    v, u = torch.nonzero((s == top) & (s > limit), as_tuple=True)
    S = nets.STRIDE
    q = out[1:, v, u]
    x = (u + q[0]) * S + (S - 1) / 2
    y = (v + q[1]) * S + (S - 1) / 2
    return torch.stack([x, y, 16 * 2 ** q[2].clamp(-2, 4), s[v, u]], 1).numpy()


def check_finder(net, scenes, limit=0.3, count=1500):
    net.eval()
    seen, false, off = {}, 0, []
    with torch.no_grad():
        for i in range(min(count, len(scenes))):
            found = spots(net(torch.from_numpy(scenes.picture(i)).permute(2, 0, 1)[None].float())[0], limit)
            used = np.zeros(len(found), bool)
            for x, y, d, cls, _, ignore in scenes.labels[i]:
                near = np.hypot(found[:, 0] - x, found[:, 1] - y) < 0.35 * d + 3 if len(found) else np.zeros(0, bool)
                used |= near
                if not ignore and cls != OTHER:
                    size = '09-12' if d < 12 else '12-16' if d < 16 else '16-24' if d < 24 else '24-48' if d < 48 else '48-  '
                    a = seen.setdefault(size, [0, 0])
                    a[0] += 1
                    a[1] += bool(near.any())
                    if near.any():
                        j = np.flatnonzero(near)[0]
                        off.append([abs(found[j, 0] - x) / d, abs(found[j, 1] - y) / d, abs(found[j, 2] / d - 1)])
            false += int((~used).sum())
    net.train()
    return ('found ' + ' '.join(f'{k}px {100 * b / a:.1f}%' for k, (a, b) in sorted(seen.items())) +
            f' | false per scene {false / min(count, len(scenes)):.3f} | error x, y, size {np.round(np.mean(off, 0), 3) if off else None}')


# -- reader ------------------------------------------------------------------------------
class Views:
    """Pool of sign and plate views, cut anew from the scenes with small mistakes of the finder."""

    def __init__(self, scenes, rng, plates=False):
        self.scenes, self.rng, self.plates = scenes, rng, plates         # plates: mostly signs that have one
        self.known = [i for i, L in enumerate(scenes.labels) if len(L) and (L[:, 5] != 2).any()]

    def off(self, x, y, d):
        """The finder misses by a few percent, much more now and then; the app looks again after the correction."""
        r = self.rng
        k = 1.0 if r.random() < 0.6 else 0.3
        return x + k * r.normal(0, 0.05) * d + r.normal(0, 0.2), y + k * r.normal(0, 0.05) * d + r.normal(0, 0.2), d * math.exp(k * r.normal(-0.03, 0.13))

    def batch(self, n):
        r, S, P, a, b, fit, size = self.rng, [], [], [], [], [], []
        while len(S) < n:
            i = self.known[r.integers(len(self.known))]
            m = self.scenes.picture(i)
            for x, y, d, cls, plate, ignore in self.scenes.labels[i]:
                if ignore == 2 or (ignore and cls != OTHER):
                    continue
                if self.plates and (plate == NO_PLATE_LABEL or (plate == 0 and r.random() < 0.7)):
                    continue
                true = x, y, d
                x, y, d = self.off(x, y, d)
                S.append(view(m, x, y, d, True))
                P.append(view(m, x, y, d, False))
                a.append(int(cls))
                b.append(int(plate))
                fit.append(((true[0] - x) / d, (true[1] - y) / d, math.log(true[2] / d)))
                size.append(d)
            if r.random() < 0.15:                              # anything else in the picture
                d = math.exp(r.uniform(math.log(10), math.log(60)))
                x, y = r.uniform(0, m.shape[1], 2)
                L = self.scenes.labels[i]
                if (np.hypot(L[:, 0] - x, L[:, 1] - y) > L[:, 2] * 0.6 + d * 0.4).all():
                    S.append(view(m, x, y, d, True))
                    P.append(view(m, x, y, d, False))
                    a.append(OTHER)
                    b.append(NO_PLATE_LABEL)
                    fit.append((math.nan,) * 3)
                    size.append(d)
        t = [torch.from_numpy(np.stack(v)).permute(0, 3, 1, 2).float() for v in (S, P)]
        return t[0], t[1], torch.tensor(a), torch.tensor(b), torch.tensor(fit, dtype=torch.float32), np.array(size)


def check_reader(net, views, count=6):
    net.eval()
    A, B, X, Y, E, D = [], [], [], [], [], []
    with torch.no_grad():
        for _ in range(count):
            s, p, a, b, fit, size = views.batch(1000)
            qs, qp, qf = net(s, p)
            A.append(qs.softmax(1)), B.append(qp.softmax(1)), X.append(a), Y.append(b), E.append((qf - fit).abs()), D.append(size)
    net.train()
    A, B, X, Y, E, D = torch.cat(A), torch.cat(B), torch.cat(X), torch.cat(Y), torch.cat(E), np.concatenate(D)
    text = []
    for lo, hi in ((9, 12), (12, 16), (16, 24), (24, 200)):
        k = torch.from_numpy((D >= lo) & (D < hi))
        v, c = A[k].max(1)
        sure = v > 0.9
        wrong = sure & (c != X[k]) & (c != OTHER)
        real = X[k] != OTHER
        h = k & (Y >= 0)
        text.append(f'{lo}px right {100 * (c == X[k]).float().mean():.1f}% sure {100 * (sure & (c == X[k]) & real).sum() / real.sum():.1f}% '
                    f'wrong {100 * wrong.float().mean():.2f}% plate {100 * (B[h].argmax(1) == Y[h]).float().mean():.1f}% off {np.round(E[k].nanmean(0).numpy(), 3)}')
    return ' | '.join(text)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('part', choices=['finder', 'reader', 'plate'])
    ap.add_argument('--scenes', action='append', required=True)
    ap.add_argument('--check', required=True)
    ap.add_argument('--extra')
    ap.add_argument('--steps', type=int, default=6000)
    ap.add_argument('--batch', type=int, default=0)
    ap.add_argument('--rate', type=float, default=3e-3)
    ap.add_argument('--threads', type=int, default=1)
    ap.add_argument('--start')
    ap.add_argument('--out', required=True)
    a = ap.parse_args()
    torch.set_num_threads(a.threads)
    cv2.setNumThreads(1)
    torch.manual_seed(1)
    rng = np.random.default_rng(2)
    scenes, check = Scenes(a.scenes), Scenes([a.check])
    finder = a.part == 'finder'
    net = nets.Finder() if finder else nets.Reader(CLASSES, len(PLATES))
    if a.start:
        net.load_state_dict(torch.load(a.start, weights_only=True))
    size = a.batch or (20 if finder else 160)
    views, held = Views(scenes, rng, a.part == 'plate'), Views(check, np.random.default_rng(3))
    extra = np.load(a.extra) if a.extra else None
    if extra is not None:
        extra = [torch.from_numpy(extra[k]).permute(0, 3, 1, 2) for k in ('sign', 'plate')]
    learning = net.plate.parameters() if a.part == 'plate' else net.parameters()
    opt = torch.optim.AdamW(learning, a.rate, weight_decay=0.02)
    plan = torch.optim.lr_scheduler.OneCycleLR(opt, a.rate, total_steps=a.steps, pct_start=0.1, final_div_factor=200)
    mean, start = None, time.time()
    for step in range(1, a.steps + 1):
        if finder:
            x, *rest = finder_batch(scenes, rng.integers(0, len(scenes), size), rng, True)
            loss = finder_loss(net(recolour(x, rng)), *rest)
        elif a.part == 'plate':
            _, p, _, lb, _, _ = views.batch(size)
            loss = F.cross_entropy(net.plate(nets.level(recolour(p, rng))), lb, ignore_index=NO_PLATE_LABEL)
        else:
            s, p, la, lb, lf, _ = views.batch(size)
            if extra is not None:
                k = torch.from_numpy(rng.integers(0, len(extra[0]), size // 8))
                s, p = torch.cat([s, extra[0][k].float()]), torch.cat([p, extra[1][k].float()])
                la, lb = torch.cat([la, torch.full((len(k),), OTHER)]), torch.cat([lb, torch.full((len(k),), NO_PLATE_LABEL)])
                lf = torch.cat([lf, torch.full((len(k), 3), math.nan)])
            qs, qp, qf = net(recolour(s, rng), recolour(p, rng))
            known = ~lf[:, 0].isnan()
            loss = (F.cross_entropy(qs, la) + 0.5 * F.cross_entropy(qp, lb, ignore_index=NO_PLATE_LABEL) +
                    4 * F.smooth_l1_loss(qf[known], lf[known], beta=0.03))
        opt.zero_grad()
        loss.backward()
        torch.nn.utils.clip_grad_norm_(net.parameters(), 5)
        opt.step()
        plan.step()
        mean = loss.item() if mean is None else 0.98 * mean + 0.02 * loss.item()
        if step % 100 == 0:
            print(f'{step} loss {mean:.4f} {time.time() - start:.0f}s cpu {time.process_time():.0f}s', flush=True)
        if step % 1000 == 0 or step == a.steps:
            print('  ', check_finder(net, check) if finder else check_reader(net, held), flush=True)
            torch.save(net.state_dict(), a.out)


if __name__ == '__main__':
    main()
