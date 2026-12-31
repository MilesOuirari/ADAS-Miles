"""Loads free pictures for the next trainings into a folder, usually in Google Drive. `data.ipynb` starts it.

usage: data.py --to FOLDER --work FOLDER [--sets night,lights,bumps,holes,tunisia] [--limit N]

Every set becomes files NAME-01.zip, NAME-02.zip ... with pictures and their labels, and is written in order. A part that is
complete is never loaded again, so after a stop the program goes on. `--limit N` takes N pictures per set and reads only their
bytes from the large packages: a trial of the real sources without 25 GB.
"""
import argparse
import concurrent.futures as futures
import io
import json
import os
import shutil
import subprocess
import time
import urllib.error
import urllib.parse
import urllib.request
import zipfile

from PIL import Image

HUB = 'https://huggingface.co/datasets/'
NIGHT = HUB + 'dronefreak/BDD100K/resolve/main/data/images_100k/100k/'
NIGHT_ZIP = HUB + 'Xing1210/bdd100k/resolve/main/bdd100k_images_100k.zip'
LIGHTS = HUB + 'yangxue/S2TLD/resolve/main/S2TLD\uff08%s\uff09.zip'
BUMPS_ZIP = 'https://zenodo.org/records/18789662/files/Road-surface-irregularities-dataset.zip'
HOLES = HUB + 'dronefreak/RDD2022/resolve/main/data/images/'
STREETS = 'https://api.panoramax.xyz/api/search?bbox=%s&limit=1000'
TUNISIA = (8.4, 33.0, 11.2, 37.5)                             # west, south, east, north; the far south has no pictures
LONG_SIDE = 1280                                              # larger pictures are made smaller: the networks see 960 at most
SPARE = 1.0e9                                                 # stays free in the Drive
TWO_WHEELS = {'rider', 'motor', 'bike', 'motorcycle', 'bicycle'}

LICENCES = '''Pictures for the training of ADAS Miles. Please keep this folder private: do not share it.

night    BDD100K, pictures at night and in twilight and by day those with two-wheelers. Pictures unchanged.
         https://bdd-data.berkeley.edu - NOT for commercial use. Networks trained with it are for a free app only.
         Copyright (c) 2018. The Regents of the University of California (Regents). All Rights Reserved.
         Permission to use, copy, modify, and distribute this software and its documentation for educational, research, and
         not-for-profit purposes, without fee and without a signed licensing agreement; and permission to use, copy, modify and
         distribute this software for commercial purposes (such rights not subject to transfer) to BDD and BAIR Commons members
         and their affiliates, is hereby granted, provided that the above copyright notice, this paragraph and the following two
         paragraphs appear in all copies, modifications, and distributions. Contact The Office of Technology Licensing, UC
         Berkeley, 2150 Shattuck Avenue, Suite 510, Berkeley, CA 94720-1620, (510) 643-7201, otl@berkeley.edu,
         http://ipira.berkeley.edu/industry-info for commercial licensing opportunities.
         IN NO EVENT SHALL REGENTS BE LIABLE TO ANY PARTY FOR DIRECT, INDIRECT, SPECIAL, INCIDENTAL, OR CONSEQUENTIAL DAMAGES,
         INCLUDING LOST PROFITS, ARISING OUT OF THE USE OF THIS SOFTWARE AND ITS DOCUMENTATION, EVEN IF REGENTS HAS BEEN ADVISED
         OF THE POSSIBILITY OF SUCH DAMAGE.
         REGENTS SPECIFICALLY DISCLAIMS ANY WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY
         AND FITNESS FOR A PARTICULAR PURPOSE. THE SOFTWARE AND ACCOMPANYING DOCUMENTATION, IF ANY, PROVIDED HEREUNDER IS
         PROVIDED "AS IS". REGENTS HAS NO OBLIGATION TO PROVIDE MAINTENANCE, SUPPORT, UPDATES, ENHANCEMENTS, OR MODIFICATIONS.
lights   S2TLD, SJTU Small Traffic Light Dataset, X. Yang and others. MIT licence. https://github.com/Thinklab-SJTU/S2TLD
bumps    Road Surface Irregularities Dataset, E. Sabanovic, VILNIUS TECH. CC BY 4.0. https://zenodo.org/records/18789662
         It contains pictures of S. Nienaber, M. J. Booysen, R. S. Kroon (2015), and some whose source is only given as
         "random Roboflow datasets". Changed: pictures made smaller.
holes    RDD2022, D. Arya, H. Maeda, S. K. Ghosh, D. Toshniwal, H. Omata, T. Kashiyama, Y. Sekimoto. CC BY-SA 4.0.
         https://github.com/sekilab/RoadDamageDetector - Changed: a choice of the pictures, large ones made smaller.
tunisia  Panoramax, instance of OpenStreetMap France. CC BY-SA 4.0. https://panoramax.openstreetmap.fr
         The author and address of every picture are in labels.jsonl. Changed: a choice, made smaller.
'''


