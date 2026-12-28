"""Puts artificial signs into real drives and checks every sign that is passed.

usage: test_sequences.py --art <svg folder> --fonts <folder> --drives <folder> --names a,b,c --seeds 1-5
                         --program <sign_test> --model signs.tflite --work <folder>

The drives come from prepare_drive.py. Signs stand at fixed places beside the way that was
really driven, so size, position and speed fit together. Use drives and seeds that were
not used for training. Every pass is one case:
  right   the display shows the value of the sign after it was passed
  silent  the sign was not noticed
  wrong   the display changed to something no sign at this place says
"""
import argparse
import json
import math
import os
import random
import re
import subprocess

import cv2
import numpy as np

from artwork import END_ALL, END_LIMIT, LIMIT, PLATES, Art, official_pictures
from boards import ELSE, END, ENTRY, BoardShop
from scene import SceneMaker

W, H, FOCAL = 1164, 874, 910.0


class Post:
    """Signs on one pole or gantry: way along the road, right offset, height of the first centre, diameter (of boards: height)."""

    def __init__(self, way, right, height, size, parts, plate, speed=0.0, group=''):
        self.way, self.right, self.height, self.size, self.parts, self.plate = way, right, height, size, parts, plate
        self.speed, self.group, self.turn, self.light = speed, group, 0.0, None


def layout(maker, length, speed, rng):
    """Random signs along `length` metres of road."""
    shop, posts, truth, way = maker.shop, [], [], 70.0
    pick = {'limit': 40, 'both': 9, 'gantry': 8, 'end': 11, 'wet': 8, 'others': 5, 'time': 3, 'info': 5, 'ring': 11, 'away': 4, 'lorry': 5}
    while way < length - 15:
        kind = rng.choices(list(pick), pick.values())[0]
        fast = speed > 22
        size = rng.choice([0.75, 0.9]) if fast else 0.6
        right, height = rng.uniform(3.2, 7.0) if fast else rng.uniform(2.6, 5.0), rng.uniform(2.1, 3.1)

        def one(art, plate=0):
            parts = [(art, 1.0 / art.disc[2], 0.0)]
            if plate:
                p = shop.plate(PLATES[plate])
                parts.append((p, rng.uniform(0.9, 1.05) * min(1.0, 1.5 * p.rgba.shape[1] / p.rgba.shape[0]), rng.uniform(0.0, 0.08)))
            return parts

        def sign(make, good):
            while True:
                a = make()
                if good(a):
                    return a
        # Nobody meets "30" at 100 km/h without other signs before it, except beside an exit.
        fits = lambda a: a.kind == LIMIT and 2.2 * a.value > 3.6 * speed
        want = None
        if kind in ('limit', 'both', 'wet', 'others', 'time', 'info', 'away'):
            a = sign(shop.limit, lambda a: fits(a) and not a.led and a.name != 'zone')
            plate = {'wet': 1, 'others': 2, 'time': 3, 'info': 4}.get(kind, 0)
            if kind == 'away':                                 # parallel road: a pair on one side
                x = rng.uniform(9, 13)
                posts += [Post(way, x, height, size, one(a), 0, group=kind), Post(way, x + rng.uniform(5, 7), height, size, one(a), 0, group=kind)]
            else:
                posts.append(Post(way, right, height, size, one(a, plate), plate, group=kind))
                if kind == 'both':
                    posts.append(Post(way, -rng.uniform(3.0, 6.0), height, size, one(a), 0, group=kind))
                if kind in ('limit', 'both', 'wet', 'info'):
                    want = a.value
        elif kind == 'gantry':
            a = sign(shop.limit, lambda a: fits(a) and a.led)
            for lane in (-3.7, 0.0, 3.7):
                posts.append(Post(way, lane + rng.uniform(-0.3, 0.3), 5.9, 0.95, one(a), 0, group=kind))
            want = a.value
        elif kind == 'end':
            a = sign(shop.end, lambda a: a.name != 'zone' and a.kind in (END_LIMIT, END_ALL))
            posts.append(Post(way, right, height, size, one(a), 0, group=kind))
            want = -1
        elif kind == 'ring':
            a = sign(shop.other, lambda a: a.ignore)
            posts.append(Post(way, right, height, size, one(a), 0, group=kind))
        else:                                                  # sticker on a slower lorry that is overtaken
            a = maker.shop.paint.black_ring().prepare()
            posts.append(Post(way, 3.6, rng.uniform(1.0, 1.7), 0.22, one(a), 0, speed=rng.uniform(0.55, 0.8) * speed, group=kind))
        truth.append(dict(way=way, group=kind, want=want, wet=kind == 'wet'))
        way += rng.uniform(75, 150)
    for p in posts:
        p.turn = rng.gauss(0, 7)
    return posts, truth


