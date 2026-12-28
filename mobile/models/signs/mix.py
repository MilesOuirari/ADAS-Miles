"""Mixes the weights of a reader before and after more training.

usage: mix.py old.pt new.pt out.pt --share 0.7 [--plate 0.85]

--share: how far to go from the old weights (0) to the new ones (1). Below 1 more of the old answers stay, above 1 the new
examples count even more. --plate: another share for the part that reads the plates.
"""
import argparse

import torch


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('old')
    ap.add_argument('new')
    ap.add_argument('out')
    ap.add_argument('--share', type=float, required=True)
    ap.add_argument('--plate', type=float)
    a = ap.parse_args()
    old, new = (torch.load(f, weights_only=True) for f in (a.old, a.new))
    mixed = {}
    for name, w in new.items():
        share = a.plate if a.plate is not None and name.startswith('plate.') else a.share
        mixed[name] = old[name] * (1 - share) + w * share if w.is_floating_point() else w
    torch.save(mixed, a.out)


if __name__ == '__main__':
    main()
