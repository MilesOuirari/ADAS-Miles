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
| Plate with a reason or a length | Like no plate |
| Plate that cannot be read | Ignored |
| The same sign twice on one side of us | Belongs to a parallel road, ignored |
| Sign more than 5.5 m to the right that we pass 2.4 times faster than it allows | Belongs to an exit, ignored |
| Gantry with different numbers | The one above our lane counts. If none is clearly above us: ignored |
| Two different signs at one place, equally near | Unknown |

**Not read:**

- Town signs of other countries: white in Austria, France, Italy, Poland and others, blue in the Netherlands and Switzerland.
  They are ignored, so **outside Germany the limit in towns stays unknown** until a round sign comes.
  Countries with yellow town signs, for example Slovenia and Croatia, were not tested.
- The green place-name sign 385. It sets no limit.
- The name of the town.
- Start and end of motorways, living streets (blue sign, walking speed), limits painted on the road.

A turn inside a town makes the limit unknown, although 50 still applies there. "Zone 30" ends only by its end sign or a town
sign. Values other than 5, 10, 20, ... 130 (15, 25, 45 in France) are rejected on purpose. Signs are not read while the speed of
the car is unknown.

## The network

Four small networks. They are trained and kept in one file, `signs.onnx` (opset 17). `to_tflite.py` makes the three files of the
app from it: both finders are in the first one, because they share a layer.

| Part | Input | Output |
|---|---|---|
| Finder | Strip of the picture, from 0.35 focal lengths above the horizon to slightly below it | For every 8 x 8 pixels: is here a limit or end sign, its exact centre and diameter |
| Reader | Each found sign as 40 x 40 pixels and the area below it as 64 x 48 pixels | One of 14 limits, end sign, something else; kind of the plate; correction of centre and diameter |
| Finder of town signs | The same strip and the first layer of the other finder | For every 16 x 16 pixels: is here a town sign, its exact centre, width and height |
| Reader of town signs | At most 4 found boards as 64 x 48 pixels | Town begins, town ends, something else; correction of centre, width and height |

The weights of the parts for round signs are the same as before the town signs came, and so are their outputs.
Inputs are RGB from 0 to 255, the scaling is inside the network. If the correction is large, the sign is read a second time.

## Training data

All round signs in the training pictures are drawn, and so are nearly all town signs and the boards that look like them.
No sign data set was used.

| What | Source | Licence |
|---|---|---|
| German signs and plates | Drawings of the official signs from [Wikimedia Commons](https://commons.wikimedia.org) and the package `@road-signs/de` 0.2.0 | Official works, section 5 UrhG (free); package MIT |
| Digits, place names and texts of other signs | Fonts D-DIN, Barlow, Barlow Condensed, Barlow Semi Condensed, Alatsi, Archivo Narrow, Dosis, Francois One, Heebo, Overpass, PT Sans, Public Sans, Rubik, Saira, Share Tech Mono, Viga | SIL Open Font License 1.1 |
| The same | Font Roboto Condensed | Apache License 2.0 |
| Backgrounds | 1300 street pictures from France, from [Panoramax](https://panoramax.xyz), ids in `backgrounds.txt` | Etalab Open Licence 2.0 (source has to be named) |
| Backgrounds of the town signs, real town signs and real look-alikes | 6325 street pictures from Germany, Panoramax, server of the IGN, ids of the sequences in `backgrounds.txt` | Etalab Open Licence 2.0 (source has to be named) |
| Backgrounds | 280 frames from 14 of the 18 development drives (comma2k19) | MIT |

`artwork.py` draws the round signs: 14 values in several digit shapes, prohibition signs with other content, signs for weight,
height and width, end signs in German and French style, black LED signs, stickers of lorries, zone boards, plates.
`scene.py` puts them into the backgrounds with perspective, light, shadow, dirt, stickers, rain drops, fog, glare at night,
motion blur, noise, sharpening, JPEG errors, partial cover and sizes from 9 to 130 pixels.

`boards.py` draws the yellow boards. Town signs: real and invented names, one to four lines with district and municipality,
second name in small letters, black or no inner frame, end signs with a name crossed out in red alone or below the next place
with arrow and distance, also with a white upper half. Look-alikes, about as many: direction signs (415, 418, 419), tables
(434, 436, 438, 439, 442, 453), diversion boards (454, 455, 457), boards of building sites, advertising, sides of yellow vans and
lorries, number plates, street names, yellow things without text, the green sign 385 and the town signs of other countries.
`board_scene.py` puts them into the backgrounds, from 9 to 78 pixels high.

`mine_boards.py` looks for real town signs and for look-alikes in the German pictures. Every place that the network took for a
town sign was looked at by eye: 77 pictures of an entry and 83 of an end are used, each in ten views, 392 places that nobody can
tell for sure are left out. 5000 of 10178 other places are used as examples of "no town sign".

Not used because the licence does not clearly allow commercial use: GTSRB and GTSDB (no licence that says so),
Mapillary Traffic Sign Dataset (non-commercial). LISA has only US signs. The pictures from Panoramax with the licence
CC BY-SA 4.0 are used for tests only.

## Results

One case is one passed sign. It is *right* if the display changes to its value (or stays quiet, if the sign is not for us),
*silent* if a sign that counts is missed, *wrong* if anything else is shown. For the signs that count (a limit or end sign for
us): recall = right / all of them, precision = right / (right + all wrong cases, also those with other signs).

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
  pictures, T and U, so the 26 ends are not independent of it. Before it were 24. All 14 displays that it added in all sets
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
  town, and the network takes it for one. Only the comparison of colours in `sign_net` rejects it. It fails if a yellow or
  white board hangs right above it (one of the two real ones had a small one and was only just rejected), or if the wall behind
  it is yellow. The network should learn this sign in its real shape,
  three times as wide as high.
- White boards for changed lanes at road works (501, two or three bent arrows) can be read as a round end sign: 21 of 178 drawn
  ones, all of three kinds (501-22, -25, -28). Then "general rules" replaces the limit of the road works. The reader of the round
  signs never saw such boards in training. None was seen in the real pictures.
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
python nets.py finder.pt reader.pt board_finder.pt board_reader.pt ../bundled/signs.onnx
python to_tflite.py ../bundled/signs.onnx ../bundled                                       # packages: ../convert/README.md
```

## Test again

`test_sequences.py` needs the folders from above and drives prepared by `core/tools/drive/prepare_drive.py`, and the program
`sign_test` from the build of `core`:

```
python test_sequences.py --art art --fonts fonts --drives drives --names <drive>,<drive> --seeds 201-206 --every 2 \
    --program build/sign_test --model ../bundled/signs.tflite --work out
```

`--every 8` gives 2.5 pictures per second, `--empty` adds no signs: every limit shown there is wrong. `--towns` puts town signs
and other yellow boards beside the road instead of round signs.
