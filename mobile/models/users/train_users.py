"""Trains the added branches of the users network; the published YOLOX inside stays as it is.

usage: train_users.py --a2d2 FOLDER --fine FOLDER --lights lights.json --weights yolox_s.pth --out users.pt --minutes 120 [--start old.pt]
"""
import argparse
import math
import queue
import threading
import time

import numpy as np
import torch
import torch.nn.functional as F

import users_data as data
from together import Together
from users_net import BINS, MEAN_SIZE, UsersNet

STEPS = (8, 16, 32)
SHARP = 12.0                                                  # of the wanted directions: 17 degrees wide, about one step
SIDE = 2.0


def grid(h, w, step):
    y, x = torch.meshgrid(torch.arange(h), torch.arange(w), indexing='ij')
    return x.reshape(-1).float(), y.reshape(-1).float(), torch.full((h * w,), float(step))


def boxes_of(raw, x, y, step):
    """[..., 4] numbers of a cell to corners in network pixels."""
    cx, cy = (raw[..., 0] + x) * step, (raw[..., 1] + y) * step
    w, h = raw[..., 2].clamp(max=6).exp() * step, raw[..., 3].clamp(max=6).exp() * step
    return torch.stack((cx - w / 2, cy - h / 2, cx + w / 2, cy + h / 2), -1)


def shared(a, b):
    """Shared area of every a [n, 4] with every b [m, 4]."""
    lo, hi = torch.maximum(a[:, None, :2], b[None, :, :2]), torch.minimum(a[:, None, 2:], b[None, :, 2:])
    return (hi - lo).clamp(min=0).prod(-1)


def area(b):
    return (b[..., 2:] - b[..., :2]).clamp(min=0).prod(-1)


def responsible(found, people, cells):
    """Cells whose own box shows a labelled road user: (image, cell, person) numbers.

    Direction and size are learned exactly at the cells that will report this road user in the app.
    """
    x, y, step = cells
    box = torch.cat([b.flatten(2) for b, _ in found], 2).permute(0, 2, 1).float()
    p = torch.cat([s.flatten(2) for _, s in found], 2).permute(0, 2, 1).float().sigmoid()
    one = p[..., 1:] * p[..., :1]                             # person, bicycle, car, motorcycle, bus, train, truck, light
    kinds = torch.stack((one[..., [2, 4, 5, 6]].sum(-1), one[..., [0, 1, 3]].amax(-1), one[..., 0]), -1)
    out = []
    for n, truth in enumerate(people):
        if not len(truth):
            continue
        b = boxes_of(box[n], x, y, step)
        use = (kinds[n].amax(-1) > 0.08).nonzero()[:, 0]
        if not len(use):
            continue
        own, t = b[use], torch.from_numpy(truth[:, 1:5])
        both = shared(own, t)
        iou = both / (area(own)[:, None] + area(t)[None] - both).clamp(min=1e-6)
        group = torch.from_numpy(truth[:, 0]).long()
        middle = ((own[:, None, 0] + own[:, None, 2]) - (t[None, :, 0] + t[None, :, 2])).abs() / 2
        part = (group == data.TWO_WHEELS)[None] & (both > 0.75 * area(own)[:, None]) & (middle < 0.3 * (t[:, 2] - t[:, 0])[None]) & (iou > 0.2)
        fits = torch.where((iou > 0.5) | part, iou, torch.zeros(())) * (kinds[n][use][:, group] > 0.08)
        best, who = fits.max(1)
        for g in range(len(truth)):
            c = ((who == g) & (best > 0)).nonzero()[:, 0]
            c = c[(best[c] * kinds[n][use[c], group[g]]).argsort(descending=True)[:10]]
            out += [(n, int(use[k]), g) for k in c]
    return out


def facing_loss(facing, chosen, people):
    if not chosen:
        return facing[0].sum() * 0, facing[0].sum() * 0, 0.0
    n, c, g = (torch.tensor(v) for v in zip(*chosen))
    all_cells = torch.cat([f.flatten(2) for f in facing], 2).float()
    v = all_cells[n, :, c]
    truth = torch.from_numpy(np.stack([people[i][j] for i, _, j in chosen]))
    # Every road user counts the same, however many cells see it.
    count = {}
    for i, _, j in chosen:
        count[i, j] = count.get((i, j), 0) + 1
    w = torch.tensor([1.0 / count[i, j] for i, _, j in chosen])
    # Seen from the side they are rare in the data, but every crossing car looks like that.
    aside = 1 + SIDE * torch.sin(truth[:, 5]).abs() * (truth[:, 0] != data.PERSON)
    centre = torch.arange(BINS) * (2 * math.pi / BINS)
    off = torch.cos(truth[:, 5:6] - centre)
    want = torch.softmax(SHARP * off, 1)
    log_p = torch.log_softmax(v[:, :BINS], 1)
    direction = (want * (want.log() - log_p)).sum(1)
    best = centre[log_p.argmax(1)]
    error = torch.rad2deg(torch.acos(torch.cos(best - truth[:, 5]).clamp(-1, 1)))
    size = F.smooth_l1_loss(v[:, BINS:], torch.log(truth[:, 6:9].clamp(min=0.2) / torch.tensor(MEAN_SIZE)), beta=0.1, reduction='none').mean(1)
    sure = 0.1 + 0.9 * truth[:, 9]
    return (direction * w * aside).sum() / (w * aside).sum(), (size * w * sure).sum() / (w * sure).sum(), float(error.median())