class Lost(Exception):
    """A source does not answer. The text is for the user."""


class Full(Exception):
    """Not enough space. The text is for the user."""


def say(text):
    print(time.strftime('%H:%M  ') + text, flush=True)


def get(url, start=None, end=None, tries=6, patience=60):
    """The bytes of a web address. Waits when the other side asks for it."""
    url = urllib.parse.quote(url, safe=':/?&=%,+@')
    for k in range(tries):
        wait = 2 ** k
        try:
            head = {'User-Agent': 'python'} | ({} if start is None else {'Range': f'bytes={start}-{end}'})
            with urllib.request.urlopen(urllib.request.Request(url, headers=head), timeout=patience) as r:
                data = r.read()
                if start is None or len(data) == end - start + 1:
                    return data
        except urllib.error.HTTPError as e:
            if e.code not in (408, 425, 429) and e.code < 500:
                raise Lost(f'{urllib.parse.urlsplit(url).netloc} answers with error {e.code}') from None
            try:
                wait = max(wait, min(120, int(e.headers.get('Retry-After') or 0)))
            except ValueError:
                pass
        except (OSError, EOFError):
            pass
        if k + 1 < tries:
            time.sleep(wait)
    raise Lost(f'{urllib.parse.urlsplit(url).netloc} does not answer') from None


class Far(io.RawIOBase):
    """A file on the web of which only the needed bytes are loaded."""

    def __init__(self, url):
        self.url, self.at = url, 0
        with urllib.request.urlopen(urllib.request.Request(urllib.parse.quote(url, safe=':/?&=%'), headers={'Range': 'bytes=0-0', 'User-Agent': 'python'}), timeout=60) as r:
            self.size = int(r.headers['Content-Range'].split('/')[-1])

    def readable(self): return True
    def seekable(self): return True
    def tell(self): return self.at

    def seek(self, to, whence=0):
        self.at = to + (0, self.at, self.size)[whence]
        return self.at

    def readinto(self, b):
        n = min(len(b), self.size - self.at)
        if n <= 0:
            return 0
        b[:n] = get(self.url, self.at, self.at + n - 1)
        self.at += n
        return n


def package(url, work, near, limit):
    """A large zip file: loaded whole, or for a trial read from afar."""
    if limit:
        return zipfile.ZipFile(io.BufferedReader(Far(url), 1 << 16))
    path = f'{work}/{near}'
    address = urllib.parse.quote(url, safe=':/?&=%')
    for k in range(8):
        # -C - goes on where the last try stopped
        code = subprocess.run(['curl', '-sSLf', '-C', '-', '--connect-timeout', '30', '--speed-limit', '10000', '--speed-time', '60', '-o', path, address], stderr=subprocess.DEVNULL).returncode
        if code == 23:
            raise Full('The disk of this computer at Google is full')
        try:
            return zipfile.ZipFile(path)
        except FileNotFoundError:
            pass
        except zipfile.BadZipFile:
            if code == 0 or code == 33:                       # complete, but damaged
                os.remove(path)
        time.sleep(min(90, 5 * 2 ** k))
    raise Lost(f'{urllib.parse.urlsplit(url).netloc} does not send the package')


