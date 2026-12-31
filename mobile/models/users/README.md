# Users network: road users, their direction and size, traffic lights

`../bundled/users.tflite` (480 x 352) and `users_large.tflite` (960 x 576, for fast chips) hold the same weights. In the app:
`miles::Detector` (core/src/vision/detector.cpp, users.cpp).

**The published YOLOX-s inside is not changed.** Boxes, kinds and scores of road users are exactly those of the original, because the
collision warning lives from them and no free data of European roads at night exists to check anything else. Only branches were added:

| Output | Meaning (raw numbers) |
|---|---|
| `box8`, `box16`, `box32` | x, y, ln width, ln height, for steps of 8, 16, 32 pixels |
| `score8` ... | any object, person, bicycle, car, motorcycle, bus, train, truck, traffic light |
| `face8` ... | **added:** 16 directions relative to the line of sight, clockwise, the first one = away from us; ln of length, width, height against 4.4, 1.9, 1.6 m |
| `light_box`, `light_score` | **added:** box of a traffic light; any light; red, red and yellow, yellow, green, off; arrow left, none or straight on, right |

Input `picture`: B, G, R, 0..255, grey 114 where the picture ends. Directions of single road users come better from the closer look of
[../facing](../facing/README.md); the branch here is the answer for those that have not had their turn.

## Data and licences

