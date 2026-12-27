"""The three networks as tasks for the training loop in train.py: where the samples come from, what is trained, the losses.

Networks, losses, weights of the losses and the choice of the samples are those of ../scene, ../facing and ../users.
"""
import math

import numpy as np
import torch

import paths  # noqa: F401  (the folders of the networks)
import change
import facing_data
import scene_data
import train_facing
import train_scene
import users_data
import users_loss
from facing_net import FacingNet
from pool import Pool, draw
from scene_net import SURFACES, SceneNet
from users_net import UsersNet

ROWS = 736                                                    # of the stock; the pictures of comma10k have 721, those of A2D2 570
POINTS = 10000                                                # lidar points of a picture; the most seen are 9400
NEAR, MIDDLE, FAR = 300.0, 700.0, 1250.0                      # focal lengths of users_data.sample; above the middle one the fine picture is used


def yolox_encoder(net, weights):
    known = torch.load(weights, map_location='cpu', weights_only=True)['model']
    net.backbone.load_state_dict({k[len('backbone.backbone.'):]: v for k, v in known.items() if k.startswith('backbone.backbone.')})
    return net


def filled_up(rows, width, column, value):
    """Lists of different length as one array; the rows added have `value` in `column`."""
    out = np.zeros((len(rows), max(1, max(len(r) for r in rows)), width), np.float32)
    out[:, :, column] = value
    for o, r in zip(out, rows):
        o[:len(r)] = r
    return out


class Task:
    """batch(rng, n) makes changed samples on the card, loss(net output) adds the parts up."""
    clip, inner, weight_decay, pool_item = 5.0, 0.15, 0.02, 0
    parts, start = (), None

    def groups(self):
        """The encoder knows COCO already and learns more slowly; its first layers stay as they are."""
        slow = [q for part in self.slow for q in part.parameters()]
        known = {id(q) for q in self.net.backbone.parameters()}
        return [dict(params=slow, scale=self.inner), dict(params=[q for q in self.net.parameters() if id(q) not in known], scale=1.0)]

    def training(self):
        self.net.train()
        for m in self.net.backbone.modules():                 # the statistics of COCO are kept, as in the scripts of the networks
            if isinstance(m, torch.nn.BatchNorm2d):
                m.eval()

    def close(self):
        self.pool.close()


class Scene(Task):
    name, parts, rate, batch_size, pool_item = 'scene', ('surface', 'distance'), 1.5e-3, 48, ROWS * 960 * 4 + POINTS * 12
    comma_share, size, start_weights = 0.25, 's', 'weights'
    views = ((640, 384, 1.0), (960, 576, 0.42))               # width, height, share of the batch size: both cost about the same

    def __init__(self, places, device, pool_size, seed, without, threads=2):
        self.places, self.device, self.without = places, device, without
        self.net = yolox_encoder(SceneNet(self.size), getattr(places, self.start_weights))
        b = self.net.backbone
        self.slow = (b.dark3, b.dark4, b.dark5)
        self.fixed = ('backbone.stem', 'backbone.dark2')
        self.table, self.far_table = (change.on(device, v) for v in (scene_data.TABLE, train_scene.FAR_WEIGHT))
        self.weight = torch.tensor([float(train_scene.WEIGHT[s]) for s in SURFACES], device=device)
        self.look()
        self.pool = Pool(self.sample, pool_size, device, kept=('focal', 'horizon'), threads=threads, seed=seed)

    def look(self):
        """Lists the pictures that are there by now; drives may still arrive."""
        street, comma = scene_data.Street(self.places.a2d2, self.places.codes, without=self.without), scene_data.Comma10k(self.places.comma)
        scenes = {}
        for i, f in enumerate(street.frames):
            scenes.setdefault(f['scene'], []).append(i)
        share = np.array([len(v) ** 0.5 for v in scenes.values()])                  # long drives must not drown the short ones
        self.source = street, comma, list(scenes.values()), share / share.sum()
        self.pictures = len(street) + len(comma)

    def sample(self, rng):
        street, comma, lists, share = self.source
        if len(comma) and rng.random() < self.comma_share:
            item = comma.get(int(rng.integers(len(comma))))
        else:
            item = street.get(int(rng.choice(lists[rng.choice(len(lists), p=share)])))
        picture, codes, focal, horizon, far = item
        if picture is None or codes is None:
            return None
        h, points = min(ROWS, picture.shape[0]), np.zeros((POINTS, 3), np.float32)
        full = np.full((ROWS, 960, 3), 114, np.uint8)
        full[:h] = picture[:h]
        label = np.full((ROWS, 960), scene_data.NOTHING, np.uint8)
        label[:h] = codes[:h]
        if far is not None:
            far = far[rng.permutation(len(far))[:POINTS]] if len(far) > POINTS else far
            points[:len(far)] = far
        return dict(picture=full, codes=label, rows=np.int64(h), points=points, focal=focal, horizon=float(horizon))

    def batch(self, rng, n):
        """Small and large views in turn by chance: the same weights serve both sizes of the app."""
        width, height, share = self.views[int(rng.integers(len(self.views)))]
        return change.scene_batch(rng, self.pool, draw(rng, self.pool, max(1, round(n * share))), width, height)

    def forward(self, batch):
        return self.net(batch[0].contiguous(memory_format=torch.channels_last), fixed_start=True)

    def loss(self, out, batch):
        _, codes, border, far = batch
        surface = train_scene.loss_of(out[0], codes, border, self.table, self.weight)
        distance = train_scene.loss_far(out[1], codes, far, self.far_table)
        return surface + 0.5 * distance, (surface, distance)


