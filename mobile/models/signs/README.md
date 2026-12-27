# Speed limit signs

`../bundled/signs.onnx` finds and reads European speed limit signs. The logic around it is in `core/src/signs`:

| File | Task |
|---|---|
| `sign_net` | Runs the network: where are round signs, what do they and the plates below them say |
| `sign_track` | Follows a sign from picture to picture and works out its real size and place |
| `limit_keeper` | Decides which limit applies after a sign was passed, and how long |
| `signs` | Puts the parts together (`miles::SignReader`) |

## What is shown

| Result | Meaning |
|---|---|
| 5 ... 130 | The last sign that was passed and is meant for us |
| -1 | An end sign was passed (one limit or all restrictions). The general rules of the road apply. That is **not** the same as "no limit" |
| 0 | Unknown |

A limit is shown only after

- at least two sightings on the way agree and hold 70 % of the weight (large sightings weigh more),
- one of them was at least 20 pixels wide, 24 for an end sign (for a focal length of 930 pixels). From afar many striped
  things look like an end sign,
- the sign grew like something of 0.33 to 1.55 m that stands still. Stickers on lorries move with the lorry, are smaller
  and hang lower,
- the sign was passed, at most 10 m to the right or 8.5 m to the left of the camera, or above the own lane, and the car
  drove 15 m more. By then a second sign at the same place has been passed, too.

It ends with

- the next sign or an end sign,
- a turn of 60 degrees or more within 100 m, or 5 km without a new sign,
- 5 seconds without pictures, because a sign may have stood there,
- a bend of 80 degrees or more within 400 m, as on the ramp of a motorway, if the car then drives more than 1.3 times the
  limit and more than 75 km/h,
- 300 m at more than twice the limit: then an end sign was missed or the town has ended.

| Case | Behaviour |
|---|---|
| Plate "bei Nässe" (when wet) | Shown with `wet_only`, unless a lower limit already applies |
| Plate with hours | Not shown, because the reader does not know the hours. If the sign is lower than the shown limit, the limit becomes unknown |
| Plate for lorries, weights, with an arrow or "Ausfahrt" (exit) | Ignored |
| Plate with a reason or a length | Like no plate |
| Plate that cannot be read | Ignored |
| The same sign twice on one side of us | Belongs to a parallel road, ignored |
| Sign more than 5.5 m to the right that we pass 2.4 times faster than it allows | Belongs to an exit, ignored |
| Gantry with different numbers | The one above our lane counts. If none is clearly above us: ignored |
| Two different signs at one place, equally near | Unknown |

**Not read:** town entry and exit signs (the limit of 50 in towns, 100 outside), "Zone 30" ends only by its end sign, start
and end of motorways, living streets (blue sign, walking speed), limits painted on the road. Values other than
5, 10, 20, ... 130 (15, 25, 45 in France) are rejected on purpose. Signs are not read while the speed of the car is unknown.

## The network

One ONNX file (opset 17) with two small networks, so that the app loads one model:

| Part | Input | Output |
|---|---|---|
| Finder | Strip of the picture, from 0.35 focal lengths above the horizon to slightly below it | For every 8 x 8 pixels: is here a limit or end sign, its exact centre and diameter |
| Reader | Each found sign as 40 x 40 pixels and the area below it as 64 x 48 pixels | One of 14 limits, end sign, something else; kind of the plate; correction of centre and diameter |

Inputs are RGB from 0 to 255, the scaling is inside the network. If the correction is large, the sign is read a second time.

## Training data

All signs in the training pictures are drawn. No picture of a real sign is needed, and no sign data set was used.

