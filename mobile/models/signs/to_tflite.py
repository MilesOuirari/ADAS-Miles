"""Writes the networks of the sign reader for the app: signs.onnx of nets.py in three parts of fixed size.

usage: to_tflite.py signs.onnx <folder>

signs.tflite finds round signs and town signs in a window of 1280 x 416 pixels, signs_read.tflite reads one round
sign and the plate below it, signs_board.tflite reads one town sign. Chips other than the CPU want sizes that never
change, so `core/src/signs/sign_net.cpp` moves the window over the picture. Needs the packages of ../convert.
"""
import sys
from pathlib import Path

import numpy as np
import onnx
import onnxruntime
from ai_edge_litert.interpreter import Interpreter
from onnx.utils import Extractor

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / 'convert'))
from onnx_to_litert import convert  # noqa: E402

# Sizes as in sign_net.cpp.
PARTS = {'signs': ({'picture': (1, 3, 416, 1280)}, ['spots', 'board_spots']),
         'signs_read': ({'sign': (1, 3, 40, 40), 'plate': (1, 3, 48, 64)}, ['sign_class', 'plate_class', 'sign_fit']),
         'signs_board': ({'board': (1, 3, 48, 64)}, ['board_class', 'board_fit'])}


def part(model, inputs, outputs):
    """The part of the network between these inputs, given with their sizes, and outputs."""
    p = Extractor(model).extract_model(list(inputs), outputs)
    for v in p.graph.input:
        del v.type.tensor_type.shape.dim[:]
        for size in inputs[v.name]:
            v.type.tensor_type.shape.dim.add().dim_value = size
    for v in p.graph.output:
        v.type.tensor_type.ClearField('shape')
    del p.graph.value_info[:]
    p.ir_version = min(p.ir_version, 10)
    return onnx.shape_inference.infer_shapes(p, strict_mode=True)


def difference(model, content):
    """Largest difference to ONNX Runtime on pictures of noise with edges."""
    right = onnxruntime.InferenceSession(model.SerializeToString(), providers=['CPUExecutionProvider'])
    run = Interpreter(model_content=content, num_threads=1).get_signature_runner('serving_default')
    dice, worst = np.random.default_rng(1), {}
    for _ in range(20):
        given = {}
        for i in right.get_inputs():
            n, c, h, w = i.shape
            coarse = dice.integers(0, 256, (n, c, h // 8, w // 8)).repeat(8, 2).repeat(8, 3)
            given[i.name] = np.clip(coarse + dice.normal(0, 10, (n, c, h, w)), 0, 255).astype(np.float32)
        ours = run(**{k: v.transpose(0, 2, 3, 1) for k, v in given.items()})
        for o, v in zip(right.get_outputs(), right.run(None, given)):
            mine = ours[o.name] if v.ndim == 2 else ours[o.name].transpose(0, 3, 1, 2)
            worst[o.name] = max(worst.get(o.name, 0), float(np.abs(mine - v).max()))
    return worst


def main():
    model, folder = onnx.load(sys.argv[1]), Path(sys.argv[2])
    for name, (inputs, outputs) in PARTS.items():
        net = part(model, inputs, outputs)
        content = convert(net)
        (folder / f'{name}.tflite').write_bytes(content)
        print(name, len(content), 'bytes, largest differences:', difference(net, content))


if __name__ == '__main__':
    main()
