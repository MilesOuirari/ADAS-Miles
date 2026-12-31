"""Two more tasks for the loop in train.py, with the pictures of data.py: road users at night (`night`), holes and bumps (`holes`)."""
import copy
import json
import os

import numpy as np
import torch
import torch.nn as nn
import torch.nn.functional as F

import paths
import change
import night_data as data
import night_loss
import users_loss
from pool import Pool, draw
from tasks import Task, filled_up
from users_net import BINS, UsersNet
from yolox import Yolox

VIEWS = ((480, 352, 1.0), (960, 576, 0.3))                   # both sizes of the app: width, height, share of the batch size
SMALLEST = 7                                                 # pixels of the longer side; what is smaller is left open
MOST = 80                                                    # boxes of a picture
BRANCHES = os.path.join(paths.MODELS, 'users', 'branches.pt')      # directions and lights as they are in the app


def users_net(weights):
    """The users network of the app."""
    net = UsersNet('s')
    net.base.load_state_dict(torch.load(weights, map_location='cpu', weights_only=True)['model'])
    rest = net.load_state_dict({k: v.float() if v.is_floating_point() else v for k, v in torch.load(BRANCHES, map_location='cpu', weights_only=True).items()}, strict=False)
    if rest.unexpected_keys or any(not k.startswith('base.') for k in rest.missing_keys):
        raise RuntimeError('branches.pt does not belong to this network')
    return net


class HolesNet(nn.Module):
    """YOLOX-tiny with three kinds of things on the road."""

    def __init__(self):
        super().__init__()
        self.base = Yolox('tiny')
        for old, k in zip(list(self.base.head.cls_preds), range(3)):
            new = nn.Conv2d(old.in_channels, len(data.DAMAGE), 1)
            nn.init.normal_(new.weight, std=0.01)
            nn.init.constant_(new.bias, -2.0)
            self.base.head.cls_preds[k] = new
            nn.init.constant_(self.base.head.obj_preds[k].bias, -5.0)

    def start(self, weights):
        known = torch.load(weights, map_location='cpu', weights_only=True)['model']
        self.base.load_state_dict({k: v for k, v in known.items() if 'cls_preds' not in k and 'obj_preds' not in k}, strict=False)
        return self

    def found(self, x):
        h, out = self.base.head, []
        for k, f in enumerate(self.base.backbone(x)):
            f = h.stems[k](f)
            r, c = h.reg_convs[k](f), h.cls_convs[k](f)
            out.append((h.reg_preds[k](r), torch.cat((h.obj_preds[k](r), h.cls_preds[k](c)), 1)))
        return out

    def forward(self, x):
        out = self.found(x)
        return (*[b for b, _ in out], *[s for _, s in out])


def learnt(items):
    """Those for the training. All of them only in a trial with a handful of pictures that has none."""
    return [x for x in items if x['split'] == 'train'] or (items if len(items) < 500 else [])


class Pictures(Task):
    """What both have in common: samples out of the .zip files, views of them, the loss of YOLOX."""
    rate, pool_item, views, largest, kinds = 1e-3, data.ROWS * data.COLUMNS * 3, VIEWS, 3.5, 0

    def begin(self, sets, device, pool_size, seed, threads):
        """sets: [(share, items, weights)]"""
        sets = [s for s in sets if len(s[1])]
        if not sets:
            raise RuntimeError(f'no pictures for {self.name}')
        share = np.array([s[0] for s in sets])
        self.items = [x for s in sets for x in s[1]]
        self.summed = np.cumsum(np.concatenate([k * np.array(s[2], float) / np.sum(s[2]) for k, s in zip(share / share.sum(), sets)]))
        self.device, self.pictures = device, len(self.items)
        self.pool = Pool(self.sample, pool_size, device, kept=('item', 'size'), threads=threads, seed=seed)

    def sample(self, rng):
        i = min(len(self.items) - 1, int(np.searchsorted(self.summed, rng.random(), 'right')))
        got = data.stored(self.items[i])
        return got and dict(picture=got[0], item=i, size=got[1])

    def training(self):
        self.net.train()
        for m in self.net.modules():                          # the statistics of COCO are kept
            if isinstance(m, nn.BatchNorm2d):
                m.eval()

    def truth(self, x, m, size, flip, width, height):
        """Boxes of this view; what is too small or mostly cut off is left open."""
        t = x['targets']
        b, left = data.seen_boxes(t[:, :4], m, size, flip, width, height)
        large = (b[:, 2:] - b[:, :2]).max(1, initial=0) >= SMALLEST if len(b) else np.zeros(0, bool)
        good = (left > 0.3) & large
        order = np.argsort(-(b[:, 2:] - b[:, :2]).prod(1)) if len(b) else np.zeros(0, int)
        use = [i for i in order if good[i]][:MOST]
        rest = [i for i in range(len(t)) if i not in use and left[i] > 0]
        o, kept = data.seen_boxes(x['opened'], m, size, flip, width, height)
        return np.concatenate([b[use], t[use, 4:5]], 1), np.concatenate([b[rest], o[kept > 0]])[:2 * MOST]

    def views_of(self, rng, n):
        width, height, share = self.views[int(rng.integers(len(self.views)))]
        slots = draw(rng, self.pool, max(1, round(n * share)))
        back, scales, rows = [], [], []
        for s in slots:
            x, size = self.items[int(self.pool.known['item'][s])], self.pool.known['size'][s]
            m, scale = data.view(rng, size, self.interesting(x), width, height, self.largest)
            flip = bool(rng.random() < 0.5)
            back.append(change.flipped(change.inverse(m[None]), np.array([flip]), width)[0])
            scales.append(scale)
            rows.append((x, m, size, flip))
        seen = change.seen(self.pool['picture'], slots, change.on(self.device, np.float32(back)), np.array(scales), width, height)
        both = [self.truth(*r, width, height) for r in rows]
        truth = change.on(self.device, filled_up([b for b, _ in both], 5, 4, -1))
        opened = change.on(self.device, filled_up([o for _, o in both], 4, 0, 0))
        return seen, rows, truth, opened, (width, height)

    @staticmethod
    def interesting(x):
        return x['targets']


