"""The small networks of the sign reader and their common ONNX file.

Finder: looks at a wide picture, fully convolutional, one answer per 8 x 8 pixels:
        is the centre of a round limit or end sign here, where exactly, how large.
Reader: looks at one enlarged sign and at the area below it, where extra plates hang. It also
        says how far the finder was off, since distances are worked out from the diameter.
BoardFinder, BoardReader: the same for the yellow town signs. The finder starts from the first
        layer of the other one, which stays as it is, so that round signs are read exactly as before.

usage: nets.py finder.pt reader.pt board_finder.pt board_reader.pt signs.onnx        writes the file for to_tflite.py
"""
import copy
import sys

import torch
import torch.nn as nn
import torch.nn.functional as F

from artwork import PLATES
from scene import CLASSES

STRIDE = 8
SIGN_SIZE, SIGN_VIEW = 40, 1.25                 # pixels; width of the view in sign diameters
PLATE_W, PLATE_H, PLATE_VIEW = 64, 48, 1.3      # the view starts at the lower edge of the sign
BOARD_STRIDE = 16
BOARD_W, BOARD_H, BOARD_VIEW = 64, 48, 1.25     # width of the view in widths of the board
BOARDS = 3                                      # classes: town begins, town ends, anything else


def conv(i, o, k=3, s=1, pad=None):
    return nn.Sequential(nn.Conv2d(i, o, k, s, (k // 2) if pad is None else pad, bias=False), nn.BatchNorm2d(o), nn.ReLU(inplace=True))


def light(i, o, k=3, s=1):
    """Depthwise and pointwise convolution: about a tenth of the work of a full one."""
    return nn.Sequential(nn.Conv2d(i, i, k, s, k // 2, groups=i, bias=False), nn.BatchNorm2d(i), nn.ReLU(inplace=True), conv(i, o, 1))


class Finder(nn.Module):
    """RGB 0..255 [1, 3, H, W] -> [1, 4, H/8, W/8]: score (before the sigmoid), x, y, log2 of the diameter."""

    def __init__(self):
        super().__init__()
        self.body = nn.Sequential(conv(3, 20, 4, 4, 0), light(20, 32), light(32, 48, 5, 2),
                                  light(48, 48, 5), light(48, 48, 5), light(48, 64, 5))
        self.head = nn.Conv2d(64, 4, 1)
        nn.init.constant_(self.head.bias[:1], -4.0)

    def forward(self, x):
        return self.head(self.body(x / 128 - 1))


def level(x):
    """Same brightness and contrast for every view, colours are kept."""
    x = x / 255
    mean = x.mean((1, 2, 3), keepdim=True)
    var = (x - mean).pow(2).mean((1, 2, 3), keepdim=True)
    return (x - mean) / (var + 0.0004).sqrt()


class Reader(nn.Module):
    """RGB 0..255 view of a sign and of the area below it -> logits of the sign and the plate classes,
    corrections: centre x and y in diameters, natural logarithm of the diameter."""

    def __init__(self, signs, plates):
        super().__init__()
        self.sign = nn.Sequential(conv(3, 16, 3, 2), conv(16, 32), conv(32, 48, 3, 2), conv(48, 64), conv(64, 48, 3, 2), nn.Flatten(),
                                  nn.Dropout(0.2), nn.Linear(48 * 25, 64), nn.ReLU(inplace=True), nn.Linear(64, signs))
        self.fit, self.far = (nn.Sequential(nn.Linear(48 * 25, 32), nn.ReLU(inplace=True), nn.Linear(32, 3)) for _ in range(2))
        self.register_buffer('limits', torch.tensor([[5.0] * (signs - 2) + [0.0] * 2]), persistent=False)
        self.plate = nn.Sequential(conv(3, 16, 3, 2), conv(16, 32, 3, 2), conv(32, 48), conv(48, 48, 3, 2), nn.Flatten(),
                                   nn.Dropout(0.3), nn.Linear(48 * 48, 48), nn.ReLU(inplace=True), nn.Linear(48, plates))

    def forward(self, sign, plate):
        x = self.sign[:6](level(sign))
        kind = self.sign[6:](x)
        return kind, self.plate(level(plate)), self.place(x, kind)

    def place(self, x, kind):
        """Corrections: from `fit` for what reads as a limit, from `far` for everything else. The finder often takes the whole white board
        of a zone for the round sign on it, and `far` knows that. In between, from 30 to 50 % for all limits together, it is a mixture."""
        limit = 1 - F.relu(1 - F.relu(F.linear(kind.softmax(1), self.limits, self.limits.new_tensor([-1.5]))))
        return self.fit(x) * limit + self.far(x) * (1 - limit)


class BoardFinder(nn.Module):
    """RGB 0..255 and the first layer of the Finder for it -> [1, 5, H/16, W/16]:
    score of a town sign (before the sigmoid), x, y, log2 of width / 32 and height / 20."""

    def __init__(self):
        super().__init__()
        self.colour = conv(3, 16, 4, 8, 0)                     # a look at the pure colour, every second 4 x 4 pixels
        self.near = light(20, 32, 5, 2)
        self.body = nn.Sequential(light(48, 64, 5, 2), light(64, 64, 5), light(64, 64, 5), light(64, 64, 5))
        self.head = nn.Conv2d(64, 5, 1)
        nn.init.constant_(self.head.bias[:1], -4.0)

    def forward(self, x, first):
        return self.head(self.body(torch.cat([self.near(first), self.colour(x / 128 - 1)], 1)))


class BoardReader(nn.Module):
    """RGB 0..255 view of a board -> logits of the classes, corrections: centre x and y in widths, natural
    logarithm of width and height."""

    def __init__(self):
        super().__init__()
        self.body = nn.Sequential(conv(3, 16, 3, 2), conv(16, 32), conv(32, 48, 3, 2), conv(48, 48), conv(48, 48, 3, 2), nn.Flatten())
        self.kind = nn.Sequential(nn.Dropout(0.3), nn.Linear(48 * 48, 64), nn.ReLU(inplace=True), nn.Linear(64, BOARDS))
        self.fit = nn.Sequential(nn.Linear(48 * 48, 32), nn.ReLU(inplace=True), nn.Linear(32, 4))

    def forward(self, board):
        x = self.body(level(board))
        return self.kind(x), self.fit(x)


class All(nn.Module):
    """One file for the app. All inputs are fed in every run; what is not needed gets the smallest size."""

    def __init__(self, finder, reader, board_finder, board_reader):
        super().__init__()
        self.first, self.rest = finder[0][0], nn.Sequential(finder[0][1:], finder[1])
        self.reader, self.board_finder, self.board_reader = reader, board_finder, board_reader

    def forward(self, picture, sign, plate, board):
        first = self.first(picture)
        s, p, f = self.reader(sign, plate)
        b, g = self.board_reader(board)
        return self.rest(first), s.softmax(1), p.softmax(1), f, self.board_finder(picture, first), b.softmax(1), g


def scaled(block):
    """First convolution of a finder with the scaling of the brightness inside, which saves time."""
    old, norm = block[0], block[1]
    new = nn.Conv2d(3, old.out_channels, old.kernel_size, old.stride)
    gain = norm.weight / (norm.running_var + norm.eps).sqrt()
    w = old.weight * gain[:, None, None, None]
    new.weight.data = w.detach() / 128
    new.bias.data = (norm.bias - norm.running_mean * gain - w.sum((1, 2, 3))).detach()
    return nn.Sequential(new, nn.ReLU())


def scaled_input(finder):
    f = copy.deepcopy(finder).eval()
    f.body[0] = scaled(f.body[0])
    return nn.Sequential(f.body, f.head)


def scaled_boards(finder):
    f = copy.deepcopy(finder).eval()
    f.colour = scaled(f.colour)
    f.forward = lambda x, first: f.head(f.body(torch.cat([f.near(first), f.colour(x)], 1)))
    return f


def export(finder, reader, board_finder, board_reader, path):
    net = All(scaled_input(finder), reader, scaled_boards(board_finder), board_reader).eval()
    example = (torch.rand(1, 3, 384, 1280) * 255, torch.rand(2, 3, SIGN_SIZE, SIGN_SIZE) * 255, torch.rand(2, 3, PLATE_H, PLATE_W) * 255,
               torch.rand(2, 3, BOARD_H, BOARD_W) * 255)
    many = {k: {0: 'n'} for k in ('sign', 'plate', 'sign_class', 'plate_class', 'sign_fit')}
    boards = {k: {0: 'b'} for k in ('board', 'board_class', 'board_fit')}
    torch.onnx.export(net, example, path, opset_version=17, dynamo=False, input_names=['picture', 'sign', 'plate', 'board'],
                      output_names=['spots', 'sign_class', 'plate_class', 'sign_fit', 'board_spots', 'board_class', 'board_fit'],
                      dynamic_axes={'picture': {2: 'h', 3: 'w'}, 'spots': {2: 'h8', 3: 'w8'}, 'board_spots': {2: 'h16', 3: 'w16'}, **many, **boards})


def main():
    nets = Finder(), Reader(CLASSES, len(PLATES)), BoardFinder(), BoardReader()
    for net, path in zip(nets, sys.argv[1:5]):
        net.load_state_dict(torch.load(path, weights_only=True))
    export(*nets, sys.argv[5])


if __name__ == '__main__':
    main()
