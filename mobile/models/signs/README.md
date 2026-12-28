# Speed limit signs and town signs

`../bundled/signs.tflite` finds European speed limit signs and the yellow signs at the beginning and the end of German towns.
`signs_read.tflite` reads the round signs, `signs_board.tflite` the yellow ones. The logic around them is in `core/src/signs`:

| File | Task |
|---|---|
| `sign_net` | Runs the networks: where are round signs and town signs, what do they and the plates below them say |
| `sign_track` | Follows a sign from picture to picture and works out its real size and place |
| `limit_keeper` | Decides which limit applies after a sign was passed, and how long |
| `signs` | Puts the parts together (`miles::SignReader`) |

## What is shown

| Result | Meaning |
|---|---|
| 5 ... 130 | The last sign that was passed and is meant for us |
| -1 | An end sign (one limit or all restrictions) or the end of a town was passed. The general rules of the road apply. That is **not** the same as "no limit" |
| 0 | Unknown |

A limit is shown only after

- at least two sightings on the way agree and hold 70 % of the weight (large sightings weigh more),
- one of them was at least 20 pixels wide, 24 for an end sign (for a focal length of 930 pixels). From afar many striped
  things look like an end sign,
- the sign grew like something of 0.33 to 1.55 m that stands still. Stickers on lorries move with the lorry, are smaller
  and hang lower,
- the sign was passed, at most 10 m to the right or 8.5 m to the left of the camera, or above the own lane, and the car
  drove 15 m more. By then a second sign at the same place has been passed, too.

Town signs (310 and 311) follow the same rules with these differences:

| Case | Behaviour |
|---|---|
| Town begins | 50 |
| Town ends: name crossed out in red, also if the next place stands above it | -1. One side of the road is enough, because those who leave often see only the back of the sign for those who arrive |
| Begin of a town only on the left | Ignored: it belongs to another road or a path. If both sides have the sign, one that can be read is enough |
| End of a town far on the left, up to 16 m | Counts, it often stands there alone, behind lanes and a cycle path. All other signs count up to 8.5 m |
| Only the crossed out lower half is there | The end of a diversion (457.2): ignored. The colour beside the upper corners tells it |
| Limit sign or zone sign at the same place, or behind the town sign | Counts more than the town sign |
| Higher limit more than 10 m before the beginning of a town | Ends there: 50 |
| Something hangs below the town sign or close to it that looks like a limit, but it, its plate or its place is not clear | Unknown |
| Round end sign where a town begins | The town counts |
| Beginning and end at one place | From one town into the next: 50 |
| The same kind of town sign again within 40 m | One sign that was followed twice. The second time changes nothing |
| Readable size | At least once 20 pixels high |
| Real size | 0.45 to 1.3 m high. The width is not used, because it shrinks when the sign is turned |
| Faster than 110 km/h | Ignored, nobody passes a town sign like that |
| More than 85 km/h for 300 m after a 50 from a town sign | Unknown: the end of the town was missed |

A limit ends with

- the next sign or an end sign,
- a turn of 60 degrees or more within 100 m, or 5 km without a new sign,
- 5 seconds without pictures, because a sign may have stood there. 3 seconds are enough if a sign was in sight before,
- a bend of 80 degrees or more within 400 m, as on the ramp of a motorway, if the car then drives more than 1.3 times the
  limit and more than 75 km/h,
- 300 m at more than twice the limit: then an end sign was missed or the town has ended.

| Case | Behaviour |
|---|---|
| Plate "bei Nässe" (when wet) | Shown with `wet_only`, unless a lower limit already applies |
| Plate with hours | Not shown, because the reader does not know the hours. If the sign is lower than the shown limit, the limit becomes unknown |
| Plate for lorries, weights, with an arrow or "Ausfahrt" (exit) | Ignored |
| Weight, axle load, width, height, length or distance in a red ring ("30 t", "2 m") | Never a limit. The last limit stays |
| Board for lanes at road works (500 to 551) | Never a limit and never an end sign. The last limit stays |
| Round sign printed on such a board (80, 2 m, end of 80, ... on the line of a lane) | Ignored, see below |
| Plate with a reason or a length | Like no plate |
| Plate that cannot be read | Ignored |
| The same sign twice on one side of us | Belongs to a parallel road, ignored |
| Sign more than 5.5 m to the right that we pass 2.4 times faster than it allows | Belongs to an exit, ignored |
| Gantry with different numbers | The one above our lane counts. If none is clearly above us: ignored |
| Two different signs at one place, equally near | Unknown |
| Faster than 80 km/h, and more than four times as fast as the sign allows | Ignored: nobody is asked for that. It is a yard, or a letter that looks like a 5 |

**Round signs printed on boards for lanes.** Such a sign is for one lane, and the app does not know in which lane the car is. Showing
it can be wrong in both directions: "80" for the left lane is no limit for the right one, and the printed end of a limit would delete
a limit that still applies. So the board changes nothing: the limit from before stays. This is the same decision as for plates with
an arrow and for gantries without a sign above us. The price: if only such a board announces a lower limit for our lane, the
old and higher limit stays on the display until the next sign on a pole.

**Not read:**

- Town signs of other countries: white in Austria, France, Italy, Poland and others, blue in the Netherlands and Switzerland.
  They are ignored, so **outside Germany the limit in towns stays unknown** until a round sign comes.
  Countries with yellow town signs, for example Slovenia and Croatia, were not tested.
- The green place-name sign 385. It sets no limit.
- The name of the town.
- Start and end of motorways, living streets (blue sign, walking speed), limits painted on the road.

A turn inside a town makes the limit unknown, although 50 still applies there. "Zone 30" ends only by its end sign or a town
sign, and that end sign is often missed, see "Known limits". Values other than 5, 10, 20, ... 130 (15, 25, 45 in France) are
rejected on purpose. Signs are not read while the speed of the car is unknown.

## The network

Four small networks. They are trained and kept in one file, `signs.onnx` (opset 17). `to_tflite.py` makes the three files of the
app from it: both finders are in the first one, because they share a layer.

| Part | Input | Output |
|---|---|---|
| Finder | Strip of the picture, from 0.35 focal lengths above the horizon to slightly below it | For every 8 x 8 pixels: is here a limit or end sign, its exact centre and diameter |
| Reader | Each found sign as 40 x 40 pixels and the area below it as 64 x 48 pixels | One of 14 limits, end sign, something else; kind of the plate; correction of centre and diameter |
| Finder of town signs | The same strip and the first layer of the other finder | For every 16 x 16 pixels: is here a town sign, its exact centre, width and height |
| Reader of town signs | At most 4 found boards as 64 x 48 pixels | Town begins, town ends, something else; correction of centre, width and height |

The reader of round signs sees where the line of a lane comes out of a printed sign, above it in the first view and below it in the
second one. It calls the sign "something else". That does most of the work. The part for the plates calls the line below a plate with
an arrow. It is the second evidence, and it is weaker, because a sure answer cost real signs: it took dark poles in front of a bright sky
for such a line. Without it a clearly visible printed "60" was still shown.
Inputs are RGB from 0 to 255, the scaling is inside the network. If the correction is large, the sign is read a second time.

## Training data

Most signs in the training pictures are drawn. The exceptions are 158 round limit signs and 160 town signs in street pictures, many
things in real pictures that only look like a sign, and about 3900 French signs from a collection of cut out signs.