def smaller(data):
    """The picture as JPEG with at most LONG_SIDE points, or as it is if it is small already. None if it is damaged."""
    try:
        picture = Image.open(io.BytesIO(data))
        size = picture.size
        if max(size) <= LONG_SIDE and picture.format == 'JPEG':
            picture.load()
            return data, size
        picture.draft('RGB', (LONG_SIDE, LONG_SIDE))
        picture = picture.convert('RGB')
        picture.thumbnail((LONG_SIDE, LONG_SIDE), Image.LANCZOS)
        out = io.BytesIO()
        picture.save(out, 'JPEG', quality=88)
        return out.getvalue(), size
    except (OSError, SyntaxError, ValueError):
        return None


class Set:
    """The parts of one set in the target folder. `items` is always in the same order, `load(item)` gives [(name, bytes)] or None."""

    spare = SPARE

    def __init__(self, name, to, work, per_part):
        self.name, self.to, self.work, self.per_part = name, to, work, per_part
        self.list = f'{to}/{name}.json'

    def finished(self):
        try:
            with open(self.list) as f:
                return json.load(f)
        except (OSError, ValueError):
            return {'parts': {}, 'complete': False}

    def write(self, items, load, threads, labels=None, in_a_row=25):
        state = self.finished()
        parts = [items[i:i + self.per_part] for i in range(0, len(items), self.per_part)]
        for k, part in enumerate(parts, 1):
            file = f'{self.name}-{k:02d}.zip'
            old = state['parts'].get(file)
            if old and old['of'] == len(part) and os.path.exists(f'{self.to}/{file}') and os.path.getsize(f'{self.to}/{file}') == old['bytes']:
                continue
            near, count, missing, row = f'{self.work}/{file}', 0, 0, 0
            with zipfile.ZipFile(near, 'w', zipfile.ZIP_STORED) as z, futures.ThreadPoolExecutor(threads) as pool:
                for start in range(0, len(part), 200):        # not all at once: the results would fill the memory
                    for got in pool.map(self._careful(load), part[start:start + 200]):
                        if got is None:
                            missing += 1
                            row += 1
                            if row >= in_a_row:
                                pool.shutdown(cancel_futures=True)
                                raise Lost('The source does not answer at the moment')
                            continue
                        row = 0
                        count += 1
                        for name, data in got:
                            z.writestr(name, data)
                if labels:
                    z.writestr('labels.jsonl', '\n'.join(json.dumps(labels(i)) for i in part))
            if missing > 0.1 * len(part):
                raise Lost(f'{missing} of {len(part)} pictures did not arrive')
            self._carry(near, file)
            state['parts'][file] = {'of': len(part), 'pictures': count, 'bytes': os.path.getsize(f'{self.to}/{file}')}
            self._note(state)
            say(f'{self.name}: part {k} of {len(parts)} is saved, {count} pictures, {state["parts"][file]["bytes"] / 1e6:.0f} MB')
        state['complete'] = True
        self._note(state)
        return sum(p['pictures'] for p in state['parts'].values())

    @staticmethod
    def _careful(load):
        def one(item):
            try:
                return load(item)
            except Lost:
                return None
        return one

    def _carry(self, near, file):
        size = os.path.getsize(near)
        there = f'{self.to}/{file}'
        already = os.path.getsize(there) if os.path.exists(there) else 0
        if shutil.disk_usage(self.to).free + already < size + self.spare:
            os.remove(near)
            raise Full(f'Your Google Drive has too little free space: the next part has {size / 1e9:.1f} GB, and 1 GB should stay free')
        shutil.copyfile(near, there)                          # over the old one: a replaced file would fill the bin of the Drive
        if os.path.getsize(there) != size:
            raise Full('Google Drive did not take the whole file')
        os.remove(near)

    def _note(self, state):
        with open(self.list, 'w') as f:
            json.dump(state, f, indent=1)


def tables(base, places, limit):
    """The tables of labels beside the pictures: [(place, row)]"""
    out = []
    for place in places[:1] if limit else places:
        out += [(place, json.loads(line)) for line in get(f'{base}{place}/metadata.jsonl').decode().splitlines() if line.strip()]
    return out


