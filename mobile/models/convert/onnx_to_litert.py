"""ONNX to LiteRT (.tflite) for networks that look at pictures.

Only operators that GPUs and NPUs run without help from the CPU are accepted, see `HANDLERS`; everything
else is refused by name. A network that wanders between the chips is slower than on the CPU alone.

Layout: ONNX stores pictures channels first, phones want channels last. Every value remembers how its
axes were turned (`Value.perm`), so a transpose costs nothing until somebody needs the original order.
Outputs stay channels last; their order is written into the file (metadata "axes"), and the app turns them back.
"""
import json

import flatbuffers
import numpy as np
import onnx
from ai_edge_litert import schema_py_generated as fb
from onnx import numpy_helper
from onnx.reference import ReferenceEvaluator

OP, OPT = fb.BuiltinOperator, fb.BuiltinOptions
NONE, RELU, RELU6 = fb.ActivationFunctionType.NONE, fb.ActivationFunctionType.RELU, fb.ActivationFunctionType.RELU6
SAME, VALID = fb.Padding.SAME, fb.Padding.VALID
LAST = {4: (0, 2, 3, 1), 3: (0, 2, 1)}
TYPES = {np.dtype(np.float32): fb.TensorType.FLOAT32, np.dtype(np.float16): fb.TensorType.FLOAT16,
         np.dtype(np.int32): fb.TensorType.INT32}


class Refused(Exception):
    """The network uses something that does not run on every chip."""


class Value:
    """A tensor of the new file: axis i of it is axis perm[i] of the ONNX tensor."""

    def __init__(self, tensor, shape, perm):
        self.tensor, self.shape, self.perm = tensor, tuple(shape), tuple(perm)

    def axis(self, onnx_axis):
        return self.perm.index(onnx_axis % len(self.perm))


def identity(n):
    return tuple(range(n))


