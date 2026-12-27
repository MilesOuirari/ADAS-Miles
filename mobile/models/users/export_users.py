"""Writes the users network as ONNX file with fixed input size. Without trained weights: --new (for a test of the converter).

usage: export_users.py users.pt users.onnx 480 352 [--size s] [--weights yolox_s.pth --new]
"""
import argparse

import torch

from users_net import OUTPUTS, UsersNet


class ForUse(torch.nn.Module):
    """The same network, but the published part only works out the kinds that are needed."""

    def __init__(self, net):
        super().__init__()
        self.net, head = net, net.base.head
        self.stem, self.dark2 = net.base.backbone.backbone.stem, net.base.backbone.backbone.dark2
        self.kinds = torch.nn.ModuleList()
        for old in head.cls_preds:
            new = torch.nn.Conv2d(old.in_channels, len(net.kinds), 1)
            new.weight.data, new.bias.data = old.weight.data[net.kinds].clone(), old.bias.data[net.kinds].clone()
            self.kinds.append(new)

    def forward(self, x):
        d2, fields = self.net.features(x)
        head, box, score = self.net.base.head, [], []
        for k, f in enumerate(fields):
            f = head.stems[k](f)
            r = head.reg_convs[k](f)
            box.append(head.reg_preds[k](r))
            score.append(torch.cat((head.obj_preds[k](r), self.kinds[k](head.cls_convs[k](f))), 1))
        facing, light_box, light_score = self.net.added(d2, fields)
        return (*box, *score, *facing, light_box, light_score)


def main():
    p = argparse.ArgumentParser()
    p.add_argument('trained')
    p.add_argument('out')
    p.add_argument('width', type=int)
    p.add_argument('height', type=int)
    p.add_argument('--size', default='s')
    p.add_argument('--weights')
    p.add_argument('--new', action='store_true')
    a = p.parse_args()
    net = UsersNet(a.size)
    if a.new:
        net.base.load_state_dict(torch.load(a.weights, map_location='cpu', weights_only=True)['model'])
    else:
        net.load_state_dict(torch.load(a.trained, map_location='cpu', weights_only=True))
    net.eval()
    torch.onnx.export(ForUse(net).eval(), torch.zeros(1, 3, a.height, a.width), a.out, input_names=['picture'],
                      output_names=list(OUTPUTS), opset_version=17, dynamo=False)


if __name__ == '__main__':
    main()
