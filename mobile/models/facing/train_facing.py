"""Trains the facing network.

usage: train_facing.py --cuts cuts.npz --weights yolox_s.pth --out facing.pt --minutes 90 [--without scene,...] [--start old.pt]
"""
import argparse
import math
import queue
import threading
import time

import numpy as np
import torch
import torch.nn.functional as F

import facing_data as data
from facing_net import BINS, MEAN_SIZE, FacingNet
from together import Together

SHARP = 12.0                                                  # how narrow the wanted distribution of the directions is
SIZE = 2.0


def loss_of(out, heading, size, whole):
    centre = torch.arange(BINS) * (2 * math.pi / BINS)
    want = torch.softmax(SHARP * torch.cos(heading[:, None] - centre), 1)
    turn = -(want * F.log_softmax(out[:, :BINS], 1)).sum(1).mean()
    e = F.smooth_l1_loss(out[:, BINS:], torch.log(size / torch.tensor(MEAN_SIZE)), beta=0.1, reduction='none').mean(1)
    return turn, (e * whole).sum() / whole.sum().clamp(min=1)


def main():
    p = argparse.ArgumentParser()
    for a in ('cuts', 'weights', 'out', 'start', 'without'):
        p.add_argument('--' + a, default='')
    p.add_argument('--minutes', type=float, default=60)
    p.add_argument('--batch', type=int, default=48)
    p.add_argument('--rate', type=float, default=1.5e-3)
    p.add_argument('--inner', type=float, default=0.15, help='rate of the encoder against the head')
    p.add_argument('--seed', type=int, default=1)
    p.add_argument('--part', type=int, default=0, help='number of this process, see together.py')
    p.add_argument('--parts', type=int, default=1)
    a = p.parse_args()
    torch.set_num_threads(1)
    seed = a.seed + 100 * a.part
    torch.manual_seed(seed)
    cuts = data.Cuts(a.cuts, without=a.without.split(','))
    print(len(cuts), 'cut-outs, by group', np.bincount(cuts.rows[:, 2].astype(int)), flush=True)

    net = FacingNet()
    known = torch.load(a.weights, map_location='cpu', weights_only=True)['model']
    net.backbone.load_state_dict({k[len('backbone.backbone.'):]: v for k, v in known.items() if k.startswith('backbone.backbone.')})
    if a.start:
        net.load_state_dict(torch.load(a.start, map_location='cpu', weights_only=True))
    net = net.to(memory_format=torch.channels_last)
    kept = {k: v.detach().clone() for k, v in net.state_dict().items()}
    slow = [q for part in (net.backbone.dark4, net.backbone.dark5) for q in part.parameters()]
    ids = {id(q) for q in net.backbone.parameters()}
    rest = [q for q in net.parameters() if id(q) not in ids]
    opt = torch.optim.AdamW([dict(params=slow, scale=a.inner), dict(params=rest, scale=1.0)], lr=a.rate, weight_decay=0.05)
    team = Together(a.out + '.parts', a.part, a.parts)
    trained = [k for k in kept if not k.startswith(('backbone.stem', 'backbone.dark2', 'backbone.dark3'))]

    batches = queue.Queue(4)

    def feed():
        rng = np.random.default_rng(seed)
        while True:
            pick = rng.choice(len(cuts), a.batch, p=cuts.weight)
            batches.put([torch.from_numpy(np.stack(x)) for x in zip(*[data.sample(rng, cuts, i) for i in pick])])

    threading.Thread(target=feed, daemon=True).start()
    began, mean, step, k = time.time(), np.zeros(3), 0, 0.0
    while k < 1:
        step += 1
        k = min(1.0, (time.time() - began) / 60 / a.minutes)
        for g in opt.param_groups:
            g['lr'] = a.rate * g['scale'] * min(1.0, step / 150) * (0.02 + 0.98 * 0.5 * (1 + math.cos(math.pi * k)))
        net.train()
        for m in net.backbone.modules():
            if isinstance(m, torch.nn.BatchNorm2d):
                m.eval()
        x, heading, size, whole = batches.get()
        with torch.autocast('cpu', dtype=torch.bfloat16):
            out = net(x.to(memory_format=torch.channels_last), fixed_start=True)
        out = out.float()
        turn, large = loss_of(out, heading, size, whole)
        opt.zero_grad(set_to_none=True)
        (turn + SIZE * large).backward()
        if not torch.isfinite(torch.nn.utils.clip_grad_norm_(net.parameters(), 5.0)):
            continue
        opt.step()
        if step % 25 == 0:
            team.mix(net, trained)
        with torch.no_grad():
            decay = min(0.998, step / (step + 20))
            for name, v in net.state_dict().items():
                if v.dtype.is_floating_point:
                    kept[name].lerp_(v, 1 - decay)
                else:
                    kept[name].copy_(v)
            best = out[:, :BINS].argmax(1) * (2 * math.pi / BINS)
            mean += [turn.item(), large.item(), (torch.cos(best - heading) < -0.707).float().mean().item()]
        if step % 100 == 0:
            print(f'{step} direction {mean[0] / 100:.3f} size {mean[1] / 100:.4f} reversed {mean[2] / 100:.3f}  '
                  f'{(time.time() - began) / step * 1000 / a.batch:.1f} ms per cut-out', flush=True)
            mean[:] = 0
        if a.part == 0 and (step % 500 == 0 or k >= 1):
            torch.save(kept, a.out)


if __name__ == '__main__':
    main()
