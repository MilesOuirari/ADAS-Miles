# Neural networks

| File in `bundled/` | Task | From | Licence |
|---|---|---|---|
| `yolox_nano.onnx`, `yolox_tiny.onnx`, `yolox_s.onnx` | Finds vehicles, people and cyclists in the camera picture. The app chooses the largest one that the phone can run fast enough | [YOLOX](https://github.com/Megvii-BaseDetection/YOLOX) 0.1.1, Copyright (c) 2021-2022 Megvii Inc. | [Apache 2.0](https://www.apache.org/licenses/LICENSE-2.0) |
| `signs.onnx` | Reads speed limit signs and the plates below them | Made for this app from drawn signs, see [signs/README.md](signs/README.md) | Ours. Backgrounds for the training: [Panoramax](https://panoramax.xyz) (Etalab Open Licence 2.0, has to be named), comma2k19 (MIT) |

The YOLOX files are **changed** copies: other input size (480 × 352) and weights stored with 16 bits. To make them again,
download `yolox_nano.onnx`, `yolox_tiny.onnx` and `yolox_s.onnx` from the YOLOX release and run for each

    python core/tools/vision/resize_model.py yolox_tiny.onnx models/bundled/yolox_tiny.onnx 480 352

Everything in `bundled/` becomes part of the app. A file with `sign` in its name is the reader for traffic signs, all others
are detectors. They must be under a licence that allows commercial use: no GPL or AGPL (for example the YOLO versions by
Ultralytics), and no "research only".
