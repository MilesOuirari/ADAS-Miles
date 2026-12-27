"""The YOLOX network (Megvii, Apache 2.0) with the module names of its published weights."""
import torch
import torch.nn as nn


class Conv(nn.Module):
    """Convolution, batch normalisation, activation."""

    def __init__(self, a, b, k, stride=1, groups=1):
        super().__init__()
        self.conv = nn.Conv2d(a, b, k, stride, (k - 1) // 2, groups=groups, bias=False)
        self.bn = nn.BatchNorm2d(b, eps=1e-3, momentum=0.03)
        self.act = nn.SiLU(inplace=True)

    def forward(self, x):
        return self.act(self.bn(self.conv(x)))


class Focus(nn.Module):
    """Every second pixel of both directions becomes four times the channels."""

    def __init__(self, b, k):
        super().__init__()
        self.conv = Conv(12, b, k)

    def forward(self, x):
        return self.conv(torch.cat((x[..., ::2, ::2], x[..., 1::2, ::2], x[..., ::2, 1::2], x[..., 1::2, 1::2]), 1))


class Bottleneck(nn.Module):
    def __init__(self, c, shortcut):
        super().__init__()
        self.conv1, self.conv2, self.shortcut = Conv(c, c, 1), Conv(c, c, 3), shortcut

    def forward(self, x):
        y = self.conv2(self.conv1(x))
        return y + x if self.shortcut else y


class CSPLayer(nn.Module):
    def __init__(self, a, b, n, shortcut=True):
        super().__init__()
        h = b // 2
        self.conv1, self.conv2, self.conv3 = Conv(a, h, 1), Conv(a, h, 1), Conv(2 * h, b, 1)
        self.m = nn.Sequential(*[Bottleneck(h, shortcut) for _ in range(n)])

    def forward(self, x):
        return self.conv3(torch.cat((self.m(self.conv1(x)), self.conv2(x)), 1))


class SPP(nn.Module):
    def __init__(self, a, b):
        super().__init__()
        self.conv1 = Conv(a, a // 2, 1)
        self.m = nn.ModuleList([nn.MaxPool2d(k, 1, k // 2) for k in (5, 9, 13)])
        self.conv2 = Conv(a // 2 * 4, b, 1)

    def forward(self, x):
        x = self.conv1(x)
        return self.conv2(torch.cat([x] + [m(x) for m in self.m], 1))


class Darknet(nn.Module):
    def __init__(self, depth, width):
        super().__init__()
        c, n = int(width * 64), max(round(depth * 3), 1)
        self.stem = Focus(c, 3)
        self.dark2 = nn.Sequential(Conv(c, 2 * c, 3, 2), CSPLayer(2 * c, 2 * c, n))
        self.dark3 = nn.Sequential(Conv(2 * c, 4 * c, 3, 2), CSPLayer(4 * c, 4 * c, 3 * n))
        self.dark4 = nn.Sequential(Conv(4 * c, 8 * c, 3, 2), CSPLayer(8 * c, 8 * c, 3 * n))
        self.dark5 = nn.Sequential(Conv(8 * c, 16 * c, 3, 2), SPP(16 * c, 16 * c), CSPLayer(16 * c, 16 * c, n, False))

    def forward(self, x):
        d2 = self.dark2(self.stem(x))
        d3 = self.dark3(d2)
        d4 = self.dark4(d3)
        return d2, d3, d4, self.dark5(d4)


class Pafpn(nn.Module):
    def __init__(self, depth, width):
        super().__init__()
        self.backbone = Darknet(depth, width)
        a, b, c = (int(v * width) for v in (256, 512, 1024))
        n = round(3 * depth)
        self.lateral_conv0, self.C3_p4 = Conv(c, b, 1), CSPLayer(2 * b, b, n, False)
        self.reduce_conv1, self.C3_p3 = Conv(b, a, 1), CSPLayer(2 * a, a, n, False)
        self.bu_conv2, self.C3_n3 = Conv(a, a, 3, 2), CSPLayer(2 * a, b, n, False)
        self.bu_conv1, self.C3_n4 = Conv(b, b, 3, 2), CSPLayer(2 * b, c, n, False)
        self.upsample = nn.Upsample(scale_factor=2, mode='nearest')

    def forward(self, x):
        _, x2, x1, x0 = self.backbone(x)
        f0 = self.lateral_conv0(x0)
        f1 = self.reduce_conv1(self.C3_p4(torch.cat((self.upsample(f0), x1), 1)))
        p2 = self.C3_p3(torch.cat((self.upsample(f1), x2), 1))
        p1 = self.C3_n3(torch.cat((self.bu_conv2(p2), f1), 1))
        return p2, p1, self.C3_n4(torch.cat((self.bu_conv1(p1), f0), 1))


class Head(nn.Module):
    def __init__(self, width, classes=80):
        super().__init__()
        h = int(256 * width)
        self.stems = nn.ModuleList([Conv(int(c * width), h, 1) for c in (256, 512, 1024)])
        self.cls_convs = nn.ModuleList([nn.Sequential(Conv(h, h, 3), Conv(h, h, 3)) for _ in range(3)])
        self.reg_convs = nn.ModuleList([nn.Sequential(Conv(h, h, 3), Conv(h, h, 3)) for _ in range(3)])
        self.cls_preds = nn.ModuleList([nn.Conv2d(h, classes, 1) for _ in range(3)])
        self.reg_preds = nn.ModuleList([nn.Conv2d(h, 4, 1) for _ in range(3)])
        self.obj_preds = nn.ModuleList([nn.Conv2d(h, 1, 1) for _ in range(3)])

    def forward(self, features):
        out = []
        for k, x in enumerate(features):
            x = self.stems[k](x)
            c, r = self.cls_convs[k](x), self.reg_convs[k](x)
            out.append(torch.cat((self.reg_preds[k](r), self.obj_preds[k](r).sigmoid(), self.cls_preds[k](c).sigmoid()), 1))
        return out


SIZES = dict(tiny=(0.33, 0.375), s=(0.33, 0.5), m=(0.67, 0.75), l=(1.0, 1.0), x=(1.33, 1.25))


class Yolox(nn.Module):
    def __init__(self, size):
        super().__init__()
        depth, width = SIZES[size]
        self.backbone, self.head = Pafpn(depth, width), Head(width)

    def forward(self, x):
        return self.head(self.backbone(x))


def load(size, path):
    net = Yolox(size)
    net.load_state_dict(torch.load(path, map_location='cpu', weights_only=True)['model'])
    return net.eval()
