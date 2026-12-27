"""Shows in about four minutes whether everything works on this graphics card and how fast it is. Needs no notebook and no Drive.

usage: try_card.py [--work FOLDER] [--seconds 12] [--allow-cpu]
before: pip install onnx==1.24.0 onnxruntime==1.32.0
Needs the folders colab, scene, facing, users and streets beside each other. Plain text; exit code 0 if every line says ok.
"""
import argparse
import gc
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time
import traceback

import torch

import paths
from keep import Keeper
from places import Places
from run import facts
from tasks import TASKS
from train import Card, Training

FAILED = []


def part(name, work, *more):
    began = time.time()
    try:
        text = work(*more)
        print(f'ok     {name}: {text}   ({time.time() - began:.0f} s)', flush=True)
    except Exception as e:
        FAILED.append(name)
        print(f'FAILED {name}: {type(e).__name__}: {e}   ({time.time() - began:.0f} s)', flush=True)
        traceback.print_exc(file=sys.stdout)


def program(script, *args):
    r = subprocess.run([sys.executable, f'{paths.HERE}/{script}', *map(str, args)], capture_output=True, text=True)
    if r.returncode:
        raise RuntimeError((r.stdout + r.stderr)[-1500:])
    return r.stdout.strip().splitlines()[-1]


def small_data(places):
    program('prepare.py', '--work', places.work, '--drive', places.drive, '--mini')
    now = json.load(open(places.status))
    if now['mistakes']:
        raise RuntimeError(f'missing: {now["mistakes"]}')
    return '15 pictures of A2D2, 8 of comma10k, start weights'


def training(places, card, name, view, seconds, tiny):
    """Some steps with the real batch and a stock of the real size."""
    kind = TASKS[name]
    if card.cuda:
        torch.cuda.empty_cache()
        torch.cuda.reset_peak_memory_stats()
    task = kind(places, card.device, card.pool(kind, tiny), 1, ())
    try:
        if view:
            task.views = (view,)
        run = Training(task, card, card.batch(kind, tiny), 3600)
        task.pool.wait(4 if tiny else 2 * run.batch)
        for _ in range(2 if tiny else 6):                     # the first ones are slow: the card tries out ways
            task.pool.refill()
            run.one_step()
        samples, taken, steps, began = run.samples, task.pool.taken, run.step, time.time()
        while time.time() - began < seconds or run.step - steps < 2:
            task.pool.refill()
            parts = run.one_step()
        took = time.time() - began
        if run.skipped > 5 or not run.step:
            raise RuntimeError(f'{run.skipped} steps with numbers that are not finite')
        text = (f'{(run.samples - samples) / took:.0f} samples/s in batches of {(run.samples - samples) // (run.step - steps)}, '
                f'{(task.pool.taken - taken) / took:.0f} new pictures/s, stock {task.pool.size}, {run.skipped} steps left out')
        if parts:
            text += ', losses ' + ' '.join(f'{p:.3f}' for p in parts)
        if card.cuda:
            text += f', {str(card.half)[6:]}, scale {run.scaler.get_scale():.0f}, most memory {torch.cuda.max_memory_allocated() / 2 ** 30:.1f} of {card.memory / 2 ** 30:.1f} GB'
        # The state goes to the disk and into a new network, which goes on.
        states, began = Keeper(places.states), time.time()
        states.save(name, run.state())
        size, took = os.path.getsize(states._files(name)[states.last[name][1]]), time.time() - began
        step = run.step
        run.restore(states.load(name))
        run.one_step()
        states.clear(name)
        if run.step + run.skipped <= step:
            raise RuntimeError('did not go on from the saved state')
        Keeper(places.finished).save(name, dict(weights={k: v.cpu().contiguous() for k, v in run.kept.items()}))
        return text + f', state {size / 1e6:.0f} MB in {took:.1f} s'
    finally:
        task.close()


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--work')
    p.add_argument('--seconds', type=float, default=12, help='of measuring per network')
    p.add_argument('--allow-cpu', action='store_true')
    a = p.parse_args()
    began, work = time.time(), a.work or tempfile.mkdtemp(prefix='try_card_')
    print(json.dumps(facts()), flush=True)
    card = Card()
    if not card.cuda and not a.allow_cpu:
        sys.exit('No graphics card.')
    tiny, places = not card.cuda, Places(work)
    part('small data', small_data, places)
    part('loading', program, 'prepare.py', '--work', places.work + '/speed', '--drive', places.drive, '--try', 8 if tiny else 96)
    for name, view in (('scene', (640, 384, 1.0)), ('scene', (960, 576, 0.42)), ('scene_large', None), ('users', None), ('facing', None)):
        part(f'training {name}{" %d x %d" % view[:2] if view else ""}', training, places, card, name, view, a.seconds, tiny)
        gc.collect()
    for name in ('scene', 'scene_large', 'users', 'facing'):
        part(f'export and measuring {name}', program, 'finish.py', name, '--work', places.work, '--drive', places.drive, '--mini')
    if not a.work:
        shutil.rmtree(work, ignore_errors=True)
    print(f'{"FAILED: " + ", ".join(FAILED) if FAILED else "Everything works."} ({(time.time() - began) / 60:.1f} min)')
    sys.exit(bool(FAILED))


if __name__ == '__main__':
    main()