def layout_weights(maker, length, speed, rng):
    """Weights, widths, heights, lengths and distances in a red ring: none may change the limit. Every fourth sign is a limit, so there is one to change."""
    posts, truth, way = [], [], 70.0
    while way < length - 15:
        art = maker.shop.paint.measure().prepare()
        if rng.random() < 0.25:
            art = maker.shop.limit()
            while art.led or art.name == 'zone' or 2.2 * art.value < 3.6 * speed:
                art = maker.shop.limit()
        want = art.value if art.kind == LIMIT else None
        posts.append(Post(way, rng.choice([1, 1, -1]) * rng.uniform(2.8, 6.0), rng.uniform(1.8, 3.1), rng.choice([0.42, 0.6, 0.6, 0.75]),
                          [(art, 1.0 / art.disc[2], 0.0)], 0, group='limit' if want else 'weight'))
        posts[-1].turn = rng.gauss(0, 7)
        truth.append(dict(way=way, group=posts[-1].group, want=want, wet=False))
        way += rng.uniform(60, 110)
    return posts, truth


def layout_zones(maker, length, rng):
    """Begins of a zone (274.1), their ends (274.2), and between them zones for something else and their ends, which change nothing."""
    posts, truth, way, inside = [], [], 70.0, False
    while way < length - 15:
        kind = 'other' if rng.random() < 0.25 else 'end' if inside else 'begin'
        paint, value = maker.shop.paint, rng.choice([30, 30, 30, 20])
        art = (paint.other_zone() if kind == 'other' else paint.zone(value, kind == 'end')).prepare()
        inside = inside if kind == 'other' else kind == 'begin'
        size = rng.choice([0.6, 0.84, 0.84]) * art.disc[2]     # the boards are 0.6 or 0.84 m wide
        posts.append(Post(way, rng.choice([1, 1, 1, -1]) * rng.uniform(2.8, 5.4), rng.uniform(2.0, 2.8), size, [(art, 1.0 / art.disc[2], 0.0)], 0, group='zone ' + kind))
        posts[-1].turn = rng.gauss(0, 9)
        truth.append(dict(way=way, group='zone ' + kind, want={'begin': value, 'end': -1, 'other': None}[kind], wet=False))
        way += rng.uniform(60, 100)
    return posts, truth


def layout_towns(maker, boards, length, speed, rng):
    """Town signs, alone or with a limit, and other boards."""
    posts, truth, way = [], [], 70.0
    pick = {'entry': 26, 'end': 14, 'end left': 14, 'entry + limit': 8, 'end + limit': 5, 'board': 33}
    part = lambda art, size, gap=0.0: (art, size * art.rgba.shape[1] / art.rgba.shape[0], gap)
    while way < length - 15:
        kind = rng.choices(list(pick), pick.values())[0]
        art = boards.other() if kind == 'board' else boards.town()
        while kind != 'board' and art.kind != (ENTRY if kind.startswith('entry') else END):
            art = boards.town()
        want = {ENTRY: 50, END: -1, ELSE: None}[art.kind]
        size = art.tall if art.kind == ELSE else rng.choice([0.65, 0.65, 0.75, 0.9])
        parts = [part(art, 1.0)]
        if 'limit' in kind:
            a = maker.shop.limit()
            while a.led or 2.2 * a.value < 3.6 * speed:
                a = maker.shop.limit()
            parts.append((a, 0.6 / size / a.disc[2], 0.08))
            want = a.value
        side = -1 if 'left' in kind else 1 if art.kind != ELSE else rng.choice([1, 1, -1])
        posts.append(Post(way, side * rng.uniform(3.4, 7.0), max(rng.uniform(1.7, 2.6), 0.6 + size / 2), size, parts, 0, group=kind))
        truth.append(dict(way=way, group=kind if kind != 'board' else 'board ' + art.name[:14], want=want, wet=False))
        way += rng.uniform(75, 150)
    for p in posts:
        p.turn = rng.gauss(0, 9)
    return posts, truth


