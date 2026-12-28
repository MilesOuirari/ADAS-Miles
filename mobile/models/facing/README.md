# Facing network: which way a road user points, and how large it is

`../bundled/facing.tflite`, 128 x 128. In the app: `Detector::loadFacing` (core/src/vision/facing.cpp). Every picture up to a
given number of road users are cut out, enlarged and shown to it; the near ones every time, the others in turn. A network that looks at the
whole street at once cannot tell front from rear of a small car, this one can.

| | |
|---|---|
| Input | `picture`: square around the box, side 1.15 x its longer side, clipped at the edge of the picture, upper left, rest grey 114; B, G, R, 0..255 |
| Output `facing` | 16 raw numbers for directions relative to the line of sight, clockwise, the first one = away from us; ln of length, width, height against 4.4, 1.9, 1.6 m |
| Network | encoder of YOLOX-s and a small head (`facing_net.py`), 5 million numbers, 0.22 G multiplications |

Directions are probabilities and not one angle, because a parked car seen in poor light really could stand either way round. The
tracker multiplies them from picture to picture with the direction in which the car moves.

**People and two wheels:** the app uses the answer only if it is clear (0.8 of the probability in five neighbouring directions), for people
also only from 60 pixels of height on in a picture 960 wide. Otherwise only the movement tells the direction.

**At night, and below 50 pixels of height,** both networks take headlights for rear lamps and are very sure of it. So the app takes from them only how the vehicle
stands, not which end is the front (`facing::doubt` gives opposite directions the same share). The front comes from the movement alone; until that is clear the
vehicle is drawn without front and rear. At night the movement must be surer (`kDarkFront` in `heading.cpp`), because the boxes wander. Measured on night
scenes of [PandaSet](https://pandaset.org) (San Francisco, other camera, 3D boxes as the truth; used for measuring only), 16 scenes with the small networks and 5 of them with the large ones, single moments, before / now:

| | Moments | Shown with a front | Turned round |
|---|---|---|---|
| Oncoming, small networks | 278 | 278 / 8 | 82 / 0 |
| Driving our way, small networks | 1448 | 1448 / 737 | 0 / 0 |
| Standing, small networks | 2040 | 2040 / 18 | 166 / 18 (one car, our own speed was wrong) |
| Oncoming, large networks | 305 | 305 / 14 | 98 / 0 |
| Driving our way, large networks | 469 | 469 / 135 | 0 / 0 |

The limit was set after a look at all these scenes. The proof are six more with the large networks, which had not run on them before: 59 of 1332 vehicles turned
round before, none now; a front for 360 of 621 that drive our way and for none of 264 that face us. So at night nearly all oncoming and standing vehicles have
no front in the view.
The price by day: 87 % instead of 100 % of the vehicles ahead of us that drive our way have a front (four recorded drives, radar as the truth, 6207 moments;
9 of them were wrong before, none now). It comes later for new cars beyond 35 m. One oncoming car at 80 to 90 m is still turned round for 0.9 s in these
drives, because its speed is measured wrong; in 26 scenes of PandaSet by day none is.

## Data and licences

| Part | From | Licence |
|---|---|---|
| Start weights of the encoder | [YOLOX-s](https://github.com/Megvii-BaseDetection/YOLOX) 0.1.1, trained on COCO, Copyright (c) 2021-2022 Megvii Inc. | [Apache 2.0](https://www.apache.org/licenses/LICENSE-2.0) |
| Road users with 3D boxes | [A2D2](https://www.a2d2.audi), Audi Autonomous Driving Dataset, Audi AG 2020 | [CC BY-ND 4.0](https://creativecommons.org/licenses/by-nd/4.0/): name it, pass on no pictures and no changed copies |

## Training

    python facing_data.py DATA/a2d2 DATA/fine DATA/cuts.npz
    python train_facing.py --cuts DATA/cuts.npz --weights yolox_s.pth --out facing.pt --minutes 90 --without 20180810_142822
    python measure_facing.py facing.pt DATA/cuts.npz --scenes 20180810_142822 --pictures look.jpg
    python export_facing.py facing.pt facing.onnx
    python ../convert/convert.py facing.onnx ../bundled/facing.tflite --pictures <folder with cut-outs>

Every group (vehicles, long vehicles, two wheels, people) and every direction gets its turn: cars seen from the side are only 7 % of the data.


## Results

75 minutes on one shared processor core. City drive that no training saw (20180810_142822), errors in degrees, "turned" = more than 90 degrees wrong:

| | Number | Middle | 90 % | Turned | Share that is clear (0.8) | Of these turned |
|---|---|---|---|---|---|---|
| Vehicles | 899 | 2.3 | 8.9 | 2.1 % | 97 % | 1.7 % |
| ... 0 to 15 m / 15 to 30 m / 30 to 60 m | 248 / 433 / 211 | 1.8 / 2.6 / 2.2 | 5.2 / 9.3 / 14.3 | 1.2 / 2.5 / 1.9 % | 99 / 98 / 92 % | 0.8 / 2.3 / 1.5 % |
| ... seen from the side | 183 | 5.6 | 27.2 | 3.3 % | 90 % | 1.8 % |
| ... longer than 6 m | 121 | 1.9 | 17.0 | 4.1 % | 90 % | 2.8 % |
| Bicycles, motorcycles | 134 | 6.8 | 157.5 | 14.2 % | 69 % | 6.5 % |
| People | 266 | 15.9 | 165.7 | 13.5 % | 53 % | 4.3 % |
| ... 80 pixels high and more | 105 | 20.8 | 143.3 | 10.5 % | 59 % | 0 of 62 |

At least 9 of the 19 turned vehicles are one car whose label is wrong (its rear is labelled as its front). Size, if nothing hides the vehicle: length wrong by 8 %, width 7 %, height 6 %
(middle of the errors); people 21, 17 and 7 %.

## Limits

- One town, by day. The same cars and people appear in many pictures, so the numbers are less certain than their count suggests.
- Faces are blurred in A2D2: the network had to learn people from their bodies and clothes. They are the weakest part, together with parked bicycles.
- A vehicle that is half hidden gets the direction of the part that can be seen, or of the car in front of it.