def light_loss(raw_box, raw_score, lights):
    """Boxes, being a light at all, colour, arrow. lights: x0, y0, x1, y1, colour (-1 unknown, -2 leave open), arrow."""
    n, _, h, w = raw_box.shape
    x, y, step = grid(h, w, 8)
    box, score = raw_box.flatten(2).permute(0, 2, 1).float(), raw_score.flatten(2).permute(0, 2, 1).float()
    want, count = torch.zeros(n, h * w), torch.ones(n, h * w)
    chosen = []
    for i, truth in enumerate(lights):
        t = torch.from_numpy(truth)
        for j in range(len(t)):
            x0, y0, x1, y1 = (float(q) for q in t[j, :4])
            inside = ((x + 0.5) * 8 > x0 - 4) & ((x + 0.5) * 8 < x1 + 4) & ((y + 0.5) * 8 > y0 - 4) & ((y + 0.5) * 8 < y1 + 4)
            if t[j, 4] < -1.5 or y1 - y0 < data.SMALLEST_LIGHT or x1 - x0 < 1.5:
                count[i, inside & (want[i] == 0)] = 0
                continue
            d = torch.maximum((x + 0.5 - (x0 + x1) / 16).abs(), (y + 0.5 - (y0 + y1) / 16).abs())
            c = (d < 1.0).nonzero()[:, 0]
            count[i, inside] = 0                              # neither yes nor no beside the middle
            want[i, c], count[i, c] = 1, 1
            chosen += [(i, int(k), j) for k in c]
    p = score[..., 0].sigmoid()
    ce = F.binary_cross_entropy_with_logits(score[..., 0], want, reduction='none')
    focus = torch.where(want > 0, 0.6 * (1 - p) ** 1.5, 0.4 * p ** 1.5)
    there = (ce * focus * count).sum() / max(1.0, float(want.sum()))
    if not chosen:
        return there, box.sum() * 0, box.sum() * 0
    i, c, j = (torch.tensor(v) for v in zip(*chosen))
    t = torch.from_numpy(np.stack([lights[a][b] for a, _, b in chosen]))
    b = boxes_of(box[i, c], x[c], y[c], step[c])
    both = (torch.minimum(b[:, 2:], t[:, 2:4]) - torch.maximum(b[:, :2], t[:, :2])).clamp(min=0).prod(-1)
    iou = both / (area(b) + area(t[:, :4]) - both).clamp(min=1e-6)
    want_size = torch.log((t[:, 2:4] - t[:, :2]) / 8)
    where = (1 - iou).mean() + 0.3 * F.smooth_l1_loss(box[i, c, 2:], want_size, beta=0.1)
    s = score[i, c]
    colour, arrow = t[:, 4].long(), t[:, 5].long()
    weight = torch.tensor([1.0, 2.0, 2.0, 1.0, 1.5])
    state = s.sum() * 0
    if (colour >= 0).any():
        state = state + F.cross_entropy(s[colour >= 0, 1:6], colour[colour >= 0], weight=weight, label_smoothing=0.02)
    if (arrow >= 0).any():
        state = state + 0.5 * F.cross_entropy(s[arrow >= 0, 6:9], arrow[arrow >= 0], weight=torch.tensor([1.5, 1.0, 2.0]), label_smoothing=0.02)
    return there, where, state


