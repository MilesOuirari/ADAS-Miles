"""Trains the scene network.

usage: train_scene.py --a2d2 FOLDER --comma FOLDER --cache FOLDER --weights yolox_s.pth --out scene.pt --steps 12000 [--minutes 150] [--start old.pt]
"""
import argparse
import math
import queue
import threading
import time

import numpy as np
import torch
import torch.nn.functional as F

import scene_data as data
from scene_net import FAR_FOCAL, SURFACES, SceneNet, quarters
from together import Together

# Rare and thin surfaces count more, large and easy ones less.
WEIGHT = dict(ROAD=1, MARKING=2, CROSSING=3, SIDEWALK=1.5, PARKING=1.5, GREEN=1, TREE=.7, BUILDING=1, BARRIER=1.6, POLE=3,
              TRAFFIC_LIGHT=6, SIGN=3, MOVING=1, SKY=.5, OTHER=1, LAMP=6)
BORDER = 3.0                                                  # the edge of the road is what the map lives from


def loss_of(raw, codes, border, table, weight):
    log_p = F.log_softmax(quarters(raw.float()), 1)
    allowed = table[codes.long()].permute(0, 3, 1, 2)         # [N, S, H, W]
    known = allowed.sum(1) > 0
    joint = torch.logsumexp(log_p + allowed.clamp(min=1e-30).log(), 1)
    w = (allowed * weight[None, :, None, None]).sum(1) / allowed.sum(1).clamp(min=1)
    w = torch.where(border, w * BORDER, w) * known
    return -(joint * w).sum() / w.sum().clamp(min=1)


STANDING = [data.S[s] for s in ('BUILDING', 'TREE', 'POLE', 'LAMP', 'TRAFFIC_LIGHT', 'SIGN', 'BARRIER')]
FAR_WEIGHT = np.ones(256, np.float32)                         # the road is known from the camera angles, what stands is not
FAR_WEIGHT[STANDING] = 3
FAR_WEIGHT[[data.S[s] for s in ('ROAD', 'MARKING', 'CROSSING')] + [data.HATCHED]] = 0.3


def loss_far(raw, codes, far, table):
    y = F.pixel_shuffle(raw.float(), 2)[:, 0]                 # same order of the quarters
    near = torch.exp(far) * 500 / FAR_FOCAL                   # metres for a usual focal length; what is near is rare in the data
    w = table[codes.long()] * (far > 0) * (1 + 2.0 * (near < 20) + 2.0 * (near < 10))
    return ((y - far).abs() * w).sum() / w.sum().clamp(min=1)


def feed(args, batch, out, seed):
    """Makes batches for ever. New scenes are taken in as soon as they are there."""
    rng = np.random.default_rng(seed)
    street = comma = None
    count = 0
    while True:
        if count % 200 == 0:
            street = data.Street(args.a2d2, args.cache, without=args.without.split(','))
            comma = data.Comma10k(args.comma) if args.comma else []
            scenes = {}
            for i, f in enumerate(street.frames):
                scenes.setdefault(f['scene'], []).append(i)
            share = np.array([len(v) ** 0.5 for v in scenes.values()])      # long scenes must not drown the short ones
            lists = list(scenes.values())
            print(f'pictures: {len(street)} in {len(lists)} scenes, {len(comma)} comma10k', flush=True)
        items = []
        while len(items) < batch:
            if len(comma) and rng.random() < args.comma_share:
                item = comma.get(int(rng.integers(len(comma))))
            else:
                item = street.get(int(rng.choice(lists[rng.choice(len(lists), p=share / share.sum())])))
            if item[0] is not None:
                items.append(data.sample(rng, item))
        out.put([torch.from_numpy(np.stack(x)) for x in zip(*items)])
        count += 1


