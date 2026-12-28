"""Views of real French signs for the training of the reader, from the training part of Panoramax/classified_fr_road_signs.

usage: french.py --signs <folder train, unpacked> --finder finder.pt --out <folder>

french.npz       weights, widths, heights, vehicles and other bans in a red ring, and limits. With labels.
french_zones.npz begins and ends of a 30 zone. With labels.
french_ends.npz  other end signs without labels, for --same of train.py
Only every second picture is used, chosen by its name. The others and the validation part stay for tests.
"""
import argparse
import glob
import math
import os
import re
import zlib

import cv2
import numpy as np
import torch

import nets
from artwork import VALUES
from scene import END, OTHER
from train import spots, view

COPIES = {'B11': 4, 'B12': 4, 'B13': 4, 'B13a': 4, 'B3': 1, 'B3a': 1, 'B8': 1, 'B15': 1, 'B17': 1}       # width, height, weight, axle load, ...
LIMIT_COPIES = 2
ZONES, ZONE_COPIES = {'B30': VALUES.index(30), 'B51': END}, 4
BORDER = 16
SIZES = 12, 50          # pixels


def sign_in(finder, picture, zone):
    """The picture with a border and x, y, d of the sign in its middle, or None. On the board of a `zone` the ring is in the lower half."""
    h, w = picture.shape[:2]
    m = cv2.copyMakeBorder(picture, BORDER, BORDER + -h % 8, BORDER, BORDER + -w % 8, cv2.BORDER_REPLICATE)
    found = spots(finder(torch.from_numpy(m).permute(2, 0, 1)[None].float())[0], 0.3)
    if not len(found):
        return None
    if zone:
        x, y, d = found[:, 0] - BORDER, found[:, 1] - BORDER, found[:, 2]
        found = found[(abs(x - w / 2) < 0.2 * w) & (y > 0.35 * h) & (d > 0.38 * w) & (d < 0.95 * w)]
        return (m, found[np.argmax(found[:, 3]), :3]) if len(found) else None
    middle = np.hypot(found[:, 0] - m.shape[1] / 2, found[:, 1] - m.shape[0] / 2)
    return m, found[np.argmin(middle - 0.3 * found[:, 2]), :3]


def seen(m, disc, rng):
    """Views of the sign from another distance, with a small mistake of the finder."""
    x, y, d = disc
    k = min(1.0, math.exp(rng.uniform(math.log(SIZES[0]), math.log(SIZES[1]))) / d)
    small = cv2.resize(m, None, fx=k, fy=k, interpolation=cv2.INTER_AREA)
    k = small.shape[1] / m.shape[1]
    x, y, d = k * (x + rng.normal(0, 0.03) * d), k * (y + rng.normal(0, 0.03) * d), k * d * math.exp(rng.normal(-0.02, 0.07))
    return view(small, x, y, d, True), view(small, x, y, d, False)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    for a in ('signs', 'finder', 'out'):
        ap.add_argument('--' + a, required=True)
    args = ap.parse_args()
    torch.set_num_threads(1)
    cv2.setNumThreads(1)
    finder = nets.Finder()
    finder.load_state_dict(torch.load(args.finder, weights_only=True))
    finder.eval()
    rng = np.random.default_rng(4)
    known, zones, ends = [], [], []
    for kind in sorted(os.listdir(args.signs)):
        limit = re.fullmatch(r'B14-(\d+)', kind)
        end = kind == 'B31' or kind.startswith('B33')
        if not (limit or end or kind in COPIES or kind in ZONES):
            continue
        for f in sorted(glob.glob(os.path.join(args.signs, kind, '*.jpg'))):
            picture = cv2.imread(f) if zlib.crc32(os.path.basename(f).encode()) % 2 == 0 else None
            if picture is None:
                continue
            k = min(1.0, 120 / max(picture.shape[:2]))
            if k < 1:
                picture = cv2.resize(picture, None, fx=k, fy=k, interpolation=cv2.INTER_AREA)
            with torch.no_grad():
                sign = sign_in(finder, cv2.cvtColor(picture, cv2.COLOR_BGR2RGB), kind in ZONES)
            if sign is None:
                continue
            label = VALUES.index(int(limit[1])) if limit and int(limit[1]) in VALUES else ZONES.get(kind, OTHER)
            for _ in range(LIMIT_COPIES if limit or end else ZONE_COPIES if kind in ZONES else COPIES[kind]):
                (ends if end else zones if kind in ZONES else known).append((*seen(*sign, rng), label))
    for name, views in (('french.npz', known), ('french_zones.npz', zones), ('french_ends.npz', ends)):
        sign, plate, label = (np.stack(v) for v in zip(*views))
        np.savez_compressed(os.path.join(args.out, name), sign=sign, plate=plate, **({} if views is ends else {'label': label}))
    print(len(known), 'views of bans and limits,', len(zones), 'of zones,', len(ends), 'of ends')


if __name__ == '__main__':
    main()