def night(to, work, limit):
    rows = tables(NIGHT, [f'{s}/shard_{k:03d}' for s, n in (('val', 2), ('train', 9), ('test', 3)) for k in range(n)], limit)
    rows = [(p.split('/')[0], r) for p, r in rows if r['timeofday'] in ('night', 'dawn/dusk') or TWO_WHEELS & set(r['objects']['category'])]
    rows.sort(key=lambda x: (x[0], x[1]['file_name']))
    rows = rows[:limit or None]
    pictures = package(NIGHT_ZIP, work, 'night.zip', limit)
    return Set('night', to, work, 15000).write(
        rows, lambda x: [(f'{x[0]}/{x[1]["file_name"]}', pictures.read(f'100k/{x[0]}/{x[1]["file_name"]}'))], 1, lambda x: {'split': x[0], **x[1]})


def lights(to, work, limit):
    items = []
    for size in ('1080x1920', '720x1280'):
        z = package(LIGHTS % size, work, f'lights{size}.zip', limit)
        names = {n.rsplit('/', 1)[-1][:-4]: n for n in z.namelist() if n.lower().endswith('.xml')}
        both = [(z, n, names[n.rsplit('/', 1)[-1][:-4]], size) for n in sorted(z.namelist()) if n.lower().endswith(('.jpg', '.png')) and n.rsplit('/', 1)[-1][:-4] in names]
        items += both[:limit or None]
    if not items:
        raise Lost('The package has another form than expected')

    def load(x):
        z, picture, label, size = x
        return [(f'{size}/{picture.rsplit("/", 1)[-1]}', z.read(picture)), (f'{size}/{label.rsplit("/", 1)[-1]}', z.read(label))]   # full size: lights are small
    return Set('lights', to, work, 3000).write(items, load, 1)