class Converter:
    def __init__(self, model, half=True):
        self.half = half
        self.model = onnx.shape_inference.infer_shapes(model, strict_mode=True, data_prop=True)
        self.graph = self.model.graph
        self.constants = {i.name: numpy_helper.to_array(i) for i in self.graph.initializer}
        self.values, self.fused = {}, {}
        self.tensors, self.buffers, self.operators, self.codes = [], [fb.BufferT()], [], []
        self.stored = {}
        self.shapes = {}
        for v in list(self.graph.value_info) + list(self.graph.output) + list(self.graph.input):
            self.shapes[v.name] = [d.dim_value for d in v.type.tensor_type.shape.dim]
        self.fold_constants()
        self.users = {}
        for n in self.nodes:
            for i in n.input:
                self.users.setdefault(i, []).append(n)
        self.results = {o.name for o in self.graph.output}
        self.nodes_done = set()
        self.focus = find_focus(self)

    # ---- preparation

    def fold_constants(self):
        self.nodes = []
        for n in self.graph.node:
            if all(i in self.constants or not i for i in n.input):
                feeds = {i: self.constants[i] for i in n.input if i}
                one = onnx.helper.make_graph([n], 'one', [onnx.helper.make_tensor_value_info(k, onnx.helper.np_dtype_to_tensor_dtype(v.dtype), v.shape)
                                                          for k, v in feeds.items()],
                                             [onnx.helper.make_empty_tensor_value_info(o) for o in n.output])
                got = ReferenceEvaluator(onnx.helper.make_model(one, opset_imports=self.model.opset_import)).run(None, feeds)
                self.constants.update(zip(n.output, got))
            elif n.op_type in ('Identity', 'Dropout'):
                self.fused[n.output[0]] = n.input[0]
            else:
                self.nodes.append(n)

    def source(self, name):
        while name in self.fused:
            name = self.fused[name]
        return name

    def only_user(self, name):
        """The node that alone uses this value, or None."""
        u = self.users.get(name, [])
        return u[0] if len(u) == 1 and name not in self.results else None

    # ---- writing

    def buffer(self, data):
        b = fb.BufferT()
        b.data = np.frombuffer(data, np.uint8)
        self.buffers.append(b)
        return len(self.buffers) - 1

    def tensor(self, name, shape, dtype=fb.TensorType.FLOAT32, buffer=0):
        t = fb.TensorT()
        t.name, t.shape, t.type, t.buffer = name, [int(s) for s in shape], dtype, buffer
        self.tensors.append(t)
        return len(self.tensors) - 1

    def constant(self, name, data):
        """Large float arrays are stored with 16 bits; every chip unpacks them once while loading."""
        data = np.ascontiguousarray(data)
        key = (data.dtype.str, data.shape, data.tobytes())
        if key in self.stored:
            return self.stored[key]
        if self.half and data.dtype == np.float32 and data.size >= 128:
            packed = data.astype(np.float16)
            if not np.isfinite(packed).all():
                raise Refused(f'{name}: weights too large for 16 bits')
            at = self.tensor(name + '_half', data.shape, fb.TensorType.FLOAT16, self.buffer(packed.tobytes()))
            out = self.tensor(name, data.shape)
            self.emit(OP.DEQUANTIZE, [at], [out], OPT.DequantizeOptions, fb.DequantizeOptionsT())
        else:
            out = self.tensor(name, data.shape, TYPES[data.dtype], self.buffer(data.tobytes()))
        self.stored[key] = out
        return out

    def ints(self, name, numbers):
        return self.constant(name, np.asarray(numbers, np.int32))

    def emit(self, op, inputs, outputs, kind=OPT.NONE, options=None):
        version = {OP.CONV_2D: 1, OP.DEQUANTIZE: 3 if self.tensors[inputs[0]].type == fb.TensorType.FLOAT16 else 1,
                   OP.RESIZE_NEAREST_NEIGHBOR: 3 if options and getattr(options, 'halfPixelCenters', False) else 1,
                   OP.RESIZE_BILINEAR: 3 if options and getattr(options, 'halfPixelCenters', False) else 1}.get(op, 1)
        if (op, version) not in self.codes:
            self.codes.append((op, version))
        o = fb.OperatorT()
        o.opcodeIndex, o.inputs, o.outputs = self.codes.index((op, version)), list(inputs), list(outputs)
        o.builtinOptionsType, o.builtinOptions = kind, options
        self.operators.append(o)

    def result(self, name, shape, perm):
        """New tensor for an ONNX value; `shape` in the order of the new file."""
        v = Value(self.tensor(name, shape), shape, perm)
        self.values[name] = v
        return v

    def value(self, name, perm=None):
        """The tensor of an ONNX value, turned if `perm` is asked for and it is not stored like that."""
        name = self.source(name)
        v = self.values[name]
        if perm is None or v.perm == tuple(perm):
            return v
        turn = [v.perm.index(p) for p in perm]
        out = Value(self.tensor(name + '_turned', [v.shape[t] for t in turn]), [v.shape[t] for t in turn], perm)
        self.emit(OP.TRANSPOSE, [v.tensor, self.ints(name + '_order', turn)], [out.tensor], OPT.TransposeOptions, fb.TransposeOptionsT())
        return out

    def activation(self, name):
        """Joins a following ReLU into the operator. Returns the function and the name of the final value."""
        n = self.only_user(name)
        if n is not None and n.op_type == 'Relu':
            self.nodes_done.add(id(n))
            return RELU, n.output[0]
        if n is not None and n.op_type == 'Clip' and self.limits(n) == (0, 6):
            self.nodes_done.add(id(n))
            return RELU6, n.output[0]
        return NONE, name

    def limits(self, n):
        a = attributes(n)
        low = self.constants[n.input[1]] if len(n.input) > 1 and n.input[1] else a.get('min', -np.inf)
        high = self.constants[n.input[2]] if len(n.input) > 2 and n.input[2] else a.get('max', np.inf)
        return float(low), float(high)

    # ---- the whole file

    def convert(self):
        inputs = [i for i in self.graph.input if i.name not in self.constants]
        for i in inputs:
            shape = self.shapes[i.name]
            if not all(shape):
                raise Refused(f'input {i.name} has no fixed size: {shape}')
            perm = LAST.get(len(shape), identity(len(shape))) if len(shape) == 4 else identity(len(shape))
            self.result(i.name, [shape[p] for p in perm], perm)
        for n in self.nodes:
            if id(n) in self.nodes_done:
                continue
            if n.op_type not in HANDLERS:
                raise Refused(f'{n.op_type} ({n.name}) does not run on every chip')
            HANDLERS[n.op_type](self, n)
        return self.write(inputs)

    def write(self, inputs):
        graph = fb.SubGraphT()
        graph.name = 'main'
        graph.tensors, graph.operators = self.tensors, self.operators
        signature = fb.SignatureDefT()
        signature.signatureKey, signature.subgraphIndex, signature.inputs, signature.outputs = 'serving_default', 0, [], []
        graph.inputs, graph.outputs, axes = [], [], {}
        for names, indices, maps in ((inputs, graph.inputs, signature.inputs), (self.graph.output, graph.outputs, signature.outputs)):
            for v in names:
                got = self.value(v.name)
                self.tensors[got.tensor].name = v.name
                axes[v.name] = got.perm
                indices.append(got.tensor)
                m = fb.TensorMapT()
                m.name, m.tensorIndex = v.name, got.tensor
                maps.append(m)
        model = fb.ModelT()
        model.version, model.description, model.subgraphs, model.signatureDefs = 3, 'miles', [graph], [signature]
        model.operatorCodes = []
        for op, version in self.codes:
            c = fb.OperatorCodeT()
            c.builtinCode, c.deprecatedBuiltinCode, c.version = op, min(op, 127), version
            model.operatorCodes.append(c)
        note = fb.MetadataT()
        note.name, note.buffer = 'axes', self.buffer(json.dumps(axes).encode())
        model.metadata, model.buffers = [note], self.buffers
        b = flatbuffers.Builder(1 << 20)
        b.Finish(model.Pack(b), b'TFL3')
        return bytes(b.Output())


