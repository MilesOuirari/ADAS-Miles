"""Trains one network on the card and can be stopped at any time: started again, it goes on where it was.

usage: train.py scene|scene_large|facing|facing_panda|users|night|holes --work FOLDER --drive FOLDER --minutes 90 [--until FILE] [--mini] [--save 180]

The learning rate follows the share of the time that is used up, so the training always ends in time and well, on a fast
card with more steps than on a slow one. Weights that are used later are the running mean of the last steps.
"""
import argparse
import math
import os
import signal
import sys
import time

import cv2
import numpy as np
import torch

from keep import Keeper
from places import NOT_STORED, WITHOUT, Places
from night_tasks import TASKS as MORE
from tasks import TASKS

TASKS = {**TASKS, **MORE}
MEAN = 0.9995                                                 # of the running mean of the weights
GIGA = 1 << 30


class Card:
    """What the device can do and how much goes into it."""

    def __init__(self, name=None):
        self.device = torch.device(name or ('cuda' if torch.cuda.is_available() else 'cpu'))
        self.cuda = self.device.type == 'cuda'
        self.memory = torch.cuda.get_device_properties(0).total_memory if self.cuda else 0
        # The T4 has no unit for bfloat16; float16 needs a scale for the gradients.
        self.half = torch.float16 if self.cuda and not torch.cuda.is_bf16_supported(including_emulation=False) else torch.bfloat16
        if self.cuda:
            torch.backends.cudnn.benchmark = True

    def batch(self, task, mini):
        if not self.cuda:
            return 2 if mini else 8
        return int(task.batch_size * (2 if self.memory > 36 * GIGA else 1.5 if self.memory > 20 * GIGA else 1 if self.memory > 13 * GIGA else 0.5))

    def pool(self, task, mini):
        if mini or not self.cuda:
            return 12 if mini else 64
        return int(min(40000, 0.3 * self.memory / task.pool_item))


