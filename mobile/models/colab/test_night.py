"""python test_night.py: checks of the trainings with the pictures of data.py, some seconds. Needs no data and no card."""
import io
import json
import math
import os
import sys
import tempfile
import zipfile

import cv2
import numpy as np
import torch

import paths  # noqa: F401
import change
import night_data as data
import night_loss
import night_measure
import night_run
import night_tasks
import users_loss
from night_marks import separate
from places import Places
from users_net import COLOURS, UsersNet

FAILED = []


def check(what, good):
    print(('ok    ' if good else 'WRONG ') + what)
    if not good:
        FAILED.append(what)


def maps(height=96, width=128, kinds=8, sure=-9.0):
    """Raw answers of a network that sees nothing: tiny boxes, surely no object."""
    out = []
    for s in (8, 16, 32):
        box, score = torch.full((1, 4, height // s, width // s), -3.0), torch.full((1, 1 + kinds, height // s, width // s), sure)
        out.append((box.requires_grad_(), score.requires_grad_()))
    return out


def loss(found, truth, opened=(), unlabelled=()):
    kinds = found[0][1].shape[1] - 1
    none = torch.zeros(1, kinds, dtype=torch.bool)
    none[0, list(unlabelled)] = True
    return night_loss.detection_loss(found, torch.tensor(truth, dtype=torch.float32).view(1, -1, 5), torch.tensor(opened, dtype=torch.float32).view(1, -1, 4), none,
                                     users_loss.cells_of([b for b, _ in found], (8, 16, 32), 'cpu'))


def say_there(found, field, row, column, box, kind, step):
    """Lets one cell answer with this box."""
    with torch.no_grad():
        b, s = found[field]
        x0, y0, x1, y1 = box
        b[0, :, row, column] = torch.tensor([(x0 + x1) / 2 / step - column, (y0 + y1) / 2 / step - row, math.log((x1 - x0) / step), math.log((y1 - y0) / step)])
        s[0, 0, row, column] = s[0, 1 + kind, row, column] = 6.0


def losses():
    box = [40., 24., 72., 56.]
    f = maps()
    place, thing, kind = loss(f, [[*box, 2]])
    (place + thing + kind).backward()
    asked = [int((s.grad[0, 0] < 0).sum()) for _, s in f]
    check(f'a car that nobody sees: cells near it learn to see it ({asked})', sum(asked) >= 1 and place > 0.5 and thing > 1)
    pull = [tuple(np.argwhere(s.grad[0, 0].numpy() < 0)[0]) for _, s in f if (s.grad[0, 0] < 0).any()]
    check('only cells whose middle lies in it or close to it', all(abs((p[1] + .5) * z - 56) < 2.5 * z + 16 for p, z in zip(pull, [z for (_, s), z in zip(f, (8, 16, 32)) if (s.grad[0, 0] < 0).any()])))
    g = maps()
    say_there(g, 1, 2, 3, box, 2, 16)
    good = loss(g, [[*box, 2]])
    check(f'found right: hardly any loss ({sum(good).item():.3f})', sum(good) < 0.1)
    check('found right, but called a person: loss of the kind', loss(g, [[*box, 0]])[2] > 3)
    wrong = loss(g, [])
    check('found where nothing is: loss', wrong[1] > 5 and wrong[0] == 0)
    check('the same inside an open box: none', loss(g, [], [[30, 20, 80, 60]])[1] < 0.5)
    check('open box elsewhere: loss stays', loss(g, [], [[80, 60, 120, 90]])[1] > 5)
    check('a kind that nobody has marked: none', loss(g, [], (), [2])[1] < 0.5)
    check('a kind that was marked: loss stays', loss(g, [], (), [1])[1] > 5)
    two = maps()
    own = two[0][0].detach(), two[0][1].detach()
    cells = users_loss.cells_of([b for b, _ in two], (8, 16, 32), 'cpu')
    raw = torch.cat([b.flatten(2) for b, _ in two], 2).permute(0, 2, 1).detach()
    score = torch.cat([s.flatten(2) for _, s in two], 2).permute(0, 2, 1).detach()
    import train_users
    best, _ = night_loss.choose(train_users.boxes_of(raw, *cells), score, torch.tensor([[[8., 8, 40, 40, 2], [60, 40, 100, 90, 0], [0, 0, 0, 0, -1]]]), cells)
    check('two boxes: each has cells of its own, the filled-up row has none', {0, 1} <= set(best[0].tolist()) and 2 not in best[0].tolist() and own[0].shape[1] == 4)
    filled = loss(maps(), [[*box, 2], [0, 0, 0, 0, -1]])
    alone = loss(maps(), [[*box, 2]])
    check('filled-up rows change nothing', all(abs((a - b).item()) < 1e-6 for a, b in zip(filled, alone)))


def views():
    rng, worst = np.random.default_rng(1), 0.0
    for _ in range(200):
        size, box = (int(rng.integers(300, 1280)), int(rng.integers(300, 736))), np.array([[0.4, 0.4, 0.5, 0.55]], np.float32)
        m, scale = data.view(rng, size, np.array([[0.4, 0.4, 0.5, 0.55, 2]]), 480, 352, 3.5)
        flip = bool(rng.random() < 0.5)
        b, left = data.seen_boxes(box, m, size, flip, 480, 352)
        back = change.flipped(change.inverse(m[None]), np.array([flip]), 480)[0]
        if left[0] > 0.999:                                  # the middle of the box must show the middle of the thing
            u, v = (b[0, 0] + b[0, 2]) / 2 - 0.5 * flip, (b[0, 1] + b[0, 3]) / 2
            x, y = back @ [u - 0.5 * flip, v, 1]
            worst = max(worst, abs(x - 0.45 * size[0]), abs(y - 0.475 * size[1]))
    check(f'boxes and pixels are moved alike, also mirrored (at most {worst:.2f} pixels apart)', 0 < worst < 1.5)
    b, left = data.seen_boxes(np.array([[-0.5, 0, 0.5, 1.0]]), np.array([[1., 0, 0], [0, 1, 0]]), (100, 100), False, 100, 100)
    check('a box cut in half', abs(left[0] - 0.5) < 1e-6 and b[0].tolist() == [0, 0, 50, 100])


def networks(folder):
    net = UsersNet('s')
    torch.save({'model': net.base.state_dict()}, folder + '/s.pth')
    new = night_tasks.users_net(folder + '/s.pth')
    check('the branches of the app fit the network', new.light_score.weight.abs().sum() > 0 and not torch.equal(new.light_score.weight, net.light_score.weight))
    x = torch.rand(1, 3, 96, 128) * 255
    with torch.no_grad():
        new.eval()
        d2, fields = new.features(x)
        found, (facing, _, light) = new.published(fields), new.added(d2, fields)
        for _, s in found:
            s[:, :3] = 3.0
    check('the same network: no loss of directions and arrows', night_tasks.Night.as_before(facing, found, facing) < 1e-6 and night_tasks.Night.arrows(light, light) < 1e-6)
    check('other directions: loss', night_tasks.Night.as_before([torch.randn_like(f) for f in facing], found, facing) > 0.1)
    holes = night_tasks.HolesNet().eval()
    out = holes(x)
    check('network for holes: six maps, three kinds', [tuple(o.shape[1:]) for o in out] == [(4, 12, 16), (4, 6, 8), (4, 3, 4), (4, 12, 16), (4, 6, 8), (4, 3, 4)])


def labels(folder):
    _, picture = cv2.imencode('.jpg', np.zeros((720, 1280, 3), np.uint8))
    picture = picture.tobytes()

    def write(name, files):
        with zipfile.ZipFile(f'{folder}/{name}-01.zip', 'w') as z:
            for n, d in files.items():
                z.writestr(n, d)
    write('night', {'train/a.jpg': picture, 'labels.jsonl': json.dumps(dict(split='train', file_name='a.jpg', timeofday='night', objects=dict(
        bbox=[[128, 72, 128, 72], [0, 0, 10, 10], [640, 0, 64, 72], [1, 1, 5, 5]], category=['rider', 'traffic sign', 'traffic light', 'motor'], traffic_light_color=['none', 'none', 'red', 'none'])))})
    x = data.night(folder)[0]
    check('night: rider is a person, signs are left out, lights are apart', np.allclose(x['targets'][0], [0.1, 0.1, 0.2, 0.2, data.KIND['person']]) and len(x['targets']) == 2
          and np.allclose(x['lights'], [[0.5, 0, 0.55, 0.1, COLOURS.index('red'), -1]]) and x['dark'])
    write('bumps', {'valid/a.jpg': picture, 'valid/a.txt': '2 0.5 0.5 0.2 0.1\n', 'train/b.jpg': picture, 'train/b.txt': ''})
    b = {x['name']: x for x in data.bumps(folder)}
    check('bumps: numbers and splits', np.allclose(b['valid/a.jpg']['targets'], [[0.4, 0.45, 0.6, 0.55, 2]]) and b['valid/a.jpg']['split'] == 'val' and len(b['train/b.jpg']['targets']) == 0)
    row = dict(split='train', objects=dict(bbox=[[10, 20, 10, 20], [0, 0, 5, 5]], category=['pothole', 'transverse_crack']), size_of_labels=[100, 200])
    write('holes', {'J.jpg': picture, 'C.jpg': picture, 'labels.jsonl': '\n'.join(json.dumps(dict(row, file_name=n, country=c)) for n, c in (('J.jpg', 'Japan'), ('C.jpg', 'China_MotorBike'), ('gone.jpg', 'Japan')))})
    h = data.holes(folder)
    check('holes: size before shrinking, no cracks, not China, missing pictures left out', len(h) == 1 and np.allclose(h[0]['targets'], [[0.1, 0.1, 0.2, 0.2, 0]]) and h[0]['unlabelled'] == (1, 2))
    xml = '<a><size><width>1000</width><height>500</height></size><object><name>wait on</name><bndbox><xmin>100</xmin><ymin>50</ymin><xmax>200</xmax><ymax>100</ymax></bndbox></object></a>'
    write('lights', {'720x1280/l.jpg': picture, '720x1280/l.xml': xml})
    marks = {'720x1280/l.jpg': [[0, 0, .5, .5, 2, 0.9], [.5, .5, 1, 1, 0, 0.2]]}
    x = data.lights(folder, marks)[0]
    check('lights: unknown colour; sure marks are truth, doubtful ones open', np.allclose(x['lights'], [[.1, .1, .2, .2, -1, -1]]) and len(x['targets']) == 1 and len(x['opened']) == 1)
    check('a damaged picture is left out', data.stored(dict(zips=type('Z', (), {'picture': lambda *_: None})(), name='x')) is None)


def numbers():
    c = night_measure.Count()
    c.add([(0.9, [0, 0, 20, 30]), (0.8, [100, 0, 120, 30]), (0.7, [200, 0, 220, 30]), (0.6, [0, 0, 20, 29])], [[0, 0, 20, 30], [50, 0, 60, 30]], [[190, 0, 230, 40]])
    part, wrong = c.at()
    check('measuring: found once, wrong ones, open ones', part[1] == 0.5 and wrong == 2)
    check('measuring: score at which as few are wrong', c.at(c.equal(1))[1] == 1 and c.at(c.equal(0))[1] == 0 and c.at(c.equal(0))[0][1] == 0.5)
    check('of two boxes for one thing the better one stays', separate(np.array([[0, 0, 10, 10], [1, 0, 11, 10], [30, 0, 40, 10]], float), np.array([.5, .9, .3])) == [1, 2])


def course(folder):
    os.makedirs(folder + '/empty')
    places = Places(folder + '/w', folder + '/d')
    try:
        night_run.copy(places, folder + '/empty', ('night',))
        good = False
    except night_run.Stop as e:
        good = 'ADAS-Miles-Pictures' in str(e)
    check('no pictures in the Drive: a sentence', good)
    night_run.say = lambda *_: None
    parts = night_run.copy(places, folder, ('night', 'bumps', 'holes'))
    check('the parts are copied; Tunisia may be missing', parts == dict(night=1, lights=1, bumps=1, holes=1, tunisia=0) and len(os.listdir(places.pictures)) == 4)
    from keep import Keeper
    Keeper(places.finished).save('holes', dict(weights={'a': torch.ones(2)}, step=3))
    night_run.pack(places, dict(torch='x'), folder + '/r.zip')
    with zipfile.ZipFile(folder + '/r.zip') as z:
        w = torch.load(io.BytesIO(z.read('holes.pt')), weights_only=True)
        check('the result with one of two networks', w['a'].dtype == torch.float16 and 'night.pt' not in z.namelist() and json.loads(z.read('facts.json'))['holes']['step'] == 3)


if __name__ == '__main__':
    torch.manual_seed(1)
    with tempfile.TemporaryDirectory() as f:
        losses()
        views()
        networks(f)
        labels(f)
        numbers()
        course(f)
    print(f'{len(FAILED)} wrong' if FAILED else 'all right')
    sys.exit(bool(FAILED))
