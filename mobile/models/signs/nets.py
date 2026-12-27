"""The two small networks of the sign reader and their common ONNX file.

Finder: looks at a wide picture, fully convolutional, one answer per 8 x 8 pixels:
        is the centre of a round limit or end sign here, where exactly, how large.
Reader: looks at one enlarged sign and at the area below it, where extra plates hang. It also
        says how far the finder was off, since distances are worked out from the diameter.

usage: nets.py finder.pt reader.pt signs.onnx        writes the file for the app
"""
import copy
import sys

import torch
import torch.nn as nn

from artwork import PLATES
from scene import CLASSES

STRIDE = 8
SIGN_SIZE, SIGN_VIEW = 40, 1.25                 # pixels; width of the view in sign diameters
PLATE_W, PLATE_H, PLATE_VIEW = 64, 48, 1.3      # the view starts at the lower edge of the sign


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
        self.fit = nn.Sequential(nn.Linear(48 * 25, 32), nn.ReLU(inplace=True), nn.Linear(32, 3))
        self.plate = nn.Sequential(conv(3, 16, 3, 2), conv(16, 32, 3, 2), conv(32, 48), conv(48, 48, 3, 2), nn.Flatten(),
                                   nn.Dropout(0.3), nn.Linear(48 * 48, 48), nn.ReLU(inplace=True), nn.Linear(48, plates))

    def forward(self, sign, plate):
        x = self.sign[:6](level(sign))
        return self.sign[6:](x), self.plate(level(plate)), self.fit(x)


class Both(nn.Module):
    """One file for the app. All three inputs are fed in every run; what is not needed gets the smallest size."""

    def __init__(self, finder, reader):
        super().__init__()
        self.finder, self.reader = finder, reader

    def forward(self, picture, sign, plate):
        s, p, f = self.reader(sign, plate)
        return self.finder(picture), s.softmax(1), p.softmax(1), f


def scaled_input(finder):
    """Same finder with the brightness scaling moved into its first layer, which saves a fifth of its time."""
    f = copy.deepcopy(finder).eval()
    old, norm = f.body[0][0], f.body[0][1]
    new = nn.Conv2d(3, old.out_channels, old.kernel_size, old.stride)
    gain = norm.weight / (norm.running_var + norm.eps).sqrt()
    w = old.weight * gain[:, None, None, None]
    new.weight.data = w.detach() / 128
    new.bias.data = (norm.bias - norm.running_mean * gain - w.sum((1, 2, 3))).detach()
    f.body[0] = nn.Sequential(new, nn.ReLU())
    return nn.Sequential(f.body, f.head)


def export(finder, reader, path):
    both = Both(scaled_input(finder), reader).eval()
    example = torch.rand(1, 3, 384, 1280) * 255, torch.rand(2, 3, SIGN_SIZE, SIGN_SIZE) * 255, torch.rand(2, 3, PLATE_H, PLATE_W) * 255
    torch.onnx.export(both, example, path, opset_version=17, dynamo=False,
                      input_names=['picture', 'sign', 'plate'], output_names=['spots', 'sign_class', 'plate_class', 'sign_fit'],
                      dynamic_axes={'picture': {2: 'h', 3: 'w'}, 'spots': {2: 'h8', 3: 'w8'}, 'sign': {0: 'n'}, 'plate': {0: 'n'},
                                    'sign_class': {0: 'n'}, 'plate_class': {0: 'n'}, 'sign_fit': {0: 'n'}})


def main():
    finder, reader = Finder(), Reader(CLASSES, len(PLATES))
    finder.load_state_dict(torch.load(sys.argv[1], weights_only=True))
    reader.load_state_dict(torch.load(sys.argv[2], weights_only=True))
    export(finder, reader, sys.argv[3])


if __name__ == '__main__':
    main()
