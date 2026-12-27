"""After the training of a network: ONNX file, comparison with the network itself, numbers on the drives held back, result file.

usage: finish.py scene|scene_large|facing|facing_panda|users --work FOLDER --drive FOLDER [--mini]
"""
import argparse
import io
import json
import math
import os
import re
import subprocess
import sys
import zipfile

import numpy as np
import torch

import paths
from keep import Keeper
from places import CHECK_CITY, CHECK_COUNTRY, Places
from scene_net import SURFACES

# Sizes for which an ONNX file is made and compared.
SIZES = dict(scene=((640, 384), (960, 576)), scene_large=((960, 576),), users=((480, 352), (640, 384), (960, 576)), facing=((128, 128),), facing_panda=((128, 128),))
SENT = ('scene', 'users', 'facing')                           # their ONNX file (first size) goes into the result; all others can be made from the weights


def file_of(name, width, height):
    return f'{name}.onnx' if name.startswith('facing') else f'{name}_{width}x{height}.onnx'


def network(name, weights):
    """The network as it is exported."""
    if name.startswith('scene'):
        from export_scene import HONEST
        from scene_net import SceneNet
        from train_scene import WEIGHT
        net = SceneNet('m' if name == 'scene_large' else 's')
        net.load_state_dict(weights)
        with torch.no_grad():
            net.out.bias -= HONEST * torch.tensor([math.log(WEIGHT[s]) for s in SURFACES] * 4)
    elif name.startswith('facing'):
        from export_facing import AsMap
        from facing_net import FacingNet
        net = FacingNet()
        net.load_state_dict(weights)
        net = AsMap(net)
    else:
        from export_users import ForUse
        from users_net import UsersNet
        net = UsersNet('s')
        net.load_state_dict(weights)
        net = ForUse(net)
    return net.eval()


def run(script, *args, log=None):
    r = subprocess.run([sys.executable, os.path.join(paths.HERE, 'plain.py'), os.path.join(paths.MODELS, script), *map(str, args)], capture_output=True, text=True)
    if r.returncode:
        raise RuntimeError(f'{os.path.basename(script)}: {(r.stderr.strip().splitlines() or ["?"])[-1]}')
    if log:
        with open(log, 'w') as f:
            f.write(r.stdout)
    return r.stdout


