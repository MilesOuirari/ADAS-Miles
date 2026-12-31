"""Everything night.ipynb does: copies the pictures of data.py from the Drive, marks, trains two networks, measures them, packs the result.

usage: night_run.py --pictures FOLDER --state FOLDER --work FOLDER [--hours 3] [--allow-cpu] [--tiny]

Started again with the same folders, it goes on where it was. Speaks as run.py does.
"""
import argparse
import errno
import glob
import hashlib
import io
import json
import os
import shutil
import sys
import time
import traceback
import urllib.request
import zipfile

import torch

import run
from keep import Keeper
from places import NOT_STORED, START_NIGHT, YOLOX, Places
from run import BOLD, FULL, GREEN, PATIENCE, RED, Stop, say

SHARE = dict(night=0.72, holes=0.28)                         # of the training time, in this order
WHAT = dict(night='people, cars, two-wheelers and lights at night', holes='holes and speed bumps')
SETS = ('night', 'lights', 'bumps', 'holes', 'tunisia')
AROUND = 40                                                  # minutes for copying, rehearsal, marks and measuring
SEND = 'Please send us the file problem_night.txt from the folder ADAS-Miles-Training in your Google Drive.'
AGAIN = 'click "Runtime" and "Run all" again'


def fetch(places, name):
    """Start weights, straight to the disk: the largest file has 800 MB."""
    file = f'{places.work}/{name}'
    if os.path.exists(file):
        return
    for k in range(4):
        try:
            checksum = hashlib.sha256()
            with urllib.request.urlopen(YOLOX + name, timeout=60) as r, open(file + '.new', 'wb') as f:
                while block := r.read(1 << 20):
                    f.write(block)
                    checksum.update(block)
            if checksum.hexdigest() == START_NIGHT[name]:
                os.replace(file + '.new', file)
                return
        except OSError:
            pass
        time.sleep(5 * (k + 1))
    raise Stop(f'A file could not be loaded from the internet. Please wait an hour, then {AGAIN}.')


def copy(places, source, need):
    """The .zip files from the Drive to the disk of the machine: reading single pictures from the Drive would be far too slow."""
    os.makedirs(places.pictures, exist_ok=True)
    files = {s: sorted(glob.glob(f'{source}/{s}-*.zip')) for s in SETS}
    for s in need:
        if not files[s]:
            raise Stop(f'The pictures "{s}" are not in the folder ADAS-Miles-Pictures of your Google Drive. Please run the page that loads the pictures first, then this one.')
    total, done, told = sum(os.path.getsize(f) for v in files.values() for f in v), 0, time.time()
    say(f'Copying the pictures from your Drive ({total / 1e9:.1f} GB) ...')
    for f in (f for v in files.values() for f in v):
        near, size = f'{places.pictures}/{os.path.basename(f)}', os.path.getsize(f)
        if not os.path.exists(near) or os.path.getsize(near) != size:
            for k in range(3):
                try:
                    shutil.copyfile(f, near + '.new')
                    if os.path.getsize(near + '.new') == size and zipfile.is_zipfile(near + '.new'):
                        os.replace(near + '.new', near)
                        break
                except OSError:
                    pass
                time.sleep(10 * (k + 1))
            else:
                raise Stop(f'Google Drive did not give the file {os.path.basename(f)}. Please wait an hour, then {AGAIN}.')
        done += size
        if time.time() - told > 30:
            told = time.time()
            say(f'  {100 * done / total:.0f} % copied')
    return {s: len(v) for s, v in files.items()}


def pack(places, facts, target):
    """Weights with 16 bits, numbers, curves. No labels; the only pictures are the free ones from Tunisia."""
    out, finished = io.BytesIO(), Keeper(places.finished)
    with zipfile.ZipFile(out, 'w', zipfile.ZIP_DEFLATED, compresslevel=1) as z:
        for name in SHARE:
            done = finished.load(name)
            if done is None:
                continue
            weights = io.BytesIO()
            torch.save({k: v.half() if v.dtype.is_floating_point else v for k, v in done.pop('weights').items()}, weights)
            z.writestr(f'{name}.pt', weights.getvalue())
            numbers = finished.read(name + '_numbers')
            if numbers:
                z.writestr(f'{name}.txt', numbers)
            facts = {**facts, name: done}
        if os.path.exists(places.drive + '/tunisia_look.jpg'):
            z.write(places.drive + '/tunisia_look.jpg', 'tunisia_look.jpg')
        z.writestr('facts.json', json.dumps(facts, indent=1))
        z.writestr('LICENCE.txt', 'night.pt was trained with BDD100K (not for profit only), S2TLD (MIT) and Panoramax (CC BY-SA 4.0): only for a free app.\n'
                                  'holes.pt was trained with pictures of E. Sabanovic, VILNIUS TECH (CC BY 4.0) and RDD2022 (CC BY-SA 4.0).\n')
    with open(target, 'r+b' if os.path.exists(target) else 'wb') as f:            # over the old one, see keep.py
        f.write(out.getvalue())
        f.truncate()
    with zipfile.ZipFile(target) as z:
        if z.testzip():
            raise IOError('the result file is damaged')
    return len(out.getvalue())


