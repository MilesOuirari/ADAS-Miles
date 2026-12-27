"""Facing network: one road user cut out of the picture and enlarged; answers which way it points and how large it is."""
import os
import sys

import torch
import torch.nn as nn

sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'users'))
from users_net import BINS, MEAN_SIZE  # noqa: E402,F401
from yolox import SIZES, Conv, Darknet  # noqa: E402

SIDE = 128                                                    # pixels of the input
ROOM = 1.15                                                   # side of the cut-out / longer side of the box


class FacingNet(nn.Module):
    """Encoder of YOLOX and a small head.

    Output [N, 19]: raw numbers of 16 directions (relative to the line of sight, clockwise, the first one centred on
    "away from us") and the logarithm of length, width, height against MEAN_SIZE.
    """

    def __init__(self, size='s', width=96):
        super().__init__()
        c = int(SIZES[size][1] * 64)
        self.backbone = Darknet(*SIZES[size])
        self.from4, self.from5 = Conv(8 * c, width, 3, 2), Conv(16 * c, width, 1)
        self.drop = nn.Dropout(0.2)
        self.whole = nn.Conv2d(2 * width, 192, SIDE // 32)    # sees all 4 x 4 cells at once
        self.act = nn.SiLU()
        self.out = nn.Conv2d(192, BINS + 3, 1)

    def forward(self, x, fixed_start=False):
        b = self.backbone
        with torch.set_grad_enabled(torch.is_grad_enabled() and not fixed_start):
            d3 = b.dark3(b.dark2(b.stem(x)))
        d4 = b.dark4(d3)
        d5 = b.dark5(d4)
        y = self.drop(torch.cat((self.from4(d4), self.from5(d5)), 1))
        return self.out(self.drop(self.act(self.whole(y)))).flatten(1)
