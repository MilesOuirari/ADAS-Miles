"""Everything the notebook does: checks, rehearsal, data, three trainings, export, numbers, result file.

usage: run.py --work FOLDER --state FOLDER [--hours 3.5] [--panda] [--allow-cpu] [--tiny]

`work` lies on the disk of the machine, about 20 GB; `state` is what must survive a stop: a folder in Google Drive or any other one.
Started again with the same folders, it goes on where it was. Needs no notebook and no Drive.

Prints short plain sentences for somebody who is no programmer. Details go to log files in the work folder.
"""
import argparse
import errno
import json
import os
import platform
import shutil
import subprocess
import sys
import threading
import time
import traceback

import paths
from keep import Keeper
from places import NOT_STORED, START, Places

GIGA = 1 << 30
SHARE = dict(facing=0.10, facing_panda=0.05, scene=0.45, users=0.20, scene_large=0.25)       # of the training time, in this order
AROUND = 25                                                   # minutes for rehearsal, first data and last numbers
WHAT = dict(facing='directions of cars and people', facing_panda='directions, second part', scene='streets', users='traffic lights',
            scene_large='streets, large network')
ENOUGH = 3                                                    # drives there before the first training begins
FULL = 'Your Google Drive takes no more files, it is probably full. Please free about 1 GB there and also empty its bin'
NO_DATA = ('The training data could not be fetched. Please wait an hour and click "Runtime" and "Run all" again. '
           'If it happens a second time, send us problem.txt from the folder ADAS-Miles-Training in your Google Drive.')
PATIENCE = 60                                                 # minutes the finished network waits for room in the Drive
GREEN, RED, BOLD, END = '\033[1;32m', '\033[1;31m', '\033[1m', '\033[0m'


class Stop(Exception):
    """Ends the run with a sentence for the owner."""


def say(text='', colour=''):
    print(f'{colour}{text}{END if colour else ""}', flush=True)


# ---------------------------------------------------------------- programs

class Programs:
    """Starts the other scripts, keeps their logs, and leaves none behind."""

    def __init__(self, places):
        self.places, self.open, self.file, self.code = places, {}, places.work + '/programs.json', {}
        self.end_old()

    def end_old(self):
        """After a restart of the notebook the programs of the last start may still run."""
        try:
            old = json.load(open(self.file))
        except (OSError, ValueError):
            return
        for pid in old:
            try:
                with open(f'/proc/{pid}/cmdline', 'rb') as f:
                    if paths.HERE.encode() in f.read() and pid != os.getpid():
                        os.kill(pid, 15)
            except OSError:
                pass

    def start(self, name, script, *args):
        log = open(f'{self.places.logs}/{name}.log', 'a')
        p = subprocess.Popen([sys.executable, '-u', f'{paths.HERE}/{script}', *map(str, args)], stdout=subprocess.PIPE, stderr=log, text=True,
                             env={**os.environ, 'PYTHONUNBUFFERED': '1'})
        self.open[name] = p
        with open(self.file, 'w') as f:
            json.dump([os.getpid(), *[q.pid for q in self.open.values()]], f)
        return p, log

    def run(self, name, script, *args, show=True):
        """Waits for the end; True if it went well."""
        p, log = self.start(name, script, *args)
        for line in p.stdout:
            log.write(line)
            log.flush()
            if show:
                say('  ' + line.rstrip(), RED if line.startswith('Your Google Drive') else '')
        p.wait()
        log.close()
        self.open.pop(name, None)
        self.code[name] = p.returncode
        return p.returncode == 0

    def beside(self, name, script, *args, show=False):
        """The same in the background; result() waits."""
        out = {}
        t = threading.Thread(target=lambda: out.update(good=self.run(name, script, *args, show=show)), daemon=True)
        t.start()
        return lambda wait=True: (t.join() if wait else None, out.get('good'))[1]

    def last_words(self, name, lines=25):
        try:
            with open(f'{self.places.logs}/{name}.log') as f:
                return ''.join(f.readlines()[-lines:])
        except OSError:
            return ''

    def end(self):
        for p in list(self.open.values()):
            if p.poll() is None:
                p.terminate()