def rehearsal(places, programs, known):
    """Every part with a few pictures and steps, in a folder of its own."""
    passed = Keeper(places.states)
    stamp = json.dumps([run.version(*(f'HEAD:mobile/models/{n}' for n in ('colab', 'users'))), known['torch'], known['card']])
    if (passed.read('rehearsal_night') or b'').decode() == stamp:
        return
    say('Rehearsal: every part once with a few pictures, about 5 minutes ...')
    small = Places(places.work + '/rehearsal')
    for name in (*START_NIGHT, 'pictures'):
        if not os.path.lexists(f'{small.work}/{name}'):
            os.symlink(f'{places.work}/{name}', f'{small.work}/{name}')
    common = ('--work', small.work, '--drive', small.drive, '--mini')
    stages = [('the marks', 'night_marks.py', common), ('the first steps', 'train.py', ('night', *common, '--until', small.weights))]
    for t in SHARE:
        stages += [(f'the training of {t}', 'train.py', (t, *common, '--steps', 4)), (f'the numbers of {t}', 'night_measure.py', (t, *common))]
    for what, script, args in stages:
        if not programs.run('rehearsal_night', script, *args, show=False):
            raise Stop(f'The rehearsal has found a mistake in {what}. Nothing is lost, but please do not start again. {SEND}')
    pack(small, known, small.drive + '/result.zip')
    shutil.rmtree(small.work, ignore_errors=True)             # takes the links away, not what they point at
    passed.write('rehearsal_night', stamp.encode())
    say('Everything works.', GREEN)


def train(places, programs, name, minutes, tiny):
    """Again after a crash, from the last state; a network that fails three times is left out."""
    tries, waited = 0, 0
    while tries < 3:
        extra = ('--mini', '--steps', 6, '--save', 2) if tiny else ()
        if programs.run('train_' + name, 'train.py', name, '--work', places.work, '--drive', places.drive, '--minutes', round(minutes, 1), *extra):
            return True
        if programs.code['train_' + name] == NOT_STORED:
            if waited >= PATIENCE:
                raise OSError(errno.ENOSPC, 'the finished network could not be stored')
            say(f'  This part is finished, but could not be stored. {FULL}. I try again every minute.', RED)
            waited += 1
            time.sleep(60)
            continue
        tries += 1
        time.sleep(5)
    return False


def problem(places, programs, mistake=''):
    """problem.txt of run.py under a name of its own."""
    there = Places(places.work, places.drive)
    there.drive = places.work + '/problem'
    os.makedirs(there.drive, exist_ok=True)
    run.write_problem(there, programs, *sorted(os.path.splitext(f)[0] for f in os.listdir(places.logs)), mistake=mistake)
    try:
        shutil.copyfile(there.drive + '/problem.txt', places.drive + '/problem_night.txt')
    except OSError:
        pass


def everything(places, a):
    began, programs = time.time(), run.Programs(places)
    try:
        known = run.check(places, a)
        finished = Keeper(places.finished)
        parts = copy(places, a.pictures, ('night', 'bumps', 'holes'))
        say('  pictures: all there' if all(parts.values()) else '  not there, the training goes on without: ' + ', '.join(s for s, n in parts.items() if not n))
        for name in START_NIGHT:
            fetch(places, name)
        rehearsal(places, programs, known)
        common, problems = ('--work', places.work, '--drive', places.drive, *(['--mini'] if a.tiny else [])), []
        done = [n for n in SHARE if finished.read(n) is not None]
        if done:
            say('Finished before: ' + '; '.join(WHAT[n] for n in done) + '.')
        if 'night' not in done or finished.read('night_numbers') is None:
            say('A large network marks cars and people in the pictures from Tunisia ...', BOLD)
            if not programs.run('marks', 'night_marks.py', *common):
                raise Stop(f'The marking did not work. Nothing is lost. {SEND}')
        facts = dict(known, hours=a.hours, parts=parts, problems=problems)
        for name in SHARE:
            if name not in done:
                say(f'Training: {WHAT[name]}', BOLD)
                if not train(places, programs, name, SHARE[name] * max(10.0, a.hours * 60 - AROUND), a.tiny):
                    problems.append(name)
                    say('  This part did not work. The rest goes on.', RED)
                    continue
                pack(places, facts, places.drive + '/result_night.zip')
            say(f'  measuring: {WHAT[name]} ...')
            if not programs.run('measure_' + name, 'night_measure.py', name, *common, show=False):
                problems.append(name + '_numbers')
        size = pack(places, facts, places.drive + '/result_night.zip')
        say()
        if problems:
            problem(places, programs)
            say(f'Finished, but not everything worked ({", ".join(problems)}). Please send us the result file and also problem_night.txt beside it.', RED)
        else:
            say(f'Finished after {(time.time() - began) / 60:.0f} minutes. The result file is in your Google Drive: ADAS-Miles-Training / result_night.zip ({size / 1e6:.0f} MB).', GREEN)
        return 0
    except Stop as e:
        problem(places, programs)
        say()
        say(str(e), RED)
        return 1
    except Exception as e:
        problem(places, programs, traceback.format_exc())
        say()
        if isinstance(e, OSError) and e.errno in (errno.ENOSPC, errno.EDQUOT):
            say(f'{FULL}, then {AGAIN}. Nothing that was finished is lost.', RED)
        else:
            say(f'Something unexpected went wrong. Nothing that was finished is lost. {SEND}', RED)
        return 1
    except KeyboardInterrupt:
        say()
        say('Stopped. Nothing is lost: "Runtime", "Run all" goes on at the same place.', BOLD)
        return 1
    finally:
        programs.end()


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--pictures', required=True)
    p.add_argument('--work', required=True)
    p.add_argument('--state', '--drive', dest='drive', required=True)
    p.add_argument('--hours', type=float, default=3, help='of everything together, roughly')
    p.add_argument('--allow-cpu', action='store_true')
    p.add_argument('--tiny', action='store_true', help='a few steps per network, for trials')
    a = p.parse_args()
    sys.exit(everything(Places(a.work, a.drive), a))


if __name__ == '__main__':
    main()
