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
| Begin of a zone (274.1) and its end (274.2) | Like a limit and like an end sign |
| Zone for something else ("Umwelt", no stopping, for people on foot) and its end | Changes nothing |
| Board for lanes at road works (500 to 551) | Never a limit and never an end sign. The last limit stays |
| Round sign printed on such a board (80, 2 m, end of 80, ... on the line of a lane) | Ignored, see below |
| Plate with a reason or a length | Like no plate |
| Plate that cannot be read | The sign is ignored. Below an end sign only the plate is ignored: it is most likely the word "ZONE" |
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
sign. Values other than 5, 10, 20, ... 130 (15, 25, 45 in France) are
rejected on purpose. Signs are not read while the speed of the car is unknown.

## The network

Four small networks. They are trained and kept in one file, `signs.onnx` (opset 17). `to_tflite.py` makes the three files of the
app from it: both finders are in the first one, because they share a layer.

| Part | Input | Output |
|---|---|---|
| Finder | Strip of the picture, from 0.35 focal lengths above the horizon to slightly below it | For every 8 x 8 pixels: is here a limit or end sign, its exact centre and diameter |
| Reader | Each found sign as 40 x 40 pixels and the area below it as 64 x 48 pixels | One of 14 limits, end sign, something else; kind of the plate; correction of centre and diameter, from one part for limits and from another one for everything else |
| Finder of town signs | The same strip and the first layer of the other finder | For every 16 x 16 pixels: is here a town sign, its exact centre, width and height |
| Reader of town signs | At most 4 found boards as 64 x 48 pixels | Town begins, town ends, something else; correction of centre, width and height |

The reader of round signs sees where the line of a lane comes out of a printed sign, above it in the first view and below it in the
second one. It calls the sign "something else". That does most of the work. The part for the plates calls the line below a plate with
an arrow. It is the second evidence, and it is weaker, because a sure answer cost real signs: it took dark poles in front of a bright sky
for such a line. Without it a clearly visible printed "60" was still shown.
The end of a zone (274.2) has lines that come out of the round part, too, but they mean the end. The grey ring and their direction set them apart from
the line of a lane. The training needs drawings with lines over the whole board: with lines only inside the ring it learned the opposite.
Inputs are RGB from 0 to 255, the scaling is inside the network. If the correction is large, the sign is read again, a round sign up to three times.

## Training data

Most signs in the training pictures are drawn. The exceptions are 158 round limit signs and 160 town signs in street pictures, many
things in real pictures that only look like a sign, and about 4100 French signs from a collection of cut out signs.

