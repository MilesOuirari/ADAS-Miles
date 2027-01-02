# Neural networks

| File in `bundled/` | Task | From | Licence |
|---|---|---|---|
| `yolox_nano.tflite` | Finds vehicles, people and cyclists. Only for phones that are too slow for `users`; it knows no lights and no directions | [YOLOX](https://github.com/Megvii-BaseDetection/YOLOX) 0.1.1, Copyright (c) 2021-2022 Megvii Inc. | [Apache 2.0](https://www.apache.org/licenses/LICENSE-2.0) |
| `users.tflite`, `users_large.tflite` | The same YOLOX-s, not changed, with added branches: traffic lights with colour and arrow, direction and size of road users. See [users/README.md](users/README.md) | YOLOX-s, branches trained for this app with [A2D2](https://www.a2d2.audi) (Audi AG) | Apache 2.0; data: [CC BY-ND 4.0](https://creativecommons.org/licenses/by-nd/4.0/), has to be named |
| `facing.tflite` | Direction and size of one road user, enlarged. See [facing/README.md](facing/README.md) | Encoder of YOLOX-s, trained for this app with A2D2 | Apache 2.0; data: CC BY-ND 4.0, has to be named |
| `scene.tflite`, `scene_large.tflite` | What every part of the picture shows (road, pavement, buildings, trees, poles, ...) and how far it is. See [scene/README.md](scene/README.md) | Encoder of YOLOX-s, trained for this app with A2D2 and [comma10k](https://github.com/commaai/comma10k) (comma.ai) | Apache 2.0; data: CC BY-ND 4.0 and MIT, have to be named |
| `road.tflite` | Own speed and turns from two pictures, for the switch "Camera only". See [ROAD_NET.md](ROAD_NET.md) | [openpilot](https://github.com/commaai/openpilot) 0.11.0, Comma.ai, not changed | MIT |
| `signs.tflite`, `signs_read.tflite`, `signs_board.tflite` | Finds round traffic signs and town signs, reads speed limits, the plates below them and town signs | Made for this app from drawn signs, see [signs/README.md](signs/README.md) | Ours. Backgrounds for the training: [Panoramax](https://panoramax.xyz) (Etalab Open Licence 2.0, has to be named), comma2k19 (MIT) |

Beside them lie `yolox_s.tflite` and `yolox_s.int8.tflite`: YOLOX-s without the additions, to compare `users` with. They stay out of the app.
Every other `name.tflite` in `bundled/` becomes part of the app, is tried on all chips of the phone and shown under Settings →
"Chips of this phone". Beside it can lie `name.int8.tflite` (the same with 8 bits) and `name.SM8750.tflite` (compiled for
one chip). How the app chooses: [docs/acceleration.md](../docs/acceleration.md).

The networks must be under a licence that allows commercial use: no GPL or AGPL (for example the YOLO versions by
Ultralytics), and no "research only".

## Making the files

The YOLOX files are **changed** copies: other input size (480 × 352), other file format, weights with 16 or 8 bits. Download
`yolox_nano.onnx` and `yolox_s.onnx` from the YOLOX release and run for each

    python core/tools/vision/resize_model.py yolox_s.onnx small/yolox_s.onnx 480 352
    python models/convert/convert.py small/yolox_s.onnx models/bundled/yolox_s.tflite --pictures <folder>

For the signs:

    python models/signs/to_tflite.py models/bundled/signs.onnx models/bundled

[convert/README.md](convert/README.md) explains the format, the pictures and what a new network has to look like.
The `.onnx` files in `bundled/` are the sources of the `.tflite` files. They are not needed on the phone and stay out of the app.
