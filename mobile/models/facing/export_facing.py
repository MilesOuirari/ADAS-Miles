"""Writes the trained facing network as ONNX file; the app gives it one road user at a time.

usage: export_facing.py facing.pt facing.onnx
"""
import sys

import torch

from facing_net import SIDE, FacingNet


class AsMap(torch.nn.Module):
    """[1, 19, 1, 1] instead of a list: stays a plain convolution network."""

    def __init__(self, net):
        super().__init__()
        self.net = net

    def forward(self, x):
        b, n = self.net.backbone, self.net
        d4 = b.dark4(b.dark3(b.dark2(b.stem(x))))
        y = torch.cat((n.from4(d4), n.from5(b.dark5(d4))), 1)
        return n.out(n.act(n.whole(y)))


def main():
    net = FacingNet()
    net.load_state_dict(torch.load(sys.argv[1], map_location='cpu', weights_only=True))
    torch.onnx.export(AsMap(net).eval(), torch.zeros(1, 3, SIDE, SIDE), sys.argv[2], input_names=['picture'],
                      output_names=['facing'], opset_version=17, dynamo=False)


if __name__ == '__main__':
    main()