# ---------------------------------------------------------------- checks

def version(*what):
    r = subprocess.run(['git', '-C', paths.HERE, 'rev-parse', *(what or ['HEAD'])], capture_output=True, text=True)
    return r.stdout.strip() if r.returncode == 0 else 'unknown'


def facts():
    import cv2
    import numpy
    import torch
    from importlib import metadata
    try:
        onnx = metadata.version('onnxruntime')
    except metadata.PackageNotFoundError:                     # night_run.py needs none
        onnx = 'none'
    card = torch.cuda.get_device_properties(0) if torch.cuda.is_available() else None
    return dict(commit=version(), python=platform.python_version(), torch=torch.__version__, numpy=numpy.__version__, opencv=cv2.__version__,
                onnxruntime=onnx, card=card.name if card else 'none', card_gb=round(card.total_memory / GIGA, 1) if card else 0,
                processors=os.cpu_count())


def check(places, a):
    known = facts()
    if known['card'] == 'none' and not a.allow_cpu:
        raise Stop('No graphics card is switched on. Please click in the menu at the top: "Runtime", then "Change runtime type", choose "T4 GPU", '
                   'click "Save", and then "Runtime" and "Run all". If Google says that no card is free at the moment, please try again in some hours.')
    if shutil.disk_usage(places.work).free < 25 * GIGA and not a.tiny:
        raise Stop('The disk of this Colab machine is too full. Please click "Runtime", "Disconnect and delete runtime", and then "Run all" again.')
    try:
        test = Keeper(places.states)
        test.write('test', os.urandom(1 << 20))
        good = test.read('test') is not None
        test.clear('test')
    except OSError:
        good = False
    if not good:
        raise Stop(FULL + ', then click "Runtime" and "Run all" again.')
    if shutil.disk_usage(places.drive).free < GIGA and not a.tiny:
        say('Your Google Drive has less than 1 GB of free space. That can be too little; please free some space while this runs.', RED)
    say(f'Graphics card: {known["card"]}, {known["card_gb"]} GB. Google Drive: works.')
    return known


def rehearsal(places, programs, known):
    """Every part with a few pictures and steps, in a folder of its own."""
    # Needed again only if the program itself has changed, not with every change of the app in the same repository.
    program = version(*(f'HEAD:mobile/models/{n}' for n in ('colab', 'scene', 'facing', 'users', 'streets')))
    passed, stamp = Keeper(places.states), json.dumps([program, known['torch'], known['card']])
    if (passed.read('rehearsal') or b'').decode() == stamp:
        return
    say('Rehearsal: every part once with a few pictures, about 5 minutes ...')
    began = time.time()
    small = Places(places.work + '/rehearsal')
    for file in START:                                        # if an earlier start has loaded them already
        if os.path.exists(f'{places.work}/{file}') and not os.path.exists(f'{small.work}/{file}'):
            os.replace(f'{places.work}/{file}', f'{small.work}/{file}')
    common = ('--work', small.work, '--drive', small.drive, '--mini')
    stages = [('the data', 'prepare.py', common)]
    for t in ('facing', 'scene', 'users', 'scene_large'):
        if t in ('facing', 'scene'):                          # a stop and a new start; for all four it would take too long
            stages.append((f'the first steps of {t}', 'train.py', (t, *common, '--until', small.weights)))
        stages += [(f'the training of {t}', 'train.py', (t, *common, '--steps', 4)), (f'the files and numbers of {t}', 'finish.py', (t, *common))]
    for what, script, args in stages:
        if not programs.run('rehearsal', script, *args, show=False):
            if script == 'prepare.py':
                raise Stop(NO_DATA)
            raise Stop(f'The rehearsal has found a mistake in {what}. Nothing is lost, but please do not start again. '
                       'Send us the file problem.txt from the folder ADAS-Miles-Training in your Google Drive.')
    from finish import pack
    size, names = pack(small, known, small.drive + '/result.zip')
    if len(names) < 12:
        raise Stop('The rehearsal could not make a complete result file. Please send us problem.txt from the folder ADAS-Miles-Training in your Google Drive.')
    for file in START:                                        # need not be loaded again
        os.replace(f'{small.work}/{file}', f'{places.work}/{file}')
    shutil.rmtree(small.work, ignore_errors=True)
    passed.write('rehearsal', stamp.encode())
    say(f'Everything works. (Rehearsal: {(time.time() - began) / 60:.0f} minutes, result file {size / 1e6:.0f} MB)', GREEN)