| What | Source | Licence |
|---|---|---|
| German signs and plates | Drawings of the official signs from [Wikimedia Commons](https://commons.wikimedia.org) and the package `@road-signs/de` 0.2.0 | Official works, section 5 UrhG (free); package MIT |
| Digits and texts of other signs | Fonts D-DIN, Barlow, Barlow Condensed, Barlow Semi Condensed, Alatsi, Archivo Narrow, Dosis, Francois One, Heebo, Overpass, PT Sans, Public Sans, Roboto Condensed, Rubik, Saira, Share Tech Mono, Viga | SIL Open Font License 1.1 |
| Backgrounds | 1300 street pictures from [Panoramax](https://panoramax.xyz), ids in `backgrounds.txt` | Etalab Open Licence 2.0 (source has to be named) |
| Backgrounds | 280 frames from 14 of the 18 development drives (comma2k19) | MIT |

`artwork.py` draws the signs: 14 values in several digit shapes, prohibition signs with other content, signs for weight,
height and width, end signs in German and French style, black LED signs, stickers of lorries, zone boards, plates.
`scene.py` puts them into the backgrounds with perspective, light, shadow, dirt, stickers, rain drops, fog, glare at night,
motion blur, noise, sharpening, JPEG errors, partial cover and sizes from 9 to 130 pixels.

Not used because the licence does not clearly allow commercial use: GTSRB and GTSDB (no licence that says so),
Mapillary Traffic Sign Dataset (non-commercial). LISA has only US signs.

## Results

One case is one passed sign. It is *right* if the display changes to its value (or stays quiet, if the sign is not for us),
*silent* if a sign that counts is missed, *wrong* if anything else is shown. For the signs that count (a limit or end sign for
us): recall = right / all of them, precision = right / (right + all wrong cases, also those with other signs).

| Test | Signs that count | Others | Recall | Precision |
|---|---|---|---|---|
| Drawn signs in 4 real drives, 10 pictures per second | 160 | 62 | 98.1 % | 100 % (0 wrong) |
| The same, 2.5 pictures per second | 159 | 59 | 98.1 % | 99.4 % (1 wrong) |
| Real signs, German streets, sequences A | 38 | 10 | 84 % | 100 % (0 wrong) |
| Real signs, German streets, sequences B | 27 | 9 | 56 % | 94 % (1 wrong) |
| 18 development drives (USA) as they are, 10 pictures per second | 0 | - | - | 0 limits shown |
| The same twice with 2.5 pictures per second and other errors of motion | 0 | - | - | 0 limits shown |
| The same through the complete engine (`drive_test`, smallest detector) | 0 | - | - | 0 limits shown |

**Drawn signs** (`test_sequences.py`, seeds 201-206 and 211-216). Drives and seeds were not used for training. The first run on
these four drives (seeds 101-106) had 3 wrong answers at 159 signs, precision 98.1 %. The rules and the reading of plates were
improved because of that, and the table shows the run with new seeds afterwards. The one wrong sign is a round "80" without red in complete darkness.

**Real signs**: 84 signs, looked at by eye, in 12 sequences of pictures from Panoramax (4988 pictures, CC BY-SA 4.0). They are
used for tests only, no picture is part of this repository or of the training. A (6 sequences) was used to tune the rules,
B (6 sequences) was not. Before the last improvements of the rules B had 17 right, 10 silent, 1 wrong.
These sequences are harder than a drive with the app: one picture every 4 to 9 m (median), and speed and heading only from
noisy satellite positions, with sudden jumps of the heading that look like a turn. Two of the silent signs in B are the second sign
of a pair whose value was shown. The network alone read 78 of the 84 signs correctly in two or more pictures. The recall in the
app on European roads is **not measured yet**.
The wrong one: "30" with a length below it and a second plate with hours much further down, which the reader does not see.

A: `0d8fac00`, `0a9bdd4f`, `c22b027d`, `8667906d`, `800af9d0`, `ab3447ce`; B: `cb6de830`, `cf92b21c`, `886db507`, `8a9bff83`,
`0c56c174`, `443d5113` (begin of the sequence ids).

**Single pictures of real French signs** (validation part of `Panoramax/classified_fr_road_signs`, Etalab Open Licence 2.0,
not for training, but to compare versions of the network):

| | Pictures | Found | Right | Right and sure (over 90 %) | Wrong and sure |
|---|---|---|---|---|---|
| Limits | 995 | 97.1 % | 80.6 % | 66.3 % | 0.20 % |
| End signs | 301 | 84.1 % | 73.8 % | 69.8 % | 0 |

Of 5504 other signs, 108 were surely read as a limit or end sign. About 93 of them are zone boards that do carry this number.

**Check scenes** (drawn, not used for training). Finder: 72 % of the signs of 9 to 12 pixels, 86 % up to 16, 97 % up to 24, 98 %
above; 0.15 false places per picture, which the reader then has to reject. Reader at 24 pixels: 96.7 % right, 0.35 % wrong and sure.

**Time**: 5.3 to 7.2 ms per picture in the median and 4.4 to 5.3 ms in the fastest tenth, in four runs (processor time of one
thread, 1280 x 720 pixels, 2.1 GHz server processor that was busy with other work). Not measured on a phone.

The C++ code and the training code give the same results: at most 0.00006 difference in a probability and 0.0002 pixels in place
and size, 58 signs in real pictures.

## Known limits

- "Abfahrt" and sometimes "Ausfahrt" (exit) below a sign are read as a harmless text. Then the limit of the exit is shown.
- Only one sign diameter below the sign is searched for plates. A second plate further down is not seen.
- A sign on a wrong lane, for example "80" for the exit, is only rejected if it stands far to the right and is much too slow
  for the current speed, or if the same sign stands on both sides of the exit.
- With few pictures per second or a bad heading many signs are missed. The reader needs a speed with less than 3 m/s uncertainty.
- Before the direction of the camera is calibrated, places are less exact and more signs are missed.
- 5 and 10 km/h did not occur in the drawn drives, 20 only twice, 10 once among the real German signs.
- After a sign the limit appears 15 m later or more.

## Training again

Python with `numpy`, `opencv-python-headless`, `torch`, `onnx`, `pillow`, `resvg-py`. About 60 minutes of processor time
for the training steps, and more for the scenes. The drawings keep their names from Wikimedia Commons
("Zeichen_274-…", "Zusatzzeichen_…"), all in one folder. The numbers in `[ ]` are the seeds that were used.

```
S="python make_scenes.py --art art --fonts fonts --back streets --back drives"
$S --count 1500 --seed 99 --out check.npz
$S --count 4000 --seed 1 --out a.npz                                                       # [1, 2]
python train.py finder --scenes a.npz --check check.npz --steps 2000 --out finder.pt
python train.py reader --scenes a.npz --check check.npz --steps 2000 --batch 128 --out reader.pt

# Real signs in the backgrounds would teach the wrong thing. Look at the sheets, note the numbers of real limit signs.
python mine.py find --finder finder.pt --reader reader.pt --back streets --back drives --out mine
python mine.py sort --back streets --back drives --out mine --real real.txt

$S --holes mine/holes.json --count 7000 --seed 11 --out b.npz                              # and [12]: c.npz
python train.py finder --scenes b.npz --scenes c.npz --check check.npz --steps 6000 --batch 16 --rate 2.5e-3 --start finder.pt --out finder.pt
python train.py reader --scenes b.npz --scenes c.npz --check check.npz --steps 5000 --batch 128 --rate 2.5e-3 --start reader.pt --extra mine/crops.npz --out reader.pt

# Signs that were confused at first are now drawn more often.
$S --holes mine/holes.json --count 5000 --seed 21 --out d.npz                              # and [22], 6000 scenes: e.npz
python train.py reader --scenes d.npz --scenes e.npz --check check.npz --steps 2900 --batch 128 --rate 1.5e-3 --start reader.pt --extra mine/crops.npz --out reader.pt
$S --holes mine/holes.json --count 4000 --seed 41 --out f.npz                              # and [42]: g.npz
python train.py plate --scenes e.npz --scenes f.npz --scenes g.npz --check check.npz --steps 2400 --batch 128 --rate 2e-3 --start reader.pt --out reader.pt
python nets.py finder.pt reader.pt ../bundled/signs.onnx
```

## Test again

`test_sequences.py` needs the folders from above and drives prepared by `core/tools/drive/prepare_drive.py`, and the program
`sign_test` from the build of `core`:

```
python test_sequences.py --art art --fonts fonts --drives drives --names <drive>,<drive> --seeds 201-206 --every 2 \
    --program build/sign_test --model ../bundled/signs.onnx --work out
```

`--every 8` gives 2.5 pictures per second, `--empty` adds no signs: every limit shown there is wrong.
