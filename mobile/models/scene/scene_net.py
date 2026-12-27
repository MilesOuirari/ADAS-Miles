"""Scene network: tells for every 4 x 4 pixels of a street picture which surface it shows."""
import os
import sys

import torch
import torch.nn as nn

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'users'))
from yolox import Conv, Darknet, SIZES  # noqa: E402

# Order of miles::Surface.
SURFACES = ('ROAD MARKING CROSSING SIDEWALK PARKING GREEN TREE BUILDING BARRIER POLE TRAFFIC_LIGHT SIGN '
            'MOVING SKY OTHER LAMP').split()


FAR = 3.0                                                     # start value of the distance: 20 m
FAR_FOCAL = 562.0


class SceneNet(nn.Module):
    """Encoder of YOLOX, decoder at 1/8 of the input.

    Every cell of 8 x 8 pixels answers for its four quarters: 4 x 16 channels, first all surfaces of the upper left
    quarter, then upper right, lower left, lower right. Sorting them into a field of twice the size is cheap outside,
    a decoder at 1/4 would not be.
    The second output is the distance of the four quarters: ln(metres straight ahead * 562 / focal length in pixels of
    the input), so that one network serves every camera and input size.
    """

    def __init__(self, size='s', width=96):
        super().__init__()
        c = int(SIZES[size][1] * 64)
        self.backbone = Darknet(*SIZES[size])
        self.from2 = Conv(2 * c, width // 2, 3, 2)
        self.from3, self.from4, self.from5 = Conv(4 * c, width, 1), Conv(8 * c, width, 1), Conv(16 * c, width, 1)
        self.join4, self.join3 = Conv(width, width, 3), Conv(width, width, 3)
        self.last = nn.Sequential(Conv(width + width // 2, 128, 3), Conv(128, 128, 3))
        self.out = nn.Conv2d(128, 4 * len(SURFACES), 1)
        self.far = nn.Conv2d(128, 4, 1)
        self.up = nn.Upsample(scale_factor=2, mode='nearest')

    def forward(self, x, fixed_start=False):
        """`fixed_start`: the first layers (edges, colours) are not trained, which saves 40 % of the time."""
        b = self.backbone
        with torch.set_grad_enabled(torch.is_grad_enabled() and not fixed_start):
            d2 = b.dark2(b.stem(x))
        d3 = b.dark3(d2)
        d4 = b.dark4(d3)
        d5 = b.dark5(d4)
        y = self.join4(self.up(self.from5(d5)) + self.from4(d4))
        y = self.join3(self.up(y) + self.from3(d3))
        y = self.last(torch.cat((y, self.from2(d2)), 1))
        return self.out(y), self.far(y) + FAR


def quarters(raw):
    """[N, 4 S, H, W] -> [N, S, 2 H, 2 W]"""
    n, _, h, w = raw.shape
    s = len(SURFACES)
    return raw.view(n, 2, 2, s, h, w).permute(0, 3, 4, 1, 5, 2).reshape(n, s, 2 * h, 2 * w)
