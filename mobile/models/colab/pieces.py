"""Cuts the newest states and results into files of at most 90 MB, to carry them from one machine to another, and joins them again.

usage: pieces.py cut STATE PIECES        only what is new since the last call is written; pieces.json tells the files and checksums
       pieces.py join PIECES STATE       afterwards run.py --state STATE goes on where the other machine was
"""
import hashlib
import json
import os
import sys

from keep import Keeper

MOST = 90_000_000
FOLDERS = 'states', 'finished'


def cut(state, target):
    os.makedirs(target, exist_ok=True)
    path = target + '/pieces.json'
    old = json.load(open(path)) if os.path.exists(path) else {}
    new = {}
    for folder in FOLDERS:
        if not os.path.isdir(f'{state}/{folder}'):
            continue
        keeper = Keeper(f'{state}/{folder}')
        for name in sorted({os.path.splitext(f)[0] for f in os.listdir(keeper.folder)}):
            data = keeper.read(name)
            if data is None:
                continue
            key, checksum = f'{folder}/{name}', hashlib.sha256(data).hexdigest()
            new[key] = dict(sha256=checksum, size=len(data), files=[f'{folder}.{name}.{k}' for k in range(-(-len(data) // MOST))])
            if old.get(key) != new[key]:
                for k, file in enumerate(new[key]['files']):
                    with open(f'{target}/{file}', 'wb') as f:
                        f.write(data[k * MOST:(k + 1) * MOST])
                print(key, f'{len(data) / 1e6:.1f} MB', *new[key]['files'])
    with open(path, 'w') as f:
        json.dump(new, f, indent=1)
    known = {f for v in new.values() for f in v['files']}
    for v in old.values():
        for file in v['files']:
            if file not in known and os.path.exists(f'{target}/{file}'):
                os.remove(f'{target}/{file}')


def join(source, state):
    for key, v in json.load(open(source + '/pieces.json')).items():
        data = b''.join(open(f'{source}/{file}', 'rb').read() for file in v['files'])
        if hashlib.sha256(data).hexdigest() != v['sha256']:
            sys.exit(f'{key}: a piece is damaged or missing')
        folder, name = key.split('/')
        Keeper(f'{state}/{folder}').write(name, data)
        print(key, 'joined')


if __name__ == '__main__':
    if len(sys.argv) != 4 or sys.argv[1] not in ('cut', 'join'):
        sys.exit(__doc__)
    dict(cut=cut, join=join)[sys.argv[1]](*sys.argv[2:])
