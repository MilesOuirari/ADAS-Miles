"""Trains the finder or the reader of the town signs.

usage: train_boards.py finder --first finder.pt --scenes a.npz [--real r.npz] --check c.npz --steps 6000 --out board_finder.pt [--start old.pt]
       train_boards.py reader --scenes a.npz [--real r.npz] --check c.npz --steps 5000 --out board_reader.pt [--start old.pt]
                       [--first finder.pt --finder board_finder.pt]

--first: finished finder of the round signs, its first layer is used and not changed.
--finder (reader): the places where this finder sees a town sign in the drawn scenes though none is there are taught, too. Its
frame may hold more than the board: around the end of a diversion it is as high as the end of a town.
--scenes, --check: from make_scenes.py --boards. --real: from mine_boards.py, a share of every batch.
"""
import argparse
import math
import time

import cv2
import numpy as np
import torch
import torch.nn.functional as F

import nets
from boards import ELSE
from train import Scenes, recolour

S = nets.BOARD_STRIDE
FEWER = 0.3             # share of the look-alikes in real pictures that is used per step: there are 30 for every town sign
MIDDLE = (S - 1) / 2


def view(picture, x, y, w):
    """The part of the picture that the reader sees; same sampling as in the app."""
    W, H, step = nets.BOARD_W, nets.BOARD_H, nets.BOARD_VIEW * w / nets.BOARD_W
    n = max(1, math.ceil(step - 0.25))
    a = np.array([[step / n, 0, x - W * step / 2 + step / n / 2], [0, step / n, y - H * step / 2 + step / n / 2]], np.float64)
    m = cv2.warpAffine(picture, a, (W * n, H * n), flags=cv2.INTER_LINEAR | cv2.WARP_INVERSE_MAP, borderMode=cv2.BORDER_REPLICATE)
    return cv2.resize(m, (W, H), interpolation=cv2.INTER_AREA) if n > 1 else m


class Mix:
    """Drawn scenes and real ones, `share` of them real."""

    def __init__(self, drawn, real, share, rng):
        self.sets = [s for s in (drawn, real) if s is not None]
        for s in self.sets:
            s.real = s is real
        self.share, self.rng = share, rng

    def pick(self):
        s = self.sets[-1 if self.rng.random() < self.share else 0]
        return s, int(self.rng.integers(len(s)))