| What | Source | Licence |
|---|---|---|
| German signs and plates | Drawings of the official signs from [Wikimedia Commons](https://commons.wikimedia.org) and the package `@road-signs/de` 0.2.0 | Official works, section 5 UrhG (free); package MIT |
| Digits, place names and texts of other signs | Fonts D-DIN, Barlow, Barlow Condensed, Barlow Semi Condensed, Alatsi, Archivo Narrow, Dosis, Francois One, Heebo, Overpass, PT Sans, Public Sans, Rubik, Saira, Share Tech Mono, Viga | SIL Open Font License 1.1 |
| The same | Font Roboto Condensed | Apache License 2.0 |
| Backgrounds | 1300 street pictures from France, from [Panoramax](https://panoramax.xyz), ids in `backgrounds.txt` | Etalab Open Licence 2.0 (source has to be named) |
| Backgrounds of the town signs, real town signs, 158 real limit signs and real look-alikes | 6325 street pictures from Germany, Panoramax, server of the IGN, ids of the sequences in `backgrounds.txt` | Etalab Open Licence 2.0 (source has to be named) |
| Real French signs: 1994 limits, 545 ends, about 1370 weights, axle loads, widths, heights and bans, 119 begins and 91 ends of a 30 zone | [`Panoramax/classified_fr_road_signs`](https://huggingface.co/datasets/Panoramax/classified_fr_road_signs), every second picture of up to 400 of a kind, training part only | Etalab Open Licence 2.0 (source has to be named) |
| Backgrounds | 280 frames from 14 of the 18 development drives (comma2k19) | MIT |

`artwork.py` draws the round signs: 14 values in several digit shapes, prohibition signs with other content, end signs in German and
French style, black LED signs, stickers of lorries, plates, round signs on plain panels, priority signs from fresh to nearly
white, and boards for lanes with and without round signs printed on them. Weights, axle loads, widths, heights, lengths and distances
(262 to 266, 273 and the French and Austrian forms) are drawn with the numbers of the limits most of the time: "t" or "m" beside the number,
below it, small or large, with a lorry, an axle or arrows. Yellow signs for the weight of military vehicles at bridges, round clocks
and company signs are look-alikes, too. Two official drawings from 1970 with a small "km" behind the number are left out, see
"Training for weights" in `history.md`. Zones are white boards with a round sign: begins, also with a faded red, their ends in grey under three to five
lines or one wide line that cross the whole board, and zones for something else with their ends. The boards
for lanes are made from random lines, bends and arrows. The official drawings of them (500 to 551) are kept out of the training, so
that the tests show what happens with shapes that the network has never seen.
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
that the reader rejected (3455) are left out, because some are real signs that are only blurred. For the training for weights 10261 of these
places and 227 limits were used without a label: the new reader has to answer there like the reader before. 9 misread limits got
their value, 9 doubtful ones were left out. The last training did the same with 4120 places, 87 limits and 5 ends from 1200 of the pictures.

`french.py` takes the real French signs. The weights, sizes, bans, limits and zones have labels, the end signs only have to stay as they are.

The pictures of the collection come from the same streets again and again, so its validation part may show signs that the training has
seen in another picture.

Not used because the licence does not clearly allow commercial use: GTSRB and GTSDB (no licence that says so),
Mapillary Traffic Sign Dataset (non-commercial). LISA has only US signs. The pictures from Panoramax with the licence
CC BY-SA 4.0 are used for tests only.

## Results

One case is one passed sign. It is *right* if the display changes to its value (or stays quiet, if the sign is not for us),
*silent* or *missed* if a sign that counts is missed, *wrong* if anything else is shown. For the signs that count (a limit or end sign for
us): recall = right / all of them, precision = right / (right + all wrong cases, also those with other signs).

The networks of the app come from five trainings: the finders from the first one, the reader of the town signs from the second one, for boards for
lanes, the reader of the round signs from the fourth one, for ends of a zone, and its part `far` from the last one, for the ring on the board of a zone.
The tests of the versions before are in `history.md`, also the lists of the drives and pictures. "Before" is the app before the last training, "now" is
the app. Both saw the same pictures in every test.

### Ends of a zone

**The mistake.** The sign 274.2 stands at the exit of nearly every residential area. If it is missed, 30 stays on the display though 50 is allowed.
After the training for ends of a zone the reader knew the sign, but in drives half of the drawn ones were still missed with 2.5 pictures per second
and one of four with about 7, the normal rate of the app. There are three reasons:

- The finder takes the whole white board for the round sign on it, for 4 of 10 drawn ends that it sees. The reader sees a small ring in a large
  picture then and says "something else".
- The word "ZONE" below the ring looks like a plate that cannot be read. Then the sign counts for nothing, although every view of it is read right.
- The finder does not see the sign at all. **This is not repaired.**

**The repair.** The reader has a second part for the place of a sign, `far`. It is used where the reader sees no limit, and it knows the board of a
zone: it leads from the board to the ring, and `sign_net` looks up to three times until the place is right. Where a limit is read, the old part `fit`
answers with the same numbers as before. `sign_track` does not wait for the plate below an end any more: what cannot be read there is most likely the
word "ZONE". A plate that is surely for lorries or for others still counts. Everything else that the four networks say about a view is the same as
before.

The finder was trained for this, too, but every version that found clearly more rings also saw 33 to 51 % more places in real streets that are no
sign. So the finder of the first training is still in the app.

**Drawn signs in real drives**, new seeds, no seed was used for training or for a choice. The second program has other fonts and shapes than
`artwork.py`. Two of five of its signs are clean, the others small, turned or dirty. Four of the five slow drives also gave 20 pictures each as
backgrounds for the training.

| Drawn | Before | Now |
|---|---|---|
| **End of a zone, about 7 pictures per second, right**, second program, five slow drives, seeds 33011-33012 | 29 of 36 (81 %) | **33 of 36 (92 %)** |
| The same, four other drives, two of them at night, seed 33031 | 19 of 27 (70 %) | **24 of 27 (89 %)** |
| The same, slow drives, drawings of `artwork.py` (`test_sequences.py --zones`), seeds 33103-33104 | 22 of 31 (71 %) | **28 of 31 (90 %)** |
| **End of a zone, 2.5 pictures per second, right**, second program, seeds 33001-33002 | 16 of 41 (39 %) | **30 of 41 (73 %)** |
| The same, drawings of `artwork.py`, seeds 33101-33102 | 18 of 29 (62 %) | **23 of 29 (79 %)** |
| The same, all of them behind dark twigs, second program, seed 33021 | 8 of 21 | 13 of 21 |
| An end that is read as another limit, all rows above | 0 of 185 | 0 of 185 |
| An end that makes the limit unknown, all rows above | 0 of 185 | 1 of 185 |
| Begin of a zone, about 7 pictures per second: slow drives, other drives, `artwork.py` | 44 of 60, 23 of 34, 29 of 36 | 43 of 60, 22 of 34, 29 of 36 |
| Begin of a zone, 2.5 pictures per second: second program, `artwork.py`, behind twigs | 35 of 54, 26 of 34, 19 of 26 | 33 of 54, 26 of 34, 18 of 26 |

The app looks for signs in every second picture that it analyses. That is about 7 times per second with a camera of 30 pictures per second, and only
about 2.5 times on a phone that is too hot or too slow.

**The begins did not get better.** The table has five less, mostly because the version before missed the end in front of them: the right number was
still on the display by chance. Where both versions showed something else before, 77 of 130 are shown with both. Of 50 missed ones of the second
program 37 have the right number in three pictures or more, but "ZONE" is taken for a plate that cannot be read. A limit does not count then, because
the plate could say "when wet" or "lorries".

**Single views**, 900 drawn signs of 12 to 64 pixels, found and read by the code of the app, seed 3342: 68 % of 409 ends of a zone are read right,
before it was 53 %. 20 % are not found at all. One is read as a limit, before it was none. Limits with and without twigs are read the same as before,
and so are 98.8 % of 80 ends of a limit. With seed 45101 it is 64 % of 376 ends of a zone, before it was 52 %.

**Real signs** in single pictures from Panoramax (CC BY-SA 4.0, tests only), found and read by the code of the app:

| | Before | Now |
|---|---|---|
| Ends of a 30 zone, the 31 signs of the check before: right, right and sure (over 90 %) | 26, 19 | **29, 19** |
| Ends of a 30 zone, the 10 signs of the test before that: right | 8 | **10** |
| **Ends of a 30 zone, 21 new signs**: right, right and sure | 12, 8 | **12, 10** |
| The same, pictures made smaller to 1280 pixels, as in the app: right, right and sure | 8, 5 | 9, 6 |
| Begins of a 30 zone, 63 signs: right, one is read as 80 | 57 | 58 |
| Ends of these three sets that were right before and are not now | - | 0 |
| Other round places in the pictures of the first two rows that are read as an end with more than 70 % | 5 | **8** |

The first two rows were used to choose between versions of this training, so they are not independent. The 21 new signs were not: they stand in 587
pictures at exits of 30 zones, at least 114 m from every picture of the older tests. 129 of the pictures were searched by eye, in the others only
places that the finder saw with a much lower limit (0.20 instead of 0.40) were looked at. So signs that it does not see at all are missing, and the
true share is lower. **In these new pictures the training brings no more signs, it only makes some surer.** Of the 9 that are missed the finder does
not see 8, and one in the shadow of leaves is read as "something else". So the finder is the next thing to repair. How many signs are read on the way
past them is in "Check of the last training".

### What must not get worse

New seeds, four drives, two of them at night, 2.5 pictures per second if nothing else is said, both versions on the same pictures. "Wrong" is a
changed or deleted limit. The tables of the training before are in `history.md`.

| Drawn, may change nothing | Wrong before | Wrong now |
|---|---|---|
| Boards for lanes with other limits and ends of all kinds, seeds 24101-24105 | 8 of 322 | 8 of 322 |
| Only the boards 523-30 with a round sign on one arrow, the same seeds | **7 of 34** | **7 of 34** |
| Weights, axle loads, widths, heights, lengths, distances, seed 33201 | 1 of 54 | 1 of 54 |
| The same, small and blurred, seed 33331 | 0 of 48 | 0 of 48 |
| "30 t", seed 33281 | 0 of 27 | 0 of 27 |
| Weights of `test_sequences.py --weights`, about 7 pictures per second, seed 33351 | 0 of 40 | 0 of 40 |
| Signs and boards of a diversion, seed 33251 | 1 of 55 | 1 of 55 |
| Zebra crossings, barriers, round clocks, company signs and other things, seed 33261 | 0 of 54 | 0 of 54 |
| Begins and ends of other zones, five slow drives, seed 33271 | 0 of 38 | 0 of 38 |

| Drawn, has to be shown | Right before | Right now |
|---|---|---|
| End signs of a limit or of all limits, seed 33401 | 43 of 45 | 43 of 45 |
| Limits that are small, blurred, turned, partly hidden, seeds 33211-33212 | 62 of 88 | 62 of 88 |
| A limit or an end beside a board for lanes, seed 33221 | 39 of 42 | 39 of 42 |
| Other limits, seed 33241 | 23 of 23 | 23 of 23 |
| A limit on one pole with a weight or a size, seeds 33291-33292 | 105 of 107 | 104 of 107 |
| Town signs of `test_sequences.py --towns`, seed 33361 | 19 of 21 | 19 of 21 |
| Limits that stand between all these objects | 216 of 218 | 216 of 218 |

| `test_sequences.py`, round signs | Before | Now |
|---|---|---|
| Seeds 421-422, 53 that count: silent; wrong ones of all | 3; 1 | 3; 1 |
| Seeds 5101-5102, 56 that count: silent; wrong ones of all | 4; 1 | 4; 1 |

Three limits are lost and two are won: small ones, and one with an axle load on its pole. Both versions read the ones that were looked at with the
same numbers, in two to four pictures. Such a sign just counts or just does not, probably because its place is computed a little differently from the
pictures before, in which it cannot be read yet.

**The boards 523-30 are not repaired.** The seeds are those of the check of the training before, which found this mistake. The reader reads the number
of the round sign on the arrow, and it is a number that stands there. What it misses is that the sign is printed on a board for lanes.

Boards for lanes in the sets `plain` and `printed` of `test_sequences.py` are in "Check of the last training". The networks for town signs are the same
files as before.

### Real streets

Real signs in pictures from Panoramax (CC BY-SA 4.0, tests only), labelled by eye. These sets are used after every training, so they are not
independent of the choices any more; A and B had a say in the last one, too. One picture stands for 4 to 10 m of the way, so more signs are missed
than with the app. The recall of the app on European roads is **not measured yet**.

| Test | Before | Now |
|---|---|---|
| Round signs, sequences A: right, silent, wrong | 30, 8, 0 | 30, 8, 0 |
| Round signs, sequences B: right, silent, wrong | 17, 10, 0 | 17, 10, 0 |
| T, 7267 pictures: entries of 29 towns, ends of 26 | 16, 14 | 16, 14 |
| U, 9146 pictures: entries of 50, ends of 39 | 27, 24 | 27, 24 |
| Second check, 7146 pictures: entries of 48, ends of 49 | 23, 24 | 23, 24 |
| The same for the view of a phone, 2732 pictures: entries of 27, ends of 13 | 17, 9 | 17, 9 |
| Round limits and ends that are shown near signs of road works, 10942 pictures | 69 | 70 |
| 18 development drives (USA) as they are, 2.5 pictures per second: limits shown | 0 | 0 |

**A few more things are called an end.** Of all 77276 round places that the finder saw in T, U, both second checks and near road works, 234 are called
an end, before it was 212. 69 of them are more than 70 % sure and at least 24 pixels large, before it was 65. Ten of these are new: four real ends of
a zone, and six trees, windows and houses. Six others are not called an end any more. 30 were passed and counted as an end, before it was 23. Three of
them are new on the display, all three are real.

**Won and lost** on the display, looked at by eye, all of them real signs:

| Round limits and ends | Lost | Won |
|---|---|---|
| T | 0 | 0 |
| U | 0 | 3: two 50 and an end of a zone |
| Second check | 0 | 1: a 50 |
| The same for the view of a phone | 1: a 100 | 1: an end of a zone |
| Near road works | 0 | 1: an end of a limit |

The 100 is read well with both versions, but its computed height is now just above the limit for signs above the road. In the second check with the
whole picture the same sign is shown. In T a 50 beside the end of a town is shown one or two pictures sooner, so the test counts two wrong ends of a
town there instead of one.

### Town signs

The finder and the reader of the town signs did not change in the last four trainings, so the drawn tests are the ones of the training for boards and
the tests before it. More about them is in `history.md`.

| Test | Result |
|---|---|
| Real entries of towns, sets T, U and second check | 16 of 29, 27 of 50, 23 of 48 |
| Real ends of towns, the same sets | 14 of 26, 24 of 39, 24 of 49 |
| Town limits shown in T, U, A and B, looked at by eye | 109, all of them real. That only proves a precision above 97 % |
| Drawn, 10 pictures per second, seeds 351-354 | recall 93.9 %, precision 98.9 % (1 wrong) |
| Drawn, 2.5 pictures per second, seeds 361-366 | recall 87.0 %, precision 100 % |
| Drawn, 2.5 pictures per second, seeds 3201-3202, after the training for boards | 6 of 43 silent, 0 wrong |

**Half of the real town signs are missed**, mostly because the test pictures are 10 m apart. The network alone read 73 of the 89 signs in U
in two or more pictures. A missed sign mostly leaves the display empty, but a limit that was known stays.

### Single pictures

**Real French signs** (validation part of `Panoramax/classified_fr_road_signs`, Etalab Open Licence 2.0). Its pictures were not used for training, but
it may show signs that the training has seen in another picture.

| | Pictures | Before: right, right and sure (over 90 %), wrong and sure | Now |
|---|---|---|---|
| Limits | 995 | 88.2 %, 78.3 %, 0.20 % | 88.5 %, 78.3 %, 0.20 % |
| Ends of a limit or of all limits | 301 | 71.1 %, 69.1 %, 0 | 72.1 %, 69.8 %, 0 |
| Ends of a 30 zone, read as an end | 88 | 76.1 %, 68.2 %, 0 | 76.1 %, 72.7 %, 0 |
| Begins of a 30 zone, read as 30 | 85 | 81.2 %, 76.5 %, 1 picture | 80.0 %, 76.5 %, 1 picture |

One end of a 30 zone is now read as 30 with more than 50 %, before it was none. Of 644 other signs, every twelfth of those that are neither a limit
nor a zone and some limits with rare numbers, none is surely read as a limit or an end with either version. Finder and reader work together here as in
the app, so the numbers are not the same as in the tables of `history.md`, where only the reader was tested.

**Drawn look-alikes** in single views of 12 to 64 pixels, used to compare the versions during the training for ends of a zone. The last training did not
change the answer for a single view:

| Read as a limit or an end | Before | Now |
|---|---|---|
| Weights, widths, heights, lengths and other bans | 1.8 % | 1.5 % |
| Of these only the weights | 3.6 % | 3.6 % |
| Weights with the "t" below the number, from 20 pixels | 4.0 % | 1.0 % |
| Yellow signs for the weight of military vehicles | 10.0 % | **12.2 %** |
| Round clocks | 17.8 % | **20.5 %** |

In drives a sign needs several such views in the same place. The two that got worse did not show that in the drives above.

**Finders**, drawn scenes that were not used for training. Round signs: 72 % of 9 to 12 pixels, 86 % up to 16, 97 % up to 24, 98 % above; 0.15 false
places per picture, which the reader has to reject. Town signs: 81 % of 9 to 12 pixels height, 91 % up to 17, 97 % up to 27, 99 % above; 0.10
places per picture where nothing is, and 40 % of the other boards.

**Time**: 10.0 ms per picture, 2.2 ms of them for the town signs (processor time of one thread with reading the picture from a pipe, 200 pictures of
German streets, 1280 x 720 pixels, 2.1 GHz server processor), measured with the first readers. The reader of today is a little larger. While other
programs kept that processor busy it was 12.3 ms and 2.6 ms. The last training did not change it: 11.8 ms before and 11.9 ms now on a busy processor
(middle of nine runs with 200 pictures). Not measured on a phone.

The C++ code and the training code give the same results: with `signs.onnx` at most 0.00006 difference in a probability and 0.0002
pixels in place and size. The files of the app have weights of 16 bits: for 43 yellow boards in real pictures at most 0.014 difference in a
probability and 0.09 pixels.

### Check of the last training

Made after the training, with a third program for the drawings, new seeds and street pictures that no test and no training had used. Both versions saw
the same pictures. The drawn boards are clean, small, turned, worn with "ZONE" above the ring, on a pole with a second board, dark in front of a
bright sky, in the shadow of leaves, dirty or partly hidden, so more of them are missed than in the tests above. **The gain is real. But half of the
real signs are still missed.**

| Check | Before | Now |
|---|---|---|
| **25 real ends of a 30 zone on the way past them**, pictures of 1280 pixels: read as an end at least once, at least twice | 7, 3 | **12, 7** |
| The same, pictures of 2048 pixels | 16, 8 | 17, 12 |
| The same signs, only the picture in which they were found: right, right and sure (over 90 %) | 6, 4 | 7, 7 |
| Other things in 573 new street pictures that are read as an end | 6 | 4 |
| **Drawn ends of a zone, about 7 pictures per second**, seeds 44011 and 44031: right | 15 of 46 (33 %) | **29 of 46 (63 %)** |
| The same, 2.5 pictures per second, seeds 44001, 44002 and 44021 | 25 of 64 (39 %) | 36 of 64 (56 %) |
| The same, 10 pictures per second, seed 44041 | 9 of 19 (47 %) | 15 of 19 (79 %) |
| Ends and begins with the second program of the tests above, 2.5 pictures per second, seed 44101: right | 9 of 19, 26 of 30 | 13 of 19, 25 of 30 |
| Ends and begins of `test_sequences.py --zones`, 2.5 pictures per second, seed 44301: right | 6 of 13, 11 of 16 | 10 of 13, 11 of 16 |
| Ends and begins behind dark twigs, 2.5 pictures per second, seed 44201: right | 0 of 20, 20 of 29 | 6 of 20, 19 of 29 |
| An end that is read as another limit; that makes the limit unknown, all ends of this table | 0; 1 of 228 | 0; 0 of 228 |
| Drawn begins of a zone, about 7, 2.5, 10 pictures per second: right | 45 of 66, 50 of 93, 22 of 28 | 40 of 66, 53 of 93, 19 of 28 |
| Drawn ends of a limit or of all limits, seeds 41401-41402: right | 53 of 60 | 53 of 60 |
| **Boards for lanes with other signs on them**, seeds 42911-42916: wrong | 1 of 395 | **2 of 395** |
| Boards for lanes without signs, with those of the official drawings, with signs of the third program, seeds 42902, 42901, 41701: wrong | 0 of 63, 0 of 64, 0 of 52 | 0 of 63, 0 of 64, 0 of 52 |
| Weights, sizes and other things; zones for something else and their ends: wrong | 1 of 160; 0 of 40 | 1 of 160; 0 of 40 |
| Limits that are small, blurred, turned or partly hidden; other limits; a sign beside a board for lanes; a limit on one pole with a weight: right | 37 of 45; 41 of 45; 41 of 44; 51 of 54 | 37 of 45; 41 of 45; 41 of 44; 51 of 54 |
| Round signs of `test_sequences.py`, seed 42701, 37 signs: silent, wrong | 2, 0 | 1, 0 |
| 18 development drives (USA) as they are, 2.5 pictures per second, seed 45001: limits shown | not run again | 0 |

**The real signs** stand at other exits of 30 zones, at least 250 m from every picture of the older tests, and got their label by eye before the
answers were looked at. 17 of them were found by eye alone, the other 8 among places that the finder saw with a much lower limit (0.2 instead of 0.4).
Of the 17 the version before read 5 at least once and 2 at least twice, now it is 9 and 5. All pictures from 75 m before a sign to 5 m behind it were
used, 3 to 24 for each sign. The app takes more, about one per 1.2 m at 30 km/h.

13 of the 25 signs are never read as an end in the pictures of 1280 pixels. In the picture in which they were found the finder gives 19 of them more
than 0.2, but only 9 more than the 0.4 that the app asks for. So it does see most of them, it is only not sure enough. That is the next thing to
repair.

**The begins that are lost**, 5 with about 7 pictures per second and 4 with 10, all stand behind an end that the version before had missed: there 30
was still on the display by chance. Of the 126 where both versions showed something else before, 60 are read now, before it was 57. For the driver it
is a change all the same: if the end is read now and the next begin is missed, "general rules" is shown where 30 applies.

**The one board for lanes more that is wrong now** is a 515-21. Both versions take its lines for an end in three pictures. Before, the doubt about
what is below the sign kept that from counting. Now an end counts in spite of that doubt, see "The repair" above. The rule decides seldom: of 50 drawn
ends that were read well on these ways, 3 had such a doubt.

## Known limits

- "Abfahrt" and sometimes "Ausfahrt" (exit) below a sign are read as a harmless text. Then the limit of the exit is shown.
- Only one sign diameter below the sign is searched for plates. A second plate further down is not seen.
- A sign on a wrong lane, for example "80" for the exit, is only rejected if it stands far to the right and is much too slow
  for the current speed, or if the same sign stands on both sides of the exit.
- With few pictures per second or a bad heading many signs are missed. The reader needs a speed with less than 3 m/s uncertainty.
- Before the direction of the camera is calibrated, places are less exact and more signs are missed.
- 5 and 10 km/h did not occur in the drawn drives, 20 only twice, 10 once among the real German signs.
- After a sign the limit appears 15 m later or more.
- **The end of a zone (274.2) is still missed often.** Drawn ones with about 7 pictures per second: 3 of 36, 3 of 31 and, in the check with more
  difficult ones, 17 of 46. With 2.5: 11 of 41, 6 of 29 and 28 of 64. Of 25 real signs 13 were not read once on the way past them, mostly because the
  finder is not sure enough. Then 30 stays on the display until the next sign, a turn, or 300 m at more than twice the limit.
- **The begin of a zone (274.1) is missed more often than its end**, 17 of 60 and 7 of 36 drawn ones with about 7 pictures per second. Mostly the
  number is read well, but the word "ZONE" below the ring is taken for a plate that cannot be read.
- Dark twigs across a begin of a zone can look like the lines of its end: 8 of 481 drawn single views, before it was 9. In drives none of 26 such
  begins was shown as an end, in the check before two of 157 made the limit unknown.
- An end with a plate for others, for example lorries, counts for us if the plate cannot be read. With a plate that is read surely it does not. For
  the same reason the lines of a board for lanes can now delete a limit a little more easily, see "Check of the last training".
- The yellow sign for the end of a diversion (457.2, "Umleitung" crossed out in red) looks like the lower half of the end of a
  town. The network knows it now, and the comparison of colours in `sign_net` is the second line. In front of a wall in exactly the
  yellow of the sign neither of them is safe.
- About 37 real boards for lanes were found for the test, and none of them was misread. None had a speed printed on it, so
  that case is tested with drawings only. 143 more official drawings of such boards could not be loaded from Wikimedia Commons and are
  not part of the test.
- **Weights that look like speeds**: a few drawn ones are still shown as a limit, 4 of 635 in the training before the last one, two of them half
  covered, two in full view. The "t" cannot be read below 11 pixels, and not at all if it is covered. A real "6 t" with the letter close to the digit
  and a real ban for lorries behind a bush were read as a limit in 15 % and 68 % of the single views by the reader before, that was not measured
  again. Only eight real signs of this kind could be tested.
- Old limits with a small "km" behind the number (1970) are read less surely than others and are often missed.
- Round company signs, some with a slash, and round clocks can be read as "general rules" and delete the limit: 3 of 105 look-alikes, all company
  signs. The badge on the back of a car is read like that as well, but it hangs too low to count.
- A round sign printed on a board for lanes is ignored, also if it is the only one that announces a lower limit for our lane. On the board 523-30, with
  a round sign on one of two arrows, that does not always work: it counted at 7 of 34 drawn boards, though it is meant for one lane only.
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

Boards for lanes, the end of a diversion in its real shape and look-alikes from the German pictures came next. Both finders stay as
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

Weights came after that. Only `sign` is trained, so the answers for the plates stay exactly the same, and with them both finders and the reader of the
town signs. `--old` keeps the certainty for limits and ends, `--same` all old answers in real pictures without a label. The drawings and the covers
were improved between the steps (more and smaller letters, then look-alikes that are half covered, at last "9t" with the letter close to a single
digit), so a new run gives a similar network, not the same one.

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

Ends of a zone came last, again only in the reader of the round signs, in two parts. `sign` learns the zones. `plate` learns that the word "ZONE"
below the ring names nobody: before, that made one of four zone signs void. Ends that the old reader was not sure about are free, everything else that
it knew has to stay. In the step that makes `e.pt` plates that it was not sure about were free, too, but with that part alone the printed "60" of
`test_signs` was shown, so only about a quarter of it is left. The drawings were improved between the steps (a red that the sun has taken, no plates
below the boards), so a new run gives a similar network, not the same one. The first step was stopped after 1000 of 1500 steps. Two real signs
"Lärmschutz" of set A and the printed "60" had a say in the choice of the last mixture.

```
cp reader.pt reader_old.pt
python french.py --signs train --finder finder.pt --out french                             # now with the zones, french_zones.npz
Z="$S --holes mine/holes.json"
$Z --count 5000 --seed 71 --lanes 0.22 --measures 0.45 --zones 0.35 --out q.npz
$Z --count 4500 --seed 72 --lanes 0.25 --measures 0.4 --zones 0.4 --out r.npz
$Z --count 5000 --seed 73 --lanes 0.25 --measures 0.4 --zones 0.4 --out s.npz
$Z --count 5000 --seed 74 --lanes 0.1 --measures 0.15 --zones 0.45 --out t.npz
$Z --count 4000 --seed 75 --lanes 0.22 --measures 0.4 --zones 0.55 --out u.npz
$Z --count 5000 --seed 76 --lanes 0.08 --measures 0.1 --zones 0.5 --out v.npz
$Z --count 2500 --seed 78 --lanes 0.1 --measures 0.12 --zones 0.2 --out w.npz
$Z --count 2500 --seed 79 --lanes 0.35 --measures 0.1 --zones 0.2 --out x.npz
F="--extra french/french.npz --extra french/french_zones.npz --extra french/french_zones.npz --extra mine/crops.npz"
T="--check check.npz --batch 128 --finder finder.pt --old reader_old.pt --keep 2"
python train.py sign $T $F --same french/french_ends.npz --scenes q.npz --steps 1500 --rate 1e-3 --share 0.3 --start reader.pt --out a.pt
T="$T $F --extra mine/crops.npz --same mine_same/same.npz --same french/french_ends.npz --share 0.35"
python train.py sign $T --scenes q.npz --scenes r.npz --steps 1200 --rate 1e-3 --start a.pt --out b.pt
python train.py sign $T --scenes r.npz --scenes s.npz --scenes s.npz --steps 1200 --rate 7e-4 --start b.pt --out c.pt
python mix.py b.pt c.pt c.pt --share 0.5
python train.py sign $T --scenes u.npz --scenes u.npz --scenes t.npz --scenes s.npz --steps 1000 --rate 6e-4 --start c.pt --out d.pt
python mix.py c.pt d.pt signs.pt --share 0.5
P="python train.py plate --check check.npz --extra mine_same/same.npz --extra french/french.npz --share 0.35 --batch 160 --old reader_old.pt"
$P --keep 2 --scenes v.npz --steps 1200 --rate 1e-3 --start reader_old.pt --out e.pt
python mix.py reader_old.pt e.pt e.pt --share 0.5
$P --keep 3 --scenes w.npz --scenes x.npz --scenes v.npz --steps 800 --rate 7e-4 --start e.pt --out f.pt
$P --keep 2 --scenes v.npz --scenes x.npz --scenes w.npz --steps 1400 --rate 1e-3 --start reader_old.pt --out g.pt
python mix.py g.pt f.pt plates.pt --share 0.5
python mix.py plates.pt signs.pt reader.pt --share 1 --plate 0                             # the part for the plates of the one, the rest of the other
python nets.py finder.pt reader.pt board_finder.pt board_reader.pt ../bundled/signs.onnx
python to_tflite.py ../bundled/signs.onnx ../bundled
```

The last training is only for the part `far` of the reader of the round signs. It takes about 3 minutes of processor time. It begins as a copy of
`fit` and learns from drawings with many ends of a zone, half of them seen as the finder sees them when it takes the whole board. `--keep` holds
everything else. A version without it, for all signs, read the ends just as well but lost two real limits in set B, so limits have their own part now.

```
$Z --count 5000 --seed 91 --lanes 0.2 --measures 0.3 --zones 0.55 --ends 0.4 --out y.npz
$Z --count 5000 --seed 92 --lanes 0.2 --measures 0.3 --zones 0.5 --ends 0.35 --out z.npz
python train.py far --check check.npz --scenes y.npz --scenes z.npz --scenes e.npz --keep 5 --steps 3300 --batch 160 --rate 2.5e-3 --start reader.pt --out reader.pt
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
red ring there, and a limit now and then. `--zones` puts begins and ends of zones there. The scripts of every training draw other
scenes with the same seeds, so results can only be compared if both versions of the networks get the same pictures.
