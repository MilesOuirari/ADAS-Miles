"""The losses of ../users/train_users.py for whole batches on the card. The same numbers; test_colab.py compares them.

People are [N, G, 10], lights [N, L, 6] with rows as in users_data.Users.truth, filled up with rows whose first (people) or
third (lights) number is below zero.
"""
import math

import torch
import torch.nn.functional as F

import train_users
import users_data as data
from users_net import BINS, MEAN_SIZE

PICKED = 10                                                   # cells that learn from one road user, at most


def cells_of(maps, steps, device):
    """x, y, step of every cell of the maps, one after the other."""
    parts = []
    for m, step in zip(maps, steps):
        y, x = torch.meshgrid(torch.arange(m.shape[2], device=device), torch.arange(m.shape[3], device=device), indexing='ij')
        parts.append(torch.stack((x.reshape(-1).float(), y.reshape(-1).float(), torch.full((x.numel(),), float(step), device=device))))
    return torch.cat(parts, 1).unbind(0)


def responsible(found, people, cells):
    """(picture, cell, road user) for the cells whose own box shows a labelled road user."""
    x, y, step = cells
    box = torch.cat([b.flatten(2) for b, _ in found], 2).permute(0, 2, 1).float()
    p = torch.cat([s.flatten(2) for _, s in found], 2).permute(0, 2, 1).float().sigmoid()
    one = p[..., 1:] * p[..., :1]
    kinds = torch.stack((one[..., [2, 4, 5, 6]].sum(-1), one[..., [0, 1, 3]].amax(-1), one[..., 0]), -1)      # [N, C, 3]
    own, t = train_users.boxes_of(box, x, y, step)[:, :, None], people[:, None, :, 1:5]
    both = (torch.minimum(own[..., 2:], t[..., 2:]) - torch.maximum(own[..., :2], t[..., :2])).clamp(min=0).prod(-1)       # [N, C, G]
    size = train_users.area(own)
    iou = both / (size + train_users.area(t) - both).clamp(min=1e-6)
    group = people[..., 0].long()
    middle = ((own[..., 0] + own[..., 2]) - (t[..., 0] + t[..., 2])).abs() / 2
    part = (group == data.TWO_WHEELS)[:, None] & (both > 0.75 * size) & (middle < 0.3 * (t[..., 2] - t[..., 0])) & (iou > 0.2)
    sure = kinds.gather(2, group.clamp(min=0)[:, None].expand(-1, kinds.shape[1], -1))
    fits = torch.where((iou > 0.5) | part, iou, 0.0) * (sure > 0.08) * (group >= 0)[:, None]
    best = fits.amax(2, keepdim=True)
    first = torch.zeros_like(fits, dtype=torch.bool).scatter_(2, fits.argmax(2, keepdim=True), True)
    value = torch.where(first & (best > 0), fits * sure, 0.0)
    top, at = value.topk(min(PICKED, value.shape[1]), 1)      # [N, 10, G]
    n, k, g = (top > 0).nonzero(as_tuple=True)
    return n, at[n, k, g], g


def facing_loss(facing, chosen, people):
    n, c, g = chosen
    v = torch.cat([f.flatten(2) for f in facing], 2).float()
    if not len(n):
        return v.sum() * 0, v.sum() * 0, 0.0
    v, truth = v[n, :, c], people[n, g]
    count = torch.zeros(people.shape[:2], device=v.device).index_put_((n, g), torch.ones(len(n), device=v.device), accumulate=True)
    w = 1 / count[n, g]
    aside = 1 + train_users.SIDE * torch.sin(truth[:, 5]).abs() * (truth[:, 0] != data.PERSON)
    centre = torch.arange(BINS, device=v.device) * (2 * math.pi / BINS)
    want = torch.softmax(train_users.SHARP * torch.cos(truth[:, 5:6] - centre), 1)
    log_p = torch.log_softmax(v[:, :BINS], 1)
    direction = (want * (want.log() - log_p)).sum(1)
    error = torch.rad2deg(torch.acos(torch.cos(centre[log_p.argmax(1)] - truth[:, 5]).clamp(-1, 1)))
    mean = torch.tensor(MEAN_SIZE, device=v.device)
    size = F.smooth_l1_loss(v[:, BINS:], torch.log(truth[:, 6:9].clamp(min=0.2) / mean), beta=0.1, reduction='none').mean(1)
    sure = 0.1 + 0.9 * truth[:, 9]
    return (direction * w * aside).sum() / (w * aside).sum(), (size * w * sure).sum() / (w * sure).sum(), error.median()


def light_loss(raw_box, raw_score, lights):
    device = raw_box.device
    x, y, step = cells_of([raw_box], [8], device)
    box, score = raw_box.flatten(2).permute(0, 2, 1).float(), raw_score.flatten(2).permute(0, 2, 1).float()
    x0, y0, x1, y1 = lights[:, None, :, :4].unbind(-1)        # [N, 1, L]
    there = lights[:, None, :, 2] > -1e5
    px, py = (x[None, :, None] + 0.5), (y[None, :, None] + 0.5)
    inside = there & (px * 8 > x0 - 4) & (px * 8 < x1 + 4) & (py * 8 > y0 - 4) & (py * 8 < y1 + 4)
    open_ = (lights[:, None, :, 4] < -1.5) | (y1 - y0 < data.SMALLEST_LIGHT) | (x1 - x0 < 1.5)
    chosen = there & ~open_ & (torch.maximum((px - (x0 + x1) / 16).abs(), (py - (y0 + y1) / 16).abs()) < 1.0)
    want = chosen.any(2).float()
    count = torch.where(want > 0, 1.0, (~inside.any(2)).float())
    p = score[..., 0].sigmoid()
    ce = F.binary_cross_entropy_with_logits(score[..., 0], want, reduction='none')
    focus = torch.where(want > 0, 0.6 * (1 - p) ** 1.5, 0.4 * p ** 1.5)
    there = (ce * focus * count).sum() / want.sum().clamp(min=1)
    i, c, j = chosen.nonzero(as_tuple=True)
    if not len(i):
        return there, box.sum() * 0, box.sum() * 0
    t = lights[i, j]
    b = train_users.boxes_of(box[i, c], x[c], y[c], step[c])
    both = (torch.minimum(b[:, 2:], t[:, 2:4]) - torch.maximum(b[:, :2], t[:, :2])).clamp(min=0).prod(-1)
    iou = both / (train_users.area(b) + train_users.area(t[:, :4]) - both).clamp(min=1e-6)
    where = (1 - iou).mean() + 0.3 * F.smooth_l1_loss(box[i, c, 2:], torch.log((t[:, 2:4] - t[:, :2]) / 8), beta=0.1)
    s, colour, arrow, state = score[i, c], t[:, 4].long(), t[:, 5].long(), score.sum() * 0
    if (colour >= 0).any():
        k = colour >= 0
        state = state + F.cross_entropy(s[k, 1:6], colour[k], weight=torch.tensor([1.0, 2.0, 2.0, 1.0, 1.5], device=device), label_smoothing=0.02)
    if (arrow >= 0).any():
        k = arrow >= 0
        state = state + 0.5 * F.cross_entropy(s[k, 6:9], arrow[k], weight=torch.tensor([1.5, 1.0, 2.0], device=device), label_smoothing=0.02)
    return there, where, state
