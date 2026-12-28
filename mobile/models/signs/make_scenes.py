"""Draws training scenes and stores them as JPEG bytes with their labels.

usage: make_scenes.py [--boards] --art <svg folder> --fonts <font folder> --back <folder> [--back ...]
                      [--holes holes.json] [--lanes 0.2] [--measures 0.2] [--zones 0.08] [--ends 0.14] --count 12000 --seed 1 --out scenes_1.npz
"""
import argparse
import json

import cv2
import numpy as np

from board_scene import BoardScenes
from scene import SceneMaker


def save(scenes, path):
    """scenes: [(JPEG bytes, [label of six numbers, ...]), ...]"""
    data = [np.asarray(jpeg).ravel() for jpeg, _ in scenes]
    labels = [[i] + row for i, (_, rows) in enumerate(scenes) for row in rows]
    np.savez(path, data=np.concatenate(data), ends=np.cumsum([0] + [len(d) for d in data]), labels=np.array(labels, np.float32).reshape(-1, 7))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--boards', action='store_true', help='town signs instead of round signs')
    ap.add_argument('--art', required=True)
    ap.add_argument('--fonts', required=True)
    ap.add_argument('--back', action='append', required=True)
    ap.add_argument('--holes', help='real round signs in the backgrounds, see mine.py')
    ap.add_argument('--count', type=int, default=12000)
    ap.add_argument('--seed', type=int, default=1)
    ap.add_argument('--out', required=True)
    ap.add_argument('--lanes', type=float, default=0.2, help='share of the boards for lanes among the look-alikes of round signs')
    ap.add_argument('--measures', type=float, default=0.2, help='share of the weights, widths, heights and lengths among the others')
    ap.add_argument('--zones', type=float, default=0.08, help='share of the zone signs among the limits, the ends and the look-alikes')
    ap.add_argument('--ends', type=float, default=0.14, help='share of the end signs')
    a = ap.parse_args()
    cv2.setNumThreads(1)
    holes = json.load(open(a.holes)) if a.holes else None
    if a.boards:
        maker = BoardScenes(a.art, a.fonts, a.back, a.seed, holes)
    else:
        maker = SceneMaker(a.art, a.fonts, a.back, a.seed, holes, lanes=a.lanes, measures=a.measures, zones=a.zones, ends=a.ends)
    scenes = []
    for i in range(a.count):
        picture, found = maker.make()
        scenes.append((maker.jpeg(picture), [l.row() for l in found]))
        if i % 1000 == 999:
            print(i + 1, 'scenes', flush=True)
    save(scenes, a.out)


if __name__ == '__main__':
    main()
