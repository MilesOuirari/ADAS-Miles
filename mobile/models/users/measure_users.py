"""Measures direction, size and traffic lights on scenes that were not used for the training.

usage: measure_users.py users.pt --a2d2 FOLDER --fine FOLDER --lights lights.json --scenes 20180810_142822 [--every 2]
                        [--width 480 --height 352 --focal 333] [--pictures out.jpg]

Two views as in the app: the whole picture (focal length --focal) and the enlarged one of the road ahead (3.1 times that).
"""
import argparse

import cv2
import numpy as np
import torch

import users_data as data
from users_decode import lights as find_lights
from users_decode import check_colours, overlap, road_users
from users_net import ARROWS, COLOURS, UsersNet

NAMES = {'Car': 'car', 'VanSUV': 'car', 'Truck': 'lorry, bus', 'Bus': 'lorry, bus', 'CaravanTransporter': 'lorry, bus',
         'UtilityVehicle': 'lorry, bus', 'Pedestrian': 'person', 'Cyclist': 'cycle', 'MotorBiker': 'cycle', 'Bicycle': 'cycle', 'Motorcycle': 'cycle'}
FITS = {'car': (0,), 'lorry, bus': (0,), 'person': (2,), 'cycle': (1, 2)}
GROUP = dict(CAR=0, TRUCK=0, BUS=0, MOTORCYCLE=1, BICYCLE=1, PERSON=2)
BGR = dict(red=(60, 60, 255), red_yellow=(0, 140, 255), yellow=(0, 230, 255), green=(120, 255, 60), off=(160, 160, 160), unknown=(255, 255, 255))


def turn(a):
    return (a + np.pi) % (2 * np.pi) - np.pi


