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
    python train_scene.py <the same> --start scene.pt --out scene2.pt --rate 0.0009 --minutes 270      # goes on with what is there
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

**How the files here were made**, on 4 shared processor cores, without a graphics card:

| | Processes (`--parts`) | Time | Pictures |
|---|---|---|---|
| 27 December 2026, five short trainings of 16 to 78 minutes, each with `--start` of the one before, the last with `--comma_share 0.45 --rate 0.001` | 2 or 3 | 3 hours | 37,000 |
| 28 December, `--start` of these, `--minutes 660 --seed 41`, stopped early | 3 | 4.6 hours | 208,000 |
| 29 December, `--start` of these, `--minutes 270 --rate 0.0009 --seed 2`, to its end | 3 | 4.5 hours | 304,000 |

The data holds 12,445 pictures of A2D2 and 3,200 of comma10k. So each one was used about 35 times on average, every time in another view and light.
The first line alone was the network of the app until version 1.0.2; below it is called "before".

## Results

Measured on two A2D2 drives and 300 comma10k pictures that no training saw, with `--every 12`, for 960 x 576 also `--width 960 --height 576 --focal 750`. Before → now:

| IoU | City (47 pictures), 640 x 384 | 960 x 576 | Country road, wet (49), 640 x 384 | 960 x 576 |
|---|---|---|---|---|
| Road | .88 → .91 | .89 → .92 | .94 → .95 | .95 → .96 |
| Marking | .57 → .64 | .59 → .67 | .74 → .78 | .77 → .81 |
| Pavement | .65 → .72 | .68 → .74 | .46 → .62 | .48 → .66 |
| Grass | .62 → .67 | .65 → .68 | .76 → .80 | .77 → .81 |
| Tree | .88 → .90 | .89 → .91 | .91 → .92 | .91 → .93 |
| Building | .82 → .85 | .83 → .87 | .49 → .50 | .46 → .48 |
| Barrier | .32 → .41 | .34 → .47 | .55 → .60 | .55 → .64 |
| Pole | .37 → .45 | .39 → .49 | .37 → .49 | .41 → .52 |
| Traffic light | .48 → .65 | .55 → .70 | none there | none there |
| Sign | .40 → .48 | .47 → .55 | .57 → .72 | .59 → .70 |
| Moving | .83 → .86 | .85 → .88 | .75 → .80 | .79 → .85 |
| Sky | .95 → .96 | .96 → .97 | .96 → .97 | .96 → .96 |
| Street lamp | .15 → .36 | .16 → .40 | .17 → .28 | .20 → .35 |
| Parking | .04 → .18 | .03 → .18 | 0 → 0 | 0 → 0 |

| Edge of the road now (before), middle / 90 % of the errors | 10 m | 20 m | 30 m | 50 m |
|---|---|---|---|---|
| City, 640 x 384 | 0.05 / 0.46 m (0.10 / 0.49) | 0.12 / 0.78 m (0.24 / 1.25) | 0.28 / 1.26 m (0.36 / 2.74) | 0.33 / 0.90 m (0.62 / 1.96) |
| City, 960 x 576 | 0.05 / 0.87 m (0.18 / 1.65) | 0.10 / 0.62 m (0.17 / 1.02) | 0.14 / 0.89 m (0.22 / 1.08) | 0.23 / 1.40 m (0.39 / 1.98) |
| Country, 640 x 384 | 0.05 / 0.15 m (0.04 / 0.15) | 0.15 / 0.48 m (0.15 / 0.53) | 0.21 / 0.88 m (0.20 / 0.88) | 0.38 / 1.41 m (0.44 / 1.45) |
| Country, 960 x 576 | 0.03 / 0.11 m (0.05 / 0.28) | 0.10 / 0.37 m (0.11 / 0.50) | 0.14 / 0.78 m (0.16 / 0.72) | 0.28 / 1.28 m (0.30 / 1.24) |

Each number stands for 29 to 81 edges.