def main():
    p = argparse.ArgumentParser()
    for a in ('a2d2', 'comma', 'cache', 'weights', 'out', 'start'):
        p.add_argument('--' + a, default='')
    p.add_argument('--size', default='s')
    p.add_argument('--steps', type=int, default=12000)
    p.add_argument('--minutes', type=float, default=1e9, help='finishes earlier if the time is up')
    p.add_argument('--batch', type=int, default=8)
    p.add_argument('--rate', type=float, default=1.5e-3)
    p.add_argument('--comma_share', type=float, default=0.25)
    p.add_argument('--threads', type=int, default=1)
    p.add_argument('--seed', type=int, default=1)
    p.add_argument('--without', default='')
    p.add_argument('--part', type=int, default=0, help='number of this process, see together.py')
    p.add_argument('--parts', type=int, default=1)
    args = p.parse_args()
    torch.set_num_threads(args.threads)
    args.seed += 100 * args.part
    torch.manual_seed(args.seed)

    net = SceneNet(args.size)
    known = torch.load(args.weights, map_location='cpu', weights_only=True)['model']
    net.backbone.load_state_dict({k[len('backbone.backbone.'):]: v for k, v in known.items() if k.startswith('backbone.backbone.')})
    if args.start:
        net.load_state_dict(torch.load(args.start, map_location='cpu', weights_only=True), strict=False)
    net = net.to(memory_format=torch.channels_last)
    kept = {k: v.detach().clone() for k, v in net.state_dict().items()}     # running mean of the weights

    slow = [q for part in (net.backbone.dark3, net.backbone.dark4, net.backbone.dark5) for q in part.parameters()]
    ids = {id(q) for q in net.backbone.parameters()}
    rest = [q for q in net.parameters() if id(q) not in ids]
    opt = torch.optim.AdamW([dict(params=slow, scale=0.15), dict(params=rest, scale=1.0)], lr=args.rate, weight_decay=0.02)
    table, far_table = torch.from_numpy(data.TABLE), torch.from_numpy(FAR_WEIGHT)
    weight = torch.tensor([float(WEIGHT[s]) for s in SURFACES])

    team = Together(args.out + '.parts', args.part, args.parts)
    trained = [k for k in kept if not k.startswith(('backbone.stem', 'backbone.dark2'))]
    batches = queue.Queue(4)
    threading.Thread(target=feed, args=(args, args.batch, batches, args.seed), daemon=True).start()
    began, mean = time.time(), 0.0
    for step in range(1, args.steps + 1):
        k = min(1.0, max(step / args.steps, (time.time() - began) / 60 / args.minutes))
        rate = args.rate * min(1.0, step / 200) * (0.02 + 0.98 * 0.5 * (1 + math.cos(math.pi * k)))
        for g in opt.param_groups:
            g['lr'] = rate * g['scale']
        net.train()
        for m in net.backbone.modules():                      # few pictures per step: keep the statistics of COCO
            if isinstance(m, torch.nn.BatchNorm2d):
                m.eval()
        x, codes, border, far = batches.get()
        with torch.autocast('cpu', dtype=torch.bfloat16):
            raw, raw_far = net(x.to(memory_format=torch.channels_last), fixed_start=True)
        surface_loss, far_loss = loss_of(raw, codes, border, table, weight), loss_far(raw_far, codes, far, far_table)
        loss = surface_loss + 0.5 * far_loss
        opt.zero_grad(set_to_none=True)
        loss.backward()
        torch.nn.utils.clip_grad_norm_(net.parameters(), 5.0)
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
        mean += np.array([surface_loss.item(), far_loss.item()])
        if step % 50 == 0:
            print(f'{step} surface {mean[0] / 50:.4f} distance {mean[1] / 50:.4f}  {(time.time() - began) / step * 1000 / args.batch:.0f} ms per picture', flush=True)
            mean = 0.0
        last = k >= 1
        if args.part == 0 and (step % 250 == 0 or last):
            torch.save(kept, args.out)
        if last:
            break


if __name__ == '__main__':
    main()