def export(places, name, weights, mini):
    """ONNX files by the scripts of the networks; each must give the same numbers as the network."""
    import onnxruntime
    pt, worst = f'{places.out}/{name}.pt', {}
    torch.save(weights, pt)
    net = network(name, weights)
    for w, h in SIZES[name][:1] if mini else SIZES[name]:
        good, folder = f'{places.out}/{file_of(name, w, h)}', name.split('_')[0]
        out = good + '.new'                                   # run.py may pack the result at any time
        run(f'{folder}/export_{folder}.py', pt, out, *(() if folder == 'facing' else (w, h)), *(('--size', 'm') if name == 'scene_large' else ()))
        x = np.random.default_rng(1).uniform(0, 255, (1, 3, h, w)).astype(np.float32)
        x[:, :, h // 3:, :] = 114
        with torch.no_grad():
            want = net(torch.from_numpy(x))
        options = onnxruntime.SessionOptions()
        options.intra_op_num_threads = 1
        got = onnxruntime.InferenceSession(out, options, providers=['CPUExecutionProvider']).run(None, {'picture': x})
        want = [want] if torch.is_tensor(want) else want
        worst[f'{w}x{h}'] = max(float(np.abs(a.numpy() - b).max() / max(1, np.abs(b).max())) for a, b in zip(want, got))
        if len(want) != len(got) or not worst[f'{w}x{h}'] < 1e-3:
            raise RuntimeError(f'the ONNX file of {name} answers differently from the network ({worst})')
        os.replace(out, good)
    return worst


def measure(places, name, mini):
    """The scripts of the networks, on drives that were not used for the training. Never on those of the last examination."""
    pt, log = f'{places.out}/{name}.pt', f'{places.out}/{name}.txt'
    if name.startswith('scene'):
        text, inputs = '', [('m', 960, 576, 750)] if name == 'scene_large' else [('s', 640, 384, 500), ('s', 960, 576, 750)]
        for size, w, h, focal in inputs[:1] if mini else inputs:
            text += f'\n######## input {w} x {h}\n' + run('scene/measure_scene.py', pt, '--a2d2', places.a2d2, '--cache', places.codes, '--comma', places.comma,
                                                         '--scenes', f'{CHECK_CITY},{CHECK_COUNTRY}', '--every', 1 if mini else 6,
                                                         '--size', size, '--width', w, '--height', h, '--focal', focal)
        with open(log, 'w') as f:
            f.write(text)
        return text
    if name.startswith('facing'):
        return run('facing/measure_facing.py', pt, places.a2d2_cuts, '--scenes', CHECK_CITY, log=log)
    return run('users/measure_users.py', pt, '--a2d2', places.a2d2, '--fine', places.fine, '--lights', places.lights, '--scenes', CHECK_CITY,
               '--every', 1 if mini else 2, log=log)


def mean_iou(text):
    """{input: mean over the surfaces and both drives} from the tables of measure_scene.py; to compare scene and scene_large."""
    out, size = {}, None
    for line in text.splitlines():
        word = line.split()
        if line.startswith('########'):
            size = ' '.join(word[2:])
        elif re.match(r' *[A-Z_]+( +\d+\.\d+){4}', line) and word[0] in SURFACES and float(word[1]) >= 0.05:      # what hardly occurs says nothing
            out.setdefault(size, []).append(float(word[2]))
    return {k: round(sum(v) / len(v), 4) for k, v in out.items()}


def pack(places, facts, target):
    """result.zip: weights, ONNX, numbers, curves, versions. No pictures, no names, no folders of the owner."""
    out, finished = io.BytesIO(), Keeper(places.finished)
    with zipfile.ZipFile(out, 'w', zipfile.ZIP_DEFLATED, compresslevel=1) as z:
        for name in SIZES:
            done = finished.load(name)
            if done is None:
                continue
            weights = io.BytesIO()
            torch.save({k: v.half() if v.dtype.is_floating_point else v for k, v in done.pop('weights').items()}, weights)
            z.writestr(f'{name}.pt', weights.getvalue())
            numbers = (finished.read(name + '_numbers') or b'').decode()
            if numbers:
                z.writestr(f'{name}.txt', numbers)
                if name.startswith('scene'):
                    done['mean_iou'] = mean_iou(numbers)
            facts = {**facts, name: done}
            first = file_of(name, *SIZES[name][0])
            if name in SENT and os.path.exists(f'{places.out}/{first}'):
                z.write(f'{places.out}/{first}', first)
        before = os.path.join(paths.HERE, 'before.txt')
        if os.path.exists(before):
            z.write(before, 'before.txt')
        z.writestr('facts.json', json.dumps(facts, indent=1))
    data = out.getvalue()
    with open(target, 'r+b' if os.path.exists(target) else 'wb') as f:            # over the old one, see keep.py
        f.write(data)
        f.truncate()
    with zipfile.ZipFile(target) as z:
        bad = z.testzip()
        if bad:
            raise IOError(f'{bad} in the result file is damaged')
        return len(data), z.namelist()


def main():
    p = argparse.ArgumentParser()
    p.add_argument('name', choices=list(SIZES))
    p.add_argument('--work', required=True)
    p.add_argument('--drive', required=True)
    p.add_argument('--mini', action='store_true')
    a = p.parse_args()
    torch.set_num_threads(1)
    places = Places(a.work, a.drive)
    finished = Keeper(places.finished)
    done = finished.load(a.name)
    worst = export(places, a.name, done['weights'], a.mini)
    print(f'{a.name}: ONNX files answer like the network (largest difference {max(worst.values()):.0e})', flush=True)
    if finished.read(a.name + '_numbers') is None:
        finished.write(a.name + '_numbers', measure(places, a.name, a.mini).encode())
    print(f'{a.name}: measured', flush=True)


if __name__ == '__main__':
    main()