| What | Source | Licence |
|---|---|---|
| German signs and plates | Drawings of the official signs from [Wikimedia Commons](https://commons.wikimedia.org) and the package `@road-signs/de` 0.2.0 | Official works, section 5 UrhG (free); package MIT |
| Digits, place names and texts of other signs | Fonts D-DIN, Barlow, Barlow Condensed, Barlow Semi Condensed, Alatsi, Archivo Narrow, Dosis, Francois One, Heebo, Overpass, PT Sans, Public Sans, Rubik, Saira, Share Tech Mono, Viga | SIL Open Font License 1.1 |
| The same | Font Roboto Condensed | Apache License 2.0 |
| Backgrounds | 1300 street pictures from France, from [Panoramax](https://panoramax.xyz), ids in `backgrounds.txt` | Etalab Open Licence 2.0 (source has to be named) |
| Backgrounds of the town signs, real town signs, 158 real limit signs and real look-alikes | 6325 street pictures from Germany, Panoramax, server of the IGN, ids of the sequences in `backgrounds.txt` | Etalab Open Licence 2.0 (source has to be named) |
| Real French signs: 1994 limits, 545 ends, about 1370 weights, axle loads, widths, heights and bans | [`Panoramax/classified_fr_road_signs`](https://huggingface.co/datasets/Panoramax/classified_fr_road_signs), every second picture of up to 400 of a kind, training part only | Etalab Open Licence 2.0 (source has to be named) |
| Backgrounds | 280 frames from 14 of the 18 development drives (comma2k19) | MIT |

`artwork.py` draws the round signs: 14 values in several digit shapes, prohibition signs with other content, end signs in German and
French style, black LED signs, stickers of lorries, zone boards, plates, round signs on plain panels, priority signs from fresh to nearly
white, and boards for lanes with and without round signs printed on them. Weights, axle loads, widths, heights, lengths and distances
(262 to 266, 273 and the French and Austrian forms) are drawn with the numbers of the limits most of the time: "t" or "m" beside the number,
below it, small or large, with a lorry, an axle or arrows. Yellow signs for the weight of military vehicles at bridges, round clocks
and company signs are look-alikes, too. Two official drawings from 1970 with a small "km" behind the number are left out, see
"Weights are no limits". The boards
for lanes are made from random lines, bends and arrows. The official drawings of them (500 to 551) are kept out of the training, so
that the test below shows what happens with shapes that the network has never seen.
`scene.py` puts them into the backgrounds with perspective, light, shadow, dirt, stickers, rain drops, fog, glare at night,
motion blur, noise, sharpening, JPEG errors, partial cover and sizes from 9 to 130 pixels. Of the look-alikes up to a half is covered,
of the limits up to a quarter.

`boards.py` draws the yellow boards. Town signs: real and invented names, one to four lines with district and municipality,
second name in small letters, black or no inner frame, end signs with a name crossed out in red alone or below the next place
with arrow and distance, also with a white upper half. Look-alikes, about as many: direction signs (415, 418, 419), tables
(434, 436, 438, 439, 442, 453), diversion boards (454, 455, 457), boards of building sites, advertising, sides of yellow vans and
lorries, number plates, street names, yellow things without text, the green sign 385 and the town signs of other countries.
`board_scene.py` puts them into the backgrounds, from 9 to 78 pixels high.

`mine_boards.py` looks for real town signs and for look-alikes in the German pictures. Every place that the network took for a
town sign was looked at by eye: 77 pictures of an entry and 83 of an end are used, each in ten views, 392 places that nobody can
tell for sure are left out. 5000 of 10178 other places are used as examples of "no town sign".

`mine.py` does the same for round signs. In 3624 of the German pictures the finder saw 23873 places. All that the reader took for an
end sign (618), and the likely ones among the others, were looked at by eye. 10114 things are used as look-alikes: trees, windows, roofs,
wheels, lane markings, bollards, triangles. 158 readable limit signs are used with their value. Places with much red in the ring
that the reader rejected (3455) are left out, because some are real signs that are only blurred. For the last training 10261 of these
places and 227 limits were used without a label: the new reader has to answer there like the reader before. 9 misread limits got
their value, 9 doubtful ones were left out.

`french.py` takes the real French signs. The weights, sizes, bans and limits have labels, the end signs only have to stay as they are.

The pictures of the collection come from the same streets again and again, so its validation part may show signs that the training has
seen in another picture.

Not used because the licence does not clearly allow commercial use: GTSRB and GTSDB (no licence that says so),
Mapillary Traffic Sign Dataset (non-commercial). LISA has only US signs. The pictures from Panoramax with the licence
CC BY-SA 4.0 are used for tests only.

## Results

One case is one passed sign. It is *right* if the display changes to its value (or stays quiet, if the sign is not for us),
*silent* if a sign that counts is missed, *wrong* if anything else is shown. For the signs that count (a limit or end sign for
us): recall = right / all of them, precision = right / (right + all wrong cases, also those with other signs).

The readers were trained twice more after the first tests: both of them for boards at road works, and at last only the reader of the round
signs, for weights. The finders and the reader of the town signs did not change in the last training. "Before" in the next part means
the readers after the training for boards. The tables further down say which readers they belong to.

### Weights are no limits (last training)

**The mistake.** The training before had only one official drawing of a "40". It is from 1970 and has a small "km" behind the number. More than
a third of all drawn 40s looked like that, so the network had learned that small letters behind a 40 mean nothing. And the drawn weights hardly
ever had a number that is also a speed. Both are changed. The price: a sign from that time with "km" on it is often missed now, see below.

**Drawn signs in real drives**: written by a second program with other fonts, other shapes and other places of the letters than
`artwork.py`. Real limits stand between them, so that a deleted limit is noticed, too. "Wrong" is a changed or deleted limit. Four
drives, two of them at night, both versions with the same pictures. No seed was used
for training, and none for a choice before the last step, except those of the check below (4101 to 4302 and 2401 to 2405), which had shown the mistake.

| Drawn | Wrong before | Wrong now |
|---|---|---|
| "30 t", 2.5 pictures per second, seeds 8001-8003 | 31 of 161 (19.3 %) | 0 of 161 (0.0 %) |
| "30 t", 10 pictures per second, seeds 8011-8012 | 22 of 108 (20.4 %) | 1 of 108 (0.9 %) |
| Weights, axle loads, widths, heights, lengths and distances, three quarters of them with the number of a limit, 2.5 pictures per second, seeds 8101-8103 | 15 of 158 (9.5 %) | 0 of 158 (0.0 %) |
| The weights 40, 60 and 80 t of the check below, seeds 4101-4104, 4301-4302 | 10 of 131 (7.6 %) | 0 of 131 (0.0 %) |
| Other weights and sizes of the check below, seeds 4101-4104, 4301-4302 | 2 of 188 (1.1 %) | 0 of 188 (0.0 %) |
| One digit and a "t": "3 t", "6 t", "8 t", "9 t", seeds 8903-8904 | 1 of 107 (0.9 %) | 0 of 107 (0.0 %) |
| Round clocks, seeds 2401-2405 | 7 of 33 (21.2 %) | 1 of 33 (3.0 %) |
| Round company signs, some with a slash, seeds 2401-2405 | 3 of 44 (6.8 %) | 3 of 44 (6.8 %) |

Together 1 of 853 signs of this kind is wrong now. For "30 t" alone it is 1 of 269, which only
proves less than 1.8 % (with 95 % certainty). The wrong one is half covered, and just the half with the "t": nothing but the place of the number tells it
from a 30. **The check below had other drawings and a worse result**: 5 of 533 (0.9 %), and those signs were in full view.

**Clocks and bridges.** 1 of 33 round clocks deletes the limit now, before it was 7. Company signs are as before, 3 of 44. The one thing at a beacon
is no mistake: the 130 that is shown there really stands in front of it. Yellow signs for military vehicles changed no limit in 105 tries, not
before and not with the version before the last step. In single views 10 % of them look more like a limit than like anything else (before 19 %).

The version before the last step had been measured with most of these seeds. It took 3 of 17 signs "9 t" for a 90 (seeds 8901-8902), that is why
there was a last step.

**From which size the "t" can be read.** The same numbers with and without a "t" beside them, 250 single views for every size, blurred,
turned and noisy like in the street:

| Pixels | 9-11 | 11-13 | 13-15 | 15-18 | 18-22 | 22-27 | 27-34 | 34-45 | 45-64 |
|---|---|---|---|---|---|---|---|---|---|
| Weight read as a limit, before | 66 % | 64 % | 68 % | 64 % | 64 % | 64 % | 57 % | 58 % | 54 % |
| Weight read as a limit, now | 21 % | 7 % | 4 % | 4 % | 3 % | 0.4 % | 0 % | 0 % | 0 % |
| The same surely (over 90 %), before | 26 % | 32 % | 42 % | 42 % | 48 % | 46 % | 45 % | 46 % | 42 % |
| The same surely, now | 2 % | 0 % | 0 % | 0.4 % | 1 % | 0 % | 0 % | 0 % | 0 % |
| Limit read surely, before | 65 % | 85 % | 94 % | 100 % | 100 % | 100 % | 100 % | 100 % | 100 % |
| Limit read surely, now | 64 % | 85 % | 94 % | 100 % | 100 % | 100 % | 100 % | 100 % | 100 % |

Below 11 pixels the letter is one or two pixels wide, and every fifth view is wrong. From 13 pixels on it is 1 view of 25, from 22 pixels on
1 of 250. With the drawings of the check below it is still 1 of 25 to 40 for large views. A limit needs a view of 20 pixels, and large views count
more, so no extra rule for weights was added in `sign_track`.

**Real pictures.** Only six real signs of this kind were found (Panoramax, CC BY-SA 4.0, tests only). Four are "40 t", 16 to 42 pixels
large: the reader before took them for a 40, now not one of 160 views is a limit. A "6 t" of 34 pixels with the letter close to the digit was a
60 in 55 % of the views, now in 15 %. **Not solved**: a ban for lorries behind a bush is read as a limit in 68 % of the views, before it was 72 %.
Of 100 French weights in the validation part 1 is surely read as a limit, before it was 2.

**What must not get worse.** The same tests as for the training before:

| Test | Before the training for boards | Before | Now |
|---|---|---|---|
| Real signs A: right, silent, wrong | 29, 9, 0 | 29, 9, 0 | 30, 8, 0 |
| Real signs B: right, silent, wrong | 15, 12, 1 | 15, 12, 1 | 16, 11, 1 |
| T: entries of 29, ends of 26 | 16, 13 | 16, 14 | 16, 14 |
| U: entries of 50, ends of 39 | 27, 24 | 28, 23 | 27, 24 |
| Second check: entries of 48, ends of 49 | 22, 26 | 22, 24 | 22, 25 |
| The same for the view of a phone: entries of 27, ends of 13 | 16, 8 | 17, 8 | 17, 8 |
| Round limits and ends that are shown near signs of road works | - | 67 | 68 |
| Drawn round signs, seeds 421-422: silent, wrong | 5, 1 of 52 | 0, 2 of 50 | **5**, 1 of 53 |
| Drawn round signs, seeds 5101-5102: silent, wrong | 4, 2 of 54 | 4, 0 of 54 | 5, 0 of 54 (version before the last step) |
| Drawn town signs, seeds 3201-3202, 43 that count: silent, wrong | 5, 0 | 6, 0 | not measured |
| Real French limits: right, right and sure, wrong and sure | 80.6 %, 66.3 %, 0.20 % | 81.9 %, 69.9 %, 0.10 % | 86.3 %, 74.2 %, 0.20 % |
| Real French ends: right, right and sure, wrong and sure | 73.8 %, 69.8 %, 0 | 73.1 %, 66.1 %, 0 | 74.1 %, 69.1 %, 0 |
| Other real French signs that are surely read as a limit or end | 121 of 6602 | 82 of 6602 | 106 of 6602 |
| The 321 places of the check below, one view: limits right of 214, other things read as a limit or end of 77 | 193, 33 | 193, 12 | 198, 7 |
| 18 development drives (USA) as they are, 2.5 and 10 pictures per second | 0 limits shown | 0 limits shown | 0 limits shown |

| Drawn, may change nothing | Wrong before | Wrong now |
|---|---|---|
| Boards for lanes with other limits or ends, 2.5 pictures per second, seeds 8803-8804 | 0 of 106 (0.0 %) | 1 of 106 (0.9 %) |
| Zebra crossings, barriers, beacons, mirrors, backs of signs and other things, seeds 2401-2405 | 1 of 187 (0.5 %) | 1 of 187 (0.5 %) |

| Drawn, has to be shown | Missed or wrong before | Missed or wrong now |
|---|---|---|
| Limits that are small (0.42 to 0.6 m), worn, blurred, turned, partly hidden, seeds 8401-8402 | 16 of 89 (18.0 %) | 18 of 89 (20.2 %) |
| End signs, and ends of the ban for overtaking, that do not count, seeds 8601-8602 | 7 of 87 (8.0 %) | 9 of 87 (10.3 %) |
| The limits between the signs with weights and sizes, seeds 8001-8003, 8011-8012, 8101-8103 | 3 of 106 (2.8 %) | 0 of 106 (0.0 %) |

**Real French signs**: more limits are read right and surely, but that proves less than it seems: limits of the same collection were in the
training for the first time, perhaps some of the same signs. The ends were in it without labels. Of the 106 other signs that are surely read as a limit
or an end all but 3 are signs for zones, that do begin or end a limit.

**Won and lost** near T, U and the second check, looked at by eye, all won ones are real signs:

| Round limits and ends | Lost | Won |
|---|---|---|
| T | 1 | 1 |
| U | 3 | 3 |
| Second check | 1 | 1 |
| The same for the view of a phone | 1 | 2 |
| Near road works | 0, and the "30, 22-6 h" that was shown as if it was always valid is gone | 2 |

In two of them "general rules" stood behind the end of a town and now the 50 is shown that stands there. In U a 30 beside a town sign is missed, and
50 is shown there.

**Limits with "km" from 1970 are often missed now, and that is worse than before.** The drawn round signs of seeds 421-422 and 5101-5102 are the
official drawings, and those of 1970 are among them. With seeds 421-422 5 signs are silent, before it was none: two 40 and one 80 with the small
"km", a 90 "when wet" and an end of 50. With seeds 5101-5102 two 50 with "km" are new among the 5 silent ones. A prohibition sign that was read as
130 is not read any more, the 50 "when wet" is still shown as if it was always valid.

**Not better**: the three signs "30 zone" of the training before are still not shown. **A little worse, but within what chance does**: small and worn
drawn limits, drawn end signs, one drawn board for lanes with a printed "30" that is half hidden, and one more of 995 French limits that is surely
read as another number.

**Not measured again with the last step**, only with the version before it: the drawn round signs of seeds 5101-5102 and new limits on their own (2 of 44
missed, before 3). The end of a diversion, boards for lanes without round signs and drawn town signs were not measured again at all.

### Check of the last training

Another examiner built everything again and used other seeds and other drawings: digits cut out of the official signs, other fonts, a "t" from 0.45
to 1.0 times the height of the digits. Three versions saw the same pictures. 133 real limits stood between the weights and sizes, and
every version read each of them right.

| Drawn, may change nothing | Before the training for boards | Before | Now |
|---|---|---|---|
| "30 t", 2.5 pictures per second, seeds 9101-9103 | 26 of 162 | 28 of 162 | 1 of 162 |
| "30 t", 10 pictures per second, seed 9111 | 10 of 54 | 10 of 54 | 0 of 54 |
| Weights, axle loads, widths, heights, lengths, distances, seeds 9201-9203 | 11 of 158 | 9 of 158 | 2 of 158 |
| The same, 10 pictures per second, seed 9211 | not measured | 9 of 51 | 1 of 51 |
| The same, small (0.42 or 0.5 m) and blurred, seeds 9301-9302 | 13 of 108 | 15 of 108 | 1 of 108 |
| Boards for lanes with other limits or ends, seeds 9701-9702 | not measured | 0 of 105 | 0 of 105 |
| Boards for lanes with other lines and with limits and ends (`own_printed`), seed 9711 | not measured | 1 of 55 | 1 of 55 |
| Zebra crossings, barriers, round clocks, company signs and other things, seeds 9741-9742 | not measured | 3 of 106 | 1 of 106 |

| Drawn, right | Before the training for boards | Before | Now |
|---|---|---|---|
| A limit on one pole with a weight or a size, seed 9601 | 46 of 53 | 47 of 53 | 52 of 53 |
| Limits that are small, blurred, turned, partly hidden, seeds 9401-9402 | 62 of 88 | 63 of 88 | 64 of 88 |
| Limits on their own, seed 9501 | not measured | 38 of 42 | 38 of 42 |
| End signs, seeds 9721-9722 | not measured | 61 of 67 | 61 of 67 |
| A limit or an end beside a board for lanes, seeds 9731-9732 | not measured | 86 of 90 | 86 of 90 |
| Begin of a zone (274.1), seeds 9801-9802 | 40 of 59 | 48 of 59 | 45 of 59 |
| **End of a zone (274.2)**, seeds 9801-9802 | 28 of 37 | **16 of 37** | **18 of 37** |

The five wrong ones are all in full view: a "30 t" with a "t" of less than half the height of the digits, a "90 t" that is small and dark, a "120 t", and
a "100 t" and a "130 t" with the "t" below the number.
Among the other things one case is left out: a real limit stands just in front of a beacon and is shown, as it should be.

**Single views**, 1500 weights and sizes and 1500 limits with the same number in the same place, blurred, turned and noisy, a third of them at night:

| Pixels | 12-16 | 16-20 | 20-26 | 26-34 | 34-46 | 46-64 |
|---|---|---|---|---|---|---|
| Weight or size read as a limit, before | 26 % | 47 % | 43 % | 41 % | 48 % | 43 % |
| The same, now | 10 % | 11 % | 6 % | 4 % | 2 % | 2 % |
| The same surely (over 90 %), before | 8 % | 22 % | 26 % | 28 % | 34 % | 35 % |
| The same surely, now | 0.8 % | 1.2 % | 1.2 % | 0.8 % | 0.8 % | 0.8 % |
| Limit read right, before | 65 % | 92 % | 97 % | 100 % | 100 % | 100 % |
| Limit read right, now | 67 % | 92 % | 98 % | 100 % | 100 % | 100 % |

So the mistake is much rarer now, but it does not vanish for large signs. Of the 21 views above 26 pixels that were still read as a limit, 14 show a
number with three digits.

**New real pictures** (Panoramax, tests only, 303 pictures near places where OpenStreetMap has such a sign), labelled by eye before the answers were
looked at. Of 126 views of weights, axle loads, widths and heights at 53 places every version misreads one: a "12 t" behind leaves as 120 now and
before, half of a "4 t" as an end before both trainings. Only two of the 126 carry a number that is also a limit, a "10 t" and a "30 t". All versions
reject both, so these pictures say little about the mistake itself. Of 29 other bans none is taken for a limit. Of 36 limits 31 were right before
and 32 are now.

**The end of a zone is read worse since the training for boards.** Of 10 real signs 274.2 in 8 other pictures 8 were read as an end before the
training for boards, 6 after it and 4 now. 3 are read as 30 now, before it was 2. The likely reason: `artwork.py` draws the lines of this sign only inside
its round part. In reality they cross the whole board, and the network has learned from the boards for lanes that a line that leaves the round part means
"something else". The begin of a zone was right in all 24 real views, with every version.

### Boards for lanes at road works (the training before the last)

"Now" in this part and in the next one means the readers after that training. They were measured again after the last one, see above.

**The test** (`test_sequences.py --lanes`): official drawings in their real size, from 70 m to the car, turned, a third
of them dirty, a fifth half hidden. Four drives, two of them at night, 2.5 pictures per second. No board may change the display.

| Boards | Wrong with the readers before (seeds 1001-1010) | Wrong now (seeds 1101-1105) |
|---|---|---|
| Without round signs, `plain` | 22 of 644 (3.4 %) | 0 of 325 |
| With the round signs of the official drawings, `printed` | 35 of 650 (5.4 %) | 0 of 320 |
| With other limits, ends and prohibitions in their place, `other` | 275 of 647 (42.5 %) | 1 of 325 (0.3 %) |

The one wrong answer is a half hidden and dirty board (505-22) with "110" printed on it. So few cases prove less than they seem to:
with 95 % certainty the true share is below 1 % for the first two rows and below 1.5 % for the last one. The networks have never seen
these drawings, but the shares for `mix.py` were chosen with them: a weaker mixture had 5 wrong answers in about 310 boards of the last
kind. With 10 pictures per second, as in the app, 1 of 130 boards of the last kind is wrong (0.8 %, seeds 1201-1202): "80" on a half
hidden 505-21.

**End of a diversion** (457.2 in its real shape, drawn): 0 of 62 are taken for the end of a town, also with the comparison of colours
switched off. The reader before took 30 of 62 without it.

**Gone** since that training: "general rules" from the front of a house, from the overexposed priority sign at night, from a tree in front of
the sky and from the back of a round sign on the left. **Not gone**: the ring of lamps with the letter S (seed 421) is still read as "5".
The rule for signs that allow less than a quarter of our speed does not help there, because the car does 72 km/h.

**Some real signs were lost and others won**, all of them looked at by eye: T 2 and 6, U 4 and 5, second check 4 and 2, the same for
the view of a phone 1 and 3, near road works 4 and 3. Mostly the sign is read as surely as before, but its place or its plate is judged a
little differently, and with one picture every 10 m that decides. **Worse than before**: three signs "30 zone" are no longer shown,
two in the second check and one near road works, although the 30 is read surely. One 30 with hours near road works is shown as if it was
always valid. And at two places a 50 right behind the end of a town was no longer shown, so "general rules" stood there instead.

Two other mixtures were measured as well. With the old part for the plates the printed "60" in `test_signs` was shown. With that part
and a share of 1.2 the boards were ignored, but only 13 signs in B were right. So A, B and the second check had a say in the choice,
and they are no longer independent of it.

### Check of the training for boards

Another examiner built everything again, wrote other drawings (boards for lanes with other lines, other digits and other places of the
round signs) and another judge, and used other seeds. A real limit stood in front of every few objects, so that a deleted limit was
noticed too. Both versions got the same pictures. "Wrong" is a changed or deleted limit. Four drives, 2.5 pictures per second, or 10
where it is said.

| Drawn | Wrong before | Wrong now |
|---|---|---|
| Official boards for lanes without round signs, seed 3001 | 0 of 54 | 0 of 54 |
| Official boards with their own round signs, seeds 2901-2902 | 3 of 109 | 0 of 109 |
| Official boards with limits and ends in their place, seeds 2501-2504 | 86 of 214 | 0 of 214 |
| The same with 10 pictures per second, seed 2505 | 22 of 54 | 0 of 54 |
| Other boards without round signs, seeds 2601-2602 | 1 of 105 | 0 of 105 |
| Other boards with limits and ends, seeds 2101-2104 | 53 of 214 | 2 of 214 (0.9 %) |
| The same with 10 pictures per second, seeds 3101-3102 | 43 of 108 | 1 of 108 |
| Round clocks, seeds 2401-2405 | 10 of 33 | 7 of 33 |
| Round company signs, some with a slash, seeds 2401-2405 | 2 of 44 | 3 of 44 |
| Zebra crossings and numbers on the road, barriers, beacons, arrow trailers, mirrors, backs of signs, timetables, boards with text at road works, seeds 2401-2405 | 0 of 187 | 0 of 187 |
| End of a diversion in its real shape, seed 2701; without the comparison of colours, seed 2702 | 0 of 53; not measured | 0 of 53; 0 of 53 |
| Weights "40 t", "60 t" and "80 t", seeds 4101-4104, 4201-4203 and 4301-4302 | 1 of 189 | **17 of 189** |
| Signs with other weights, widths and heights, bans for lorries and for overtaking, seeds 4101-4104 and 4201-4203 | 2 of 291 | 2 of 291 |

On two of the three wrong boards the printed "60" sits at the tip of an arrow, so that no line comes out below the sign. On the third
one "120" sits in a bend at the edge of the board, at night.

The weights were the reason for the last training.

| Real signs that must still be read, drawn | Right before | Right now |
|---|---|---|
| End signs, seeds 2201-2204 | 125 of 128 | 123 of 128 |
| A limit or an end on its own pole less than 9 m from a board for lanes, seeds 2301-2303 | 117 of 131 | 125 of 131 |
| Limits, seed 2801 | 45 of 45 | 45 of 45 |

**New real pictures** (Panoramax, tests only): 3002 pictures of 47 fast German drives near road works that no test had used. 321
round places where one of the versions saw something were labelled by eye before the answers were looked at.

| | Before | Now |
|---|---|---|
| Real limits read right in the single picture | 193 of 214 | 202 of 214 |
| Real limits read as another number | 6 | 6 |
| Real ends read right | 7 of 7 | 7 of 7 |
| Places on boards for lanes read as an end | 7 of 7 | 0 of 7 |
| Other things read as a limit or an end | 72 of 77 | 19 of 77 |
| Shown limits and ends in the drives, all of them real | 19 | 21 |

The places were chosen because a version saw something there, so the shares are no shares of all signs or things in the street.
About 18600 more pictures were searched for white boards. Together about 37 real boards for lanes and 4 plans of a diversion were
found. In 241 pictures of their surroundings the readers after that training took none of them for a limit or an end. A real end of 70 right beside
such a board is still read.

Real signs A, B, T, U, both second checks and the signs of road works were repeated: the numbers of the part before are the same. The
18 development drives show 0 limits with 10 pictures per second too.

**The drawings of the tests have changed.** The part before was made with the scripts from before, for both versions. The new scripts
draw other scenes with the same seeds: signs in the full light of the car at night, dark poles, boards for lanes among the
look-alikes. With them the drawn round signs give, at 2.5 pictures per second:

| Seeds | Signs that count | Before | Now |
|---|---|---|---|
| 421-422 | 52, now 50 | 5 silent, 1 wrong | 0 silent, 2 wrong |
| 5101-5102 | 54 | 4 silent, 2 wrong | 4 silent, 0 wrong |
| Drawn town signs, 3201-3202 | 43 | 5 silent, 0 wrong | 6 silent, 0 wrong |

The two wrong answers after that training: a 50 "when wet" is shown as if it was always valid, although 40 applies (the readers before did the same),
and a prohibition sign is read as 130. The number of signs that count depends on what is shown before them.

The boards for lanes of the kind `other` with seeds 1101-1102 have 1 wrong answer in 131: "30" is shown at a 515-22.

### Before both trainings

| Test | Signs that count | Others | Recall | Precision |
|---|---|---|---|---|
| Drawn signs in 4 real drives, 10 pictures per second | 162 | 60 | 98.1 % | 100 % (0 wrong) |
| The same, 2.5 pictures per second | 159 | 59 | 96.9 % | 99.4 % (1 wrong) |
| Real signs, German streets, sequences A | 38 | 10 | 76 % | 100 % (0 wrong) |
| Real signs, German streets, sequences B | 27 | 9 | 56 % | 94 % (1 wrong) |
| 18 development drives (USA) as they are, 10 pictures per second | 0 | - | - | 0 limits shown |
| The same twice with 2.5 pictures per second and other errors of motion | 0 | - | - | 0 limits shown |
| The same through the complete engine (`drive_test`, smallest detector) | 0 | - | - | 0 limits shown |

The last two rules for town signs came after these runs. The first test, A and B were repeated with them: every answer is the same.
The run with 2.5 pictures per second and the development drives were not repeated. These rules can only turn a limit into "unknown".
After the repairs of the second check (see below) the 18 drives were run once more with 2.5 pictures per second: 0 limits shown. Seed
201 was repeated with 10 pictures per second (28 signs that count, 1 silent, 0 wrong). The new seeds 421-422 with 2.5 have 50 signs
that count, 1 silent, and one wrong answer: another prohibition sign was read as "5".

**Drawn signs** (`test_sequences.py`, seeds 201-206 and 211-216). Drives and seeds were not used for training. The first run on
these four drives (seeds 101-106) had 3 wrong answers at 159 signs, precision 98.1 %. The rules and the reading of plates were
improved because of that, and the table shows the run with new seeds afterwards. The one wrong sign is a round "80" without red in complete darkness.
With 2.5 pictures per second two signs were just readable enough with `signs.onnx` in ONNX Runtime (98.1 %) and just not with the
rounded numbers of the files in the app.

**Real signs**: 84 signs, looked at by eye, in 12 sequences of pictures from Panoramax (4988 pictures, CC BY-SA 4.0). They are
used for tests only, no picture is part of this repository or of the training. A (6 sequences) was used to tune the rules,
B (6 sequences) was not. The last rules (waiting for 15 m, unknown after 5 seconds without pictures) cost 3 right signs in A
and 2 in B, because these sequences are sparse and have gaps. Before them A had 32 right, 6 silent and B 17 right, 10 silent,
1 wrong. The town signs changed nothing here: the same round signs are right, silent and wrong with and without them. The 6 town signs
that are now shown in A and B are all real ones, but one display is wrong: in `0d8fac00` the next town begins where the last one
ends, its sign is half hidden behind a lamp post, and "general rules" is shown instead of 50.
These sequences are harder than a drive with the app: one picture every 4 to 9 m (median), and speed and heading only from
noisy satellite positions, with sudden jumps of the heading that look like a turn. Two of the silent signs in B are the second sign
of a pair whose value was shown. The network alone read 78 of the 84 signs correctly in two or more pictures. The recall in the
app on European roads is **not measured yet**.
The wrong one: "30" with a length below it and a second plate with hours much further down, which the reader does not see.

A: `0d8fac00`, `0a9bdd4f`, `c22b027d`, `8667906d`, `800af9d0`, `ab3447ce`; B: `cb6de830`, `cf92b21c`, `886db507`, `8a9bff83`,
`0c56c174`, `443d5113` (begin of the sequence ids).

**Real town signs in Germany**: 99 sequences of Panoramax (CC BY-SA 4.0, tests only), chosen because OpenStreetMap has a town
sign beside their way. The sequences were split into two halves before the first result: T to tune network and rules, U for one
last look. No sequence is in both, none is in A, B or the training. "Right" means that 45 m behind the sign the display shows
what applies there. 18 of the 61 town limits in U come from
town signs that are not in the map. They were looked at again: all are real and of the right kind. They do not count for the recall.

| | Pictures | Way | Entries right | Ends right | Town limits shown | Of them not at a town sign |
|---|---|---|---|---|---|---|
| T, tuned with it | 7267 | 91 km | 16 of 29 | 14 of 26 | 43 | 0 |
| U, first run | 9146 | 110 km | 25 of 50 | 20 of 39 | 58 | 0 |
| U, after repairs of the test, networks of the app | 9146 | 110 km | 27 of 50 | 22 of 39 | 61 | 0 |
| Of these: at least 5 pictures in the last 60 m | | | 18 of 31 | 20 of 30 | | |

- **No board was taken for a town sign by mistake**: 109 town limits in T, U, A and B, each looked at by eye. 18000 of the 21400
  pictures are more than 100 m away from every town sign, with yellow direction signs, vans and advertising in them. Still, 109 right
  ones only prove a precision above 97 % (with 95 % certainty).
- Twice in U a town sign was right, but the limit sign at the same place or 40 m behind it was seen in one picture only and missed: 50
  instead of 30, and "general rules" instead of 50.
- **Half of the town signs are missed**, mostly because of the pictures: one every 10 m (median, up to 25 m in some sequences), so
  the last one is often far before the sign, and places with errors of several metres. The network alone read 73 of the 89 signs in
  U correctly in two or more pictures, 86 in at least one.
- The first run on U used `signs.onnx` itself. The files of the app differ from it by rounding: with `signs.onnx` T has 16
  entries and 15 ends right, the repaired U 28 and 23.
- Speed and place come from the satellite positions, the turning of the car from the pictures, in place of the gyroscope of a phone.
- A missed sign mostly leaves the display empty, because nothing was known before. Where a limit was known, it stays: once in T and
  once in U 70 behind an entry, once in T and once in U 50 behind an end.
- Repaired after the first run on U: 12 cameras store whole seconds only. The test program took that for jumps of 200 km/h, and
  nobody passes a town sign like that. One entry was marked with the wrong limit (50 instead of 80, the sign stands in the middle
  of the road). The network and its thresholds were not changed after that run. Four rules were added or changed because of
  drawn signs: a board that is hardly readable no longer hurries the decision about round signs behind it, one town sign that was
  followed twice counts once, and the limit is unknown if a limit seems to hang below a town sign but its plate or its place is not
  clear. For the last three the stored answers of the network were used again, and no shown limit in T and U changed.
- 6 signs in 6 more sequences could not be tested, because the direction of the camera was not found.

T: `04249922`, `09f7b422`, `0ba76a76`, `176d0657`, `177ddcf7`, `1fdfc2ed`, `23280197`, `232d0521`, `245863a2`, `29fba7ce`,
`2a5a9dc9`, `2ce2f4b5`, `2f039289`, `3259f926`, `35d47111`, `4156c6b5`, `453d876d`, `4b99b012`, `4f788eae`, `503605d0`,
`63581b22`, `63eb4449`, `6438689b`, `648d8404`, `65772838`, `81c6d4ca`, `87e5e784`, `88f9296d`, `8babac57`, `8c1ca0a6`,
`8de2e0e3`, `969c1ff7`, `9e93f653`, `a6cbf7c4`, `b74104f1`, `c4aaec62`, `ef487178`, `ffe40de7`.

U: `004432a1`, `022b0d07`, `02b30c6b`, `036b6ccf`, `03a8ae3d`, `04eeee97`, `079d7679`, `0969606e`, `0a45c22e`, `0c115578`,
`10d2f5e0`, `10f8bc78`, `11e47ac2`, `1221e617`, `136a35ea`, `16f77b6b`, `171b2558`, `1bc5b087`, `1c3b2ecb`, `23df5519`,
`2795e44a`, `288c1aed`, `291781de`, `2b467b1a`, `2f8dc729`, `3398ccb3`, `34ff2754`, `3c7f254b`, `3fff2651`, `46185bba`,
`46a0a243`, `49691451`, `4bfab0c7`, `500f9098`, `55559c65`, `55941f8b`, `559c9ba6`, `55f84923`, `564f2180`, `56622031`,
`569a93b9`, `5855347b`, `585e34aa`, `5d394b6b`, `5d88f6b4`, `5f71f5ff`, `60c45551`, `641de11b`, `65f88fac`, `67df067d`,
`6caf3568`, `7076aaa8`, `78263113`, `97327d0a`, `acbb2ef9`, `afb5ba50`, `b456c150`, `d8cddb90`, `e23f265d`, `e5b3b4c3`,
`e6df13ca`.

**Second check in Germany**, after the networks were finished, with sequences that nobody had used before (Panoramax, CC BY-SA 4.0,
tests only, ids in `check_streets.txt`). The signs were labelled by eye before the first run.

| | Pictures | Way | Entries right | Ends right | Town limits shown | Of them wrong |
|---|---|---|---|---|---|---|
| Beside 97 town signs | 7146 | 55 km | 22 of 48 | 26 of 49 | 43 | 1 |
| The same, 58 drives cut to the view of a phone | 2732 | 20 km | 16 of 27 | 8 of 13 | 21 | 0 |
| Beside signs of road works | 10942 | 87 km | - | - | 9 | 0 |

- The one wrong town limit is the sign of a side road, see "Known limits". No other board became a town limit: about 390 yellow and
  orange boards, vans and lamps near road works were looked at.
- Most of these cameras have a very wide view, and the signs are small. That is why more of them are missed than in U.
- Three times an old limit (70, 70 and 80) stayed behind a missed entry. With the view of a phone it was one.
- Three times "general rules" was shown behind the end of a town although a 50 stands there, because that sign was missed.
- 111 round limits were shown, 109 of them are real. The two wrong ones are "general rules": the front of a house in a narrow street,
  and a priority sign that was overexposed at night.
- Four things were repaired because of this check: the end of a diversion, the ends of towns far on the left, a higher limit
  shortly before the beginning of a town, and gaps of 3 to 5 seconds with a sign in sight. The reach of 16 m was chosen with these
  pictures, T and U, so the 26 ends are not independent of it. Before it was 24. All 14 displays that it added in all sets
  are real and for our road.
- With these rules T has 16 entries and 13 ends right (one is unknown now because of a gap of 3 seconds), U 27 and 24, and A and B show one more real end of a town.
- The end of a diversion (457.2) in its real shape, drawn, 2.5 pictures per second: 30 of 62 were taken for the end of a town
  before, 0 of 62 now. The only two real ones that were found were both taken for it before and are both ignored now. The size of
  the difference in colour was chosen with 673 pictures of real ends (2 of them are lost), these two, and drawn ones.

**Drawn town signs** (`test_sequences.py --towns`, the four drives from above):

| Seeds | Pictures per second | Signs that count | Others | Recall | Precision |
|---|---|---|---|---|---|
| 303-306 | 10 | 94 | 56 | 95.7 % | 97.8 % (2 wrong) |
| 311-314 | 2.5 | 98 | 51 | 94.9 % | 97.9 % (2 wrong) |
| 321-324 | 10 | 100 | 47 | 92.0 % | 96.8 % (3 wrong) |
| 331-334 | 10 | 98 | 51 | 98.0 % | 99.0 % (1 wrong) |
| 341-344 | 2.5 | 105 | 42 | 85.7 % | 95.7 % (4 wrong) |
| 351-354, final rules | 10 | 99 | 52 | 93.9 % | 98.9 % (1 wrong) |
| 361-366, final rules | 2.5 | 154 | 66 | 87.0 % | 100 % (0 wrong) |
| 401-404, before the repairs of the second check | 2.5 | 102 | 44 | 87.3 % | 97.8 % (2 wrong) |
| 401-404, rules of the app | 2.5 | 102 | 44 | 87.3 % | 98.9 % (1 wrong) |
| 411, rules of the app | 10 | 21 | 16 | 85.7 % | 94.7 % (1 wrong) |

Every run had new seeds. The network was the same in all of them, the rules were changed after 303-306, after 321-324 and after
331-344, because of the wrong answers there. The wrong ones of 401-404 are a crossed out word and a board for changed lanes, both
"general rules", the one of 411 is a town sign that was placed 22 m too early. The 13 wrong ones of the first seven rows:

- 7 times the limit on the post of the town sign was missed, or its plate or place was not clear, and the town sign counted. These 7
  places were run again with the final rules: 6 show nothing or unknown now, one still shows 50 instead of 90, because the limit was
  placed 3 m beside its post.
- 3 times a town sign was placed up to 31 m from where it stands. The value was right, but came too early or twice.
- 2 times the end of a diversion was taken for the end of a town, see below.
- Once a board of road works was taken for the beginning of a town.

**Single pictures of real French signs** (validation part of `Panoramax/classified_fr_road_signs`, Etalab Open Licence 2.0,
not for training, but to compare versions of the network):

| | Pictures | Found | Right | Right and sure (over 90 %) | Wrong and sure |
|---|---|---|---|---|---|
| Limits | 995 | 97.1 % | 80.6 % | 66.3 % | 0.20 % |
| End signs | 301 | 84.1 % | 73.8 % | 69.8 % | 0 |

Of 5504 other signs, 108 were surely read as a limit or end sign. About 93 of them are zone boards that do carry this number.

**Check scenes** (drawn, not used for training). Finder: 72 % of the signs of 9 to 12 pixels, 86 % up to 16, 97 % up to 24, 98 %
above; 0.15 false places per picture, which the reader then has to reject. Reader at 24 pixels: 96.7 % right, 0.35 % wrong and sure.
Finder of the town signs: 81 % of those of 9 to 12 pixels height, 91 % up to 17, 97 % up to 27, 99 % above; 0.10 places per picture
where nothing is, and 40 % of the other boards. Reader of the town signs: 94 % right at 9 to 13 pixels height, 98 % up to 19, 96 %
up to 29, 99 % above. Up to 3 % of the other boards are surely taken for a town sign in a single picture: drawn boards of road
works that nobody could tell apart. The rules above need several pictures.

**Time**: 10.0 ms per picture, 2.2 ms of them for the town signs (processor time of one thread with reading the picture from a pipe,
200 pictures of German streets, 1280 x 720 pixels, 2.1 GHz server processor). While other programs kept that processor busy
it was 12.3 ms and 2.6 ms. Not measured on a phone.

The C++ code and the training code give the same results: with `signs.onnx` at most 0.00006 difference in a probability and 0.0002
pixels in place and size, 58 signs in real pictures. The files of the app have weights of 16 bits: for 43 yellow boards in real
pictures at most 0.014 difference in a probability and 0.09 pixels.

## Known limits

- "Abfahrt" and sometimes "Ausfahrt" (exit) below a sign are read as a harmless text. Then the limit of the exit is shown.
- Only one sign diameter below the sign is searched for plates. A second plate further down is not seen.
- A sign on a wrong lane, for example "80" for the exit, is only rejected if it stands far to the right and is much too slow
  for the current speed, or if the same sign stands on both sides of the exit.
- With few pictures per second or a bad heading many signs are missed. The reader needs a speed with less than 3 m/s uncertainty.
- Before the direction of the camera is calibrated, places are less exact and more signs are missed.
- 5 and 10 km/h did not occur in the drawn drives, 20 only twice, 10 once among the real German signs.
- After a sign the limit appears 15 m later or more.
- The yellow sign for the end of a diversion (457.2, "Umleitung" crossed out in red) looks like the lower half of the end of a
  town. The network knows it now, and the comparison of colours in `sign_net` is the second line. In front of a wall in exactly the
  yellow of the sign neither of them is safe.
- About 37 real boards for lanes were found after the training for boards, and none of them was misread. None had a speed printed on it, so
  that case is tested with drawings only. 143 more official drawings of such boards could not be loaded from Wikimedia Commons and are
  not part of the test.
- **Weights that look like speeds**: a "30 t" of which just the half with the "t" is covered can still be shown as 30 (1 of 108 with 10 pictures
  per second). Below 11 pixels the "t" cannot be read at all. A real "6 t" with the letter close to the digit is read as 60 in 15 % of the
  single views, a real ban for lorries behind a bush as a limit in 68 %. Only six real signs of this kind
  could be tested, and two more in the check. There 5 of 533 drawn signs were shown as a limit, all in full view, for example a "30 t" with a small "t".
- **The end of a zone (274.2) is often missed**, about twice as often as before the training for boards. Then 30 stays on the display until the next
  sign, a turn, or 300 m at more than twice the limit. See the check of the last training.
- Old limits with a small "km" behind the number (1970) are read less surely now and are often missed.
- One of 33 round clocks and 3 of 44 round company signs, some with a slash, are read as "general rules" and delete the limit. The badge
  on the back of a car is read like that as well, but it hangs too low to count.
- A round sign printed on a board for lanes is ignored, also if it is the only one that announces a lower limit for our lane.
- The town sign of a side road on the right counts for us if it stands less than 10 m to the right and faces us. Seen once in the
  real pictures: 50 came 60 m too early.
- The end of a town at another road 8.5 to 16 m to the left would count for us. None was seen in the real pictures.
- The end of a town with a white upper half in front of a bright sky can be taken for the end of a diversion and is missed then.
- If a limit sign stands with a town sign and is not seen, or is placed 3 m or more beside it, the town sign counts: 50 is shown
  instead of 30 or 70.
- A town sign is only used if it is seen in two pictures, once at least 20 pixels high. If the end of a town is missed, the 50
  stays until the next sign, a turn, or 300 m faster than 85 km/h.
- Only few of the real pictures of town signs were taken at night or in rain. The signs of the training at night are drawn.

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
```

The town signs came later. The finder of the round signs gives their finder its first layer and stays as it is.
`germany` holds the pictures of the second list in `backgrounds.txt`.

```
B="python make_scenes.py --boards --art art --fonts fonts"
A="--check town_check.npz"
$B --back streets --back drives --count 1200 --seed 99 --out town_check.npz
$B --back streets --back drives --count 3500 --seed 1 --out a.npz
python train_boards.py finder --first finder.pt --scenes a.npz $A --steps 2000 --out board_finder.pt
python train_boards.py reader --scenes a.npz $A --steps 1500 --out board_reader.pt

# Real town signs and look-alikes. Look at the sheets, note the numbers of the town signs.
F="--first finder.pt --finder board_finder.pt --reader board_reader.pt"
python mine_boards.py find $F --back germany --out mine --limit 0.25
python mine_boards.py sort --back germany --out mine --town town.txt --end end.txt --unclear unclear.txt --copies 10
$B --holes mine/holes.json --back germany --back streets --back drives --count 6000 --seed 2 --out b.npz    # [2, 3, 4]: b, c, d.npz
R="--scenes a.npz --scenes b.npz --scenes c.npz --scenes d.npz --real mine/real.npz $A --share 0.35"
python train_boards.py finder --first finder.pt $R --start board_finder.pt --steps 4500 --out board_finder.pt
python train_boards.py reader $R --start board_reader.pt --steps 4500 --out board_reader.pt

# The better network finds town signs that were overlooked before and taught as look-alikes.
python mine_boards.py find $F --back germany --out mine --limit 0.15
python mine_boards.py sort --back germany --out mine --town town.txt --end end.txt --unclear unclear.txt --copies 10 --likely 3000 --any 2000
$B --back streets --back drives --count 5000 --seed 5 --out e.npz
$B --holes mine/holes.json --back germany --back drives --count 7000 --seed 6 --out f.npz
R="--scenes e.npz --scenes f.npz --real mine/real.npz $A --share 0.4"
python train_boards.py finder --first finder.pt $R --start board_finder.pt --steps 5000 --rate 2.5e-3 --out board_finder.pt
python train_boards.py reader $R --start board_reader.pt --steps 5500 --out board_reader.pt
```

Boards for lanes, the end of a diversion in its real shape and look-alikes from the German pictures came last. Both finders stay as
they are. Before the first step the readers from above are kept as `reader_old.pt` and `board_reader_old.pt`. `e.npz` is the file
of the round signs (seed 22), `f.npz` the one of the town signs (seed 6). The drawings of the boards were improved between the steps, so
a new run gives a similar network, not the same one. The shares of `mix.py` are a choice between two things: more boards that are
ignored, or more real signs that are read. They were chosen with single pictures of real signs, of town signs, and of the official
boards with other numbers printed on them. So these drawings had a say in the choice, although no training step has seen them.

```
# Look at the sheets. real.txt: the numbers of real signs, "12=80" for those with a value that a person can read.
python mine.py find --finder finder.pt --reader reader.pt --back germany --out mine_de
python mine.py sort --back germany --out mine_de --real real.txt
X="--extra mine/crops.npz --extra mine_de/crops.npz --extra mine_de/real.npz"
T="--check check.npz --batch 128 --finder finder.pt --share 0.25 --rate 1e-3 --start reader.pt --out reader.pt"
$S --holes mine/holes.json --count 6000 --seed 51 --out h.npz                              # [51 to 54]: h, i, j, k.npz
$S --holes mine/holes.json --count 5000 --seed 55 --lanes 0.75 --out l.npz                 # [55, 56]: l, m.npz, 57 with 6000: n.npz
$S --holes mine/holes.json --count 5000 --seed 58 --lanes 0.6 --out o.npz
python train.py sign $T $X --scenes h.npz --scenes i.npz --scenes e.npz --steps 4000
python train.py sign $T $X --scenes i.npz --scenes j.npz --scenes k.npz --steps 2500 --keep 2
python train.py sign $T $X --scenes j.npz --scenes l.npz --scenes m.npz --scenes e.npz --steps 3500 --keep 2
T="--check check.npz --batch 128 --keep 2 --start reader.pt --out reader.pt"
python train.py plate $T --scenes j.npz --scenes k.npz --scenes e.npz --steps 3000 --rate 1e-3
python train.py plate $T --scenes k.npz --scenes l.npz --scenes e.npz --steps 3000 --rate 1e-3
python train.py plate $T --scenes m.npz --scenes n.npz --scenes e.npz --steps 3500 --rate 1.5e-3
python train.py plate $T --scenes n.npz --scenes o.npz --scenes e.npz $X --share 0.4 --old reader_old.pt --steps 1400 --rate 1e-3
python mix.py reader_old.pt reader.pt reader.pt --share 1.1 --plate 0.85

$B --holes mine/holes.json --back germany --back streets --back drives --count 6000 --seed 8 --out p.npz
R="--scenes p.npz --scenes f.npz --real mine/real.npz $A --share 0.4 --first finder.pt --finder board_finder.pt"
python train_boards.py reader $R --start board_reader.pt --steps 3500 --rate 1e-3 --out board_reader.pt
python mix.py board_reader_old.pt board_reader.pt board_reader.pt --share 0.7
python nets.py finder.pt reader.pt board_finder.pt board_reader.pt ../bundled/signs.onnx
python to_tflite.py ../bundled/signs.onnx ../bundled                                       # packages: ../convert/README.md
```

Weights came last. Only `sign` is trained, so the answers for the plates stay exactly the same, and with them both finders and the reader of
the town signs. `--old` keeps the certainty for limits and ends, `--same` all old answers in real pictures without a label. The
drawings and the covers were improved between the steps (more and smaller letters, then look-alikes that are half covered, at last "9t" with the letter close to
a single digit), so a new run
gives a similar network, not the same one.

```
cp reader.pt reader_old.pt
python french.py --signs train --finder finder.pt --out french                             # training part of the collection, unpacked
python mine.py find --finder finder.pt --reader reader.pt --back germany --out mine_same
python mine.py same --back germany --out mine_same --real misread.txt                      # look at the sheets: numbers of misread limits
M="$S --holes mine/holes.json"
$M --count 5000 --seed 61 --lanes 0.25 --measures 0.6 --out q.npz
$M --count 6000 --seed 62 --lanes 0.25 --measures 0.5 --out r.npz
$M --count 6000 --seed 63 --lanes 0.3 --measures 0.5 --out s.npz
$M --count 6000 --seed 64 --lanes 0.3 --measures 0.55 --out t.npz
$M --count 5500 --seed 65 --lanes 0.2 --measures 0.65 --out u.npz
$M --count 3500 --seed 66 --lanes 0.2 --measures 0.75 --out v.npz
X="--extra mine/crops.npz --extra french/french.npz --extra mine_same/real.npz --same mine_same/same.npz --same french/french_ends.npz"
T="--check check.npz --batch 128 --finder finder.pt --old reader_old.pt --keep 2 --start reader.pt --out reader.pt"
python train.py sign $T $X --scenes q.npz --steps 1500 --rate 1e-3 --share 0.25            # the French limits only came with the third step
python train.py sign $T $X --scenes q.npz --scenes r.npz --steps 3000 --rate 1e-3 --share 0.25
python train.py sign $T $X --scenes q.npz --scenes r.npz --scenes s.npz --steps 2500 --rate 8e-4 --share 0.3
python train.py sign $T $X --scenes r.npz --scenes s.npz --scenes t.npz --scenes t.npz --steps 3000 --rate 8e-4 --share 0.3
python train.py sign $T $X --scenes s.npz --scenes t.npz --scenes u.npz --scenes u.npz --steps 2000 --rate 7e-4 --share 0.3
python train.py sign $T $X --scenes u.npz --scenes v.npz --scenes v.npz --steps 1200 --rate 7e-4 --share 0.3
python nets.py finder.pt reader.pt board_finder.pt board_reader.pt ../bundled/signs.onnx
python to_tflite.py ../bundled/signs.onnx ../bundled
```

## Test again

`test_sequences.py` needs the folders from above and drives prepared by `core/tools/drive/prepare_drive.py`, and the program
`sign_test` from the build of `core`:

```
python test_sequences.py --art art --fonts fonts --drives drives --names <drive>,<drive> --seeds 201-206 --every 2 \
    --program build/sign_test --model ../bundled/signs.tflite --work out
```

`--every 8` gives 2.5 pictures per second, `--empty` adds no signs: every limit shown there is wrong. `--towns` puts town signs
and other yellow boards beside the road instead of round signs. `--lanes plain`, `printed` or `other` puts boards for lanes there:
without round signs, with those of the official drawings, or with other ones in their place. `--weights` puts weights and sizes in a
red ring there, and a limit now and then. The scripts of every training draw other scenes with the same seeds, so results can only be
compared if both versions of the networks get the same pictures.
