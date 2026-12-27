"""Writes the trained scene network as ONNX file with fixed input size.

usage: export_scene.py scene.pt scene.onnx 640 384 [--size s]
"""
import argparse
import math

import torch

from scene_net import SURFACES, SceneNet
from train_scene import WEIGHT

# The training counts rare surfaces more than they are worth, so the network names them too often. How much of this is
# taken back: 1 = real probabilities; a little less keeps thin poles and far lights, which the map can check again.
HONEST = 0.7


def main():
    p = argparse.ArgumentParser()
    p.add_argument('weights')
    p.add_argument('out')
    p.add_argument('width', type=int)
    p.add_argument('height', type=int)
    p.add_argument('--size', default='s')
    a = p.parse_args()
    net = SceneNet(a.size)
    net.load_state_dict(torch.load(a.weights, map_location='cpu', weights_only=True))
    net.eval()
    with torch.no_grad():
        net.out.bias -= HONEST * torch.tensor([math.log(WEIGHT[s]) for s in SURFACES] * 4)
    torch.onnx.export(net, torch.zeros(1, 3, a.height, a.width), a.out, input_names=['picture'], output_names=['surface', 'range'],
                      opset_version=17, dynamo=False)


if __name__ == '__main__':
    main()
