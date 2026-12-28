"""Turns an ONNX network into the two files the app uses:

    name.tflite        float, weights with 16 bits: GPU, CPU
    name.int8.tflite   8 bits everywhere: NPU, CPU

    python convert.py network.onnx name.tflite --pictures <folder with pictures of the road> [--rgb]

The pictures only show which sizes the numbers inside the network have; 100 to 200 with day, night, rain and
different roads are enough. Afterwards the script compares both files with ONNX Runtime on pictures it did not use.
"""
import argparse
import copy
from pathlib import Path

import cv2
import numpy as np
import onnx
import onnxruntime
from ai_edge_litert import schema_py_generated as schema
from ai_edge_litert.interpreter import Interpreter
from litert_quantizer import quantizer, recipe

from onnx_to_litert import convert

MOST_LOST = 0.8


def separate_yolox(model):
    """YOLOX glues boxes (up to 20) and scores (0 to 1) of three scales into one list. With 8 bits one list has one
    scale for all its numbers and the scores would be lost, so the parts become outputs of their own:
    box8, object8, kind8, box16, ... Other networks are returned as they are."""
    made = {o: n for n in model.graph.node for o in n.output}

    def before(name, kind):
        node = made.get(name)
        while node is not None and node.op_type in ('Identity', 'Transpose', 'Reshape', 'Flatten'):
            node = made.get(node.input[0])
        return node if node is not None and node.op_type == kind else None

    outputs = [o.name for o in model.graph.output]
    whole = before(outputs[0], 'Concat') if len(outputs) == 1 else None
    scales = [before(i, 'Concat') for i in whole.input] if whole is not None else []
    if len(scales) != 3 or not all(s is not None and len(s.input) == 3 for s in scales):
        return model
    model = onnx.shape_inference.infer_shapes(copy.deepcopy(model))
    names = {}
    for step, scale in zip((8, 16, 32), scales):
        names.update({old: f'{part}{step}' for part, old in zip(('box', 'object', 'kind'), scale.input)})
    shapes = {v.name: v for v in model.graph.value_info}
    for node in model.graph.node:
        node.input[:] = [names.get(i, i) for i in node.input]
        node.output[:] = [names.get(o, o) for o in node.output]
    del model.graph.output[:]
    for old, new in names.items():
        shape = [d.dim_value for d in shapes[old].type.tensor_type.shape.dim]
        model.graph.output.append(onnx.helper.make_tensor_value_info(new, onnx.TensorProto.FLOAT, shape))
    needed, keep = {o.name for o in model.graph.output}, []
    for node in reversed(model.graph.node):
        if needed & set(node.output):
            keep.append(node)
            needed |= set(node.input)
    del model.graph.node[:]
    model.graph.node.extend(reversed(keep))
    return model


def load_pictures(folder, width, height, rgb):
    pictures = []
    for path in sorted(Path(folder).iterdir()):
        p = cv2.imread(str(path))
        if p is None:
            continue
        step = min(p.shape[1] / width, p.shape[0] / height)
        w, h = round(width * step), round(height * step)
        x, y = (p.shape[1] - w) // 2, (p.shape[0] - h) // 2
        p = cv2.resize(p[y:y + h, x:x + w], (width, height), interpolation=cv2.INTER_AREA)
        pictures.append((p[..., ::-1] if rgb else p).astype(np.float32)[None])
    if len(pictures) < 20:
        raise SystemExit(f'{folder}: only {len(pictures)} pictures')
    return pictures


def weights(model):
    """Names of the tensors that are the same for every picture."""
    m = schema.Model.GetRootAs(model, 0)
    g = m.Subgraphs(0)
    tensors = [g.Tensors(i) for i in range(g.TensorsLength())]
    return {t.Name().decode() for t in tensors if m.Buffers(t.Buffer()).DataLength()}


def ranges(model, pictures):
    """Smallest and largest number of every tensor over all pictures, without the weights: given a range, the quantizer
    would use it for all channels of a convolution instead of one per channel. The outermost 0.005 % of a picture do not count:
    without them the steps for all other numbers are finer, and boxes keep their width (tried against the full range
    and against means, see README). A picture itself always spans 0 to 255."""
    net = Interpreter(model_content=model, num_threads=2, experimental_preserve_all_tensors=True)
    net.allocate_tensors()
    pictured = net.get_input_details()[0]
    low, high, shape, fixed = {}, {}, {}, weights(model)
    for p in pictures:
        net.set_tensor(pictured['index'], p)
        net.invoke()
        for t in net.get_tensor_details():
            if t['dtype'] != np.float32 or not t['name'] or t['name'] in fixed:
                continue
            try:
                v = net.get_tensor(t['index'])
            except ValueError:                     # inside a fused operator
                continue
            few = v.size < 5000
            shape[t['name']] = (1,) * v.ndim
            low[t['name']] = min(low.get(t['name'], 0), v.min() if few else np.percentile(v, 0.005))
            high[t['name']] = max(high.get(t['name'], 0), v.max() if few else np.percentile(v, 99.995))
    low[pictured['name']], high[pictured['name']] = 0, 255
    return {k: {'min': np.full(shape[k], low[k], np.float32), 'max': np.full(shape[k], high[k], np.float32)} for k in low}