# ---------------------------------------------------------------- data beside the training

class Data:
    def __init__(self, places, programs, *more):
        self.places, self.shown = places, None
        if os.path.exists(places.status):
            os.remove(places.status)
        self.result = programs.beside('prepare', 'prepare.py', '--work', places.work, '--drive', places.drive, *more)

    def now(self):
        try:
            s = json.load(open(self.places.status))
        except (OSError, ValueError):
            s = dict(done=0, total=0, phase='start')
        if self.result(wait=False) is False:
            s['phase'] = 'failed'
        return s

    def tell(self):
        s = self.now()
        missing = s['phase'] == 'ready' and s.get('mistakes')
        text = f'all there except {", ".join(missing)}, the training goes on without' if missing else 'all there' if s['phase'] == 'ready' else f'{s["done"]} of {s["total"]} drives there' if s['phase'] == 'drives' else f'last part, {s["phase"]}'
        if s['total'] and text != self.shown:
            say(f'  data: {text}')
            self.shown = text
        return s

    def wait(self, ready, what):
        began = told = time.time()
        while not ready():
            s = self.tell()
            if s['phase'] == 'failed' or s['phase'] == 'ready' and not ready():
                raise Stop(NO_DATA)
            if time.time() - told > 60:
                told = time.time()
                say(f'  waiting for {what}, {(told - began) / 60:.0f} min')
            time.sleep(2)


# ---------------------------------------------------------------- everything

