#!/usr/bin/env python3
"""Writes the small networks that tests/offroad/test_ground_reader.cpp loads.

usage: make_ground_models.py <tests/offroad folder>

ground.tflite has input and outputs like the network of models/ground, 96x64, but only tells colours: what is brighter in red is
nearer, and a red place is hard, a green one slow, a blue one sky, a black one easy. So a test can paint ground that is known exactly.
depth_only.tflite and kinds_only.tflite have one of both outputs. wrong_kinds.tflite knows fewer kinds and wrong_names.tflite gives
its outputs other names: both must be refused.
"""
import os
import sys

import numpy as np
from onnx import TensorProto, helper, numpy_helper

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../../models/convert'))
from onnx_to_litert import convert

WIDTH, HEIGHT = 96, 64
EASY, SLOW, SOFT, PLANTS, HARD, SKY, COUNT = range(7)


def network(depth='depth', ground='ground', kinds=COUNT):
    nodes, outputs, constants = [], [], []

    def layer(name, cell, weights, bias):
        constants.extend([numpy_helper.from_array(weights, f'w_{name}'), numpy_helper.from_array(bias, f'b_{name}')])
        nodes.append(helper.make_node('AveragePool', ['images'], [f'mean_{name}'], kernel_shape=[cell, cell], strides=[cell, cell]))
        nodes.append(helper.make_node('Conv', [f'mean_{name}', f'w_{name}', f'b_{name}'], [name]))
        outputs.append(helper.make_tensor_value_info(name, TensorProto.FLOAT, [1, len(bias), HEIGHT//cell, WIDTH//cell]))

    if depth:
        layer(depth, 2, np.array([2, 0, 0], np.float32).reshape(1, 3, 1, 1), np.array([0.5], np.float32))
    if ground:
        weights, bias = np.zeros((kinds, 3, 1, 1), np.float32), np.full(kinds, -4, np.float32)
        bias[EASY] = 2
        for kind, plane in ((HARD, 0), (SLOW, 1), (SKY, 2)):
            if kind < kinds:
                weights[kind, plane] = 10
        layer(ground, 8, weights, bias)
    graph = helper.make_graph(nodes, 'test', [helper.make_tensor_value_info('images', TensorProto.FLOAT, [1, 3, HEIGHT, WIDTH])], outputs, constants)
    return convert(helper.make_model(graph, opset_imports=[helper.make_opsetid('', 11)]))


if __name__ == '__main__':
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    for name, parts in (('ground', {}), ('depth_only', {'ground': None}), ('kinds_only', {'depth': None}), ('wrong_kinds', {'kinds': 5}),
                        ('wrong_names', {'depth': 'far', 'ground': 'kind'})):
        with open(os.path.join(sys.argv[1], name + '.tflite'), 'wb') as f:
            f.write(network(**parts))
