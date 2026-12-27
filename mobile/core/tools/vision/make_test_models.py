#!/usr/bin/env python3
"""Writes the two small networks that tests/vision/test_detector.cpp loads.

usage: make_test_models.py <tests/vision folder>

blocks.onnx has input and output like a YOLOX network of 96x64, but only reports
colours: a cell is an object as surely as it is red, a car as surely as it is
green and a person as surely as it is blue. Every box is twice as wide and high
as its cell. So a test can paint road users whose place is known exactly.
wrong.onnx has another output size and must be refused.
"""
import os
import sys

import numpy as np
import onnx
from onnx import TensorProto, helper, numpy_helper

WIDTH, HEIGHT, VALUES = 96, 64, 85


def network(values):
    weights, bias = np.zeros((values, 3, 1, 1), np.float32), np.zeros(values, np.float32)
    bias[:2], bias[2:4] = 0.5, np.log(2.0)         # middle of the cell, twice its size
    for value, plane in ((4, 2), (5+2, 1), (5+0, 0)):   # planes: blue, green, red
        weights[value, plane] = 1/255
    constants = [numpy_helper.from_array(weights, 'w'), numpy_helper.from_array(bias, 'b'),
                 numpy_helper.from_array(np.array([1, values, -1], np.int64), 'flat')]
    nodes = []
    for s in (8, 16, 32):
        nodes += [helper.make_node('AveragePool', ['images'], [f'mean{s}'], kernel_shape=[s, s], strides=[s, s]),
                  helper.make_node('Conv', [f'mean{s}', 'w', 'b'], [f'cells{s}']),
                  helper.make_node('Reshape', [f'cells{s}', 'flat'], [f'list{s}'])]
    nodes += [helper.make_node('Concat', ['list8', 'list16', 'list32'], ['all'], axis=2),
              helper.make_node('Transpose', ['all'], ['output'], perm=[0, 2, 1])]
    cells = sum((WIDTH//s)*(HEIGHT//s) for s in (8, 16, 32))
    graph = helper.make_graph(nodes, 'test', [helper.make_tensor_value_info('images', TensorProto.FLOAT, [1, 3, HEIGHT, WIDTH])],
                              [helper.make_tensor_value_info('output', TensorProto.FLOAT, [1, cells, values])], constants)
    model = helper.make_model(graph, opset_imports=[helper.make_opsetid('', 11)])
    model.ir_version = 7
    onnx.checker.check_model(model, full_check=True)
    return model


if __name__ == '__main__':
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    onnx.save(network(VALUES), os.path.join(sys.argv[1], 'blocks.onnx'))
    onnx.save(network(12), os.path.join(sys.argv[1], 'wrong.onnx'))