class Training:
    def __init__(self, task, card, batch, seconds, seed=1, scaled=None):
        self.task, self.card, self.batch, self.seconds, self.seed = task, card, batch, seconds, seed
        self.net = task.net.to(card.device).to(memory_format=torch.channels_last)
        self.opt = torch.optim.AdamW(task.groups(), lr=task.rate, weight_decay=task.weight_decay)
        self.scaler = torch.amp.GradScaler(card.device.type, init_scale=1024.0, enabled=card.half == torch.float16 if scaled is None else scaled)
        self.kept = {k: v.detach().clone() for k, v in self.net.state_dict().items()}
        self.moving = [k for k, v in self.kept.items() if v.dtype.is_floating_point and not k.startswith(task.fixed)]
        self.rng = np.random.default_rng(seed)
        self.step, self.samples, self.spent, self.skipped, self.in_a_row, self.slower, self.smaller, self.curve = 0, 0, 0.0, 0, 0, 1.0, 0, []
        torch.manual_seed(seed)

    # ---- state

    def state(self):
        return dict(net=self.net.state_dict(), kept=self.kept, opt=self.opt.state_dict(), scaler=self.scaler.state_dict(), rng=self.rng.bit_generator.state,
                    noise=torch.get_rng_state(), noise_card=torch.cuda.get_rng_state() if self.card.cuda else None,
                    **{k: getattr(self, k) for k in ('step', 'samples', 'spent', 'skipped', 'slower', 'smaller', 'curve', 'batch')})

    def fits(self, s):
        mine = self.net.state_dict()
        return {k: v.shape for k, v in s['net'].items()} == {k: v.shape for k, v in mine.items()}

    def restore(self, s):
        self.net.load_state_dict(s['net'])
        for k, v in s['kept'].items():
            self.kept[k].copy_(v)
        self.opt.load_state_dict(s['opt'])
        if self.scaler.is_enabled() and s['scaler']:
            self.scaler.load_state_dict(s['scaler'])
        self.rng.bit_generator.state = s['rng']
        torch.set_rng_state(s['noise'])
        if self.card.cuda and s['noise_card'] is not None:
            torch.cuda.set_rng_state(s['noise_card'])
        for k in ('step', 'samples', 'spent', 'skipped', 'slower', 'smaller', 'curve'):
            setattr(self, k, s[k])
        self.batch = min(self.batch, s['batch']) if s['smaller'] else self.batch

    # ---- steps

    def share(self):
        return min(1.0, self.spent / self.seconds)

    def rate(self):
        return self.task.rate * self.slower * min(1.0, (self.step + 1) / 300) * (0.02 + 0.98 * 0.5 * (1 + math.cos(math.pi * self.share())))

    def one_step(self):
        """Parts of the loss as numbers, None if the step was skipped."""
        for g in self.opt.param_groups:
            g['lr'] = self.rate() * g['scale']
        self.task.training()
        batch = self.task.batch(self.rng, self.batch)
        with torch.autocast(self.card.device.type, dtype=self.card.half):
            out = self.task.forward(batch)
        loss, parts = self.task.loss(out, batch)
        self.opt.zero_grad(set_to_none=True)
        self.scaler.scale(loss).backward()
        self.scaler.unscale_(self.opt)
        length = torch.nn.utils.clip_grad_norm_([p for g in self.opt.param_groups for p in g['params']], self.task.clip)
        good = bool(torch.isfinite(length)) and bool(torch.isfinite(loss.detach()))
        if good:
            self.scaler.step(self.opt)
        self.scaler.update()
        if not good:
            self.skip()
            return None
        self.in_a_row = 0
        self.step += 1
        self.samples += len(batch[0])
        with torch.no_grad():
            now = self.net.state_dict()
            decay = min(MEAN, self.step / (self.step + 20))
            torch._foreach_lerp_([self.kept[k] for k in self.moving], [now[k] for k in self.moving], 1 - decay)
            for k, v in now.items():
                if not v.dtype.is_floating_point:
                    self.kept[k].copy_(v)
        return [float(p.detach()) if torch.is_tensor(p) else p for p in parts]

    def skip(self):
        """A step with numbers that are not finite changes nothing. Many of them in a row: back to the mean, half the rate."""
        self.skipped += 1
        self.in_a_row += 1
        with torch.no_grad():                                 # the statistics of the layers have seen them already
            for k, v in self.net.state_dict().items():
                if v.dtype.is_floating_point and not torch.isfinite(v).all():
                    v.copy_(self.kept[k])
        if self.in_a_row >= 30:
            if self.slower < 0.2:
                raise RuntimeError('the numbers of the training do not stay finite')
            self.net.load_state_dict(self.kept)
            self.opt.state.clear()
            self.slower, self.in_a_row = self.slower / 2, 0

    def smaller_batch(self):
        self.batch = max(1, self.batch * 3 // 4)
        self.smaller += 1
        self.opt.zero_grad(set_to_none=True)
        if self.scaler.is_enabled():                          # a step that broke off may have left half its work behind
            self.scaler = torch.amp.GradScaler(self.card.device.type, init_scale=1024.0)
        if self.card.cuda:
            torch.cuda.empty_cache()


def no_memory(error):
    """cuDNN has words of its own for it."""
    return isinstance(error, torch.OutOfMemoryError) or 'cuDNN' in str(error) or 'out of memory' in str(error)


class States:
    """The state in the Drive; if the Drive is full, on the disk of the machine. The one with more steps counts."""

    def __init__(self, places, name):
        self.name, self.drive, self.disk = name, Keeper(places.states), Keeper(places.work + '/states')

    def load(self):
        return max((s for s in (self.drive.load(self.name), self.disk.load(self.name)) if s), key=lambda s: s['step'], default=None)

    def save(self, state):
        """True if it is in the Drive."""
        try:
            self.drive.save(self.name, state)
            self.disk.clear(self.name)
            return True
        except OSError:
            self.disk.save(self.name, state)
            return False

    def clear(self):
        for keeper in (self.drive, self.disk):
            keeper.clear(self.name)


def left(seconds):
    m = max(1, round(seconds / 60))
    return f'{m // 60} h {m % 60:02d} min' if m >= 60 else f'{m} min'


def main():
    p = argparse.ArgumentParser()
    p.add_argument('task', choices=list(TASKS))
    p.add_argument('--work', required=True)
    p.add_argument('--drive', required=True)
    p.add_argument('--minutes', type=float, default=60)
    p.add_argument('--save', type=float, default=180, help='seconds between two copies of the state')
    p.add_argument('--until', help='makes a pause as soon as this file is there')
    p.add_argument('--steps', type=int, default=0, help='ends after so many steps, for trials')
    p.add_argument('--batch', type=int, default=0)
    p.add_argument('--device')
    p.add_argument('--mini', action='store_true', help='a few steps, to see whether everything works')
    a = p.parse_args()
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(1))
    cv2.setNumThreads(1)
    places, card = Places(a.work, a.drive), Card(a.device)
    states, finished = States(places, a.task), Keeper(places.finished)
    if finished.read(a.task) is not None:
        print(f'{a.task}: finished already', flush=True)
        return
    if not card.cuda:
        torch.set_num_threads(max(1, int(os.environ.get('OMP_NUM_THREADS', 0)) or os.cpu_count() // 2))
    kind = TASKS[a.task]
    before = finished.load(kind.start) if kind.start else None
    task = kind(places, card.device, card.pool(kind, a.mini), int(time.time()), () if a.mini else WITHOUT.get(a.task, ()))
    if before:
        task.net.load_state_dict(before['weights'])
    own = f'{os.environ["MILES_START"]}/{a.task}.pt' if os.environ.get('MILES_START') else ''
    if not before and os.path.exists(own):
        task.net.load_state_dict(torch.load(own, map_location='cpu', weights_only=True))
        task.rate = 0.6 * task.rate                           # it knows the streets already: smaller steps
        print(f'{a.task}: begins with {own}', flush=True)
    run = Training(task, card, a.batch or card.batch(kind, a.mini), a.minutes * 60)
    old = states.load()
    if old and not run.fits(old):                             # saved by an older version of the program
        print(f'{a.task}: the saved state does not fit any more, starts anew', flush=True)
    elif old:
        run.restore(old)
        print(f'{a.task}: goes on at {100 * run.share():.0f} % (step {run.step})', flush=True)
    del old
    task.pool.wait(8 if a.mini else 4 * run.batch)
    began = told = saved = looked = time.time()
    total, count, first, first_sample = np.zeros(len(kind.parts)), 0, run.step, run.samples
    while run.share() < 1 and not (a.steps and run.step >= a.steps):
        start = time.time()
        task.pool.refill()
        try:
            parts = run.one_step()
        except RuntimeError as e:
            parts = None
            if run.batch <= 1 or not no_memory(e):
                raise
            run.smaller_batch()
        if parts is not None:
            total, count = total + parts, count + 1
        now = time.time()
        run.spent += now - start
        if now - told >= 60 or run.share() >= 1:
            speed = (run.samples - first_sample) / max(1e-9, now - began)
            mean = total / max(1, count)
            run.curve.append([round(run.spent), run.step, *[round(float(v), 5) for v in mean]])
            rest = f', {left(run.seconds - run.spent)} left' if run.share() < 1 else ''
            print(f'{a.task}: {100 * run.share():3.0f} % done{rest}   (step {run.step}, {speed:.0f} samples/s, '
                  + ', '.join(f'{n} {v:.3f}' for n, v in zip(kind.parts, mean)) + ')', flush=True)
            told, total, count = now, total * 0, 0
        if now - saved >= a.save:
            if not states.save(run.state()):
                print('Your Google Drive takes no files, it is probably full. The training goes on; please free 1 GB there (also empty its bin).', flush=True)
            run.spent += time.time() - now
            saved = time.time()
        if a.task.startswith('scene') and now - looked > 120:          # drives still arrive during the first half hour
            looked = now
            try:
                task.look()
            except (OSError, ValueError):                     # a list that is just being written
                pass
        if a.until and run.step - first >= 2 and os.path.exists(a.until):
            states.save(run.state())
            task.close()
            print(f'{a.task}: makes a pause at {100 * run.share():.0f} %', flush=True)
            return
    task.close()
    try:
        finished.save(a.task, dict(weights={k: v.cpu().contiguous() for k, v in run.kept.items()}, step=run.step, samples=run.samples, minutes=round(run.spent / 60, 1), batch=run.batch,
                                   pictures=task.pictures, new_samples=task.pool.taken, skipped=run.skipped, smaller=run.smaller, slower=run.slower,
                                   parts=list(kind.parts), curve=run.curve))
    except OSError:
        states.save(run.state())                              # the next start only has to store it
        sys.exit(NOT_STORED)
    states.clear()
    print(f'{a.task}: finished after {run.step} steps', flush=True)


if __name__ == '__main__':
    main()