def lane_boards(folder, kind):
    """Official drawings of the boards for lanes, with or without round signs on them. The training has never seen one."""
    with_sign = r'Zeichen_(505|515|523|537)' if kind == 'other' else r'Zeichen_(505|515|523|524|525|526|535|536|537|545|546)'
    return [(n, m) for n, m in official_pictures(folder, 384)
            if re.match(r'Zeichen_5[0-5]\d', n) and bool(re.match(with_sign, n)) == (kind != 'plain')]


def exchange_signs(maker, board, rng):
    """Another limit, end or prohibition in the place of the red rings on a board."""
    hsv = cv2.cvtColor(board[..., :3], cv2.COLOR_RGB2HSV)
    count, _, stats, _ = cv2.connectedComponentsWithStats(((hsv[..., 1] > 120) & (hsv[..., 2] > 90)).astype(np.uint8))
    board = board.copy()
    for x, y, w, h, area in stats[1:count]:
        if area < 200 or abs(int(w) - h) > 0.15 * w or w < 60:
            continue
        k = rng.random()
        art = maker.shop.limit() if k < 0.65 else maker.shop.end() if k < 0.8 else maker.shop.other()
        while art.led or art.name == 'zone' or art.rgba.shape[0] != art.rgba.shape[1]:
            art = maker.shop.limit()
        ring = cv2.resize(art.rgba, (int(w), int(h)), interpolation=cv2.INTER_AREA).astype(float)
        alpha, place = ring[..., 3:] / 255, board[y:y + h, x:x + w, :3]
        place[:] = place * (1 - alpha) + ring[..., :3] * alpha
    return board


def layout_lanes(maker, boards, kind, length, rng):
    """Boards for lanes at road works in their real size, turned, some dirty or partly hidden. None may change the limit."""
    posts, truth, way = [], [], 70.0
    while way < length - 15:
        name, board = rng.choice(boards)
        if kind == 'other':
            board = exchange_signs(maker, board, rng)
        alpha = board[..., 3:].astype(np.float32) / 255
        rgb = board[..., :3] * alpha
        if rng.random() < 0.35:
            rgb = SceneMaker.wear(maker, rgb.astype(np.float32), alpha)
        board = np.dstack([np.clip(rgb, 0, 255), alpha * 255]).astype(np.uint8)
        h, w = board.shape[:2]
        if rng.random() < 0.2:                                 # a car or a bush in front of a third to a half
            if rng.random() < 0.6:
                grey = rng.randint(15, 200)
                colour = (grey, grey, grey + 5)
            else:
                colour = (rng.randint(20, 70), rng.randint(50, 100), rng.randint(10, 50))
            q = rng.uniform(0.3, 0.55)
            x0, y0, x1, y1 = rng.choice([(0, 0, int(q * w), h), (int((1 - q) * w), 0, w, h), (0, int((1 - q) * h), w, h)])
            part = board[y0:y1, x0:x1, :3]
            part[:] = np.clip(np.array(colour) + np.random.default_rng(rng.randrange(9 ** 6)).normal(0, 12, part.shape), 0, 255)
        tall = rng.uniform(1.4, 2.0)
        post = Post(way, rng.choice([1, 1, -1]) * rng.uniform(3.2, 7.5), max(rng.uniform(1.7, 2.7), 0.6 + tall / 2), tall,
                    [(Art(board, name=name).prepare(), w / h, 0.0)], 0, group='board')
        post.turn = rng.gauss(0, 13)
        posts.append(post)
        truth.append(dict(way=way, group=name[8:14], want=None, wet=False))
        way += rng.uniform(45, 80)
    return posts, truth