| Part | From | Licence |
|---|---|---|
| Whole detector, unchanged | [YOLOX-s](https://github.com/Megvii-BaseDetection/YOLOX) 0.1.1, trained on COCO, Copyright (c) 2021-2022 Megvii Inc. | [Apache 2.0](https://www.apache.org/licenses/LICENSE-2.0) |
| Pictures, 3D boxes, places of traffic lights | [A2D2](https://www.a2d2.audi), Audi Autonomous Driving Dataset, Audi AG 2020 | [CC BY-ND 4.0](https://creativecommons.org/licenses/by-nd/4.0/): name it, pass on no pictures and no changed copies |

A2D2 does not tell the colour of a light. Colours were guessed from the pixels and corrected by eye, arrows were set by eye
(`../streets/lights.py`). Red and yellow, and yellow alone, last only seconds and are rare: real red lights are changed into them.

## Training

    python train_users.py --a2d2 DATA/a2d2 --fine DATA/fine --lights DATA/lights.json --weights yolox_s.pth --out users.pt \
           --minutes 120 --without 20180810_142822
    python measure_users.py users.pt --a2d2 DATA/a2d2 --fine DATA/fine --lights DATA/lights.json --scenes 20180810_142822
    python export_users.py users.pt users.onnx 480 352
    python ../convert/convert.py users.onnx ../bundled/users.tflite --pictures <100 to 200 pictures of roads>

`compare_core.py` checks that the C++ classes of the app say the same as these scripts.

`branches.pt` holds the added branches of the network in the app, with 16 bits. `../colab/night.ipynb` goes on from there.

## Results

100 minutes on one shared processor core, after a first training of the same kind. City drive that no training saw (20180810_142822), 113 pictures:

**Road users:** `users.tflite` and the original `yolox_s.tflite` give the same boxes and scores (107 of 107 on 24 pictures; the same lines in
`core/tools/drive/evaluate.py` on 18 recorded drives: 12 of them, 20 seconds each,
with this file, 6 of them, 40 seconds each, with an earlier one). The trained weights hold all 462 lists of the published ones, bit by bit.

The whole app on the same 18 drives (18 minutes, a third of them dark, radar as the truth, `drive_test --tier 2`):

| Vehicle ahead | `yolox_s.int8`, before | `users.int8` | `users_large` |
|---|---|---|---|
| Found at 0-15, 15-30, 30-50, 50-80 m | 82.3, 96.5, 87.5, 83.1 % | 82.3, 96.6, 88.6, 82.7 % | 82.3, 97.6, 88.5, 83.9 % |
| Distance shown too long at 3-5 m, worst 5 % of the moments | from 2.2 m on | from 0.2 m on | from 0.1 m on |
| Shown without anything on the radar | 2 of 1592 checks | 3 of 1619 | 3 of 1602 |
| Warnings (all confirmed) | 2 | 2, one of them 0.75 s later | 2, one of them 0.2 s earlier |

The rows compare the networks, with the tracking of that time. With today's `users.int8` finds 98.9, 98.2, 92.4 and 83.1 %.

The second line is no merit of the networks: the enlarged view cuts a car right in front of us, so such cars are now measured in the
whole picture (`yolox::merge`). No drive has an emergency in it, so none of this shows how early an urgent warning comes. Large pictures
make more of a wet road at night: the three false ones of `users_large` are from there.

| Traffic lights by height in the input | 8-12 px | 12-20 px | 20 px and more | False ones per picture |
|---|---|---|---|---|
| 480 x 352, whole picture, score from 0.52 | .56 of 27 | 6 of 6 | .95 of 22 | 0.07 |
| 480 x 352, enlarged view, from 0.52 | .43 of 14 | .85 of 27 | 1.00 of 30 | 0.07 |
| 960 x 576, whole picture, from 0.52 | .87 of 15 | .89 of 18 | .97 of 34 | 0.06 |
| 480 x 352, whole picture, from 0.35 | .74 of 27 | 6 of 6 | .95 of 22 | 0.47 |

**Colour** of the lights that were found and whose colour a person could tell (90, both views): 84 right, 5 "not sure", 1 wrong: a yellow light
10 pixels high was called red with a sureness of 0.67. The app shows a colour only from 0.7 on. Red and green were never mixed up.

**Direction** by the branch in this network, whole picture: cars middle 4 degrees, 90 % 163, turned round 12 % (where surer than 0.7: 6 %). People: useless. That is
why [../facing](../facing/README.md) exists.

## Limits

- **No night in the data.** How often lights are missed in the dark is not known. 162 pictures of 18 American drives (comma2k19, another camera, 67 of them
  dark) without labels were looked at by eye: lights are found by day and by night, but about 14 of 80 "red" ones and 7 of 63 "green" ones
  were none, most of the red ones rear lamps of distant cars at night. The map has to throw out what hangs too low.
- In these pictures the network called the dark backs of many lights "green". So a colour counts only if the pixels show a lamp of that colour that stands out from
  the housing (`check_colours`, in the app `users::checkColours`). That took away 30 of 93 greens, most of them wrong, and 4 of 84 reds, and none of the right
  colours in the table above.
  At night the glow of a lamp fills the whole box and its middle is white. Such white is not taken for green inside a red glow, nor for red inside a
  green one: the colour stays unknown then. The same holds for "yellow" where half of the box is deep red.
- **In the dark** street lamps, no-entry signs, rear lamps and shop signs were called red or green. There the brightest pixels must have the tint of a signal, and
  the map asks for five agreeing looks ([docs/view.md](../../docs/view.md)). On 13 recorded night drives (another camera) 64 spans of green were shown before, 12
  of them for our own lane and wrong; now 5, none for our lane, 4 of them beside distant green lights for up to 0.2 s. On 17 night scenes of a third camera
  (PandaSet) 15 before, about 8 of them wrong; now 4, all right. With the large networks 11 of these scenes showed 15 before and one now, a real light. Two limits
  were set after a look at these recordings (blue light, following a light for a second). Red neon signs are still taken for red lights now and then.
  The price: right colours at night come later or not at all, above all where a lamp blinds the camera. By day these rules cost nothing as long as the day is not
  taken for night. First it was: a dark bonnet or an underpass was enough, and on 24 recorded day drives 1130 instead of 1276 moments (ten a second) showed
  green for our lane. Measured in the upper half of the picture (`Night` in `core/src/vision/letterbox.hpp`) it is 1276 again.
- Yellow (112 lights), red with yellow (69) and lights that are off are rare in the data; the drive above has hardly any. Their share of errors is not known.
- False lights are mostly small round signs, direction boards, shop signs and dark gaps in trees.
- German lights only: side by side lamps and lights without a black board are missing.