def attributes(n):
    return {a.name: onnx.helper.get_attribute_value(a) for a in n.attribute}


# ---- operators

def spatial(n, a, size):
    """Padding, strides and dilation as (top, left, bottom, right), (y, x), (y, x)."""
    if a.get('auto_pad', b'NOTSET') not in (b'NOTSET', b'VALID'):
        raise Refused(f'{n.name}: automatic padding, export with fixed numbers')
    if a.get('ceil_mode', 0):
        raise Refused(f'{n.name}: ceil_mode')
    return a.get('pads', [0, 0, 0, 0]), a.get('strides', [1, 1]), a.get('dilations', [1, 1])


def padding(c, x, name, kernel, pads, strides, dilations):
    """TFLite knows only "same" and "valid"; anything else becomes an operator of its own in front."""
    fits = True
    for i in range(2):
        size, reach = x.shape[1 + i], (kernel[i] - 1) * dilations[i] + 1
        need = max((-(-size // strides[i]) - 1) * strides[i] + reach - size, 0)
        fits = fits and (pads[i], pads[i + 2]) == (need // 2, need - need // 2)
    if not any(pads):
        return x, VALID
    if fits:
        return x, SAME
    grown = [x.shape[0], x.shape[1] + pads[0] + pads[2], x.shape[2] + pads[1] + pads[3], x.shape[3]]
    out = Value(c.tensor(name + '_padded', grown), grown, x.perm)
    c.emit(OP.PAD, [x.tensor, c.ints(name + '_pads', [[0, 0], [pads[0], pads[2]], [pads[1], pads[3]], [0, 0]])], [out.tensor],
           OPT.PadOptions, fb.PadOptionsT())
    return out, VALID


def convolution(c, n):
    a = attributes(n)
    w = c.constants[n.input[1]]
    bias = c.constants[n.input[2]] if len(n.input) > 2 else np.zeros(w.shape[0], np.float32)
    groups, name = a.get('group', 1), n.output[0]
    pads, strides, dilations = spatial(n, a, w.shape[2:])
    after = c.only_user(name)
    if after is not None and after.op_type == 'BatchNormalization':
        scale, shift, mean, var = (c.constants[i] for i in after.input[1:5])
        k = scale / np.sqrt(var + attributes(after).get('epsilon', 1e-5))
        w, bias = w * k[:, None, None, None], shift + (bias - mean) * k
        c.nodes_done.add(id(after))
        name = after.output[0]
    focus = c.focus.get(n.input[0])
    if focus:
        x, w, strides, pads = focus_convolution(c, focus, w, pads, strides, dilations)
    else:
        x = c.value(n.input[0], LAST[4])
    act, name = c.activation(name)
    out_shape = c.shapes[name]
    x, pad = padding(c, x, name, w.shape[2:], pads, strides, dilations)
    if groups == 1:
        w, op, kind, o = w.transpose(0, 2, 3, 1), OP.CONV_2D, OPT.Conv2DOptions, fb.Conv2DOptionsT()
    elif groups == x.shape[3] and w.shape[0] % groups == 0:
        w, op, kind, o = w.transpose(1, 2, 3, 0), OP.DEPTHWISE_CONV_2D, OPT.DepthwiseConv2DOptions, fb.DepthwiseConv2DOptionsT()
        o.depthMultiplier = w.shape[3] // groups
    else:
        raise Refused(f'{n.name}: {groups} groups')
    o.padding, o.strideH, o.strideW, o.fusedActivationFunction = pad, strides[0], strides[1], act
    o.dilationHFactor, o.dilationWFactor = dilations
    y = c.result(name, [out_shape[p] for p in LAST[4]], LAST[4])
    c.emit(op, [x.tensor, c.constant(name + '_w', w.astype(np.float32)), c.constant(name + '_b', bias.astype(np.float32))], [y.tensor], kind, o)


def focus_convolution(c, focus, w, pads, strides, dilations):
    """YOLOX sorts the picture into every second pixel first. The next convolution does the same with a twice as large step."""
    source, order = focus
    if pads != [1, 1, 1, 1] or list(strides) != [1, 1] or list(dilations) != [1, 1] or w.shape[2:] != (3, 3):
        raise Refused('the convolution after the pixel sorting has an unusual shape')
    x = c.value(source, LAST[4])
    channels = x.shape[3]
    big = np.zeros((w.shape[0], channels, 6, 6), w.dtype)
    for k, (dy, dx) in enumerate(order):
        big[:, :, dy::2, dx::2] = w[:, k * channels:(k + 1) * channels]
    return x, big, [2, 2], [2, 2, 2, 2]


def find_focus(c):
    """Slices x[:, :, dy::2, dx::2] that are joined along the channels, as at the input of YOLOX."""
    joined, steps = {}, {}
    for n in c.nodes:
        if n.op_type == 'Slice' and all(i in c.constants for i in n.input[1:]) and len(n.input) == 5:
            begin, axes, step = (c.constants[n.input[i]].tolist() for i in (1, 3, 4))
            if step == [2] * len(step) and set(axes) <= {2, 3} and all(b in (0, 1) for b in begin):
                root, off = steps.get(n.input[0], (n.input[0], {}))[:2]
                steps[n.output[0]] = (root, {**off, **dict(zip(axes, begin))}, steps.get(n.input[0], (0, 0, []))[2] + [n])
        elif n.op_type == 'Concat' and attributes(n)['axis'] == 1 and len(n.input) == 4 and all(i in steps for i in n.input):
            found = [steps[i] for i in n.input]
            if len({f[0] for f in found}) == 1 and all(set(f[1]) == {2, 3} for f in found) and c.only_user(n.output[0]) is not None:
                joined[n.output[0]] = (found[0][0], [(f[1][2], f[1][3]) for f in found])
                c.nodes_done.update({id(n)} | {id(s) for f in found for s in f[2]})
    return joined


def transposed(c, n):
    a = attributes(n)
    x, w = c.value(n.input[0], LAST[4]), c.constants[n.input[1]]
    k, s, p = list(w.shape[2:]), a.get('strides', [1, 1]), a.get('pads', [0, 0, 0, 0])
    if a.get('group', 1) != 1 or any(a.get('output_padding', [0, 0])) or s != [2, 2] or (k, p) not in (([2, 2], [0] * 4), ([4, 4], [1] * 4)):
        raise Refused(f'{n.name}: only kernel 2 without and kernel 4 with padding 1, step 2, one group')
    o = fb.TransposeConvOptionsT()
    o.padding, o.strideH, o.strideW = VALID if k == [2, 2] else SAME, 2, 2
    shape = [c.shapes[n.output[0]][q] for q in LAST[4]]
    bias = c.constants[n.input[2]] if len(n.input) > 2 else np.zeros(w.shape[1], np.float32)
    y = c.result(n.output[0], shape, LAST[4])
    c.emit(OP.TRANSPOSE_CONV, [c.ints(n.output[0] + '_size', shape), c.constant(n.output[0] + '_w', w.transpose(1, 2, 3, 0).astype(np.float32)),
                               x.tensor, c.constant(n.output[0] + '_b', bias.astype(np.float32))], [y.tensor], OPT.TransposeConvOptions, o)


def simple(op, kind=OPT.NONE, options=None):
    def handler(c, n):
        x = c.value(n.input[0])
        y = c.result(n.output[0], x.shape, x.perm)
        c.emit(op, [x.tensor], [y.tensor], kind, options() if options else None)
    return handler


def gelu(c, n):
    x = c.value(n.input[0])
    o = fb.GeluOptionsT()
    o.approximate = attributes(n).get('approximate', b'none') == b'tanh'
    y = c.result(n.output[0], x.shape, x.perm)
    c.emit(OP.GELU, [x.tensor], [y.tensor], OPT.GeluOptions, o)


def pair(op, kind, options):
    def handler(c, n):
        variable = [i for i in n.input if c.source(i) not in c.constants]
        x = c.value(variable[0])
        inputs = []
        for i in n.input:
            i = c.source(i)
            if i in c.constants:
                k = np.asarray(c.constants[i], np.float32)
                k = k.reshape((1,) * (len(x.perm) - k.ndim) + k.shape).transpose(x.perm)
                inputs.append(c.constant(i, k.reshape(()) if k.size == 1 else k))
            else:
                v = c.value(i, x.perm)
                if v.shape != x.shape and 1 not in v.shape + x.shape:
                    raise Refused(f'{n.name}: maps of different size')
                inputs.append(v.tensor)
        act, name = c.activation(n.output[0])
        o = options()
        o.fusedActivationFunction = act
        shape = c.shapes[name]
        y = c.result(name, [shape[p] for p in x.perm], x.perm)
        c.emit(op, inputs, [y.tensor], kind, o)
    return handler


def square(c, n):
    if float(c.constants[n.input[1]]) != 2:
        raise Refused(f'{n.name}: only squares')
    x = c.value(n.input[0])
    y = c.result(n.output[0], x.shape, x.perm)
    c.emit(OP.MUL, [x.tensor, x.tensor], [y.tensor], OPT.MulOptions, fb.MulOptionsT())


def clip(c, n):
    limits = c.limits(n)
    kinds = {(0, 6): OP.RELU6, (0, np.inf): OP.RELU}
    if limits not in kinds:
        raise Refused(f'{n.name}: limits {limits}')
    simple(kinds[limits])(c, n)


def concat(c, n):
    first = c.value(n.input[0])
    inputs = [c.value(i, first.perm) for i in n.input]
    o = fb.ConcatenationOptionsT()
    o.axis = first.axis(attributes(n)['axis'])
    shape = list(first.shape)
    shape[o.axis] = sum(v.shape[o.axis] for v in inputs)
    y = c.result(n.output[0], shape, first.perm)
    c.emit(OP.CONCATENATION, [v.tensor for v in inputs], [y.tensor], OPT.ConcatenationOptions, o)


def pool(op):
    def handler(c, n):
        a = attributes(n)
        x = c.value(n.input[0], LAST[4])
        kernel = a['kernel_shape']
        pads, strides, dilations = spatial(n, a, kernel)
        if a.get('count_include_pad', 0) and any(pads) or dilations != [1, 1]:
            raise Refused(f'{n.name}: padding counts, or holes in the window')
        same, pad = padding(c, x, n.output[0], kernel, pads, strides, dilations)
        if same is not x:
            raise Refused(f'{n.name}: this padding is not possible')
        o = fb.Pool2DOptionsT()
        o.padding, (o.strideH, o.strideW), (o.filterHeight, o.filterWidth) = pad, strides, kernel
        y = c.result(n.output[0], [c.shapes[n.output[0]][p] for p in LAST[4]], LAST[4])
        c.emit(op, [x.tensor], [y.tensor], OPT.Pool2DOptions, o)
    return handler


def mean(c, n):
    a = attributes(n)
    x = c.value(n.input[0])
    axes = [2, 3] if n.op_type == 'GlobalAveragePool' else a.get('axes') or c.constants[n.input[1]].tolist()
    if not a.get('keepdims', 1):
        raise Refused(f'{n.name}: keep the dimensions')
    inside = sorted(x.axis(k) for k in axes)
    o = fb.ReducerOptionsT()
    o.keepDims = True
    y = c.result(n.output[0], [1 if i in inside else s for i, s in enumerate(x.shape)], x.perm)
    c.emit(OP.MEAN, [x.tensor, c.ints(n.output[0] + '_axes', inside)], [y.tensor], OPT.ReducerOptions, o)


def resize(c, n):
    a = attributes(n)
    x = c.value(n.input[0], LAST[4])
    shape = [c.shapes[n.output[0]][p] for p in LAST[4]]
    factor = (shape[1] / x.shape[1], shape[2] / x.shape[2])
    way = a.get('coordinate_transformation_mode', b'half_pixel')
    mode = a.get('mode', b'nearest')
    if factor[0] != factor[1] or factor[0] not in (2, 4) or mode not in (b'nearest', b'linear'):
        raise Refused(f'{n.name}: {mode.decode()} by {factor}, only 2 or 4 times, nearest or linear')
    size = c.ints(n.output[0] + '_size', shape[1:3])
    y = c.result(n.output[0], shape, LAST[4])
    if mode == b'nearest':
        # For whole factors every way of counting picks the same pixel, except rounding up.
        if a.get('nearest_mode', b'round_prefer_floor') == b'ceil' or way == b'align_corners':
            raise Refused(f'{n.name}: rounding')
        c.emit(OP.RESIZE_NEAREST_NEIGHBOR, [x.tensor, size], [y.tensor], OPT.ResizeNearestNeighborOptions, fb.ResizeNearestNeighborOptionsT())
        return
    o = fb.ResizeBilinearOptionsT()
    if way not in (b'half_pixel', b'pytorch_half_pixel', b'asymmetric'):
        raise Refused(f'{n.name}: {way.decode()}')
    o.halfPixelCenters = way != b'asymmetric'
    c.emit(OP.RESIZE_BILINEAR, [x.tensor, size], [y.tensor], OPT.ResizeBilinearOptions, o)


def cut(c, n):
    """Slice with step 1."""
    x = c.value(n.input[0])
    begin, end = c.constants[n.input[1]].tolist(), c.constants[n.input[2]].tolist()
    axes = c.constants[n.input[3]].tolist() if len(n.input) > 3 and n.input[3] else list(range(len(begin)))
    steps = c.constants[n.input[4]].tolist() if len(n.input) > 4 else [1] * len(begin)
    if steps != [1] * len(steps):
        raise Refused(f'{n.name}: step {steps}')
    first, size = [0] * len(x.shape), list(x.shape)
    for k, b, e in zip(axes, begin, end):
        i = x.axis(k)
        b, e = (np.clip(v + (x.shape[i] if v < 0 else 0), 0, x.shape[i]) for v in (b, e))
        first[i], size[i] = int(b), int(e - b)
    y = c.result(n.output[0], size, x.perm)
    c.emit(OP.SLICE, [x.tensor, c.ints(n.output[0] + '_begin', first), c.ints(n.output[0] + '_size', size)], [y.tensor],
           OPT.SliceOptions, fb.SliceOptionsT())


def split(c, n):
    x, k, at = c.value(n.input[0]), attributes(n).get('axis', 0), 0
    i = x.axis(k)
    for name in n.output:
        first, size = [0] * len(x.shape), list(x.shape)
        first[i], size[i] = at, c.shapes[name][k]
        at += size[i]
        y = c.result(name, size, x.perm)
        c.emit(OP.SLICE, [x.tensor, c.ints(name + '_begin', first), c.ints(name + '_size', size)], [y.tensor], OPT.SliceOptions, fb.SliceOptionsT())


def reshape(c, n):
    old, new = c.shapes[c.source(n.input[0])], c.shapes[n.output[0]]
    x = c.value(n.input[0])
    if len(old) == 4 and len(new) == 3 and new[:2] == old[:2] and x.perm == LAST[4]:
        perm = LAST[3]                          # rows and columns become one axis: channels may stay last
    elif len(old) == 4 and new == [old[0], old[1], 1, 1] or len(old) == 4 and len(new) == 2 and old[2:] == [1, 1]:
        perm = LAST[4] if len(new) == 4 else identity(2)
    else:
        x, perm = c.value(n.input[0], identity(len(old))), identity(len(new))
    shape = [new[p] for p in perm]
    o = fb.ReshapeOptionsT()
    o.newShape = shape
    y = c.result(n.output[0], shape, perm)
    c.emit(OP.RESHAPE, [x.tensor, c.ints(n.output[0] + '_shape', shape)], [y.tensor], OPT.ReshapeOptions, o)


def transpose(c, n):
    p = attributes(n)['perm']
    x = c.value(n.input[0])
    c.values[n.output[0]] = Value(x.tensor, x.shape, [p.index(k) for k in x.perm])


def matrix(c, n):
    a = attributes(n)
    if a.get('alpha', 1.0) != 1 or a.get('beta', 1.0) != 1 or a.get('transA', 0):
        raise Refused(f'{n.name}: factors')
    x, w = c.value(n.input[0], (0, 1)), c.constants[n.input[1]]
    w = w if a.get('transB', 0) else w.T
    act, name = c.activation(n.output[0])
    o = fb.FullyConnectedOptionsT()
    o.fusedActivationFunction = act
    y = c.result(name, [x.shape[0], w.shape[0]], (0, 1))
    c.emit(OP.FULLY_CONNECTED, [x.tensor, c.constant(name + '_w', w), c.constant(name + '_b', c.constants[n.input[2]])], [y.tensor],
           OPT.FullyConnectedOptions, o)


def softmax(c, n):
    x = c.value(n.input[0])
    if x.axis(attributes(n).get('axis', -1)) != len(x.shape) - 1:
        raise Refused(f'{n.name}: only over the last axis')
    o = fb.SoftmaxOptionsT()
    o.beta = 1.0
    y = c.result(n.output[0], x.shape, x.perm)
    c.emit(OP.SOFTMAX, [x.tensor], [y.tensor], OPT.SoftmaxOptions, o)


HANDLERS = {
    'Conv': convolution, 'ConvTranspose': transposed, 'Relu': simple(OP.RELU), 'Clip': clip,
    'Sigmoid': simple(OP.LOGISTIC), 'Tanh': simple(OP.TANH), 'Gelu': gelu, 'HardSwish': simple(OP.HARD_SWISH, OPT.HardSwishOptions, fb.HardSwishOptionsT),
    'Add': pair(OP.ADD, OPT.AddOptions, fb.AddOptionsT), 'Mul': pair(OP.MUL, OPT.MulOptions, fb.MulOptionsT),
    'Sub': pair(OP.SUB, OPT.SubOptions, fb.SubOptionsT), 'Div': pair(OP.DIV, OPT.DivOptions, fb.DivOptionsT),
    'Pow': square, 'Sqrt': simple(OP.SQRT), 'Concat': concat, 'MaxPool': pool(OP.MAX_POOL_2D), 'AveragePool': pool(OP.AVERAGE_POOL_2D),
    'GlobalAveragePool': mean, 'ReduceMean': mean, 'Resize': resize, 'Slice': cut, 'Split': split, 'Reshape': reshape,
    'Flatten': reshape, 'Transpose': transpose, 'Gemm': matrix, 'Softmax': softmax,
}


def convert(model, half=True):
    """Returns the bytes of a .tflite file. Raises `Refused` with the reason."""
    return Converter(model, half).convert()