def draw(maker, frame, seen, look, night):
    """Pastes one post at its size in this frame; works on an enlarged copy of the surroundings."""
    p, u, v, d = seen
    heights = [w * a.rgba.shape[0] / a.rgba.shape[1] for a, w, _ in p.parts]
    half = 0.75 * d * max(w for _, w, _ in p.parts) + 6
    low = (sum(heights) + sum(g for _, _, g in p.parts)) * d + 12
    x0, y0 = int(max(0, u - half)), int(max(0, v - half))
    x1, y1 = int(min(W, u + half)), int(min(H, v + low + (0 if p.speed or p.height > 4 else 3.2 / p.size * d)))
    if x1 - x0 < 6 or y1 - y0 < 6:
        return
    part = frame[y0:y1, x0:x1]
    m = cv2.resize(part, None, fx=2, fy=2, interpolation=cv2.INTER_LINEAR).astype(np.float32)
    turn = math.radians(p.turn)
    basis = np.array([[math.cos(turn), 0], [0.0, 1.0]]) * d * 2
    top = np.array([(u - x0) * 2 + 0.5, (v - y0) * 2 + 0.5 - heights[0] * d])
    if not p.speed and p.height < 4:                           # pole
        wide = max(1, round(0.1 * d * 2))
        g = tuple(float(q) for q in p.light * 130)
        cv2.line(m, (int(top[0]), int(top[1] + 2 * heights[0] * d * 0.5)), (int(top[0]), m.shape[0]), g, wide)
    down = 0.0
    for i, (art, width, gap) in enumerate(p.parts):
        maker.paste(m, art, top + basis @ np.array([0, down + gap + heights[i] / 2]), basis * width, p.light, (90.0, look['haze']))
        down += gap + heights[i]
    m = cv2.GaussianBlur(m, (0, 0), look['blur'])
    m = cv2.resize(m, (x1 - x0, y1 - y0), interpolation=cv2.INTER_AREA)
    changed = np.abs(m - part.astype(np.float32)).max(2) > 3
    m = m + maker.np.standard_normal(m.shape, np.float32) * look['noise']
    m = cv2.imdecode(cv2.imencode('.jpg', np.clip(m, 0, 255).astype(np.uint8), [cv2.IMWRITE_JPEG_QUALITY, look['quality']])[1], 1)
    part[changed] = m[changed]


def table(path):
    return np.atleast_1d(np.genfromtxt(path, delimiter=',', names=True))


