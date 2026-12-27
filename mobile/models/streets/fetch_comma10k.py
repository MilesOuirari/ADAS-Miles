"""Makes a small copy of comma10k (comma.ai, MIT licence, https://github.com/commaai/comma10k).

usage: python -I fetch_comma10k.py OUT [--train 3200 --check 300]

    OUT/<name>.jpg   960 pixels wide
    OUT/<name>.png   0 road, 1 lane line, 2 undrivable, 3 movable, 4 own car, 255 unknown colour

Names that end in 9 are for checks only, as in the original.
"""
import argparse
import os
import time
from concurrent.futures import ThreadPoolExecutor

import cv2
import numpy as np
import requests

URL = 'https://raw.githubusercontent.com/commaai/comma10k/master/'
COLOURS = {0x402020: 0, 0xff0000: 1, 0x808060: 2, 0x00ff66: 3, 0xcc00ff: 4}


def get(path):
    for k in range(6):
        try:
            r = requests.get(URL + path, timeout=60)
            r.raise_for_status()
            return r.content
        except requests.RequestException:
            time.sleep(2 * k + 1)
    raise IOError(path)


def fetch(out, name):
    to = f'{out}/{name[:-4]}'
    if os.path.exists(to + '.png'):
        return
    image = cv2.imdecode(np.frombuffer(get('imgs/' + name), np.uint8), cv2.IMREAD_COLOR)
    mask = cv2.imdecode(np.frombuffer(get('masks/' + name), np.uint8), cv2.IMREAD_COLOR)
    size = (960, round(image.shape[0] * 960 / image.shape[1]))
    m = cv2.resize(mask, size, interpolation=cv2.INTER_NEAREST).astype(int)
    colour = m[..., 2] << 16 | m[..., 1] << 8 | m[..., 0]
    label = np.full(colour.shape, 255, np.uint8)
    for c, k in COLOURS.items():
        label[colour == c] = k
    cv2.imwrite(to + '.jpg', cv2.resize(image, size, interpolation=cv2.INTER_AREA), [cv2.IMWRITE_JPEG_QUALITY, 90])
    cv2.imwrite(to + '.png', label)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('out')
    p.add_argument('--train', type=int, default=3200)
    p.add_argument('--check', type=int, default=300)
    a = p.parse_args()
    cv2.setNumThreads(1)
    os.makedirs(a.out, exist_ok=True)
    names = sorted(line.split('/')[1] for line in get('files_trainable').decode().split() if line.startswith('masks/'))
    rng = np.random.default_rng(1)
    chosen = [*rng.permutation([n for n in names if not n.endswith('9.png')])[:a.train],
              *rng.permutation([n for n in names if n.endswith('9.png')])[:a.check]]
    with ThreadPoolExecutor(6) as pool:
        for job in [pool.submit(fetch, a.out, n) for n in chosen]:
            job.result()


if __name__ == '__main__':
    main()
