"""Prepares the road network (lane lines, road edges, vehicle ahead) for the app.

    python road_net.py driving_vision.onnx road.onnx

Source: openpilot, github.com/commaai/openpilot, tag v0.11.0, selfdrive/modeld/models/driving_vision.onnx
(SHA-256 ee29ee5bce84d1ce23e9ff381280de9b4e4d96d2934cd751740354884e112c66), MIT licence, Copyright (c) 2018, Comma.ai, Inc.
The weights stay as they are. Changed is only how the network is written down:
  - inputs and all calculations with 32-bit floats; the converter stores the weights with 16 bits again,
  - the output of 1576 numbers becomes one output for each part the app reads, the rest is cut off,
  - the length of a vector is written with multiplication, sum and square root, which every chip knows.
Next step: convert.py.
"""
import sys

import numpy as np
import onnx
from onnx import TensorProto, helper, numpy_helper

# Parts of the output in the order of the metadata "output_slices".
PARTS = [('meta', 55), ('desire_pred', 32), ('pose', 12), ('wide_from_device_euler', 6), ('road_transform', 12), ('lane_lines', 528),
         ('lane_lines_prob', 8), ('road_edges', 264), ('lead', 144), ('lead_prob', 3), ('hidden_state', 512)]
USED = ['pose', 'road_transform', 'lane_lines', 'lane_lines_prob', 'road_edges', 'lead', 'lead_prob']


def to_float(model):
    """float16 -> float32, everywhere."""
    def wide(t):
        return numpy_helper.from_array(numpy_helper.to_array(t).astype(np.float32), t.name) if t.data_type == TensorProto.FLOAT16 else t
    graph = model.graph
    tensors = [wide(t) for t in graph.initializer]
    del graph.initializer[:]
    graph.initializer.extend(tensors)
    for n in graph.node:
        for a in n.attribute:
            if a.type == onnx.AttributeProto.TENSOR:
                a.t.CopyFrom(wide(a.t))
            elif n.op_type == 'Cast' and a.name == 'to' and a.i == TensorProto.FLOAT16:
                a.i = TensorProto.FLOAT
    for v in list(graph.input) + list(graph.output):
        v.type.tensor_type.elem_type = TensorProto.FLOAT
    del graph.value_info[:]


def without(graph, kind):
    """Takes out operators that change nothing."""
    for n in [n for n in graph.node if n.op_type == kind]:
        for other in graph.node:
            other.input[:] = [n.input[0] if i == n.output[0] else i for i in other.input]
        graph.node.remove(n)


def separate(graph):
    joined = next(n for n in graph.node if n.output[0] == graph.output[0].name)
    if joined.op_type != 'Concat' or len(joined.input) != len(PARTS):
        raise SystemExit('unknown network: the output is not made of the expected parts')
    names = {old: name for (name, _), old in zip(PARTS, joined.input) if name in USED}
    graph.node.remove(joined)
    for n in graph.node:
        n.input[:] = [names.get(i, i) for i in n.input]
        n.output[:] = [names.get(o, o) for o in n.output]
    del graph.output[:]
    graph.output.extend(helper.make_tensor_value_info(name, TensorProto.FLOAT, [1, size]) for name, size in PARTS if name in USED)


def only_needed(graph):
    needed, keep = {o.name for o in graph.output}, []
    for n in reversed(graph.node):
        if needed & set(n.output):
            keep.append(n)
            needed |= set(n.input)
    del graph.node[:]
    graph.node.extend(reversed(keep))
    used = [t for t in graph.initializer if t.name in needed]
    del graph.initializer[:]
    graph.initializer.extend(used)


def plain_length(graph, size=512):
    """x / max(|x|, small): the chain ReduceL2, Clip, Expand becomes x*x, sum (a matrix of ones), square root."""
    nodes = []
    made = {o: n for n in graph.node for o in n.output}
    for n in graph.node:
        if n.op_type == 'ReduceL2':
            x, y = n.input[0], n.output[0]
            nodes += [helper.make_node('Mul', [x, x], [y + '_square']),
                      helper.make_node('Gemm', [y + '_square', 'ones', 'nothing'], [y + '_sum'], transB=1),
                      helper.make_node('Sqrt', [y + '_sum'], [y])]
        elif n.op_type in ('Clip', 'Expand'):
            continue
        elif n.op_type == 'Div' and n.input[1] in made and made[n.input[1]].op_type == 'Expand':
            length = made[made[made[n.input[1]].input[0]].input[0]].output[0]
            nodes.append(helper.make_node('Div', [n.input[0], length], list(n.output)))
        else:
            nodes.append(n)
    del graph.node[:]
    graph.node.extend(nodes)
    graph.initializer.append(numpy_helper.from_array(np.ones((1, size), np.float32), 'ones'))
    graph.initializer.append(numpy_helper.from_array(np.full(1, 1e-12, np.float32), 'nothing'))


def main(source, target):
    model = onnx.load(source)
    to_float(model)
    without(model.graph, 'Cast')
    separate(model.graph)
    only_needed(model.graph)
    plain_length(model.graph)
    only_needed(model.graph)
    del model.metadata_props[:]
    onnx.checker.check_model(model, full_check=True)
    onnx.save(model, target)


if __name__ == '__main__':
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    main(*sys.argv[1:])