class SceneLarge(Scene):
    """The same with the encoder of YOLOX-m, only for the large file of fast phones."""
    name, size, start_weights, batch_size, views = 'scene_large', 'm', 'larger', 16, ((960, 576, 1.0),)


class Facing(Task):
    name, parts, rate, batch_size, pool_item = 'facing', ('direction', 'size', 'reversed'), 1.5e-3, 256, 208 * 208 * 3
    weight_decay, second, rare = 0.05, 0.0, 3.0               # rare: people and two wheels are drawn so many times as often as in ../facing

    @staticmethod
    def files(places):
        return [places.a2d2_cuts]

    def __init__(self, places, device, pool_size, seed, without, threads=2):
        self.device = device
        self.net = yolox_encoder(FacingNet('s'), places.weights)
        self.slow = (self.net.backbone.dark4, self.net.backbone.dark5)
        self.fixed = ('backbone.stem', 'backbone.dark2', 'backbone.dark3')
        self.sets = [facing_data.Cuts(f, without=without) for f in self.files(places)]
        self.pictures = sum(len(c) for c in self.sets)
        self.pool = Pool(self.sample, pool_size, device, kept=('row', 'size'), threads=threads, seed=seed)

    def sample(self, rng):
        cuts = self.sets[int(rng.random() < self.second)]
        i = min(len(cuts) - 1, int(np.searchsorted(self.summed(cuts), rng.random(), 'right')))
        p = cuts.picture(i)
        full = np.zeros((facing_data.LARGEST, facing_data.LARGEST, 3), np.uint8)
        p = p[:facing_data.LARGEST, :facing_data.LARGEST]
        full[:p.shape[0], :p.shape[1]] = p
        return dict(picture=full, row=cuts.rows[i], size=(p.shape[1], p.shape[0]))

    @staticmethod
    def summed(cuts):
        if not hasattr(cuts, 'summed'):
            weight = cuts.weight * np.where(cuts.rows[:, 2] > 0, Facing.rare, 1.0)
            cuts.summed = np.cumsum(weight / weight.sum())
        return cuts.summed

    def batch(self, rng, n):
        slots = draw(rng, self.pool, n)
        rows, sizes = (np.array([self.pool.known[k][s] for s in slots]) for k in ('row', 'size'))
        flip, turn, box, heading, reduced = change.draw_cut_outs(rng, rows, sizes, facing_data.SIDE, facing_data.ROOM)
        changes = change.draw_changes(rng, n, facing_data.SIDE, facing_data.SIDE, False)
        x = change.cut_outs(self.pool['picture'][change.on(self.device, slots)], sizes, flip, turn, box, reduced, facing_data.SIDE, facing_data.ROOM)
        return change.change(x, changes), *(change.on(self.device, np.float32(v)) for v in (heading, rows[:, 4:7], rows[:, 13]))

    def forward(self, batch):
        return self.net(batch[0].contiguous(memory_format=torch.channels_last), fixed_start=True)

    def loss(self, out, batch):
        _, heading, size, whole = batch
        out = out.float()
        with torch.device(self.device):                       # loss_of makes small helpers without saying where
            turn, large = train_facing.loss_of(out, heading, size, whole)
        with torch.no_grad():
            best = out[:, :train_facing.BINS].argmax(1) * (2 * math.pi / train_facing.BINS)
            turned = (torch.cos(best - heading) < -0.707).float().mean()
        return turn + train_facing.SIZE * large, (turn, large, turned)