class Night(Pictures):
    """The whole users network goes on learning from the state in the app. Its first layers stay, so that what the branch for lights takes
    from there keeps its meaning. Directions have no labels here: the network must go on answering as the one in the app."""
    name, parts, batch_size = 'night', ('place', 'object', 'kind', 'light', 'light box', 'light state', 'as before'), 40
    fixed = ('base.backbone.backbone.stem', 'base.backbone.backbone.dark2')

    def __init__(self, places, device, pool_size, seed, without=(), threads=2):
        self.net = users_net(places.weights)
        self.before = copy.deepcopy(self.net).to(device).eval().to(memory_format=torch.channels_last)
        for p in self.before.parameters():
            p.requires_grad_(False)
        b = self.net.base.backbone.backbone
        for part in (self.net.base.backbone, self.net.base.head):
            for p in part.parameters():
                p.requires_grad_(True)
        for part in (b.stem, b.dark2):
            for p in part.parameters():
                p.requires_grad_(False)
        self.slow = (b.dark3, b.dark4, b.dark5)
        marks = json.load(open(places.marks))
        night, lights, tunisia = map(learnt, (data.night(places.pictures), data.lights(places.pictures, marks), data.tunisia(places.pictures, marks)))
        self.begin([(0.74, night, [self.interest(x) for x in night]), (0.12, lights, np.ones(len(lights))), (0.14, tunisia, np.ones(len(tunisia)))],
                   device, pool_size, seed, threads)

    @staticmethod
    def interest(x):
        """People, two wheels and cars that stand or drive across are rare and important."""
        t, kind = x['targets'], x['targets'][:, 4]
        w, h = (t[:, 2] - t[:, 0]) * 16, (t[:, 3] - t[:, 1]) * 9
        across = np.isin(kind, [data.KIND['car']]) & (w > 2.1 * h) & (w > 0.5)
        return (0.5 + 0.7 * min(3, (kind == data.KIND['person']).sum()) + 1.2 * min(3, np.isin(kind, [data.KIND['bicycle'], data.KIND['motorcycle']]).sum())
                + min(2, across.sum()) + 0.15 * min(4, len(t)) + 0.2 * min(3, len(x['lights'])))

    def groups(self):
        slow = [q for part in self.slow for q in part.parameters()]
        known = {id(q) for q in slow}
        base = [q for q in self.net.base.parameters() if q.requires_grad and id(q) not in known]
        own = [q for n, q in self.net.named_parameters() if not n.startswith('base.')]
        return [dict(params=slow, scale=0.05), dict(params=base, scale=0.12), dict(params=own, scale=0.3)]

    @staticmethod
    def interesting(x):
        lights = x['lights'][:, :5] if x['lights'] is not None else np.zeros((0, 5), np.float32)
        return np.concatenate([x['targets'], lights])

    def batch(self, rng, n):
        seen, rows, truth, opened, (width, height) = self.views_of(rng, n)
        lights, more = [], []
        for x, m, size, flip in rows:
            if x['lights'] is None:                           # one open light as large as the picture: nothing is right or wrong
                lights.append(np.float32([[0, 0, width, height, data.OPEN, -1]]))
                continue
            b, left = data.seen_boxes(x['lights'][:, :4], m, size, flip, width, height)
            colour = np.where(left > 0.9, x['lights'][:, 4], data.OPEN)
            lights.append(np.concatenate([b, colour[:, None], x['lights'][:, 5:6]], 1)[left > 0])
            more.append(b[left > 0])
        changes = change.draw_changes(rng, len(rows), height, width, False)
        changes['dark'] &= ~np.array([r[0]['dark'] for r in rows])                      # night is dark enough
        return change.change(seen, changes), truth, opened, change.on(self.device, filled_up(lights, 6, 2, -1e6))

    def forward(self, batch):
        x = batch[0].contiguous(memory_format=torch.channels_last)
        with torch.no_grad():
            d2, fields = self.before.features(x)
            old = self.before.published(fields), self.before.added(d2, fields)
        d2, fields = self.net.features(x)
        return self.net.published(fields), self.net.added(d2, fields), old

    def loss(self, out, batch):
        found, (facing, light_box, light_score), (old_found, (old_facing, _, old_light)) = out
        _, truth, opened, lights = batch
        none = torch.zeros(len(truth), 8, dtype=torch.bool, device=self.device)
        none[:, data.KIND['light']] = True                    # lights have a branch of their own
        place, thing, kind = night_loss.detection_loss(found, truth, opened, none, users_loss.cells_of([b for b, _ in found], (8, 16, 32), self.device))
        light, where, state = users_loss.light_loss(light_box, light_score, lights)
        same = self.as_before(facing, old_found, old_facing) + self.arrows(light_score, old_light)
        return 5 * place + thing + kind + light + 0.5 * where + 0.5 * state + same, (place, thing, kind, light, where, state, same)

    @staticmethod
    def as_before(facing, old_found, old_facing):
        """Directions and sizes, where the network of the app sees a road user."""
        flat = lambda maps: torch.cat([m.flatten(2) for m in maps], 2).permute(0, 2, 1).float()            # noqa: E731
        new, old, p = flat(facing), flat(old_facing), flat([s for _, s in old_found]).sigmoid()
        weight = p[..., 0] * p[..., 1:8].amax(2)
        weight = torch.where(weight > 0.2, weight, 0.0)
        a, b = torch.log_softmax(new[..., :BINS], 2), torch.log_softmax(old[..., :BINS], 2)
        each = (b.exp() * (b - a)).sum(2) + F.smooth_l1_loss(new[..., BINS:], old[..., BINS:], beta=0.1, reduction='none').mean(2)
        return (each * weight).sum() / weight.sum().clamp(min=1)

    @staticmethod
    def arrows(new, old):
        new, old = new.float(), old.float()
        weight = old[:, 0].sigmoid()
        weight = torch.where(weight > 0.4, weight, 0.0)
        a, b = torch.log_softmax(new[:, 6:9], 1), torch.log_softmax(old[:, 6:9], 1)
        return ((b.exp() * (b - a)).sum(1) * weight).sum() / weight.sum().clamp(min=1)