def feed(args, out):
    rng = np.random.default_rng(args.seed)
    count, users, weight = 0, None, None
    while True:
        if count % 250 == 0:
            users = data.Users(args.a2d2, args.fine, args.lights, without=args.without.split(','))
            # Rare things first: people, cycles, lights, lorries.
            weight = np.empty(len(users))
            for i, f in enumerate(users.frames):
                kinds = [data.GROUP.get(b['cls'], 0) for b in f['boxes'] or []]
                seen = users.lights.get((f['scene'], f['id']), [])
                weight[i] = (0.5 + min(4, len(kinds)) * 0.3 + 1.5 * min(3, sum(k > 0 for k in kinds)) + 0.8 * min(3, len(seen))
                             + sum(b['cls'] in ('Truck', 'Bus') for b in f['boxes'] or []) * 0.5
                             + 1.5 * min(3, sum(abs(np.sin(b['heading'])) > 0.6 for b in f['boxes'] or [])))
            weight /= weight.sum()
            print(f'{len(users)} pictures', flush=True)
        got = [data.sample(rng, users, int(i)) for i in rng.choice(len(users), args.batch, p=weight)]
        out.put((torch.from_numpy(np.stack([g[0] for g in got])), [g[1] for g in got], [g[2] for g in got]))
        count += 1


def main():
    p = argparse.ArgumentParser()
    for a in ('a2d2', 'fine', 'lights', 'weights', 'out', 'start', 'without'):
        p.add_argument('--' + a, default='')
    p.add_argument('--size', default='s')
    p.add_argument('--minutes', type=float, default=120)
    p.add_argument('--batch', type=int, default=8)
    p.add_argument('--rate', type=float, default=2e-3)
    p.add_argument('--threads', type=int, default=1)
    p.add_argument('--seed', type=int, default=1)
    p.add_argument('--part', type=int, default=0, help='number of this process, see together.py')
    p.add_argument('--parts', type=int, default=1)
    args = p.parse_args()
    torch.set_num_threads(args.threads)
    args.seed += 100 * args.part
    torch.manual_seed(args.seed)

    net = UsersNet(args.size)
    net.base.load_state_dict(torch.load(args.weights, map_location='cpu', weights_only=True)['model'])
    if args.start:
        old, now = torch.load(args.start, map_location='cpu', weights_only=True), net.state_dict()
        fits = {k: v for k, v in old.items() if k in now and v.shape == now[k].shape}      # a branch with a new shape starts afresh
        print(f'{len(fits)} of {len(now)} parts taken over', flush=True)
        net.load_state_dict(fits, strict=False)
    net = net.to(memory_format=torch.channels_last)
    mine = [q for q in net.parameters() if q.requires_grad]
    opt = torch.optim.AdamW(mine, lr=args.rate, weight_decay=0.02)
    kept = {k: v.detach().clone() for k, v in net.state_dict().items()}
    moving = [k for k in kept if not k.startswith('base.')]

    team = Together(args.out + '.parts', args.part, args.parts)
    batches = queue.Queue(4)
    threading.Thread(target=feed, args=(args, batches), daemon=True).start()
    began, step, mean = time.time(), 0, np.zeros(6)
    while True:
        step += 1
        k = min(1.0, (time.time() - began) / 60 / args.minutes)
        opt.param_groups[0]['lr'] = args.rate * min(1.0, step / 200) * (0.02 + 0.98 * 0.5 * (1 + math.cos(math.pi * k)))
        x, people, lights = batches.get()
        net.train()
        with torch.autocast('cpu', dtype=torch.bfloat16):
            with torch.no_grad():
                d2, fields = net.features(x.to(memory_format=torch.channels_last))
                found = net.published(fields)
            facing, light_box, light_score = net.added(d2, fields)
        cells = [torch.cat(v) for v in zip(*[grid(*b.shape[2:], s) for (b, _), s in zip(found, STEPS)])]
        direction, size, error = facing_loss(facing, responsible(found, people, cells), people)
        there, where, state = light_loss(light_box, light_score, lights)
        loss = direction + size + 2 * there + where + state
        opt.zero_grad(set_to_none=True)
        loss.backward()
        torch.nn.utils.clip_grad_norm_(mine, 10.0)
        opt.step()
        if step % 25 == 0:
            team.mix(net, moving)
        with torch.no_grad():
            now = net.state_dict()
            decay = min(0.998, step / (step + 20))
            for name in moving:
                if now[name].dtype.is_floating_point:
                    kept[name].lerp_(now[name], 1 - decay)
                else:
                    kept[name].copy_(now[name])
        mean += [v if isinstance(v, float) else v.item() for v in (direction, size, error, there, where, state)]
        if step % 50 == 0:
            m = mean / 50
            print(f'{step} direction {m[0]:.3f} size {m[1]:.4f} median {m[2]:.0f} deg | light {m[3]:.3f} box {m[4]:.3f} state {m[5]:.3f}  '
                  f'{(time.time() - began) / step * 1000 / args.batch:.0f} ms per picture', flush=True)
            mean[:] = 0
        if args.part == 0 and (step % 250 == 0 or k >= 1):
            torch.save(kept, args.out)
        if k >= 1:
            break


if __name__ == '__main__':
    main()
