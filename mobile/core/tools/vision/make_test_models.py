#!/usr/bin/env python3
"""Writes the two small networks that tests/vision/test_detector.cpp loads.

usage: make_test_models.py <tests/vision folder>

blocks.tflite has input and outputs like a YOLOX network of 96x64, but only reports
colours: a cell is an object as surely as it is red, a car as surely as it is
green and a person as surely as it is blue. Every box is twice as wide and high
as its cell. So a test can paint road users whose place is known exactly.
wrong.tflite knows fewer kinds and must be refused.
"""
import os
import sys

import numpy as np
from onnx import TensorProto, helper, numpy_helper

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../../models/convert'))
from onnx_to_litert import convert

WIDTH, HEIGHT = 96, 64


def network(kinds):
    parts = {'box': 4, 'object': 1, 'kind': kinds}
    weights = {k: np.zeros((n, 3, 1, 1), np.float32) for k, n in parts.items()}
    bias = {k: np.zeros(n, np.float32) for k, n in parts.items()}
    bias['box'][:] = 0.5, 0.5, np.log(2.0), np.log(2.0)       # middle of the cell, twice its size
    for part, value, plane in (('object', 0, 2), ('kind', 2, 1), ('kind', 0, 0)):   # planes: blue, green, red
        weights[part][value, plane] = 1/255
    constants = [numpy_helper.from_array(v[k], f'{n}_{k}') for n, v in (('w', weights), ('b', bias)) for k in parts]
    nodes, outputs = [], []
    for s in (8, 16, 32):
        nodes.append(helper.make_node('AveragePool', ['images'], [f'mean{s}'], kernel_shape=[s, s], strides=[s, s]))
        for part, values in parts.items():
            nodes.append(helper.make_node('Conv', [f'mean{s}', f'w_{part}', f'b_{part}'], [f'{part}{s}']))
            outputs.append(helper.make_tensor_value_info(f'{part}{s}', TensorProto.FLOAT, [1, values, HEIGHT//s, WIDTH//s]))
    graph = helper.make_graph(nodes, 'test', [helper.make_tensor_value_info('images', TensorProto.FLOAT, [1, 3, HEIGHT, WIDTH])],
                              outputs, constants)
    return convert(helper.make_model(graph, opset_imports=[helper.make_opsetid('', 11)]))


if __name__ == '__main__':
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    for name, kinds in (('blocks', 80), ('wrong', 12)):
        with open(os.path.join(sys.argv[1], name + '.tflite'), 'wb') as f:
            f.write(network(kinds))