class Holes(Pictures):
    name, parts, batch_size = 'holes', ('place', 'object', 'kind'), 48
    fixed, largest = ('base.backbone.backbone.stem',), 2.5

    def __init__(self, places, device, pool_size, seed, without=(), threads=2):
        self.net = HolesNet().start(places.tiny)
        b = self.net.base.backbone.backbone
        for p in b.stem.parameters():
            p.requires_grad_(False)
        self.slow = (b.dark2, b.dark3, b.dark4, b.dark5)
        sets = [learnt(v) for v in (data.bumps(places.pictures), data.holes(places.pictures))]
        self.begin([(k, v, [1.0 + 2.0 * (x['targets'][:, 4] == 2).any() + 1.0 * (x['targets'][:, 4] == 1).any() for x in v]) for k, v in zip((0.6, 0.4), sets)],
                   device, pool_size, seed, threads)

    def groups(self):
        slow = [q for part in self.slow for q in part.parameters()]
        known = {id(q) for q in slow}
        return [dict(params=slow, scale=0.15), dict(params=[q for q in self.net.parameters() if q.requires_grad and id(q) not in known], scale=0.6)]

    def batch(self, rng, n):
        seen, rows, truth, opened, (width, height) = self.views_of(rng, n)
        unlabelled = np.zeros((len(rows), len(data.DAMAGE)), bool)
        for u, r in zip(unlabelled, rows):
            u[list(r[0]['unlabelled'])] = True
        changes = change.draw_changes(rng, len(rows), height, width, False)
        return change.change(seen, changes), truth, opened, change.on(self.device, unlabelled)

    def forward(self, batch):
        return self.net.found(batch[0].contiguous(memory_format=torch.channels_last))

    def loss(self, out, batch):
        _, truth, opened, unlabelled = batch
        parts = night_loss.detection_loss(out, truth, opened, unlabelled, users_loss.cells_of([b for b, _ in out], (8, 16, 32), self.device))
        return 5 * parts[0] + parts[1] + parts[2], parts


TASKS = {t.name: t for t in (Night, Holes)}