def to_bytes(model, pictures):
    q = quantizer.Quantizer(bytes(model), recipe.static_wi8_ai8())
    return bytes(q.quantize(ranges(model, pictures)).quantized_model)


class Lite:
    """A .tflite file with float inputs and outputs, channels first like ONNX."""

    def __init__(self, content):
        self.net = Interpreter(model_content=content, num_threads=2)
        self.net.allocate_tensors()
        self.signature = self.net.get_signature_runner('serving_default')
        self.into, self.out = self.signature.get_input_details(), self.signature.get_output_details()

    def __call__(self, picture):
        (name, d), = self.into.items()
        scale, zero = d['quantization']
        x = np.clip(np.round(picture / scale + zero), -128, 127).astype(np.int8) if scale else picture
        result = {}
        for k, v in self.signature(**{name: x}).items():
            scale, zero = self.out[k]['quantization']
            v = (v.astype(np.float32) - zero) * scale if scale else v
            result[k] = np.moveaxis(v, -1, 1) if v.ndim > 2 else v
        return result


def compare(model, files, pictures):
    """Prints the root of the mean square difference to ONNX Runtime per output, next to the spread of the numbers.
    Returns the largest share of the spread for each file."""
    s = onnxruntime.InferenceSession(model.SerializeToString(), providers=['CPUExecutionProvider'])
    names = [o.name for o in s.get_outputs()]
    nets = {k: Lite(v) for k, v in files.items()}
    square = {k: dict.fromkeys(names, 0.0) for k in files}
    spread = {n: [] for n in names}
    for p in pictures:
        right = dict(zip(names, s.run(None, {s.get_inputs()[0].name: p.transpose(0, 3, 1, 2)})))
        for n in names:
            spread[n].append(right[n].std())
        for k, net in nets.items():
            for n, v in net(p).items():
                square[k][n] += float(np.mean((v - right[n]) ** 2)) / len(pictures)
    print(f'{"output":>12} {"spread":>9} ' + ' '.join(f'{k:>9}' for k in files))
    for n in names:
        print(f'{n:>12} {np.mean(spread[n]):9.4f} ' + ' '.join(f'{square[k][n] ** 0.5:9.5f}' for k in files))
    return {k: max(square[k][n] ** 0.5 / np.mean(spread[n]) for n in names) for k in files}


def main():
    a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    a.add_argument('network')
    a.add_argument('output')
    a.add_argument('--pictures', help='without it only the float file is written')
    a.add_argument('--rgb', action='store_true', help='the network wants red first; YOLOX wants blue first')
    a = a.parse_args()
    output = Path(a.output)
    if output.suffix != '.tflite':
        raise SystemExit('the output must end with .tflite')
    model = separate_yolox(onnx.load(a.network))
    model.ir_version = min(model.ir_version, 10)
    files = {'float': convert(model)}
    output.write_bytes(files['float'])
    print(f'{output}: {len(files["float"]) / 1e6:.2f} MB')
    if not a.pictures:
        return
    height, width = (d.dim_value for d in model.graph.input[0].type.tensor_type.shape.dim[2:])
    pictures = load_pictures(a.pictures, width, height, a.rgb)
    check, teach = pictures[::5], [p for i, p in enumerate(pictures) if i % 5]
    files['8 bit'] = to_bytes(convert(model, half=False), teach)
    lost = compare(model, files, check)
    if lost['float'] > 0.01:
        raise SystemExit('the float file gives other numbers than the network')
    # Networks made of depthwise convolutions often do not survive 8 bits: YOLOX nano loses everything.
    if lost['8 bit'] > MOST_LOST:
        raise SystemExit(f'8 bits lose {100 * lost["8 bit"]:.0f} % of the numbers: no file written')
    output.with_suffix('.int8.tflite').write_bytes(files['8 bit'])
    print(f'{output.with_suffix(".int8.tflite")}: {len(files["8 bit"]) / 1e6:.2f} MB')


if __name__ == '__main__':
    main()
