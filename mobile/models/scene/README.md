# Scene network: what every part of the picture shows, and how far it is

`../bundled/scene.tflite` (640 x 384) and `scene_large.tflite` (960 x 576, for fast chips) hold the same weights. In the app:
`miles::SceneReader` (core/src/vision/scene_reader.cpp).

| | |
|---|---|
| Input | `picture`: B, G, R, 0..255, grey 114 where the picture ends |
| Output `surface` | for each 8 x 8 pixels 4 quarters x 16 raw numbers, in the order of `miles::Surface`: road, marking, crossing, pavement, parking, grass, tree, building, barrier, pole, traffic light, sign, moving, sky, other, street lamp |
| Output `range` | for each quarter ln(metres straight ahead x 562 / focal length in pixels of the input) |
| Network | encoder of YOLOX-s, own decoder at 1/8 of the picture (`scene_net.py`), 4.8 million numbers, 5.1 G multiplications for 640 x 384 |

The distance is trained with the focal length taken out, so one network serves every phone and both sizes.

## Data and licences

| Part | From | Licence |
|---|---|---|
| Start weights of the encoder | [YOLOX-s](https://github.com/Megvii-BaseDetection/YOLOX) 0.1.1, trained on COCO, Copyright (c) 2021-2022 Megvii Inc. | [Apache 2.0](https://www.apache.org/licenses/LICENSE-2.0) |
| Pictures, surfaces, lidar | [A2D2](https://www.a2d2.audi), Audi Autonomous Driving Dataset, Audi AG 2020 | [CC BY-ND 4.0](https://creativecommons.org/licenses/by-nd/4.0/): name it, pass on no pictures and no changed copies |
| Pictures with five classes, also at night | [comma10k](https://github.com/commaai/comma10k), comma.ai | [MIT](https://github.com/commaai/comma10k/blob/master/LICENSE) |

What the labels mean and how to get the data: [../streets](../streets/README.md).

## Training

    python train_scene.py --a2d2 DATA/a2d2 --comma DATA/comma10k --cache DATA/codes --weights yolox_s.pth --out scene.pt \
           --minutes 180 --without 20180810_142822,20181204_170238
    python measure_scene.py scene.pt --a2d2 DATA/a2d2 --cache DATA/codes --comma DATA/comma10k \
           --scenes 20180810_142822,20181204_170238 --pictures look.jpg
    python export_scene.py scene.pt scene.onnx 640 384
    python ../convert/convert.py scene.onnx ../bundled/scene.tflite --pictures <100 to 200 pictures of roads>

- A label may leave open what it is ("no road" in comma10k). Then the network only has to choose one of the allowed surfaces.
  The table in `scene_data.py` says which one is likely. This matters: when "road" of comma10k could be road or car park with the same
  right, a longer training called every road of that camera a car park. Look at the comma10k lines after every training.
- The border between road and everything beside it counts three times, thin things (poles, signs, lights, lamps) three to six
  times. `export_scene.py` takes most of this back, so the probabilities stay honest.
- Artificial changes: focal length 385 to 900 pixels, height of the horizon, tilt, mirror, white balance, exposure, dusk, haze,
  drops, blur, noise, bonnet, JPEG.
- Several slow processes may train together (`--part`, `--parts`, `../users/together.py`).


## Results

The files here were trained on 4 shared processor cores in about two hours, which means that every picture was seen once or twice. They are
a beginning; a graphics card can do much more ([../colab](../colab)). Measured on two A2D2 drives and 300 comma10k pictures that no training saw:

| IoU, 640 x 384 / 960 x 576 | City (47 pictures) | Country road, wet (49) |
|---|---|---|
| Road | .88 / .89 | .94 / .95 |
| Marking | .57 / .59 | .74 / .77 |
| Pavement | .65 / .68 | .46 / .48 |
| Grass | .62 / .65 | .76 / .77 |
| Tree | .88 / .89 | .91 / .91 |
| Building | .82 / .83 | .49 / .46 |
| Barrier | .32 / .34 | .55 / .55 |
| Pole | .37 / .39 | .37 / .41 |
| Traffic light | .48 / .55 | none there |
| Sign | .40 / .47 | .57 / .59 |
| Moving | .83 / .85 | .75 / .79 |
| Sky | .95 / .96 | .96 / .96 |
| Street lamp | .15 / .16 | .17 / .20 |
| Parking | .04 / .03 | 0 / 0 |

| Edge of the road, middle / 90 % of the errors | 10 m | 20 m | 30 m | 50 m |
|---|---|---|---|---|
| City, 640 x 384 | 0.10 / 0.49 m | 0.24 / 1.25 m | 0.36 / 2.74 m | 0.62 / 1.96 m |
| City, 960 x 576 | 0.18 / 1.65 m | 0.17 / 1.02 m | 0.22 / 1.08 m | 0.39 / 1.98 m |
| Country, 640 x 384 | 0.04 / 0.15 m | 0.15 / 0.53 m | 0.20 / 0.88 m | 0.44 / 1.45 m |
| Country, 960 x 576 | 0.05 / 0.28 m | 0.11 / 0.50 m | 0.16 / 0.72 m | 0.30 / 1.24 m |

Road IoU on comma10k (American roads, another camera): .93 by day, .88 in the dark; 960 x 576: .91 and .84. Cells where the network is surer
than 0.8 (about 80 to 88 % of all) are right in 97 to 99 %. With 8 bits 98.5 % of the cells stay the same.

| Distance of standing things, middle error | 3-10 m | 10-20 m | 20-35 m | 35-60 m | 60-90 m |
|---|---|---|---|---|---|
| City / country, 640 x 384 | 22 / 18 % | 15 / 15 % | 21 / 18 % | 26 / 29 % | 45 / 49 % |

## Limits

- **In streets it was not trained on the pavement begins too late.** Against the labelled lidar of [PandaSet](https://pandaset.org) (San Francisco, 14 + 14
  scenes by day, used for measuring only) the first pavement in a single picture lies 0.40 m too far out where the edge is within 4.5 m of our middle line, and
  the map says the same (0.35 to 0.40 m). It is not the geometry: with the right labels of A2D2 the same map is wrong by 0.1 to 0.2 m without a side, and with this
  network on A2D2 as well. The network calls the gutter and the face of the kerb road. Between 4.5 and 8 m the map is 0.6 to 0.9 m too far out, because pavement
  seen between and behind parked cars is called road too. `scene_large` has the same errors. In the dark the first pavement of a single picture comes 0.4 to
  1 m too early instead, so no constant can repair it. More towns with kerbs in the training can.
- **Posts, lamps and signs are guesses in a single picture.** Half of those that the map used to show had nothing upright within 1.5 m. It now shows only what stood
  in the same place in four looks on six metres of way: 14 of 16 right by day in 14 scenes that were not used for the rule (43 % of 194 before), but only 11 of 20
  in 17 scenes at dusk and at night (42 % of 167 before). The price: 7 of 129 real posts are shown by day, 18 before.
- **Car parks are not recognised**, they are called road or pavement. Street lamps: one head in five. Zebra crossings: hardly any in the two
  drives, so there is no number for them.
- Fences and low walls are often taken for buildings or grass. Pavements are missed most often where they are not raised (country road).
- Distances beyond 35 m are too short, very near ones too long. Use them only where the camera angles say nothing.
- A2D2 was recorded by day from August to December in southern Germany; no night, no snow. In the dark only the road was measured, and buildings against trees
  at night are guesswork.
- The held-out numbers come from two drives with 96 pictures. Other towns will differ.
