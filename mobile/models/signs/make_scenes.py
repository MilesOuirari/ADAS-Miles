"""Draws training scenes and stores them as JPEG bytes with their labels.

usage: make_scenes.py --art <svg folder> --fonts <font folder> --back <folder> [--back ...]
                      [--holes holes.json] --count 12000 --seed 1 --out scenes_1.npz
"""
import argparse
import json

import cv2
import numpy as np

from scene import SceneMaker


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--art', required=True)
    ap.add_argument('--fonts', required=True)
    ap.add_argument('--back', action='append', required=True)
    ap.add_argument('--holes', help='real round signs in the backgrounds, see mine.py')
    ap.add_argument('--count', type=int, default=12000)
    ap.add_argument('--seed', type=int, default=1)
    ap.add_argument('--out', required=True)
    a = ap.parse_args()
    cv2.setNumThreads(1)
    maker = SceneMaker(a.art, a.fonts, a.back, a.seed, json.load(open(a.holes)) if a.holes else None)
    data, ends, labels = [], [0], []
    for i in range(a.count):
        picture, found = maker.make()
        data.append(np.asarray(maker.jpeg(picture)).ravel())
        ends.append(ends[-1] + len(data[-1]))
        labels += [[i] + l.row() for l in found]
        if i % 1000 == 999:
            print(i + 1, 'scenes', len(labels), 'signs', flush=True)
    np.savez(a.out, data=np.concatenate(data), ends=np.array(ends), labels=np.array(labels, np.float32).reshape(-1, 7))


if __name__ == '__main__':
    main()