def everything(places, a):
    began = time.time()
    programs = Programs(places)
    try:
        known = check(places, a)
        rehearsal(places, programs, known)
        finished, minutes = Keeper(places.finished), {}
        names = [n for n in SHARE if n != 'facing_panda' or a.panda]
        total = max(10.0, a.hours * 60 - AROUND)
        target, later, problems = places.drive + '/result.zip', {}, []
        done = [n for n in names if finished.read(n) is not None]
        if done:
            say('Finished before: ' + ', '.join(WHAT[n] for n in done) + '.')
        common = ('--work', places.work, '--drive', places.drive)
        measured = {n for n in done if finished.read(n + '_numbers') is not None}
        data = None
        if len(measured) < len(names):
            data = Data(places, programs, *(['--panda'] if a.panda else []), *(['--mini'] if a.tiny else []))
            threading.Thread(target=follow, args=(data, programs), daemon=True).start()

        def result(last=False):
            from finish import pack
            try:
                return pack(places, dict(known, minutes=minutes, hours=a.hours, problems=problems, data=data.now() if data else {}), target)[0]
            except OSError:
                if last:
                    raise
                say(f'  {FULL}. The training goes on.', RED)
                return 0

        def train(name, *more):
            """Again after a crash, from the last state; a network that fails three times is left out."""
            if finished.read(name) is not None:
                return True
            say(f'Training: {WHAT[name]}', BOLD)
            start = time.time()
            extra = ('--mini', '--steps', 12, '--save', 2) if a.tiny else ()
            tries, waited = 0, 0
            while tries < 3:
                if programs.run('train_' + name, 'train.py', name, *common, '--minutes', round(SHARE[name] * total, 1), *more, *extra):
                    minutes[name] = round(minutes.get(name, 0) + (time.time() - start) / 60, 1)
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
            problems.append(name)
            write_problem(places, programs, 'train_' + name)
            say(f'  This part did not work ({WHAT[name]}). The others go on.', RED)
            return False

        def after(name):
            """Files and missing numbers in the background, while the next network is trained."""
            later[name] = programs.beside('finish_' + name, 'finish.py', name, *common, *(['--mini'] if a.tiny else []))

        def there(file):
            return lambda: os.path.exists(file)

        # The card has work while the rest of the data arrives; also after a stop, on a machine where all of it is missing.
        for name, weights in (('scene', places.weights), ('scene_large', places.larger)):
            if finished.read(name) is None and not os.path.exists(places.a2d2_cuts):
                data.wait(lambda: data.now()['done'] >= (1 if a.tiny else ENOUGH) and os.path.exists(places.comma + '.done') or data.now()['phase'] == 'ready', 'the first drives')
                if os.path.exists(weights) and not os.path.exists(places.a2d2_cuts):
                    train(name, '--until', places.a2d2_cuts)
        for name in names:
            if finished.read(name) is None:
                if name == 'facing_panda':
                    data.wait(lambda: data.now()['phase'] == 'ready', 'PandaSet')
                    if not os.path.exists(places.panda_cuts) or finished.read('facing') is None:
                        problems.append(name)
                        continue
                else:
                    data.wait(there(dict(scene_large=places.larger, users=places.lights).get(name, places.a2d2_cuts)), 'the rest of the data')
                if not train(name):
                    continue
            if name not in measured:
                data.wait(there(places.a2d2_cuts), 'the rest of the data')
            after(name)
            if result() and name not in done:
                say(f'  The result file in your Drive is up to date. {sum(finished.read(n) is not None for n in names)} of {len(names)} parts are finished.')
        for name, ended in later.items():
            say(f'  measuring: {WHAT[name]} ...')
            if not ended():
                problems.append(name + '_numbers')
                write_problem(places, programs, 'finish_' + name)
        size = result(last=True)
        if not problems and not a.tiny:
            shutil.rmtree(places.prepared, ignore_errors=True)
        say()
        if problems:
            say(f'Finished, but not everything worked ({", ".join(problems)}). Please send us the result file and also problem.txt beside it.', RED)
        else:
            say(f'Finished after {(time.time() - began) / 60:.0f} minutes. The result file is in your Google Drive: ADAS-Miles-Training / result.zip ({size / 1e6:.0f} MB).', GREEN)
    except Stop as e:
        write_problem(places, programs, *sorted(os.path.splitext(f)[0] for f in os.listdir(places.logs)))
        say()
        say(str(e), RED)
        return 1
    except Exception as e:
        write_problem(places, programs, *sorted(os.path.splitext(f)[0] for f in os.listdir(places.logs)), mistake=traceback.format_exc())
        say()
        if isinstance(e, OSError) and e.errno in (errno.ENOSPC, errno.EDQUOT):
            say(FULL + ', then click "Runtime" and "Run all" again. Nothing that was finished is lost.', RED)
            return 1
        say('Something unexpected went wrong. Nothing that was finished is lost. Please send us the file problem.txt from the folder ADAS-Miles-Training in your Google Drive.', RED)
        return 1
    except KeyboardInterrupt:
        say()
        say('Stopped. Nothing is lost: "Runtime", "Run all" goes on at the same place.', BOLD)
        return 1
    finally:
        programs.end()
    return 0


def follow(data, programs):
    while data.tell()['phase'] not in ('ready', 'failed'):
        time.sleep(20)


def write_problem(places, programs, *names, mistake=''):
    """What we need to find a mistake: versions and the last lines of the logs."""
    try:
        versions = json.dumps(facts(), indent=1)
    except Exception as e:                                    # a library is missing: that may be the problem itself
        versions = f'{type(e).__name__}: {e}'
    try:
        with open(places.drive + '/problem.txt', 'w') as f:
            f.write(versions + '\n' + mistake)
            for n in names:
                f.write(f'\n----- {n}\n{programs.last_words(n)}')
    except OSError:
        pass


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--work', required=True)
    p.add_argument('--state', '--drive', dest='drive', required=True)
    p.add_argument('--hours', type=float, default=3.5, help='of everything together, roughly')
    p.add_argument('--panda', action='store_true', help='also use PandaSet; its terms are shown in the notebook')
    p.add_argument('--allow-cpu', action='store_true', help='for trials without a graphics card')
    p.add_argument('--tiny', action='store_true', help='a few steps per network, for trials')
    a = p.parse_args()
    sys.exit(everything(Places(a.work, a.drive), a))


if __name__ == '__main__':
    main()
