"""Do the C++ classes of the app say the same as the training scripts? Compares tools/vision/look_once with PyTorch.

usage: compare_core.py look_once users.pt users.tflite scene.pt scene.tflite facing.pt facing.tflite PICTURES WORK [--count 20]

Every picture is cut to the input of the network first, so only network and decoding are compared, not the resizing.
"""
import argparse
import math
import os
import shutil
import subprocess
import sys

import cv2
import numpy as np
import torch

from users_decode import check_colours, direction, lights, overlap, road_users
from users_net import COLOURS, UsersNet

sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'scene'))
from export_scene import HONEST  # noqa: E402
from scene_net import FAR_FOCAL, SURFACES, SceneNet, quarters  # noqa: E402
from train_scene import WEIGHT  # noqa: E402

sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'facing'))
from facing_data import cut_out  # noqa: E402
from facing_net import BINS, FacingNet  # noqa: E402

KIND = ('CAR', 'TRUCK', 'BUS', 'MOTORCYCLE', 'BICYCLE', 'PERSON')
HALF = 0.5                                                    # C++ counts edges from the middle of the first pixel


def fitted(picture, width, height):
    s = max(width / picture.shape[1], height / picture.shape[0])
    p = cv2.resize(picture, None, fx=s, fy=s, interpolation=cv2.INTER_AREA)
    y, x = (p.shape[0] - height) // 2, (p.shape[1] - width) // 2
    return p[y:y + height, x:x + width]


