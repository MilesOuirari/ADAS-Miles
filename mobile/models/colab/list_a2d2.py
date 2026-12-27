"""Writes a2d2_files.json: where every file we need lies in the two archives of A2D2, so that only these bytes are loaded.

usage: list_a2d2.py a2d2_files.json          about 5 minutes; needed again only if the archives or the choice of drives change

    {archive: {drive: {kind: [picture number, first byte, size, picture number, ...]}}}

Follows the entries of the .tar files from header to header. The drives of the last examination are not in the list, and the
notebook loads nothing that is not in it.
"""
import json
import os
import sys
import threading
import time
from concurrent.futures import ThreadPoolExecutor

import requests

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', 'streets'))
import fetch_a2d2  # noqa: E402

CLOSED = (*fetch_a2d2.EXAM, fetch_a2d2.EXAM_LATER_HALF)
KINDS = dict(camera='.png', time='.json', label='.png', label3D='.json', lidar='.npz')
local = threading.local()


def read(url, start, size):
    if not hasattr(local, 'session'):
        local.session = requests.Session()
    for k in range(8):
        try:
            r = local.session.get(url, headers={'Range': f'bytes={start}-{start + size - 1}'}, timeout=60)
            r.raise_for_status()
            return r.content
        except requests.RequestException:
            time.sleep(1 + 2 * k)
    raise IOError(f'{url} at {start}')


def entries(url, start, stop):
    """(name, first byte, size) of the files whose entry begins in [start, stop)."""
    p = max(0, start - (1 << 20)) // 512 * 512                # the places are known to about 1 MB
    data = read(url, p, 1 << 21)
    first = next(k for k in range(0, len(data), 512) if data[k + 257:k + 262] == b'ustar')
    p += first
    while p < stop:
        head, name = read(url, p, 1536), None
        if head[156:157] == b'L':                             # a long name is a block of its own in front of the file
            name, head = head[512:1024].rstrip(b'\0').decode(), head[1024:]
            p += 1024
        size = int(head[124:136].strip(b'\0 ') or b'0', 8)
        if head[156:157] == b'0':
            yield name or head[:100].rstrip(b'\0').decode(), p + 512, size
        p += 512 + (size + 511) // 512 * 512


def walk(archive, scene, kind, start, stop):
    out = {}
    for path, first, size in entries(fetch_a2d2.URL + archive, start, stop):
        parts, (stem, ending) = path.split('/'), os.path.splitext(path)
        if len(parts) < 5 or parts[1] != scene or parts[2] != kind or parts[3] != 'cam_front_center':
            continue
        number = int(stem.rsplit('_', 1)[1])
        share = fetch_a2d2.SHARE.get(scene, 1.0) if archive == fetch_a2d2.WITHOUT_BOXES else 1.0
        if (number * 2654435761 % (1 << 32)) / (1 << 32) >= share:
            continue
        name = 'time' if kind == 'camera' and ending == '.json' else kind
        if ending == KINDS[name]:
            out.setdefault(name, []).extend((number, first, size))
    print(archive, scene, kind, {k: len(v) // 3 for k, v in out.items()}, flush=True)
    return out


def main():
    places = json.load(open(HERE + '/../streets/a2d2_places.json'))
    with ThreadPoolExecutor(90) as pool:
        jobs = [(a, s, pool.submit(walk, a, s, k, *b)) for a, scenes in places.items() for s, kinds in scenes.items()
                if s not in CLOSED for k, b in kinds.items()]
        out = {}
        for a, s, job in jobs:
            out.setdefault(a, {}).setdefault(s, {}).update(job.result())
    with open(sys.argv[1], 'w') as f:
        json.dump(out, f, separators=(',', ':'))


if __name__ == '__main__':
    main()