def bumps(to, work, limit):
    z = package(BUMPS_ZIP, work, 'bumps.zip', limit)
    names = set(z.namelist())
    items = [(n, n.replace('/images/', '/labels/').rsplit('.', 1)[0] + '.txt') for n in sorted(names) if '/images/' in n and n.lower().endswith(('.jpg', '.jpeg', '.png'))]
    items = [x for x in items if x[1] in names]
    items = items[::max(1, len(items) // limit)][:limit] if limit else items
    if not items:
        raise Lost('The package has another form than expected')

    def load(x):
        got = smaller(z.read(x[0]))
        if not got:
            return None
        split, name = x[0].split('/')[-3], x[0].rsplit('/', 1)[-1].rsplit('.', 1)[0]
        return [(f'{split}/{name}.jpg', got[0]), (f'{split}/{name}.txt', z.read(x[1]))]
    count = Set('bumps', to, work, 5000).write(items, load, 1 if limit else 2)
    if not limit:
        with open(f'{to}/bumps_classes.txt', 'wb') as f:      # what the numbers of the labels mean
            f.write(b'\n'.join(z.read(n) for n in sorted(names) if n.endswith('.yaml')))
    return count


def holes(to, work, limit):
    rows = tables(HOLES, [f'{s}/shard_{k:03d}' for s, n in (('valid', 2), ('train', 9), ('test', 2)) for k in range(n)], limit)
    rows = sorted(((p, r) for p, r in rows if r['subset'] != 'China_Drone'), key=lambda x: (x[0], x[1]['file_name']))      # not seen from the air
    yes = [x for x in rows if 'pothole' in x[1]['objects']['category']]
    no = [x for x in rows if 'pothole' not in x[1]['objects']['category']]
    rows = yes + no[::max(1, len(no) // max(1, len(yes)))][:len(yes)]       # as many roads without a hole
    rows = rows[::max(1, len(rows) // limit)][:limit] if limit else sorted(rows, key=lambda x: (x[0], x[1]['file_name']))

    def load(x):
        got = smaller(get(f'{HOLES}{x[0]}/{x[1]["file_name"]}'))
        if not got:
            return None
        x[1]['size_of_labels'] = got[1]                       # the boxes belong to the picture before it was made smaller
        return [(x[1]['file_name'], got[0])]
    return Set('holes', to, work, 4000).write(rows, load, 6, lambda x: {'split': x[0].split('/')[0], **x[1]})


def tunisia(to, work, limit):
    found = {}

    def look(west, south, east, north, deep=0):
        near = json.loads(get(STREETS % f'{west:.4f},{south:.4f},{east:.4f},{north:.4f}')).get('features', [])
        found.update((x['id'], x) for x in near)
        if len(near) >= 1000 and deep < 9 and not limit:      # the server gives no more at once
            x, y = (west + east) / 2, (south + north) / 2
            for part in ((west, south, x, y), (x, south, east, y), (west, y, x, north), (x, y, east, north)):
                look(*part, deep + 1)
    look(*TUNISIA)
    ways = {}
    for x in found.values():
        if (x['properties'].get('pers:interior_orientation') or {}).get('field_of_view') != 360:
            ways.setdefault(x.get('collection'), []).append(x)
    # Long series are drives; single pictures show anything. Neighbours in a series are nearly the same.
    items = [x for k in sorted(ways, key=str) if len(ways[k]) >= 50 for x in sorted(ways[k], key=lambda x: (x['properties'].get('datetime') or '', x['id']))[::3]]
    items = items[::max(1, len(items) // limit)][:limit] if limit else items
    if not items:
        raise Lost('No pictures were found')

    def address(x):
        return x['assets']['hd' if 'sd' not in x['assets'] else 'sd']['href']

    def load(x):
        got = smaller(get(address(x), tries=2, patience=20))
        return got and [(x['id'] + '.jpg', got[0])]
    return Set('tunisia', to, work, 4000).write(items, load, 2, lambda x: {
        'file': x['id'] + '.jpg', 'place': x['geometry']['coordinates'], 'time': x['properties'].get('datetime'), 'licence': x['properties'].get('license'),
        'authors': [p.get('name') for p in x.get('providers') or []], 'address': address(x)}, in_a_row=8)


SETS = {'night': (night, 'Night: people, cars, two-wheelers and traffic lights'), 'lights': (lights, 'Traffic lights'), 'bumps': (bumps, 'Speed bumps and holes'),
        'holes': (holes, 'Holes in the road'), 'tunisia': (tunisia, 'Roads in Tunisia')}


def main(argv=None):
    a = argparse.ArgumentParser()
    a.add_argument('--to', required=True)
    a.add_argument('--work', required=True)
    a.add_argument('--sets', default=','.join(SETS))
    a.add_argument('--limit', type=int, default=0)
    a = a.parse_args(argv)
    os.makedirs(a.to, exist_ok=True)
    with open(f'{a.to}/LICENCES.txt', 'w') as f:
        f.write(LICENCES)
    if a.limit:
        Set.spare = 0
    good, bad = [], []
    for name in [s for s in a.sets.split(',') if s]:
        load, title = SETS[name]
        if Set(name, a.to, a.work, 1).finished()['complete']:
            say(f'{title}: already in your Drive')
            good.append(title)
            continue
        say(f'{title}: loading ...')
        shutil.rmtree(a.work, ignore_errors=True)             # packages of the set before
        os.makedirs(a.work)
        try:
            count = load(a.to, a.work, a.limit)
            say(f'{title}: finished, {count} pictures')
            good.append(title)
        except Full as e:
            say(f'{title}: stopped. {e}.')
            bad.append(title)
        except Lost as e:
            say(f'{title}: not complete. {e}.')
            bad.append(title)
        except Exception as e:                                # the other sets shall still be loaded
            say(f'{title}: not complete ({type(e).__name__}: {str(e)[:150]}).')
            bad.append(title)
    shutil.rmtree(a.work, ignore_errors=True)
    print()
    if bad:
        print('\033[1;31mNot complete: ' + ', '.join(bad) + '. What is saved stays. Please click "Run all" again later: it goes on there.\033[0m')
    else:
        print('\033[1;32mEverything is in your Google Drive.\033[0m')
    return len(bad)


if __name__ == '__main__':
    raise SystemExit(main())