class FacingPanda(Facing):
    """Goes on from the finished facing network with vehicles of PandaSet, many of them seen from the side and some at night."""
    name, rate, second, start = 'facing_panda', 0.7e-3, 0.4, 'facing'

    @staticmethod
    def files(places):
        return [places.a2d2_cuts, places.panda_cuts]


class Users(Task):
    name, parts, rate, batch_size, pool_item = 'users', ('direction', 'size', 'degrees', 'light', 'light box', 'light state'), 2e-3, 48, 672 * 1440 * 3
    clip, width, height = 10.0, 480, 352

    def __init__(self, places, device, pool_size, seed, without, threads=2):
        self.device = device
        self.net = UsersNet('s')
        self.net.base.load_state_dict(torch.load(places.weights, map_location='cpu', weights_only=True)['model'])
        self.fixed = ('base.',)
        self.users = users_data.Users(places.a2d2, places.fine, places.lights, without=without)
        self.pictures = len(self.users)
        self.summed = np.cumsum(self.interest())
        self.pool = Pool(self.sample, pool_size, device, kept=('people', 'lights', 'to_picture', 'far'), threads=threads, seed=seed)

    def groups(self):
        return [dict(params=[q for q in self.net.parameters() if q.requires_grad], scale=1.0)]

    def training(self):
        self.net.train()

    def interest(self):
        """How often a picture is drawn, as in train_users.feed: rare things first."""
        weight = np.empty(len(self.users))
        for i, f in enumerate(self.users.frames):
            boxes = f['boxes'] or []
            kinds = [users_data.GROUP.get(b['cls'], 0) for b in boxes]
            lamps = self.users.lights.get((f['scene'], f['id']), [])
            weight[i] = (0.5 + min(4, len(kinds)) * 0.3 + 1.5 * min(3, sum(k > 0 for k in kinds)) + 0.8 * min(3, len(lamps))
                         + sum(b['cls'] in ('Truck', 'Bus') for b in boxes) * 0.5 + 1.5 * min(3, sum(abs(np.sin(b['heading'])) > 0.6 for b in boxes)))
        return weight / weight.sum()

    def sample(self, rng):
        far = rng.random() < math.log(FAR / MIDDLE) / math.log(FAR / NEAR)
        i = min(len(self.users) - 1, int(np.searchsorted(self.summed, rng.random(), 'right')))
        f, picture, to_picture = self.users.get(i, FAR if far else NEAR)
        if picture is None:
            return None
        full = np.full((self.users.part['height'], self.users.part['width'], 3), 114, np.uint8)
        full[:picture.shape[0], :picture.shape[1]] = picture
        people, lights = self.users.truth(f)
        return dict(picture=full, people=people, lights=lights, to_picture=to_picture, far=float(far))

    def batch(self, rng, n):
        """As users_data.sample; the numbers are worked out here, the pictures on the card."""
        slots, camera = draw(rng, self.pool, n), self.users.a2d2.CAMERA
        w, h, back, scale, all_people, all_lights = self.width, self.height, [], [], [], []
        for s in slots:
            people, lights = self.pool.known['people'][s].copy(), self.pool.known['lights'][s].copy()
            lowest, highest = (MIDDLE, FAR) if self.pool.known['far'][s] else (NEAR, MIDDLE)
            focal = float(np.exp(rng.uniform(np.log(lowest), np.log(highest))))
            targets = np.concatenate([people[:, 1:5], lights[:, :4], lights[:, :4]])
            x0, y0 = camera['cx'], camera['cy']
            u, v = w / 2 + rng.uniform(-1, 1) * w * 0.2, h * rng.uniform(0.35, 0.65)
            if focal > 450 and len(targets):                  # far views are useless where nothing is
                t = targets[rng.integers(len(targets))]
                x0, y0 = (t[0] + t[2]) / 2, (t[1] + t[3]) / 2
                u, v = rng.uniform(0.15, 0.85) * w, rng.uniform(0.2, 0.8) * h
            m = users_data.view_matrix(camera['fx'], focal, x0, y0, u, v, rng.normal(0, 0.02))
            whole = m @ np.linalg.inv(self.pool.known['to_picture'][s])
            flip = rng.random() < 0.5
            people[:, 1:5] = users_data.moved(people[:, 1:5], m[:2], flip, w)
            lights[:, :4] = users_data.moved(lights[:, :4], m[:2], flip, w)
            if flip:
                people[:, 5] *= -1
                known = lights[:, 5] >= 0
                lights[known, 5] = 2 - lights[known, 5]
            back.append(change.flipped(change.inverse(whole[None, :2]), np.array([flip]), w)[0])
            scale.append(np.hypot(whole[0, 0], whole[1, 0]))
            all_people.append(people)
            all_lights.append(lights)
        changes = change.draw_changes(rng, n, h, w, False)
        x = change.seen(self.pool['picture'], slots, change.on(self.device, np.float32(back)), np.array(scale), w, h)
        self.other_states(rng, x, all_lights)
        return change.change(x, changes), *(change.on(self.device, v) for v in (filled_up(all_people, 10, 0, -1), filled_up(all_lights, 6, 2, -1e6)))

    @staticmethod
    def other_states(rng, x, all_lights):
        """Some red lights become yellow or red and yellow, by users_data.other_state on the small piece of the picture."""
        for picture, lights in zip(x, all_lights):
            for light in lights:
                if light[4] != users_data.COLOURS.index('red') or rng.random() >= 0.2:
                    continue
                x0, y0, x1, y1 = np.rint(light[:4]).astype(int)
                if x0 < 0 or y0 < 0 or x1 > x.shape[3] or y1 > x.shape[2] or x1 - x0 < 3 or y1 - y0 < 9:
                    continue
                piece = picture[:, y0:y1, x0:x1].round().clamp(0, 255).byte().permute(1, 2, 0).cpu().numpy().copy()
                light[4] = users_data.other_state(rng, piece, np.array([0, 0, x1 - x0, y1 - y0]))
                picture[:, y0:y1, x0:x1] = torch.from_numpy(piece).permute(2, 0, 1).to(x.device)

    def forward(self, batch):
        with torch.no_grad():
            d2, fields = self.net.features(batch[0].contiguous(memory_format=torch.channels_last))
            found = self.net.published(fields)
        return found, self.net.added(d2, fields)

    def loss(self, out, batch):
        found, (facing, light_box, light_score) = out
        _, people, lights = batch
        chosen = users_loss.responsible(found, people, users_loss.cells_of([b for b, _ in found], (8, 16, 32), self.device))
        direction, size, error = users_loss.facing_loss(facing, chosen, people)
        there, where, state = users_loss.light_loss(light_box, light_score, lights)
        return direction + size + 2 * there + where + state, (direction, size, error, there, where, state)


TASKS = {t.name: t for t in (Scene, SceneLarge, Facing, FacingPanda, Users)}