def brightened(picture):
    """What the app does to dark pictures before a network sees them: letterbox.cpp, nightGamma."""
    mean = picture[:(picture.shape[0] + 1) // 2:8, ::8].mean()
    gamma = 0.6 + 0.4 * min(1.0, max(0.0, (mean - 45) / 25))
    return 255 * (picture.astype(np.float32) / 255) ** gamma, gamma


def core(tool, users, scene, facing, names):
    out, now = {}, None
    for line in subprocess.run([tool, users, scene, facing, *names], check=True, capture_output=True, text=True).stdout.splitlines():
        kind, *v = line.split()
        if kind == 'picture':
            now = out.setdefault(v[0], dict(user=[], light=[]))
        elif kind in ('user', 'light'):
            now[kind].append([float(q) for q in v])
    return out


def main():
    p = argparse.ArgumentParser()
    for a in ('tool', 'users', 'users_lite', 'scene', 'scene_lite', 'facing', 'facing_lite', 'pictures', 'work'):
        p.add_argument(a)
    p.add_argument('--count', type=int, default=20)
    a = p.parse_args()
    torch.set_num_threads(1)
    os.makedirs(a.work, exist_ok=True)
    for name in ('users_lite', 'scene_lite', 'facing_lite'):  # alone in a folder, or the 8-bit file beside it is used
        setattr(a, name, shutil.copy(getattr(a, name), f'{a.work}/{name}.tflite'))
    users, scene, facing = UsersNet().eval(), SceneNet().eval(), FacingNet().eval()
    facing.load_state_dict(torch.load(a.facing, map_location='cpu', weights_only=True))
    users.load_state_dict(torch.load(a.users, map_location='cpu', weights_only=True))
    scene.load_state_dict(torch.load(a.scene, map_location='cpu', weights_only=True))
    files = sorted(f for f in os.listdir(a.pictures) if f.endswith(('.jpg', '.png')))
    files = files[::max(1, len(files) // a.count)][:a.count]
    names = {}
    for k, f in enumerate(files):
        picture = cv2.imread(os.path.join(a.pictures, f))
        for what, size in (('users', (480, 352)), ('scene', (640, 384))):
            names[what, k] = f'{a.work}/{what}{k}.ppm'
            cv2.imwrite(names[what, k], fitted(picture, *size))

    def forward(net, name):
        x = np.float32(brightened(cv2.imread(name))[0]).transpose(2, 0, 1)
        with torch.no_grad():
            return net(torch.from_numpy(x)[None])

    said = core(a.tool, a.users_lite, '-', '-', [names['users', k] for k in range(len(files))])
    count, missed, worst = dict(user=0, light=0), dict(user=0, light=0), {}

    def note(name, value):
        worst.setdefault(name, []).append(abs(float(value)))

    for k in range(len(files)):
        maps = [m.numpy() for m in forward(users, names['users', k])]
        other = said[names['users', k]]
        for d in road_users(maps):
            if d['score'] < 0.35:                             # near the limit a rounding error decides
                continue
            count['user'] += 1
            fits = [o for o in other['user'] if overlap(np.array(o[2:6]) + HALF, d['box']) > 0.85 and KIND[int(o[0])] == d['kind']]
            if not fits:
                missed['user'] += 1
                continue
            o = max(fits, key=lambda o: overlap(np.array(o[2:6]) + HALF, d['box']))
            note('user score', o[1] - d['score'])
            note('user box [px]', np.abs(np.array(o[2:6]) + HALF - d['box']).max())
            if d['kind'] != 'PERSON' and math.isfinite(o[7]) and math.isfinite(d['sigma']):
                note('user heading [deg]', math.degrees(math.remainder(o[6] - d['heading'], 2 * math.pi)))
                note('user sigma [rad]', o[7] - d['sigma'])
            note('user size [m]', np.abs(np.array(o[8:11]) - d['size']).max())
        for d in check_colours(cv2.imread(names['users', k]), lights(maps)):
            if d['score'] < 0.4:
                continue
            count['light'] += 1
            fits = [o for o in other['light'] if overlap(np.array(o[2:6]) + HALF, d['box']) > 0.85]
            if not fits:
                missed['light'] += 1
                continue
            colour = ('unknown', *COLOURS)[int(fits[0][0])]
            note('light score', fits[0][1] - d['score'])
            note('light colour differs', colour != d['colour'])
            note('light arrow differs', fits[0][7] != d['arrow'])
    # The closer look, at the same boxes. Enlarging is not done with the same filter: small differences are expected.
    for k, result in enumerate(core(a.tool, a.users_lite, '-', a.facing_lite, [names['users', k] for k in range(len(files))]).values()):
        picture = cv2.imread(names['users', k])
        gamma = brightened(picture)[1]
        for o in result['user']:
            if o[5] - o[3] < 12 or not math.isfinite(o[7]):
                continue
            x = np.float32(255 * (cut_out(picture, np.array(o[2:6]) + HALF) / 255) ** gamma).transpose(2, 0, 1)
            with torch.no_grad():
                raw = facing(torch.from_numpy(x)[None])[0].numpy()
            p = np.exp(raw[:BINS] - raw[:BINS].max())
            heading, sigma, share = direction(p / p.sum())
            if share > 0.7:
                note('closer heading [deg]', math.degrees(math.remainder(o[6] - heading, 2 * math.pi)))
    core(a.tool, '-', a.scene_lite, '-', [names['scene', k] for k in range(len(files))])
    shift, same, cells = HONEST * torch.tensor([math.log(WEIGHT[s]) for s in SURFACES])[:, None, None], 0, 0
    for k in range(len(files)):
        surfaces, far = forward(scene, names['scene', k])
        prob = torch.softmax(quarters(surfaces)[0] - shift, 0).numpy()
        field = cv2.imread(names['scene', k] + '.pgm', cv2.IMREAD_GRAYSCALE)
        surface, score = np.split(field, 2)
        same += (surface == prob.argmax(0)).sum()
        cells += surface.size
        note('scene probability', np.abs(score / 255 - prob.max(0)).mean())
        far = torch.pixel_shuffle(far, 2)[0, 0].numpy()
        said_far = np.fromfile(names['scene', k] + '.range', np.float32).reshape(far.shape)
        there = said_far > 0
        note('scene distance [log]', np.abs(np.log(said_far[there] * FAR_FOCAL) - far[there]).mean())
    print(f'{len(files)} pictures. Road users {count["user"]}, not the same in C++ {missed["user"]}; lights {count["light"]}, not the same {missed["light"]}; '
          f'surface the same in {same / cells:.4f} of the cells')
    for name, v in worst.items():
        print(f'{name:>22}: mean difference {np.mean(v):.4f}, largest {np.max(v):.4f}')


if __name__ == '__main__':
    main()
