# From ONNX to the files of the app

| Script | Makes |
|---|---|
| `convert.py` | `name.tflite` (float) and `name.int8.tflite` (8 bits) from an ONNX network with one picture as input, and compares both with the original |
| `road_net.py` | a form of the road network that `convert.py` understands, see [ROAD_NET.md](../ROAD_NET.md) |
| `onnx_to_litert.py` | the translation itself, used by the others |

Needs Python 3.11 with `ai-edge-litert` 2.5.0, `litert-quantizer` 0.13.0, `onnx`, `onnxruntime`, `opencv-python` and `numpy`.

## What a network has to look like

- One picture at a time and fixed sizes everywhere. GPU and NPU translate the network once and cannot change a size later.
- Only operators that `onnx_to_litert.py` knows. It refuses all others with a message; it never puts in something similar.
  They were chosen because GPU and NPU run them completely. One unknown operator would send the network back and forth
  between the chips, which costs more than the fast chip gives.
- Every kind of number is an output of its own. With 8 bits an output has one scale for all its numbers: boxes (0 to 20)
  and probabilities (0 to 1) in one list would lose the probabilities. `convert.py` separates them for YOLOX.
- Depthwise convolutions are cheap on the CPU, but often do not survive 8 bits. YOLOX nano is made of them: with 8 bits
  its error is larger than the numbers themselves. `convert.py` notices this and writes no 8-bit file.

## 8 bits

A picture folder tells `convert.py` how large the numbers inside the network become. 100 to 200 pictures with day, night,
rain and different roads are enough. For the files in `bundled/` 126 pictures of comma2k19 (MIT licence) were used, from
the drives for development, none from those that are kept for the final test. A fifth of the pictures is left out and used
for the comparison.

Outliers cost exactness. YOLOX tiny on pictures that were not used for the scale, compared with the float network
(118 detections, root of the mean square error):

| Range of the numbers | Found again | Width of the boxes | Score |
|---|---|---|---|
| Smallest to largest | 117 | 4.0 % | 0.041 |
| Mean of smallest and largest per picture | 118 | 4.1 %, lower edge wrong by 9 pixels | 0.077 |
| Without the outermost 0.005 % of each picture (used) | 116 | 3.3 % | 0.034 |

The width decides about the distance to the car ahead: an error of 3 % is 3 % of the distance.

The ranges must not contain the weights. The quantizer would then use one range for all channels of a convolution
instead of one per channel; for YOLOX-s that doubled the errors.

## In the app

The build packs all files of a network into one: `users.tflite`, `users.int8.tflite` and `users_large.tflite` hold the same
weights, so `users.pack` stores them once with 12 bits and is less than half as large. After the installation the app makes the files
again (`android/pack`). The 8-bit file comes back exactly, the weights of the others change by less than 1/1500 of the largest
one in their channel. Files with another picture size must be called `name_large.tflite` to share. Networks below 4 MB stay as they are.
