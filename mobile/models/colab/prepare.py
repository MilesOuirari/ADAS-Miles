"""Fetches the training data from its original sources and makes the small copy the training reads. Runs beside the training.

usage: prepare.py --work FOLDER --drive FOLDER [--mini] [--panda] [--processes 2] [--try 96]

A2D2 (Audi AG, CC BY-ND 4.0) and comma10k (comma.ai, MIT), as in ../streets. If the Drive has room, the copy is also kept there
(private, never to be shared: A2D2 does not allow to pass on changed copies), because a second start is much faster then.
Progress and mistakes stand in prepare.json for run.py. Started again, it goes on with the next drive.
"""
import argparse
import hashlib
import json
import multiprocessing
import os
import shutil
import subprocess
import sys
import tarfile
import threading
import time
from concurrent.futures import ProcessPoolExecutor, ThreadPoolExecutor

import cv2

import paths
from places import BY_EYE, CHECK_CITY, CHECK_COUNTRY, FILES, START, YOLOX, Places

GIGA = 1 << 30
ROOM = 8 * GIGA                                               # free space needed in the Drive to keep a copy of 6 GB there
# Lights, people, crossings and country roads first, so that the training can begin with a fair mixture.
FIRST = ('20181107_132300', '20180925_112730', '20181204_191844', '20181108_103155', '20181016_125231')
MINI = {'20181107_132300': 6, CHECK_CITY: 6, CHECK_COUNTRY: 3}
THREADS = 8


def tell(places, **more):
    try:
        now = json.load(open(places.status))
    except (OSError, ValueError):
        now = {}
    now.update(more, at=time.time())
    with open(places.status + '.new', 'w') as f:
        json.dump(now, f)
    os.replace(places.status + '.new', places.status)


# ---------------------------------------------------------------- one drive

COPY = None


def begin(places, copy=None):
    """In every process: camera, classes and loader of the small copy. Only the first process loads and writes them and hands them
    on: written by all at once, one process may read a file that another one is just writing."""
    global COPY
    import fetch_a2d2
    cv2.setNumThreads(1)
    COPY = copy or fetch_a2d2.Copy(places.a2d2, places.fine)
    if copy is None:
        os.rmdir(places.a2d2 + '/exam')                       # an empty folder; the drives for it are not in our list
    if places.a2d2 not in sys.path:
        sys.path.insert(0, places.a2d2)


def frames(places, scene, archive, wanted):
    """Fetches and reduces some pictures of a drive with label, boxes, lidar and surface codes. Returns their times."""
    import a2d2
    import fetch_a2d2
    import list_a2d2
    import scene_data
    url = fetch_a2d2.URL + archive

    def one(job):
        i, where = job
        data = {k: list_a2d2.read(url, *v) for k, v in where.items()}
        if any(len(data[k]) != v[1] for k, v in where.items()):
            raise IOError(f'part of {scene} is missing')
        if 'time' in data:
            COPY.time[scene, i] = json.loads(data['time'])['cam_tstamp']
        COPY.label(scene, i, data['label'])
        for kind in ('label3D', 'lidar'):
            if kind in data:
                getattr(COPY, dict(label3D='boxes', lidar='lidar')[kind])(scene, i, data[kind])
        COPY.camera(scene, i, data['camera'])
        name = f'{i:09d}'
        lidar = f'{name}_lidar.npz'
        f = dict(id=i, scene=scene, picture=name + '.jpg', label=name + '.png', lidar=lidar if os.path.exists(f'{places.a2d2}/{scene}/{lidar}') else None)
        cv2.imwrite(f'{places.codes}/{scene}/{name}.png', scene_data.a2d2_codes(a2d2, f))
        return i, COPY.time.get((scene, i))

    with ThreadPoolExecutor(THREADS) as pool:
        return list(pool.map(one, wanted))