def main():
    p = argparse.ArgumentParser()
    p.add_argument('weights')
    for a in ('a2d2', 'fine', 'lights', 'scenes', 'pictures'):
        p.add_argument('--' + a, default='')
    p.add_argument('--every', type=int, default=2)
    p.add_argument('--width', type=int, default=480)
    p.add_argument('--height', type=int, default=352)
    p.add_argument('--focal', type=float, default=333)
    p.add_argument('--size', default='s')
    p.add_argument('--light', type=float, default=0.35, help='least score of a traffic light')
    a = p.parse_args()
    torch.set_num_threads(1)
    net = UsersNet(a.size)
    net.load_state_dict(torch.load(a.weights, map_location='cpu', weights_only=True))
    net.eval().to(memory_format=torch.channels_last)
    users = data.Users(a.a2d2, a.fine, a.lights, scenes=a.scenes.split(','))
    cam = users.a2d2.CAMERA
    seen, lamps, shown = [], [], []
    false_lights, wrong_scores = {'whole': 0, 'enlarged': 0}, {'whole': [], 'enlarged': []}
    index = range(0, len(users), a.every)
    for count, i in enumerate(index):
        for name, focal in (('whole', a.focal), ('enlarged', a.focal * 3.1)):
            f, picture, to_picture = users.get(i, focal)
            m = data.view_matrix(cam['fx'], focal, cam['cx'], cam['cy'], a.width / 2, a.height * 0.5, 0.0)
            image = data.draw(picture, m @ np.linalg.inv(to_picture), a.width, a.height)
            with torch.no_grad(), torch.autocast('cpu', dtype=torch.bfloat16):
                x = torch.from_numpy(image.astype(np.float32).transpose(2, 0, 1))[None].to(memory_format=torch.channels_last)
                maps = [o.float().numpy() for o in net(x)]
            found, lit = road_users(maps), check_colours(picture, find_lights(maps, lowest=0.2), to_picture @ np.linalg.inv(m))
            all_lit = lit
            lit = [d for d in lit if d['score'] >= a.light]
            half = np.array([0.5, 0.5, 0.5, 0.5])                 # edges count from the corner of the picture
            for b in f['boxes'] or []:
                if 'box3d' not in b or b['cls'] not in NAMES:
                    continue
                box = data.moved(np.float64([b['box3d']]), m[:2], False, a.width)[0] + half
                if box[0] < 0 or box[1] < 0 or box[2] > a.width or box[3] > a.height:
                    continue
                kind = NAMES[b['cls']]
                fit = [(overlap(d['box'], box), d) for d in found if GROUP[d['kind']] in FITS[kind]]
                o, d = max(fit, key=lambda q: q[0], default=(0, None))
                row = dict(view=name, kind=kind, x=float(np.hypot(*b['centre'][:2])), found=o > (0.3 if kind == 'cycle' else 0.5), hidden=b['occlusion'], aside=abs(np.sin(b['heading'])) > 0.5)
                if row['found']:
                    row.update(error=float(turn(d['heading'] - b['heading'])), sigma=float(d['sigma']), share=float(d['share']), size=np.log(d['size'] / np.array(b['size'])))
                seen.append(row)
            truth = [(data.moved(np.float64([l['box']]), m[:2], False, a.width)[0] + half, l) for l in users.lights.get((f['scene'], f['id']), [])]
            used = set()
            for box, l in truth:
                if l.get('colour') == 'ignore' or box[0] < 0 or box[1] < 0 or box[2] > a.width or box[3] > a.height:
                    continue
                o, k = max(((overlap(d['box'], box), k) for k, d in enumerate(lit)), default=(0, -1))
                row = dict(view=name, h=box[3] - box[1], found=o > 0.3, score=max((d['score'] for d in all_lit if overlap(d['box'], box) > 0.3), default=0), colour=l.get('colour', 'unknown'), arrow=l.get('arrow', 'unknown'))
                if row['found']:
                    used.add(k)
                    row.update(said=lit[k]['colour'], pointed=ARROWS[lit[k]['arrow'] + 1])
                lamps.append(row)
            for k, d in enumerate(lit):
                near = any(overlap(d['box'], box) > 0.05 for box, _ in truth)
                false_lights[name] += k not in used and not near and d['box'][0] > 0 and d['box'][2] < a.width
            wrong_scores[name] += [d['score'] for d in all_lit if not any(overlap(d['box'], box) > 0.05 for box, _ in truth) and d['box'][0] > 0 and d['box'][2] < a.width]
            if a.pictures and count % max(1, len(index) // 10) == 0 and len(shown) < 20:
                im = cv2.resize(image, None, fx=2, fy=2, interpolation=cv2.INTER_LINEAR)
                for d in found:
                    x0, y0, x1, y1 = (int(2 * v) for v in d['box'])
                    cv2.rectangle(im, (x0, y0), (x1, y1), (255, 200, 80), 1)
                    c, r = ((x0 + x1) // 2, (y0 + y1) // 2), max(14, (y1 - y0) // 2)
                    tip = (int(c[0] + r * np.sin(d['heading'])), int(c[1] - 0.45 * r * np.cos(d['heading'])))
                    cv2.arrowedLine(im, c, tip, (0, 255, 0) if d['share'] > 0.7 else (0, 200, 255) if d['share'] > 0.5 else (90, 90, 90), 2, cv2.LINE_AA)
                for d in lit:
                    x0, y0, x1, y1 = (int(2 * v) for v in d['box'])
                    cv2.rectangle(im, (x0 - 2, y0 - 2), (x1 + 2, y1 + 2), BGR[d['colour']], 2)
                    cv2.putText(im, f'{"<^>"[d["arrow"] + 1]}{d["score"]:.1f}', (x0, y0 - 4), 0, 0.4, BGR[d['colour']], 1, cv2.LINE_AA)
                shown.append(im)
    print(f'{len(index)} pictures')
    print(f'{"view":>9} {"kind":>11} {"distance":>9} {"boxes":>6} {"found":>6} | {"median":>7} {"90 %":>6} {"reversed":>9} | where sure (share of the answer > 0.7): {"share":>5} {"median":>7} {"90 %":>6} {"reversed":>9}')
    for view in ('whole', 'enlarged'):
        for kind in ('car', 'lorry, bus', 'cycle', 'person'):
            for lo, hi in ((0, 15), (15, 30), (30, 60), (60, 150), (0, 150)):
                r = [s for s in seen if s['view'] == view and s['kind'] == kind and lo <= s['x'] < hi]
                g = [s for s in r if s['found']]
                if len(g) < 8:
                    continue
                e = np.degrees(np.abs([s['error'] for s in g]))
                sure = np.array([s['share'] for s in g]) > 0.7
                q = e[sure] if sure.any() else np.array([np.nan])
                print(f'{view:>9} {kind:>11} {lo:4}-{hi:<4} {len(r):6} {len(g) / len(r):6.2f} | {np.median(e):6.1f}  {np.percentile(e, 90):6.1f} {(e > 120).mean():8.3f}  |'
                      f'{"":26}{sure.mean():5.2f} {np.median(q):6.1f}  {np.percentile(q, 90):6.1f} {(q > 120).mean():8.3f}')
            g = [s for s in seen if s['view'] == view and s['kind'] == kind and s['found'] and s['hidden'] <= 1]
            if g:
                k = np.abs(np.exp([s['size'] for s in g]) - 1)
                print(f'{view:>9} {kind:>11} size, not hidden: median error length {np.median(k[:, 0]):.2f}, width {np.median(k[:, 1]):.2f}, height {np.median(k[:, 2]):.2f}')
    print('seen from the side (30 to 150 degrees):')
    for kind in ('car', 'lorry, bus', 'cycle', 'person'):
        e = np.degrees(np.abs([s['error'] for s in seen if s['found'] and s['kind'] == kind and s['aside']]))
        if len(e):
            print(f'  {kind:>11}: {len(e)}, median {np.median(e):.1f}, 90 % {np.percentile(e, 90):.1f} degrees, reversed {(e > 120).mean():.3f}')
    g = [s for s in seen if s['found'] and s['share'] > 0.7 and abs(s['error']) < 2]
    z = np.abs([s['error'] / s['sigma'] for s in g])
    print(f'uncertainty where sure and not reversed: {np.mean(z < 1):.2f} of the errors below 1 sigma (right: 0.68), {np.mean(z < 2):.2f} below 2 sigma (0.95)')
    for view in ('whole', 'enlarged'):
        print(f'traffic lights, {view}: false ones per picture {false_lights[view] / len(index):.3f}')
        for lo, hi in ((5, 8), (8, 12), (12, 20), (20, 40), (40, 200)):
            r = [s for s in lamps if s['view'] == view and lo <= s['h'] < hi]
            if not r:
                continue
            g = [s for s in r if s['found']]
            known = [s for s in g if s['colour'] in COLOURS]
            right = sum(s['said'] == s['colour'] for s in known)
            none = sum(s['said'] == 'unknown' for s in known)
            arrows = [s for s in g if s['arrow'] in ARROWS]
            print(f'  {lo:3}-{hi:<3} px high: {len(r):5}, found {len(g) / len(r):.2f} | colour known for {len(known)}: right {right}, unknown {none}, wrong {len(known) - right - none}'
                  f' | arrow right {sum(s["pointed"] == s["arrow"] for s in arrows)} of {len(arrows)}')
    print('traffic lights by least score: false ones per picture | share found by height in pixels')
    for view in ('whole', 'enlarged'):
        for least in (0.35, 0.45, 0.52, 0.6, 0.7, 0.8):
            line = []
            for lo, hi in ((8, 12), (12, 20), (20, 200)):
                r = [s['score'] >= least for s in lamps if s['view'] == view and lo <= s['h'] < hi]
                line.append(f'{lo}-{hi}: {np.mean(r):.2f} of {len(r)}' if r else f'{lo}-{hi}: -')
            print(f'  {view:>9} {least:.2f}: {np.sum(np.array(wrong_scores[view]) >= least) / len(index):.3f} | ' + ', '.join(line))
    if shown:
        while len(shown) % 4:
            shown.append(np.zeros_like(shown[0]))
        cv2.imwrite(a.pictures, np.vstack([np.hstack(shown[k:k + 4]) for k in range(0, len(shown), 4)]))


if __name__ == '__main__':
    main()
