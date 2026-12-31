"""The loss that YOLOX was trained with (choice of the responsible cells "SimOTA", see https://arxiv.org/abs/2107.08430), for whole
batches on the card, with boxes that are left open: what is found there is neither right nor wrong.
"""
import torch
import torch.nn.functional as F

import train_users

REACH = 2.5                                                  # cells around the middle of a box that may answer for it
FAR = 1e6


def shares(own, t):
    """Common area of own [N, C, 4] and t [N, G, 4], and both areas."""
    a, b = own[:, :, None], t[:, None]
    both = (torch.minimum(a[..., 2:], b[..., 2:]) - torch.maximum(a[..., :2], b[..., :2])).clamp(min=0).prod(-1)
    return both, train_users.area(own)[:, :, None], train_users.area(t)[:, None]


@torch.no_grad()
def choose(own, score, truth, cells):
    """[N, C] number of the box a cell answers for, or -1; and how well its own box fits already."""
    x, y, step = cells
    n, c = own.shape[:2]
    if not truth.shape[1]:
        return torch.full((n, c), -1, device=own.device), own.new_zeros(n, c)
    there, t = truth[:, :, 4] >= 0, truth[:, :, :4]
    px, py = ((x + 0.5) * step)[None, :, None], ((y + 0.5) * step)[None, :, None]
    x0, y0, x1, y1 = (v[:, None] for v in t.unbind(-1))
    inside = (px > x0) & (px < x1) & (py > y0) & (py < y1)
    reach = (REACH * step)[None, :, None]
    middle = ((px - (x0 + x1) / 2).abs() < reach) & ((py - (y0 + y1) / 2).abs() < reach)
    may = (inside | middle) & there[:, None]
    both, a, b = shares(own, t)
    iou = torch.where(may, both / (a + b - both).clamp(min=1e-6), 0.0)
    p = (score[..., 1:].sigmoid() * score[..., :1].sigmoid()).sqrt().clamp(1e-6, 1 - 1e-6)
    no = torch.log1p(-p)
    k = truth[:, :, 4].long().clamp(min=0)[:, None].expand(-1, c, -1)
    kind = -(p.log() - no).gather(2, k) - no.sum(2, keepdim=True)
    cost = kind - 3 * torch.log(iou + 1e-8) + 1e5 * ~(inside & middle)
    cost = torch.where(may, cost, torch.inf)
    many = min(10, c)
    count = iou.topk(many, 1)[0].sum(1).int().clamp(min=1)    # [N, G]: a box that is found well gets more cells
    low, at = cost.topk(many, 1, largest=False)
    use = (torch.arange(many, device=own.device)[None, :, None] < count[:, None]) & torch.isfinite(low)
    chosen = torch.zeros_like(may).scatter_(1, at, use)
    best = torch.where(chosen, cost, torch.inf).argmin(2)      # one cell answers for one box only
    best = torch.where(chosen.any(2), best, -1)
    return best, iou.gather(2, best.clamp(min=0)[..., None])[..., 0]


def detection_loss(found, truth, opened, unlabelled, cells):
    """found: [(box, score)] of the steps; truth [N, G, 5] (kind below zero: filled up), opened [N, I, 4], unlabelled [N, kinds]
    true where nobody has marked this kind. Returns the losses of place, object and kind."""
    x, y, step = cells
    raw = torch.cat([b.flatten(2) for b, _ in found], 2).permute(0, 2, 1).float()
    score = torch.cat([s.flatten(2) for _, s in found], 2).permute(0, 2, 1).float()
    own = train_users.boxes_of(raw, x, y, step)
    best, fit = choose(own.detach(), score.detach(), truth, cells)
    yes = best >= 0
    with torch.no_grad():
        count = torch.ones_like(fit)
        if opened.shape[1]:
            both, a, _ = shares(own, opened)
            count = torch.where((both > 0.5 * a.clamp(min=1e-6)).any(2), 0.0, count)
        kind = score[..., 1:].argmax(2)
        count = torch.where(unlabelled.gather(1, kind), 0.0, count)
        count = torch.where(yes, 1.0, count)
    all_ = yes.sum().clamp(min=1)
    thing = (F.binary_cross_entropy_with_logits(score[..., 0], yes.float(), reduction='none') * count).sum() / all_
    n, c = yes.nonzero(as_tuple=True)
    if not len(n):
        return raw.sum() * 0, thing, score.sum() * 0
    t, b = truth[n, best[n, c]], own[n, c]
    both = (torch.minimum(b[:, 2:], t[:, 2:4]) - torch.maximum(b[:, :2], t[:, :2])).clamp(min=0).prod(-1)
    iou = both / (train_users.area(b) + train_users.area(t[:, :4]) - both).clamp(min=1e-6)
    want = F.one_hot(t[:, 4].long(), score.shape[2] - 1).float() * fit[n, c][:, None]
    kinds = F.binary_cross_entropy_with_logits(score[n, c, 1:], want, reduction='none').sum() / all_
    return (1 - iou ** 2).mean(), thing, kinds