def jobs_of(scene, most=None):
    """[(archive, [(picture number, {kind: (first byte, size)})])] in small parts."""
    out = []
    for archive, scenes in json.load(open(FILES)).items():
        found = {}
        for kind, v in scenes.get(scene, {}).items():
            for i, first, size in zip(v[::3], v[1::3], v[2::3]):
                found.setdefault(i, {})[kind] = (first, size)
        good = sorted((i, w) for i, w in found.items() if 'camera' in w and 'label' in w)
        if most:                                              # those with boxes in the middle of the drive
            good = good[len(good) // 2:][:most]
        out += [(archive, good[k:k + 16]) for k in range(0, len(good), 16)]
    return out


def fetch_drive(places, pool, copy, scene, most=None):
    for folder in (places.a2d2, places.fine, places.codes):   # a stop may have left half a file
        shutil.rmtree(f'{folder}/{scene}', ignore_errors=True)
        os.makedirs(f'{folder}/{scene}')
    for job in [pool.submit(frames, places, scene, *j) for j in jobs_of(scene, most)]:
        for i, t in job.result():
            copy.time[scene, i] = t
    copy.index(scene)


# ---------------------------------------------------------------- the copy in the Drive

class Copies:
    """Packed drives in the Drive. Everything here may fail (no room, no connection): then the data is simply fetched again."""

    def __init__(self, places, wanted=True):
        self.folder, self.list, self.on = places.prepared, {}, wanted
        self.places = places
        try:
            os.makedirs(self.folder, exist_ok=True)
            if os.path.exists(self.folder + '/list.json'):
                self.list = json.load(open(self.folder + '/list.json'))
            self.on = wanted and (bool(self.list) or shutil.disk_usage(self.folder).free > ROOM)
        except (OSError, ValueError):
            self.list, self.on = {}, False

    def fetch(self, name):
        if name not in self.list:
            return False
        path, local = f'{self.folder}/{name}.tar', f'{self.places.work}/{name}.tar'
        try:
            shutil.copyfile(path, local)
            with open(local, 'rb') as f:
                if hashlib.file_digest(f, 'sha256').hexdigest() != self.list[name]:
                    return False
            new = self.places.work + '/unpack'
            shutil.rmtree(new, ignore_errors=True)
            with tarfile.open(local) as t:
                members = sorted({m.name for m in t if m.name.count('/') == 0 and m.isfile() or m.name.count('/') == 1 and m.isdir()} or {name})
                t.extractall(new, filter='data')
            for m in sorted(members, reverse=True):           # a2d2 with the list of the drive comes last
                to = f'{self.places.work}/{m}'
                shutil.rmtree(to, ignore_errors=True)
                os.makedirs(os.path.dirname(to), exist_ok=True)
                os.replace(f'{new}/{m}', to)
            return True
        except (OSError, tarfile.TarError):
            return False
        finally:
            if os.path.exists(local):
                os.remove(local)

    def store(self, name, members):
        if not self.on or name in self.list:
            return
        local = f'{self.places.work}/{name}.tar'
        try:
            with tarfile.open(local, 'w') as t:
                for m in members:
                    if os.path.exists(f'{self.places.work}/{m}'):
                        t.add(f'{self.places.work}/{m}', m, filter=lambda i: i.replace(uid=0, gid=0, uname='', gname='', deep=False))
            with open(local, 'rb') as f:
                checksum = hashlib.file_digest(f, 'sha256').hexdigest()
            shutil.copyfile(local, f'{self.folder}/{name}.tar')
            self.list[name] = checksum
            with open(self.folder + '/list.json', 'w') as f:
                json.dump(self.list, f)
        except OSError:
            self.on = False
        finally:
            if os.path.exists(local):
                os.remove(local)


# ---------------------------------------------------------------- everything

def weights(places, name):
    import requests
    file = f'{places.work}/{name}'
    if os.path.exists(file):
        return
    data = requests.get(YOLOX + name, timeout=120).content
    if hashlib.sha256(data).hexdigest() != START[name]:
        raise IOError(f'{name} arrived damaged')
    with open(file + '.new', 'wb') as f:
        f.write(data)
    os.replace(file + '.new', file)


def comma(places, copies, mini):
    done = places.comma + '.done'
    if os.path.exists(done):
        return
    if not copies.fetch('comma'):
        size = ['--train', '6', '--check', '2'] if mini else []
        subprocess.run([sys.executable, f'{paths.MODELS}/streets/fetch_comma10k.py', places.comma, *size], check=True)
        copies.store('comma', ['comma'])
    open(done, 'w').close()


def by_eye(lights):
    """Adds what was seen by eye. arrows: numbers of the lights in their drive; colours: single pictures of a light, "picture-light"."""
    for scene, seen in json.load(open(BY_EYE)).items():
        arrow = {n: a for a, numbers in seen['arrows'].items() for n in numbers}
        for x in lights.get(scene, []):
            x['arrow'] = arrow.get(x['light'], x['arrow'])
            x['colour'] = seen['colours'].get(f'{x["id"]}-{x["light"]}', x['colour'])


def lights(places):
    if os.path.exists(places.lights):
        return
    raw = places.work + '/lights_found.json'
    subprocess.run([sys.executable, f'{paths.MODELS}/streets/lights.py', 'find', places.a2d2, places.fine, raw], check=True)
    found = json.load(open(raw))
    by_eye(found)
    with open(places.lights + '.new', 'w') as f:
        json.dump(found, f)
    os.replace(places.lights + '.new', places.lights)


def cuts(places):
    if os.path.exists(places.a2d2_cuts):
        return
    new = places.work + '/cuts_new.npz'
    subprocess.run([sys.executable, f'{paths.MODELS}/facing/facing_data.py', places.a2d2, places.fine, new], check=True)
    os.replace(new, places.a2d2_cuts)


def forget_incomplete(places, todo):
    """Lights and cut-outs made while a drive was missing (no connection) would lack it for ever."""
    if any(not os.path.exists(f'{places.a2d2}/{scene}/index.json') for scene in todo):
        for file in (places.lights, places.a2d2_cuts):
            if os.path.exists(file):
                os.remove(file)


def fetch_drives(places, copies, mistakes, todo, get):
    """In two rounds: a drive that was missed because the connection was lost for some minutes gets another chance at the end."""
    def there(scene):
        return os.path.exists(f'{places.a2d2}/{scene}/index.json')
    for k, scene in enumerate([*todo, *todo]):
        tell(places, done=min(k, len(todo)), phase='drives')
        if not there(scene) and not copies.fetch(scene) and attempt([], scene, get, scene):
            copies.store(scene, [f'{n}/{scene}' for n in ('a2d2', 'fine', 'codes')])
    mistakes += [scene for scene in todo if not there(scene)]


def drives():
    known = {s for scenes in json.load(open(FILES)).values() for s in scenes}
    late = [CHECK_COUNTRY, CHECK_CITY]
    return [*FIRST, *sorted(known - set(FIRST) - set(late)), *late]


def speed(places, processes, most):
    """Fetches a few pictures only to see how long all of them will take."""
    begin(places)
    everything = sum(len(where) for scene in drives() for _, where in jobs_of(scene))
    with ProcessPoolExecutor(processes, multiprocessing.get_context('spawn'), begin, (places, COPY)) as pool:
        list(pool.map(abs, range(4 * processes)))             # the processes have started
        start = time.time()
        fetch_drive(places, pool, COPY, FIRST[0], most)
        rate = most / (time.time() - start)
    print(f'{rate:.1f} pictures/s fetched and reduced with {processes} processes, so all {everything} take about {everything / rate / 60:.0f} min')


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--work', required=True)
    p.add_argument('--drive', required=True)
    p.add_argument('--mini', action='store_true')
    p.add_argument('--panda', action='store_true')
    p.add_argument('--processes', type=int, default=max(1, os.cpu_count() or 1))
    p.add_argument('--try', type=int, default=0, dest='speed', help='only so many pictures, prints the speed')
    a = p.parse_args()
    places = Places(a.work, a.drive)
    if a.speed:
        return speed(places, a.processes, a.speed)
    if os.path.exists(places.status):
        os.remove(places.status)
    copies, todo, mistakes = Copies(places, not a.mini), list(MINI) if a.mini else drives(), []
    tell(places, done=0, total=len(todo), phase='start weights', began=time.time())
    try:
        for name in START:
            attempt(mistakes, name, weights, places, name)
        if not os.path.exists(places.weights):
            raise IOError('the start weights of YOLOX could not be loaded')
        # The copy of comma10k needs little processor and much patience: beside the drives.
        beside = threading.Thread(target=lambda: attempt(mistakes, 'comma10k', comma, places, copies, a.mini))
        beside.start()
        begin(places)
        forget_incomplete(places, todo)
        with ProcessPoolExecutor(a.processes, multiprocessing.get_context('spawn'), begin, (places, COPY)) as pool:
            fetch_drives(places, copies, mistakes, todo, lambda scene: fetch_drive(places, pool, COPY, scene, MINI[scene] if a.mini else None))
        beside.join()
        tell(places, done=len(todo), phase='traffic lights')
        for name, file, make in (('lights', places.lights, lights), ('cuts', places.a2d2_cuts, cuts)):
            tell(places, phase=dict(lights='traffic lights', cuts='vehicles and people')[name])
            if not os.path.exists(file) and not copies.fetch(name):
                make(places)
                if not set(todo) & set(mistakes):             # else the next start makes it again, with the missing drives
                    copies.store(name, [os.path.basename(file)])
        if a.panda:
            import panda
            tell(places, phase='PandaSet')
            if not copies.fetch('panda') and attempt(mistakes, 'PandaSet', panda.make, places, a.mini):
                copies.store('panda', [os.path.basename(places.panda_cuts)])
        tell(places, phase='ready', mistakes=mistakes, kept=copies.on)
    except Exception as e:
        tell(places, phase='failed', error=f'{type(e).__name__}: {e}', mistakes=mistakes)
        raise


def attempt(mistakes, name, work, *more):
    """One part of the data may be missing; the training goes on with the others."""
    for k in range(3):
        try:
            work(*more)
            return True
        except Exception as e:
            print(name, type(e).__name__, e, flush=True)
            time.sleep(5 * k)
    mistakes.append(name)
    return False


if __name__ == '__main__':
    main()
