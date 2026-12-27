#!/usr/bin/env python3
"""Prepares a YOLOX network (ONNX) for the app: another input size and half the file size.

usage: resize_model.py <in.onnx> <out.onnx> <width> <height>

The network slides over its input, so any multiple of 32 works. A size with the
shape of the camera picture wastes no work on padding: 480x352 looks at a 4:3
picture 13 % sharper than 416x416 for the same work.

The weights are stored with 16 bits. ONNX Runtime turns them back into 32 bits once while it
loads the file, so the network computes as before and only the download gets smaller.
"""
import sys

import numpy as np
import onnx


def halve(graph):
    casts = []
    for i in graph.initializer:
        values = onnx.numpy_helper.to_array(i)
        if values.dtype != np.float32 or values.size < 256:
            continue
        name = i.name
        i.CopyFrom(onnx.numpy_helper.from_array(values.astype(np.float16), name + '_half'))
        casts.append(onnx.helper.make_node('Cast', [name + '_half'], [name], name=name + '_cast', to=onnx.TensorProto.FLOAT))
        for old in [v for v in graph.input if v.name == name]:
            graph.input.remove(old)
    nodes = casts + list(graph.node)
    del graph.node[:]
    graph.node.extend(nodes)


def main(source, target, width, height):
    if width % 32 or height % 32 or min(width, height) < 64:
        sys.exit('width and height must be multiples of 32')
    model = onnx.load(source)
    graph = model.graph
    if len(graph.input) != 1 or len(graph.output) != 1:
        sys.exit('expected one input and one output')
    # The only places that may know the old size are reshapes to a fixed number of cells.
    constants = {i.name: onnx.numpy_helper.to_array(i) for i in graph.initializer}
    for node in graph.node:
        if node.op_type == 'Reshape' and constants.get(node.input[1], [None])[-1] != -1:
            sys.exit(f'{node.name} has a fixed size')
    dims = graph.input[0].type.tensor_type.shape.dim
    dims[2].dim_value, dims[3].dim_value = height, width
    cells = sum((width//s)*(height//s) for s in (8, 16, 32))
    graph.output[0].type.tensor_type.shape.dim[1].dim_value = cells
    del graph.value_info[:]
    halve(graph)
    onnx.checker.check_model(model, full_check=True)
    onnx.save(model, target)
    print(f'{target}: {width}x{height}, {cells} cells')


if __name__ == '__main__':
    if len(sys.argv) != 5:
        sys.exit(__doc__)
    main(sys.argv[1], sys.argv[2], int(sys.argv[3]), int(sys.argv[4]))