# -- finder ------------------------------------------------------------------------------
def finder_batch(items, rng, augment):
    pictures, target, weight, place, where = [], [], [], [], []
    for b, (scenes, i) in enumerate(items):
        m, L = scenes.picture(i), scenes.labels[i]
        if augment:                                            # move and zoom, so that boards meet the grid everywhere
            k = math.exp(rng.uniform(-0.25, 0.25))
            sx, sy = rng.uniform(0, S, 2)
            a = np.array([[k, 0, sx - (k - 1) * rng.uniform(0, m.shape[1])], [0, k, sy - (k - 1) * rng.uniform(0, m.shape[0])]])
            m = cv2.warpAffine(m, a, (m.shape[1], m.shape[0]), flags=cv2.INTER_LINEAR if k > 0.9 else cv2.INTER_AREA, borderMode=cv2.BORDER_REFLECT)
            L = L.copy()
            L[:, 0], L[:, 1] = L[:, 0] * k + a[0, 2], L[:, 1] * k + a[1, 2]
            L[:, 2:4] *= k
        h, w = m.shape[0] // S, m.shape[1] // S
        t, q = np.zeros((h, w), np.float32), np.ones((h, w), np.float32)
        yy, xx = np.mgrid[0:h, 0:w]
        cx, cy = xx * S + MIDDLE, yy * S + MIDDLE
        for x, y, bw, bh, cls, ignore in L:
            inside = (np.abs(cx - x) < max(0.6 * bw, 0.8 * S)) & (np.abs(cy - y) < max(0.6 * bh, 0.8 * S))
            if ignore:
                q[inside] = 0
            elif cls == ELSE:
                q[inside] = np.minimum(q[inside], 0.35)        # the reader is there for them
            elif 0 <= x < m.shape[1] and 0 <= y < m.shape[0]:
                rx, ry = max(0.16 * bw, 0.5 * S), max(0.16 * bh, 0.5 * S)
                d = ((cx - x) / rx) ** 2 + ((cy - y) / ry) ** 2
                t = np.maximum(t, np.exp(-0.5 * d) * (d < 4.8))
                u, v = int(np.clip((x + 0.5) // S, 0, w - 1)), int(np.clip((y + 0.5) // S, 0, h - 1))
                t[v, u] = 1
                for j in range(max(0, v - 1), min(h, v + 2)):
                    for k in range(max(0, u - 1), min(w, u + 2)):
                        if abs(x - cx[j, k]) < max(0.4 * bw, 0.71 * S) and abs(y - cy[j, k]) < max(0.4 * bh, 0.71 * S):
                            where.append((b, j, k))
                            place.append(((x - cx[j, k]) / S, (y - cy[j, k]) / S, math.log2(bw / 32), math.log2(bh / 20)))
        pictures.append(np.ascontiguousarray(m))
        target.append(t)
        weight.append(q)
    x = torch.from_numpy(np.stack(pictures)).permute(0, 3, 1, 2).float()
    return (x, torch.from_numpy(np.stack(target)), torch.from_numpy(np.stack(weight)),
            torch.tensor(np.array(where).reshape(-1, 3), dtype=torch.long), torch.tensor(np.array(place, np.float32).reshape(-1, 4)))


def finder_loss(out, target, weight, where, place):
    p = out[:, 0].sigmoid().clamp(1e-5, 1 - 1e-5)
    hit = target > 0.999
    loss = -torch.where(hit, (1 - p) ** 2 * p.log(), (1 - target) ** 4 * p ** 2 * (1 - p).log() * weight)
    loss = loss.sum() / hit.sum().clamp(min=1)
    if len(where):
        loss = loss + 0.6 * F.smooth_l1_loss(out[where[:, 0], 1:, where[:, 1], where[:, 2]], place, beta=0.1)
    return loss


def spots(out, limit):
    """Local maxima of one answer map -> rows of x, y, width, height, score."""
    s = out[0].sigmoid()
    top = F.max_pool2d(s[None, None], 3, 1, 1)[0, 0]
    v, u = torch.nonzero((s == top) & (s > limit), as_tuple=True)
    q = out[1:, v, u]
    return torch.stack([(u + q[0]) * S + MIDDLE, (v + q[1]) * S + MIDDLE, 32 * 2 ** q[2].clamp(-2, 4), 20 * 2 ** q[3].clamp(-2, 4), s[v, u]], 1).numpy()


def check_finder(net, first, scenes, limit=0.3, count=1500):
    net.eval()
    seen, others, false, off = {}, [0, 0], 0, []
    n = min(count, len(scenes))
    with torch.no_grad():
        for i in range(n):
            x = torch.from_numpy(scenes.picture(i)).permute(2, 0, 1)[None].float()
            found = spots(net(x, first(x / 128 - 1))[0], limit)
            used = np.zeros(len(found), bool)
            for x, y, w, h, cls, ignore in scenes.labels[i]:
                near = (np.abs(found[:, 0] - x) < 0.35 * w + 4) & (np.abs(found[:, 1] - y) < 0.35 * h + 4)
                used |= near
                if cls == ELSE or ignore:
                    others[0] += 1
                    others[1] += bool(near.any())
                    continue
                size = '09-13' if h < 13 else '13-18' if h < 18 else '18-28' if h < 28 else '28-  '
                a = seen.setdefault(size, [0, 0])
                a[0] += 1
                a[1] += bool(near.any())
                if near.any():
                    j = np.flatnonzero(near)[0]
                    off.append([abs(found[j, 0] - x) / w, abs(found[j, 1] - y) / h, abs(found[j, 2] / w - 1), abs(found[j, 3] / h - 1)])
            false += int((~used).sum())
    net.train()
    return ('found ' + ' '.join(f'{k}px {100 * b / a:.1f}%' for k, (a, b) in sorted(seen.items())) + f' | other boards {100 * others[1] / max(1, others[0]):.0f}%'
            f' | nothing there, per scene {false / n:.3f} | error x, y, w, h {np.round(np.mean(off, 0), 3) if off else None}')


# -- reader ------------------------------------------------------------------------------
def add_mistakes(scenes, finder, first, limit=0.3):
    finder.eval()
    with torch.no_grad():
        for i, L in enumerate(scenes.labels):
            m = torch.from_numpy(scenes.picture(i)).permute(2, 0, 1)[None].float()
            town = L[(L[:, 4] != ELSE) | (L[:, 5] == 1)]
            new = [(x, y, w, h, ELSE, 0) for x, y, w, h, _ in spots(finder(m, first(m / 128 - 1))[0], limit)
                   if ((np.abs(town[:, 0] - x) > 0.6 * np.maximum(town[:, 2], w)) | (np.abs(town[:, 1] - y) > 0.8 * np.maximum(town[:, 3], h))).all()]
            scenes.labels[i] = np.concatenate([L, np.array(new, np.float32).reshape(-1, 6)])


class Views:
    """Pool of views, cut anew with small mistakes of the finder."""

    def __init__(self, mix, rng):
        self.mix, self.rng = mix, rng

    def batch(self, n):
        r, V, kind, fit, size = self.rng, [], [], [], []
        while len(V) < n:
            scenes, i = self.mix.pick()
            L = scenes.labels[i]
            m = scenes.picture(i)
            for x, y, w, h, cls, ignore in L:
                if ignore or w < 11 or (cls == ELSE and scenes.real and r.random() > FEWER):
                    continue
                k = r.choice([0.3, 1.0, 2.0], p=[0.4, 0.5, 0.1])     # small boards are sometimes found much too wide
                a = x + k * r.normal(0, 0.05) * w + r.normal(0, 0.3), y + k * r.normal(0, 0.06) * h + r.normal(0, 0.3), w * math.exp(k * r.normal(0, 0.14))
                b = h * math.exp(k * r.normal(0, 0.12))
                V.append(view(m, *a))
                kind.append(int(cls))
                fit.append(((x - a[0]) / a[2], (y - a[1]) / a[2], math.log(w / a[2]), math.log(h / b)) if cls != ELSE else (math.nan,) * 4)
                size.append((h, b / a[2]))
            if r.random() < 0.25 or (len(L) == 0 and r.random() < 0.7):
                w = math.exp(r.uniform(math.log(14), math.log(120)))
                x, y = r.uniform(0, m.shape[1]), r.uniform(0, m.shape[0])
                if (np.hypot(L[:, 0] - x, L[:, 1] - y) > 0.6 * L[:, 2] + 0.4 * w).all():
                    V.append(view(m, x, y, w))
                    kind.append(ELSE)
                    fit.append((math.nan,) * 4)
                    size.append((0.65 * w, 0.65))
        return (torch.from_numpy(np.stack(V)).permute(0, 3, 1, 2).float(), torch.tensor(kind), torch.tensor(fit, dtype=torch.float32), np.array(size))


def check_reader(net, views, count=5):
    net.eval()
    P, K, D, E = [], [], [], []
    with torch.no_grad():
        for _ in range(count):
            v, k, fit, size = views.batch(1000)
            a, b = net(v)
            P.append(a.softmax(1)), K.append(k), D.append(size[:, 0]), E.append((b - fit).abs())
    net.train()
    P, K, D, E, text = torch.cat(P), torch.cat(K), np.concatenate(D), torch.cat(E), []
    for lo, hi in ((9, 14), (14, 20), (20, 30), (30, 400)):
        k = torch.from_numpy((D >= lo) & (D < hi))
        v, c = P[k].max(1)
        town = K[k] != ELSE
        sure = (v > 0.9) & (c != ELSE)
        text.append(f'{lo}px right {100 * (c == K[k]).float().mean():.1f}% towns surely read {100 * (sure & (c == K[k])).sum() / town.sum():.1f}% '
                    f'others taken for one {100 * (sure & ~town).sum() / (~town).sum():.2f}% mixed up {100 * (sure & town & (c != K[k])).sum() / town.sum():.2f}% '
                    f'off {np.round(E[k].nanmean(0).numpy(), 3)}')
    return ' | '.join(text)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('part', choices=['finder', 'reader'])
    ap.add_argument('--first')
    ap.add_argument('--finder')
    ap.add_argument('--scenes', action='append', required=True)
    ap.add_argument('--real')
    ap.add_argument('--share', type=float, default=0.4, help='of the real pictures')
    ap.add_argument('--check', required=True)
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
    finder = a.part == 'finder'
    first = None
    if a.first:
        whole = nets.Finder()
        whole.load_state_dict(torch.load(a.first, weights_only=True))
        first = whole.body[0].eval().requires_grad_(False)
    net = nets.BoardFinder() if finder else nets.BoardReader()
    if a.start:
        net.load_state_dict(torch.load(a.start, weights_only=True))
    drawn, check = Scenes(a.scenes), Scenes([a.check])
    if a.finder and not finder:
        guide = nets.BoardFinder()
        guide.load_state_dict(torch.load(a.finder, weights_only=True))
        add_mistakes(drawn, guide, first)
    mix = Mix(drawn, Scenes([a.real]) if a.real else None, a.share if a.real else 0.0, rng)
    size = a.batch or (16 if finder else 128)
    views, held = Views(mix, rng), Views(Mix(check, None, 0, np.random.default_rng(4)), np.random.default_rng(3))
    opt = torch.optim.AdamW(net.parameters(), a.rate, weight_decay=0.02)
    plan = torch.optim.lr_scheduler.OneCycleLR(opt, a.rate, total_steps=a.steps, pct_start=0.1, final_div_factor=200)
    mean, start = None, time.time()
    for step in range(1, a.steps + 1):
        if finder:
            x, *rest = finder_batch([mix.pick() for _ in range(size)], rng, True)
            x = recolour(x, rng)
            with torch.no_grad():
                f = first(x / 128 - 1)
            loss = finder_loss(net(x, f), *rest)
        else:
            v, kind, fit, _ = views.batch(size)
            v = recolour(v, rng)
            qk, qf = net(v)
            known = ~fit[:, 0].isnan()
            loss = F.cross_entropy(qk, kind, label_smoothing=0.01) + 4 * F.smooth_l1_loss(qf[known], fit[known], beta=0.03)
        opt.zero_grad()
        loss.backward()
        torch.nn.utils.clip_grad_norm_(net.parameters(), 5)
        opt.step()
        plan.step()
        mean = loss.item() if mean is None else 0.98 * mean + 0.02 * loss.item()
        if step % 100 == 0:
            print(f'{step} loss {mean:.4f} {time.time() - start:.0f}s cpu {time.process_time():.0f}s', flush=True)
        if step % 1000 == 0 or step == a.steps:
            print('  ', check_finder(net, first, check) if finder else check_reader(net, held), flush=True)
            torch.save(net.state_dict(), a.out)


if __name__ == '__main__':
    main()
