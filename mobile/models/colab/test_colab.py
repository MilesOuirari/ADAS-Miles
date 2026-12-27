"""Checks that the way over the card gives the same training as the way over the processor in ../scene, ../facing, ../users.

usage: test_colab.py            needs no data and no card, some minutes; fails with the name of the check
"""
import contextlib
import io
import os
import sys
import tempfile
import types

import cv2
import numpy as np
import torch

import paths  # noqa: F401  (the folders of the networks)
import change
import facing_data
import scene_data
import train_users
import users_data
import users_loss
from keep import Keeper
from pool import Pool, draw

RESULTS = []


def check(name, ok, seen=''):
    RESULTS.append(ok)
    print(f'{"ok  " if ok else "FAIL"} {name} {seen}', flush=True)


def street(rng, h=570, w=960):
    """Something with edges, areas and fine structure."""
    x = cv2.resize(rng.integers(0, 256, (h // 40, w // 40, 3), np.uint8), (w, h), interpolation=cv2.INTER_CUBIC)
    for _ in range(60):
        a, b = rng.integers(0, w, 2), rng.integers(0, h, 2)
        cv2.line(x, (int(a[0]), int(b[0])), (int(a[1]), int(b[1])), rng.integers(0, 256, 3).tolist(), int(rng.integers(1, 9)), cv2.LINE_AA)
    return x


def labels(rng, h=570, w=960):
    x = cv2.resize(rng.choice([*range(23), 255], (h // 30, w // 30)).astype(np.uint8), (w, h), interpolation=cv2.INTER_NEAREST)
    for _ in range(30):
        a, b = rng.integers(0, w, 2), rng.integers(0, h, 2)
        cv2.line(x, (int(a[0]), int(b[0])), (int(a[1]), int(b[1])), int(rng.integers(0, 16)), int(rng.integers(1, 5)))
    return x


def test_view():
    """The same picture, labels, border and distances as scene_data for the same camera, small and large scale, mirrored or not."""
    rng = np.random.default_rng(3)
    off, wrong, far_off, border_off = [], [], [], []
    for k, focal in enumerate((390, 480, 600, 700, 880)):
        picture, codes, flip = street(rng), labels(rng), k % 2 == 1
        far = np.c_[rng.uniform(0, 960, 3000), rng.uniform(0, 570, 3000), rng.uniform(3, 80, 3000)].astype(np.float32)
        u, v, roll, pick = 320 + rng.uniform(-40, 40), rng.uniform(130, 230), rng.normal(0, 0.025), int(rng.integers(4))
        image, label, place = scene_data.view(picture, codes, 843.7, 285.0, 640, 384, focal, u, v, roll)
        want_far = scene_data.distances(far, place, 640, 384, focal, flip)
        if flip:
            image, label = image[:, ::-1].copy(), label[:, ::-1].copy()
        want = scene_data.cells(label, pick)
        m = place.astype(np.float64)[None]
        t = lambda a: torch.from_numpy(np.float32(a))                              # noqa: E731
        f = np.array([flip])
        got = change.seen(torch.from_numpy(picture)[None], np.array([0]), t(change.flipped(change.inverse(m), f, 640)), np.array([focal / 843.7]), 640, 384)
        half = m / 2
        half[:, :, 2] -= 0.25
        c = change.nearest(torch.from_numpy(codes)[None], torch.tensor([570]), t(change.flipped(change.inverse(half), f, 320)), 320, 192)
        got_far = change.distances(torch.from_numpy(far)[None], t(m), torch.tensor([flip]), torch.tensor([float(focal)]), 640, 384)[0].numpy()
        c = change.cells(c, torch.tensor([pick]))
        off.append(np.abs(got[0].permute(1, 2, 0).numpy() - image).mean())
        wrong.append((c[0].numpy() != want).mean())
        border_off.append((change.road_border(c)[0].numpy() != scene_data.road_border(want)).mean())
        far_off.append((np.abs(got_far - want_far) > 1e-3).mean())
    check('view: picture', max(off) < 4, np.round(off, 2))
    check('view: labels', max(wrong) < 0.01, np.round(wrong, 4))
    check('view: border', max(border_off) < 0.01, np.round(border_off, 4))
    check('view: distances', max(far_off) < 0.002, np.round(far_off, 4))


def test_large_view():
    """The view of 960 x 576 shows what that of 640 x 384 shows, 1.5 times as large."""
    focal, horizon = np.full(50, 843.7), np.full(50, 285.0)
    small, large = (change.draw_scene_views(np.random.default_rng(3), focal, horizon, 960, w, h) for w, h in ((640, 384), (960, 576)))
    check('large view: same part of the street', np.allclose(large[0], 1.5 * small[0]) and np.allclose(large[2], 1.5 * small[2]))


def test_jpeg():
    rng = np.random.default_rng(4)
    x = np.stack([street(rng, 384, 640) for _ in range(3)])
    quality = np.array([35, 60, 88])
    want = np.stack([cv2.imdecode(cv2.imencode('.jpg', p, [cv2.IMWRITE_JPEG_QUALITY, int(q)])[1], 1) for p, q in zip(x, quality)]).astype(np.float32)
    got = change.packed(torch.from_numpy(x).permute(0, 3, 1, 2).float(), torch.from_numpy(quality).float()).permute(0, 2, 3, 1).numpy()
    off, size = np.abs(got - want).mean((1, 2, 3)), np.abs(x - want).mean((1, 2, 3))
    check('JPEG: as from the library', (off < 0.35 * size).all(), f'{np.round(off, 2)} of a change of {np.round(size, 2)}')


def summary(x, codes=None):
    """Numbers that describe how a picture looks: light, colour, contrast, fine structure, noise."""
    g = x.mean(0)
    fine = np.abs(g[:, 1:] - g[:, :-1])
    return [g.mean(), g.std(), np.abs(x - g).mean(), fine.mean(), np.median(fine), x[:, -20:].mean(), g[: g.shape[0] // 4].mean(), (g > 250).mean(), (g < 5).mean()]


def same_distribution(name, a, b, limit):
    """Largest difference of the two distributions of every number (Kolmogorov-Smirnov), against what chance allows."""
    a, b = np.array(a), np.array(b)
    worst = []
    for x, y in zip(a.T, b.T):
        at = np.sort(np.r_[x, y])
        worst.append(np.abs(np.searchsorted(np.sort(x), at, 'right') / len(x) - np.searchsorted(np.sort(y), at, 'right') / len(y)).max())
    check(name, max(worst) < limit, f'{np.round(worst, 3)} below {limit:.3f}')


def test_change(n=400):
    """Light and weather: the same distribution of brightness, contrast, colour and sharpness as scene_data.disturb."""
    rng, many = np.random.default_rng(5), []
    pictures = [cv2.resize(street(rng), (160, 96), interpolation=cv2.INTER_AREA).astype(np.float32) for _ in range(20)]
    for labelled in (True, False):
        one = [summary(scene_data.disturb(rng, pictures[k % 20].copy(), np.zeros((48, 80), np.uint8) if labelled else None).transpose(2, 0, 1)) for k in range(n)]
        x = torch.from_numpy(np.stack([pictures[k % 20] for k in range(n)])).permute(0, 3, 1, 2)
        codes = torch.zeros((n, 48, 80), dtype=torch.uint8)
        got = change.change(x, change.draw_changes(rng, n, 96, 160, labelled), codes if labelled else None)
        many = [summary(p) for p in got.numpy()]
        same_distribution(f'changes {"with" if labelled else "without"} labels: distribution', one, many, 1.95 * (2 / n) ** 0.5)
        check('changes: range', float(got.min()) >= 0 and float(got.max()) <= 255 and bool(torch.isfinite(got).all()))
        if labelled:
            share = float((codes == scene_data.S['OTHER']).float().mean())
            check('changes: bonnet in the labels', 0.005 < share < 0.06, f'{share:.3f}')


def test_noise():
    """Noise in all three colours and as strong as drawn (a plain number as spread makes cv2.randn change only the first colour)."""
    d = change.draw_changes(np.random.default_rng(9), 40, 96, 160, False)
    for name in ('colour', 'dark', 'curved', 'haze', 'wet', 'packed', 'again'):
        d[name][:] = False
    d['kernels'], d['noisy'][:], d['noise'][:] = {}, True, 6.0
    spread = change.change(torch.full((40, 3, 96, 160), 120.0), d).std((0, 2, 3))
    check('changes: noise in all colours', bool(((spread - 6).abs() < 0.1).all()), spread.numpy().round(2))


def test_cut_outs():
    rng = np.random.default_rng(6)
    n, side, room = 60, facing_data.SIDE, facing_data.ROOM
    canvas, sizes, rows, want = np.zeros((n, 208, 208, 3), np.uint8), np.zeros((n, 2), int), np.zeros((n, 15)), []
    for i in range(n):
        w, h = int(rng.integers(20, 209)), int(rng.integers(20, 209))
        canvas[i, :h, :w] = cv2.resize(street(rng, 240, 320), (w, h), interpolation=cv2.INTER_AREA)
        sizes[i] = w, h
        rows[i, 7:11] = [rng.uniform(0, w * .3), rng.uniform(0, h * .3), rng.uniform(w * .7, w), rng.uniform(h * .7, h)]
    flip, turn, box, heading, reduced = change.draw_cut_outs(rng, rows, sizes, side, room)
    got = change.cut_outs(torch.from_numpy(canvas), sizes, flip, turn, box, reduced, side, room)
    for i in range(n):
        p = canvas[i, :sizes[i, 1], :sizes[i, 0]]
        p = p[:, ::-1].copy() if flip[i] else p
        p = cv2.warpAffine(p, turn[i], p.shape[1::-1], borderMode=cv2.BORDER_REPLICATE)
        want.append(facing_data.cut_out(p, box[i], reduced[i]))
    off = np.abs(got.permute(0, 2, 3, 1).numpy() - np.stack(want)).mean((1, 2, 3))
    check('cut-outs: as facing_data.cut_out', np.median(off) < 1.5 and np.percentile(off, 90) < 4, f'mean difference: median {np.median(off):.2f}, 90 % {np.percentile(off, 90):.2f}, most {off.max():.2f}')


def test_users_losses():
    rng, g = np.random.default_rng(7), torch.Generator().manual_seed(7)
    n, shapes = 3, ((8, 44, 60), (16, 22, 30), (32, 11, 15))
    people, lamps = [], []
    for i in range(n):
        m = int(rng.integers(3, 9))
        xy, wh = rng.uniform(0, [380, 250], (m, 2)), rng.uniform(20, 120, (m, 2))
        people.append(np.float32(np.c_[rng.integers(0, 3, m), xy, xy + wh, rng.uniform(-3, 3, m), rng.uniform(1, 5, (m, 3)), rng.integers(0, 2, m)]))
        k = np.arange(5)
        x, y = 40 + 80 * k + rng.uniform(-9, 9, 5), rng.uniform(40, 300, 5)
        lamps.append(np.float32(np.c_[x, y, x + rng.uniform(1, 14, 5), y + rng.uniform(4, 30, 5), rng.integers(-2, 5, 5), rng.integers(-1, 3, 5)]))
    people[1] = people[1][:0]
    found = []
    for step, h, w in shapes:
        box, score = torch.randn((n, 4, h, w), generator=g), torch.randn((n, 9, h, w), generator=g) - 2
        for i in range(n):                                    # cells that see a road user, more or less well
            for p in people[i]:
                r, c = int((p[2] + p[4]) / 2 / step), int((p[1] + p[3]) / 2 / step)
                for a in range(max(0, r - 1), min(h, r + 2)):
                    for b in range(max(0, c - 1), min(w, c + 2)):
                        box[i, :, a, b] = torch.tensor([(p[1] + p[3]) / 2 / step - b, (p[2] + p[4]) / 2 / step - a, np.log((p[3] - p[1]) / step), np.log((p[4] - p[2]) / step)]) + torch.randn(4, generator=g) * .1
                        score[i, 0, a, b], score[i, 1 + [2, 1, 0][int(p[0])], a, b] = 2, 2 * float(torch.rand((), generator=g))
        found.append((box, score))
    facing = [torch.randn((n, 19, h, w), generator=g, requires_grad=True) for _, h, w in shapes]
    light_box, light_score = (torch.randn((n, c, 44, 60), generator=g, requires_grad=True) for c in (4, 9))
    leaves = [*facing, light_box, light_score]
    cells = [torch.cat(v) for v in zip(*[train_users.grid(h, w, s) for s, h, w in shapes])]
    chosen = train_users.responsible(found, people, cells)
    want = [*train_users.facing_loss(facing, chosen, people)[:2], *train_users.light_loss(light_box, light_score, lamps)]
    from tasks import filled_up
    p, l = (torch.from_numpy(v) for v in (filled_up(people, 10, 0, -1), filled_up(lamps, 6, 2, -1e6)))
    mine = users_loss.responsible(found, p, users_loss.cells_of([b for b, _ in found], (8, 16, 32), 'cpu'))
    got = [*users_loss.facing_loss(facing, mine, p)[:2], *users_loss.light_loss(light_box, light_score, l)]
    check('users: the same cells learn', set(zip(*(v.tolist() for v in mine))) == {tuple(c) for c in chosen}, f'{len(chosen)} cells')
    for name, a, b in zip(('direction', 'size', 'light', 'light box', 'light state'), want, got):
        ga, gb = (torch.autograd.grad(v, leaves, retain_graph=True, allow_unused=True) for v in (a, b))
        grad = max(float((x - y).abs().max()) for x, y in zip(ga, gb) if x is not None and y is not None)
        a, b = a.detach(), b.detach()
        check(f'users: loss of {name}', abs(float(a) - float(b)) < 1e-5 * max(1, abs(float(a))) and grad < 1e-6, f'{float(a):.5f} {float(b):.5f}, gradients differ by {grad:.1e}')


def test_pool():
    count = iter(range(10 ** 9))
    pool = Pool(lambda rng: dict(value=np.float32([next(count)]), name=f'n{0}', number=1.5), 8, 'cpu', kept=('name', 'number'), threads=1)
    pool.wait(8)
    first = set(pool['value'][:, 0].tolist())
    while pool.taken < 24:
        pool.refill(4)
    now = set(pool['value'][:, 0].tolist())
    check('pool: new samples replace the oldest', first == set(range(8)) and min(now) >= 16 and len(now) == 8, sorted(now))
    check('pool: a batch has different samples', len(set(draw(np.random.default_rng(0), pool, 8))) == 8)
    pool.close()

    def broken(rng):
        raise ValueError('file is damaged')
    pool = Pool(broken, 4, 'cpu', threads=1)
    try:
        pool.wait(1)
        check('pool: an error in a thread is reported', False)
    except ValueError:
        check('pool: an error in a thread is reported', True)


class Small:
    """A task for the training loop that needs no data: a line through noisy points."""
    name, parts, rate, batch_size, pool_item, clip, weight_decay, start = 'small', ('error',), 1e-2, 16, 4, 5.0, 0.01, None
    fixed = ('nothing',)

    def __init__(self):
        torch.manual_seed(0)
        self.net = torch.nn.Sequential(torch.nn.Conv2d(3, 8, 3, padding=1), torch.nn.BatchNorm2d(8), torch.nn.SiLU(), torch.nn.Conv2d(8, 1, 1))
        self.bad, self.full = set(), 0
        self.calls = 0

    def groups(self):
        return [dict(params=list(self.net.parameters()), scale=1.0)]

    def training(self):
        self.net.train()

    def batch(self, rng, n):
        self.calls += 1
        if self.full:
            self.full -= 1
            raise torch.OutOfMemoryError('no room')
        x = torch.from_numpy(rng.normal(size=(n, 3, 8, 8)).astype(np.float32)) + 0.1 * torch.randn(n, 3, 8, 8)
        return x * (float('nan') if self.calls in self.bad else 1)

    def forward(self, x):
        return self.net(x)

    def loss(self, out, x):
        e = ((out.float() - x.sum(1, keepdim=True)) ** 2).mean()
        return e, (e,)


def test_training():
    import io
    import tempfile

    from keep import Keeper
    from train import Card, Training
    card = Card('cpu')
    make = lambda scaled=False: Training(Small(), card, 16, 100.0, scaled=scaled)      # noqa: E731

    def go(run, steps):
        for _ in range(steps):
            run.one_step()
            run.spent += 1.0

    for scaled in (False, True):                              # with and without the scale that float16 needs
        whole = make(scaled)
        go(whole, 20)
        first = make(scaled)                                  # starts with the same random numbers
        go(first, 8)
        with tempfile.TemporaryDirectory() as folder:
            Keeper(folder).save('small', first.state())
            torch.manual_seed(99)
            second = make(scaled)
            second.restore(Keeper(folder).load('small'))
        go(second, 12)
        same = all(torch.equal(a, b) for a, b in zip(whole.kept.values(), second.kept.values())) and whole.step == second.step == 20
        check(f'training: stopped and continued = never stopped {"(scaled)" if scaled else ""}', same)
    run = make(True)
    go(run, 5)
    before, run.task.bad = {k: v.clone() for k, v in run.kept.items()}, {run.task.calls + 1}
    went = run.one_step()
    unchanged = all(torch.equal(before[k], v) for k, v in run.kept.items()) and all(bool(torch.isfinite(v).all()) for v in run.net.state_dict().values())
    check('training: a step with NaN is left out', went is None and run.skipped == 1 and unchanged)
    go(run, 40)
    check('training: and it learns on', all(bool(torch.isfinite(v).all()) for v in run.kept.values()) and run.step == 45)
    run.task.bad = set(range(10 ** 4))
    try:
        for _ in range(200):
            run.one_step()
        check('training: gives up if nothing works', False)
    except RuntimeError as e:
        check('training: gives up if nothing works', 'finite' in str(e))
    run = make()
    run.smaller_batch()
    check('training: smaller batch', run.batch == 12)
    out = io.BytesIO()
    torch.save(run.state(), out)
    check('training: state is readable without foreign code', bool(torch.load(io.BytesIO(out.getvalue()), weights_only=True)))


def test_full_drive():
    """A Drive without room costs nothing: the state goes to the disk of the machine, and the newest one counts."""
    from places import Places
    from train import States, no_memory
    with tempfile.TemporaryDirectory() as t:
        states = States(Places(t + '/work', t + '/drive'), 'small')
        check('full Drive: normally only the Drive has the state', states.save(dict(step=1)) and states.disk.read('small') is None and states.load()['step'] == 1)

        def full(*_):
            raise OSError(28, 'No space left on device')
        write, states.drive.write = states.drive.write, full
        check('full Drive: said, and the state is not lost', not states.save(dict(step=2)) and states.load()['step'] == 2)
        states.drive.write = write
        check('full Drive: room again', states.save(dict(step=3)) and states.load()['step'] == 3 and states.disk.read('small') is None)
        states.clear()
        check('full Drive: cleared', states.load() is None)
    errors = RuntimeError('cuDNN error: CUDNN_STATUS_INTERNAL_ERROR'), torch.OutOfMemoryError('x'), RuntimeError('size mismatch')
    check('memory: words of cuDNN are understood, other mistakes are not hidden', [no_memory(e) for e in errors] == [True, True, False])


def test_other_version():
    """A state of a network with other layers is not loaded."""
    from train import Card, Training
    run = Training(Small(), Card('cpu'), 16, 100.0)
    old = run.state()
    other = dict(old, net={**old['net'], '3.weight': torch.zeros(2, 8, 1, 1)})
    check('older version: noticed', run.fits(old) and not run.fits(other) and not run.fits(dict(old, net={})))


def test_result_file():
    """The ONNX file gets its name only when it is complete and compared: the result may be packed at any time."""
    import finish
    from facing_net import FacingNet
    from places import Places
    with tempfile.TemporaryDirectory() as t:
        places, run, seen = Places(t + '/work', t + '/drive'), finish.run, []

        def export(script, pt, out, *more, **kw):
            seen.append(out)
            return run(script, pt, out, *more, **kw)
        finish.run = export
        try:
            finish.export(places, 'facing', FacingNet().state_dict(), True)
        finally:
            finish.run = run
        check('result: no half ONNX file under the final name', seen == [places.out + '/facing.onnx.new'] and os.listdir(places.out).count('facing.onnx') == 1
              and not os.path.exists(seen[0]))


def test_other_states():
    """Red lights become yellow or red and yellow in the picture and in the label, everything else stays."""
    import tasks
    rng, colours = np.random.default_rng(12), users_data.COLOURS
    x = torch.full((60, 3, 96, 96), 90.0)
    x[:, :, 20:62, 40:56] = 25.0
    x[:, 2, 23:33, 43:53] = 230.0                             # the upper lamp is on
    before = x.clone()
    lights = [np.float32([[40, 20, 56, 62, colours.index('red'), 1], [5, 20, 12, 40, colours.index('green'), 1]]) for _ in range(60)]
    tasks.Users.other_states(rng, x, lights)
    states = [colours[int(v[0, 4])] for v in lights]
    changed = [bool((a != b).any()) for a, b in zip(x, before)]
    check('other states: about a fifth of the red lights', 4 <= sum(s != 'red' for s in states) <= 22, str({s: states.count(s) for s in set(states)}))
    check('other states: picture and label change together', changed == [s != 'red' for s in states])
    outside = torch.ones(96, 96, dtype=torch.bool)
    outside[20:62, 40:56] = False
    check('other states: only inside the light', bool((x[:, :, outside] == before[:, :, outside]).all()) and all(v[1, 4] == colours.index('green') for v in lights))


def test_copies():
    """Packed drives in the Drive: come back complete; damaged, missing or half written ones do not count."""
    import prepare
    from places import Places
    room, prepare.ROOM = prepare.ROOM, 0
    with tempfile.TemporaryDirectory() as t:
        def put(places):
            for folder in ('a2d2', 'fine', 'codes'):
                os.makedirs(f'{places.work}/{folder}/one')
                with open(f'{places.work}/{folder}/one/1.png', 'w') as f:
                    f.write(folder)
            with open(places.lights, 'w') as f:
                f.write('{}')

        first, second = Places(t + '/a', t + '/drive'), Places(t + '/b', t + '/drive')
        put(first)
        copies = prepare.Copies(first)
        copies.store('one', ['a2d2/one', 'fine/one', 'codes/one'])
        copies.store('lights', ['lights.json'])
        copies = prepare.Copies(second)
        good = copies.fetch('one') and copies.fetch('lights')
        same = all(open(f'{second.work}/{f}/one/1.png').read() == f for f in ('a2d2', 'fine', 'codes')) and os.path.exists(second.lights)
        check('copies: come back', good and same and not copies.fetch('two'))
        with open(t + '/drive/prepared/one.tar', 'r+b') as f:
            f.seek(700)
            f.write(b'xx')
        check('copies: a damaged one is refused', not prepare.Copies(second).fetch('one'))
        check('copies: nothing without room', not prepare.Copies(Places(t + '/c', t + '/other'), False).on)
    prepare.ROOM = room


def test_missing_drive():
    """What was made while a drive was missing is made again as soon as the drive can be fetched."""
    import prepare
    from places import Places
    with tempfile.TemporaryDirectory() as t:
        places = Places(t + '/work', t + '/drive')
        for file in (places.lights, places.a2d2_cuts, places.a2d2 + '/one/index.json'):
            os.makedirs(os.path.dirname(file), exist_ok=True)
            open(file, 'w').close()
        prepare.forget_incomplete(places, ['one'])
        kept = os.path.exists(places.lights) and os.path.exists(places.a2d2_cuts)
        prepare.forget_incomplete(places, ['one', 'two'])
        check('missing drive: lights and cut-outs are made again, but only then', kept and not os.path.exists(places.lights) and not os.path.exists(places.a2d2_cuts))


def test_begin():
    """The working processes take the loader of the first one and write nothing into the folder others are reading."""
    import prepare
    from places import Places
    with tempfile.TemporaryDirectory() as t:
        places, copy, path = Places(t + '/work', t + '/drive'), object(), list(sys.path)
        before = sorted(os.walk(t))
        try:
            prepare.begin(places, copy)
        finally:
            sys.path[:] = path
        check('data: working processes write no common files', prepare.COPY is copy and sorted(os.walk(t)) == before)


def test_lost_connection():
    """A drive that could not be fetched is tried again after the others; what stays missing is named."""
    import prepare
    from places import Places
    with tempfile.TemporaryDirectory() as t:
        places, stored, mistakes, tries = Places(t + '/work', t + '/drive'), [], [], []
        copies = types.SimpleNamespace(fetch=lambda name: False, store=lambda name, what: stored.append(name))

        def get(scene):
            tries.append(scene)
            if scene == 'never' or scene == 'late' and tries.count(scene) < 4:
                raise OSError('no connection')
            os.makedirs(f'{places.a2d2}/{scene}')
            open(f'{places.a2d2}/{scene}/index.json', 'w').close()
        sleep, prepare.time.sleep = prepare.time.sleep, lambda seconds: None
        try:
            prepare.fetch_drives(places, copies, mistakes, ['late', 'good', 'never'], get)
        finally:
            prepare.time.sleep = sleep
        check('lost connection: a missed drive is fetched at the end', stored == ['good', 'late'] and mistakes == ['never'], (stored, mistakes))


def test_pieces():
    """States cut into small files and joined again are the same."""
    import pieces
    old, pieces.MOST = pieces.MOST, 1000
    with tempfile.TemporaryDirectory() as t:
        a, b = os.urandom(3500), os.urandom(10)
        Keeper(t + '/one/states').write('scene', a)
        Keeper(t + '/one/finished').write('facing', b)
        with contextlib.redirect_stdout(io.StringIO()):
            pieces.cut(t + '/one', t + '/pieces')
            many = len(os.listdir(t + '/pieces'))
            pieces.join(t + '/pieces', t + '/two')
        check('pieces: joined again', Keeper(t + '/two/states').read('scene') == a and Keeper(t + '/two/finished').read('facing') == b and many == 6, f'{many} files')
    pieces.MOST = old


class Pretended(dict):
    """A stock on a card that is not there."""
    def __init__(self, known, filled, **arrays):
        super().__init__(arrays)
        self.known, self.filled = known, filled


def test_devices():
    """Runs batches and losses with tensors that only pretend to lie on a card: mixing them with ordinary ones is an error."""
    from torch._subclasses.fake_tensor import FakeTensor, FakeTensorMode
    from torch.utils._pytree import tree_map_only

    import tasks
    import train_scene
    from facing_net import FacingNet
    from scene_net import SceneNet
    from users_net import UsersNet

    def steps(t, index):
        """Slices and numbers one by one; the C++ way asks for a real card. Returns the view and the tensors that remain."""
        index = index if isinstance(index, tuple) else (index,)
        if Ellipsis in [i for i in index if i is Ellipsis]:
            k = next(n for n, i in enumerate(index) if i is Ellipsis)
            index = index[:k] + (slice(None),) * (t.ndim - sum(i is not None and i is not Ellipsis for i in index)) + index[k + 1:]
        dim, chosen = 0, []
        for i in index:
            if i is None:
                t = t.unsqueeze(dim)
            elif isinstance(i, slice):
                t = torch.ops.aten.slice.Tensor(t, dim, i.start, i.stop, i.step or 1)
            elif isinstance(i, (int, np.integer)):
                t = t.select(dim, int(i))
                continue
            else:
                chosen += [None] * (dim - len(chosen)) + [i if torch.is_tensor(i) else torch.tensor(i, device=t.device)]
            dim += 1
        return t, chosen

    def get(t, index):
        t, chosen = steps(t, index)
        return torch.ops.aten.index.Tensor(t, chosen) if chosen else t

    def put(t, index, value):
        t, chosen = steps(t, index)
        value = value if torch.is_tensor(value) else torch.tensor(value, dtype=t.dtype, device=t.device)
        torch.ops.aten.index_put_(t, chosen, value) if chosen else torch.ops.aten.copy_(t, value)

    def moved(net):
        for m in net.modules():
            for k, v in m._parameters.items():
                m._parameters[k] = None if v is None else torch.nn.Parameter(torch.empty(v.shape, device=d), requires_grad=v.requires_grad)
            for k, v in m._buffers.items():
                m._buffers[k] = torch.empty(v.shape, dtype=v.dtype, device=d)
        return net.eval()

    def like(device, values):
        values = np.asarray(values)
        return torch.empty(values.shape, dtype=torch.from_numpy(values[:0].copy() if values.ndim else values).dtype, device=device)

    nets = SceneNet('s'), SceneNet('m'), FacingNet(), UsersNet('s')
    old = {k: FakeTensor.__dict__.get(k) for k in ('__getitem__', '__setitem__', '__bool__', '__iter__', '__invert__', 'nonzero', 'contiguous', 'float', 'long', 'double', 'byte')}
    start, torch.cuda._lazy_init = torch.cuda._lazy_init, lambda: None
    FakeTensor.__getitem__, FakeTensor.__setitem__, FakeTensor.__bool__ = get, put, lambda t: True
    FakeTensor.__iter__, FakeTensor.__invert__ = lambda t: iter(t.unbind(0)), lambda t: torch.ops.aten.bitwise_not(t)
    FakeTensor.contiguous = lambda t, memory_format=torch.contiguous_format: t.clone(memory_format=memory_format)
    for name, kind in dict(float=torch.float32, long=torch.int64, double=torch.float64, byte=torch.uint8).items():
        setattr(FakeTensor, name, lambda t, kind=kind: torch.ops.aten._to_copy(t, dtype=kind))
    five = lambda t, *more: torch.zeros((5, *more), dtype=torch.int64, device=t.device)      # noqa: E731
    FakeTensor.nonzero = lambda t, as_tuple=False: tuple(five(t) for _ in range(t.ndim)) if as_tuple else five(t, t.ndim)
    rng, d, send, change.on = np.random.default_rng(8), torch.device('cuda'), change.on, like
    try:
        with FakeTensorMode():
            try:
                torch.zeros(3, device=d) + torch.zeros(3)
                check('devices: a mistake would be noticed', False)
            except RuntimeError:
                check('devices: a mistake would be noticed', True)
            byte = lambda *shape: torch.zeros(shape, dtype=torch.uint8, device=d)      # noqa: E731
            scene, large, facing, users = (object.__new__(t) for t in (tasks.Scene, tasks.SceneLarge, tasks.Facing, tasks.Users))
            scene.net, large.net, facing.net, users.net = (moved(n) for n in nets)
            scene.device = large.device = facing.device = users.device = d
            scene.table, scene.far_table = (change.on(d, v) for v in (scene_data.TABLE, train_scene.FAR_WEIGHT))
            scene.weight = torch.ones(16, device=d)
            scene.pool = Pretended(dict(focal=np.full(40, 843.7), horizon=np.full(40, 285.)), 40, picture=byte(40, 736, 960, 3), codes=byte(40, 736, 960),
                                   rows=torch.zeros(40, dtype=torch.int64, device=d), points=torch.zeros((40, tasks.POINTS, 3), device=d))
            large.table, large.far_table, large.weight, large.pool = scene.table, scene.far_table, scene.weight, scene.pool
            row = np.array([0, 0, 0, 1., 4, 2, 2, 10, 10, 60, 50, 1, 20, 1, 0])
            facing.pool = Pretended(dict(row=[row] * 40, size=[(80, 70)] * 40), 40, picture=byte(40, 208, 208, 3))
            people, lights = np.float32([[0, 100, 100, 200, 180, 1, 4, 2, 2, 1]]), np.float32([[300, 100, 320, 150, 0, 1]])
            users.users = type('', (), dict(a2d2=type('', (), dict(CAMERA=dict(fx=843.7, cx=480., cy=285.)))))
            users.pool = Pretended(dict(people=[people] * 40, lights=[lights] * 40, to_picture=[np.eye(3)] * 40, far=np.zeros(40)), 40, picture=byte(40, 672, 1440, 3))
            users.other_states = lambda *_: None              # works on numpy pieces
            for task in (scene, large, facing, users):
                batch = task.batch(rng, 40)
                with torch.no_grad():                         # the outputs come with 16 bits, as from autocast
                    out = tree_map_only(torch.Tensor, lambda t: torch.ops.aten._to_copy(t, dtype=torch.float16), task.forward(batch))
                    loss, _ = task.loss(out, batch)
                on_card = all(t.device.type == 'cuda' for t in (*batch, loss) if torch.is_tensor(t))
                check(f'devices: {task.name}, 40 samples', on_card and loss.dtype == torch.float32, str(loss.dtype))
    finally:
        torch.cuda._lazy_init, change.on = start, send
        for k, v in old.items():
            if v is None:
                delattr(FakeTensor, k)
            else:
                setattr(FakeTensor, k, v)


def test_keeper():
    with tempfile.TemporaryDirectory() as folder:
        k = Keeper(folder)
        check('storage: nothing there', k.read('x') is None and k.load('x') is None)
        for n in range(3):
            k.write('x', b'%d' % n * 1000)
        check('storage: newest copy, two files', Keeper(folder).read('x') == b'2' * 1000 and len(os.listdir(folder)) == 2)
        newest = max(os.listdir(folder), key=lambda f: Keeper._read(f'{folder}/{f}')[0])
        with open(f'{folder}/{newest}', 'r+b') as f:          # a stop in the middle of writing
            f.seek(500)
            f.write(b'broken')
        k = Keeper(folder)
        check('storage: a damaged copy falls back to the one before', k.read('x') == b'1' * 1000)
        k.write('x', b'new')
        check('storage: the good copy was not written over', Keeper(folder).read('x') == b'new' and any(
            (Keeper._read(f'{folder}/{f}') or (0, b''))[1] == b'1' * 1000 for f in os.listdir(folder)))
        old, new = Keeper(folder), Keeper(folder)             # an old session that still runs beside a new one
        old.write('x', b'4')
        for n in range(5, 8):
            new.write('x', b'%d' % n)
        old.write('x', b'8')
        copies = [(Keeper._read(f'{folder}/{f}') or (0, b''))[1] for f in os.listdir(folder)]
        check('storage: two sessions never write over the newest copy', Keeper(folder).read('x') == b'8' and b'7' in copies, copies)
        k.clear('x')
        check('storage: cleared', Keeper(folder).read('x') is None)


if __name__ == '__main__':
    torch.set_num_threads(1)
    cv2.setNumThreads(1)
    chosen = sys.argv[1:]
    for name, test in list(globals().items()):
        if name.startswith('test_') and (not chosen or name[5:] in chosen):
            test()
    print(f'{sum(RESULTS)} of {len(RESULTS)} checks passed')
    sys.exit(not all(RESULTS))