Road IoU on comma10k (American roads, another camera): .95 by day (.93 before), .92 in the dark (.88); 960 x 576: .94 (.91) and .90 (.84). Cells
where the network is surer than 0.8 (85 to 92 % of all) are right in 97 to 98 %.

With 8 bits the surface stays the same in 96.1 % of the cells and the distance changes by 2.9 % in the middle (25 pictures of comma10k; before 97.1
and 2.8 %). Longer trained, the numbers inside the network have a wider spread, so 8 bits cost a little more.

| Distance of standing things, middle error now (before) | 3-10 m | 10-20 m | 20-35 m | 35-60 m | 60-90 m |
|---|---|---|---|---|---|
| City, 640 x 384 | 12 % (22) | 11 % (15) | 15 % (21) | 17 % (26) | 35 % (45) |
| Country, 640 x 384 | 20 % (18) | 17 % (15) | 17 % (18) | 22 % (29) | 32 % (49) |

**What got worse**, on all 563 pictures of the city drive and 300 of comma10k: road called car park 0.02 → 0.12 % of the labelled road (none on comma10k);
vehicles in the dark called road 4.5 → 4.9 %. In the map of the city drive, compared with the lidar:

| | Before | Now |
|---|---|---|
| Walls 3 to 15 m away: more than 2.5 m off; middle error | 8 % of 130; 0.35 m | 15 % of 201; 0.65 m |
| Houses 30 to 60 m away: more than 2.5 m off | 14 % of 213 | 22 % of 209 |
| Near edge of the road at 40 and 50 m: found | 44 % of 36, 17 % of 23 | 31 and 9 % |

In 11 drives at night in the USA (8 minutes) the map knows the edges of the road less often: at 10, 20 and 30 m in 82, 83 and 64 % before, in 76, 79 and 61 %
now. By day it is 73, 73 and 54 % before, 72, 73 and 59 % now (12 drives).

The network also takes the second look before every "Brake!". What the longer training changed there, and why a new network must be measured there
before it goes into the app: [warnings.md](../../docs/warnings.md).

## Limits

The first two points were measured with the network before and have not been repeated.

- **In streets it was not trained on the pavement begins too late.** Against the labelled lidar of [PandaSet](https://pandaset.org) (San Francisco, 14 + 14
  scenes by day, used for measuring only) the first pavement in a single picture lies 0.40 m too far out where the edge is within 4.5 m of our middle line, and
  the map says the same (0.35 to 0.40 m). It is not the geometry: with the right labels of A2D2 the same map is wrong by 0.1 to 0.2 m without a side, and with this
  network on A2D2 as well. The network calls the gutter and the face of the kerb road. Between 4.5 and 8 m the map is 0.6 to 0.9 m too far out, because pavement
  seen between and behind parked cars is called road too. `scene_large` has the same errors. In the dark the first pavement of a single picture comes 0.4 to
  1 m too early instead, so no constant can repair it. More towns with kerbs in the training can.
- **Posts, lamps and signs are guesses in a single picture.** Half of those that the map used to show had nothing upright within 1.5 m. It now shows only what stood
  in the same place in four looks on six metres of way: 14 of 16 right by day in 14 scenes that were not used for the rule (43 % of 194 before), but only 11 of 20
  in 17 scenes at dusk and at night (42 % of 167 before). The price: 7 of 129 real posts are shown by day, 18 before.
- **Car parks are not recognised**, three of four spots are called road or pavement. Street lamps: half of their spots in the city. Zebra crossings: hardly any in the two
  drives, so there is no number for them.
- Fences and low walls are often taken for buildings or grass. Pavements are missed most often where they are not raised (country road).
- Distances beyond 35 m are too short, very near ones too long. Use them only where the camera angles say nothing.
- A2D2 was recorded by day from August to December in southern Germany; no night, no snow. In the dark only the road was measured, and buildings against trees
  at night are guesswork.
- The held-out numbers come from two drives with 96 pictures. Other towns will differ.