def run(args, name, seed):
    rng = random.Random(seed * 7919 + sum(name.encode()))
    maker = SceneMaker(args.art, args.fonts, [], seed + 5000)
    maker.wear = lambda rgb, alpha: rgb                        # must not change from picture to picture
    folder = os.path.join(args.drives, name)
    t = np.atleast_1d(np.genfromtxt(f'{folder}/frames.csv', skip_header=1))[::args.every]
    speed, imu, mount = (table(f'{folder}/{f}.csv') for f in ('truth_speed', 'imu', 'truth_pose'))
    v = np.interp(t, speed['t'], speed['speed'])
    q = np.interp(t, imu['t'], np.convolve(imu['gz'], np.ones(9) / 9, 'same'))
    dt = np.diff(t, prepend=t[0])
    way, heading = np.cumsum(v * dt), np.cumsum(q * dt)
    x, y = np.cumsum(v * dt * np.cos(heading)), np.cumsum(v * dt * np.sin(heading))
    pitch, yaw = float(np.nanmedian(mount['pitch'])), float(np.nanmedian(mount['yaw']))
    if args.lanes:
        posts, truth = layout_lanes(maker, args.boards, args.lanes, way[-1], rng)
    elif args.weights:
        posts, truth = layout_weights(maker, way[-1], float(np.median(v)), rng)
    elif args.zones:
        posts, truth = layout_zones(maker, way[-1], rng)
    elif args.towns:
        posts, truth = layout_towns(maker, BoardShop(args.art, args.fonts, seed + 7000), way[-1], float(np.median(v)), rng)
    else:
        posts, truth = ([], []) if args.empty else layout(maker, way[-1], float(np.median(v)), rng)

    work = os.path.join(args.work, f'{name}_{seed}')
    os.makedirs(work, exist_ok=True)
    gain, bias = 1 + rng.gauss(0, 0.01), rng.gauss(0, 0.003)   # what the sensors of a phone make of it
    np.savetxt(f'{work}/motion.csv', np.column_stack([t, v * gain, q + bias]), delimiter=',', header='t,speed,yaw_rate', comments='', fmt='%.5f')
    see = subprocess.Popen(['ffmpeg', '-nostdin', '-v', 'error', '-threads', '1', '-f', 'hevc', '-i', f'{folder}/video.hevc',
                            '-f', 'rawvideo', '-pix_fmt', 'rgb24', '-'], stdout=subprocess.PIPE)
    test = subprocess.Popen([args.program, '--model', args.model, '--motion', f'{work}/motion.csv', '--out', f'{work}/result.csv',
                             '--size', f'{W}x{H}', '--focal', str(FOCAL),
                             '--pose', f'{pitch + rng.gauss(0, 0.004):.4f},{yaw + rng.gauss(0, 0.004):.4f},0,1.22'],
                            stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=False)
    look, bright = None, None
    for i in range(len(t)):
        raw = see.stdout.read(W * H * 3)
        see.stdout.read(W * H * 3 * (args.every - 1))
        if len(raw) < W * H * 3:
            break
        frame = np.frombuffer(raw, np.uint8).reshape(H, W, 3).copy()
        if look is None:
            bright = frame[:H // 2].mean()
            look = dict(blur=rng.uniform(0.7, 1.5), noise=rng.uniform(1, 4) if bright > 60 else rng.uniform(3, 8),
                        quality=rng.randint(70, 93), haze=rng.uniform(0, 0.15))
            for p in posts:
                p.light = maker.light(p.parts[0][0], bright < 60)
                if not p.parts[0][0].led:                      # as bright as the surroundings allow
                    p.light = p.light * min(1.0, max(0.45, bright / 140))
        near = []
        for p in posts:
            at = p.way + p.speed * (t[i] - t[0]) if p.speed else p.way
            if not way[i] < at < way[i] + 90 and not p.speed:
                continue
            j = min(np.searchsorted(way, at), len(way) - 1)
            px, py = x[j] - math.sin(heading[j]) * p.right, y[j] + math.cos(heading[j]) * p.right
            dx, dy = px - x[i], py - y[i]
            ahead, right = math.cos(heading[i]) * dx + math.sin(heading[i]) * dy, math.cos(heading[i]) * dy - math.sin(heading[i]) * dx
            if p.speed and at > way[-1]:
                continue
            if ahead < 1.5 or ahead > 90:
                continue
            c, s = math.cos(yaw), math.sin(yaw)
            fx, fy, fz = c * ahead + s * right, c * right - s * ahead, 1.22 - p.height
            c, s = math.cos(pitch), math.sin(pitch)
            fx, fz = c * fx + s * fz, c * fz - s * fx
            if fx > 1:
                near.append((ahead, (p, W / 2 + FOCAL * fy / fx, H / 2 + FOCAL * fz / fx, FOCAL * p.size / fx)))
        for _, seen in sorted(near, key=lambda n: -n[0]):
            _, u, vv, d = seen
            if -d < u < W + d and -3 * d < vv < H and d < 260:
                draw(maker, frame, seen, look, bright < 60)
        if args.keep and i % args.keep == 0:
            cv2.imwrite(f'{work}/{i:04d}.jpg', frame[..., ::-1])
        test.stdin.write(frame.tobytes())
    test.stdin.close()
    see.stdout.close()
    see.wait()
    print(test.stdout.read().decode().strip(), flush=True)
    test.wait()
    return judge(f'{work}/result.csv', way, truth, way[min(i, len(way) - 1)], 18 if args.towns or args.lanes else 12)


def judge(path, way, truth, end, reach):
    """`reach`: a limit belongs to a sign at most this far [m] from it. Town signs are large, their place is less exact."""
    rows = [l.split(',')[:5] for l in open(path).read().split('\n')[1:] if l]
    kmh, far = np.array([int(r[1]) for r in rows]), np.array([float(r[3]) for r in rows])
    events, last = [], (0, 0.0)
    for i in range(len(rows)):
        if kmh[i] and (kmh[i] != last[0] or far[i] < last[1] - 0.5):
            events.append(dict(way=way[i] - far[i], kmh=int(kmh[i]), wet=rows[i][4] == '1', used=False))
        last = (kmh[i], far[i])
    cases, step = [], float(np.median(np.diff(way)))
    for c in truth:
        if c['way'] > end - 15:
            continue
        near = [e for e in events if abs(e['way'] - c['way']) < reach + step and not e['used']]
        for e in near:
            e['used'] = True
        before = kmh[max(0, np.searchsorted(way, c['way']) - 1)]
        if c['wet'] and 0 < before <= c['want']:               # the shown limit is the stricter one and has to stay
            c = dict(c, want=None)
        good = [e for e in near if c['want'] is not None and e['kmh'] == c['want'] and e['wet'] == c['wet']]
        k = 'wrong' if len(good) < len(near) else 'right' if good else 'silent' if c['want'] is not None else 'right'
        cases.append(dict(c, result=k, got=[e['kmh'] for e in near]))
    cases += [dict(way=e['way'], group='nothing', want=None, result='wrong', got=[e['kmh']]) for e in events if not e['used']]
    return cases


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    for a in ('art', 'fonts', 'drives', 'names', 'program', 'model', 'work'):
        ap.add_argument('--' + a, required=True)
    ap.add_argument('--seeds', default='1-3')
    ap.add_argument('--every', type=int, default=2, help='use every Nth of the 20 pictures per second')
    ap.add_argument('--empty', action='store_true', help='add no signs: every limit that is shown is wrong')
    ap.add_argument('--towns', action='store_true', help='town signs and other boards instead of round signs')
    ap.add_argument('--lanes', choices=['plain', 'printed', 'other'], help='boards for lanes at road works: without round signs, with those of the '
                    'official drawings, with other ones in their place')
    ap.add_argument('--weights', action='store_true', help='weights and sizes in a red ring, with a limit now and then')
    ap.add_argument('--zones', action='store_true', help='begins and ends of 30 and 20 zones, and other zones. For slow drives: nobody drives fast there')
    ap.add_argument('--keep', type=int, default=0, help='store every Nth picture')
    args = ap.parse_args()
    cv2.setNumThreads(1)
    a, b = (args.seeds.split('-') * 2)[:2]
    args.boards = lane_boards(args.art, args.lanes) if args.lanes else []
    cases = []
    for name in args.names.split(','):
        for seed in range(int(a), int(b) + 1):
            new = run(args, name, seed)
            cases += [dict(c, drive=name, seed=seed) for c in new]
            for c in new:
                if c['result'] != 'right':
                    print('  ', name[-8:], seed, c, flush=True)
    json.dump(cases, open(os.path.join(args.work, 'cases.json'), 'w'))
    groups = {}
    for c in cases:
        g = groups.setdefault(c['group'], dict(right=0, silent=0, wrong=0))
        g[c['result']] += 1
    for k, g in sorted(groups.items()):
        print(f"{k:20s} right {g['right']:4d} silent {g['silent']:3d} wrong {g['wrong']:3d}")
    if args.empty:
        print(len(cases), 'limits shown where no sign is')
    real = [c for c in cases if c['want'] is not None]
    shown = sum(c['result'] == 'right' for c in real)
    wrong = sum(c['result'] == 'wrong' for c in cases)
    if real:
        print(f'signs that count {len(real)}: recall {100 * shown / len(real):.1f} %, precision {100 * shown / max(1, shown + wrong):.1f} %, look-alikes {len(cases) - len(real)}')


if __name__ == '__main__':
    main()
