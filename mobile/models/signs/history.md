# Older readers of the signs

The readers of the round signs and of the town signs were trained several times, each time because a test had found a mistake. This file keeps the
tests of the versions that are **not in the app any more**, oldest first. What the app can do now is in `README.md`. Only the finders are still the
first ones, the reader of the town signs is the one of the training for boards, and most of the reader of the round signs is the one of the training for
ends of a zone. In every part "before" and "now" are the versions that are named
there. "Above" and "below" mean the same part or its check. The numbers of the pictures and the signs of the tests are explained in the first part.

| Version | Why |
|---|---|
| First readers | - |
| Training for boards for lanes | Signs on boards for lanes were shown as limits, their lines as the end of all limits |
| Training for weights | "40 t" was shown as 40 |
| Training for ends of a zone | The end of a 30 zone was missed more often than before |
| Training for the ring on the board of a zone, in the app | The finder takes the whole board of a zone for the round sign, see `README.md` |

## First readers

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

- The one wrong town limit is the sign of a side road, see "Known limits" in `README.md`. No other board became a town limit: about 390 yellow and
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
- With these rules T has 16 entries and 13 ends right (one is unknown now because of a gap of 3 seconds), U 27 and 24, and A and B show one more real
  end of a town.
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

## Training for boards for lanes

"Before" are the first readers, "now" the ones after this training. Both readers were trained, the finders were not.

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

## Check of the training for boards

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

The weights were the reason for the next training.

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

## Training for weights

"Before" are the readers after the training for boards, "now" the ones after this training. Only the reader of the round signs was trained.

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

Together 1 of 853 signs of this kind is wrong now. For "30 t" alone it is 1 of 269, which only proves less than 1.8 % (with 95 % certainty). The wrong
one is half covered, and just the half with the "t": nothing but the place of the number tells it from a 30. **The check below had other drawings and
a worse result**: 5 of 533 (0.9 %), and those signs were in full view.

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

**Not measured again with the last step**, only with the version before it: the drawn round signs of seeds 5101-5102 and new limits on their own (2 of
44 missed, before 3). The end of a diversion, boards for lanes without round signs and drawn town signs were not measured again at all.

## Check of the training for weights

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

The five wrong ones are all in full view: a "30 t" with a "t" of less than half the height of the digits, a "90 t" that is small and dark, a "120 t",
and a "100 t" and a "130 t" with the "t" below the number. Among the other things one case is left out: a real limit stands just in front of a beacon
and is shown, as it should be.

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
training for boards, 6 after it and 4 now. 3 are read as 30 now, before it was 2. The likely reason: `artwork.py` draws the lines of this sign only
inside its round part. In reality they cross the whole board, and the network has learned from the boards for lanes that a line that leaves the round
part means "something else". The begin of a zone was right in all 24 real views, with every version.

## Training for ends of a zone

**The mistake.** The sign 274.2 stands at the exit of nearly every residential area. It is a white board with a grey round sign and a grey "ZONE", and
black lines cross all of it. If it is missed, 30 stays on the display though 50 is allowed. There were three reasons:

- `artwork.py` had drawn the lines only inside the round part. From the boards for lanes the network had learned that a line that leaves the round
  part means "something else".
- The word "ZONE" below the ring was often taken for a plate that names somebody else. Then the sign counted for nothing, although it was read surely.
  That took begins of a zone, too, among them three real ones that had been lost with the training for boards.
- The finder places the round part of this sign badly or does not see it. **This is not repaired**, because the finder did not change.

**Drawn signs in real drives.** The signs come from a second program with other fonts and shapes than `artwork.py`: 274.1 and 274.2 for 30 and for 20,
three to five lines or one wide line. 2.5 pictures per second. No seed was used for training or for a choice. Seeds 12001-12003 were run with a
version before the last mixture, too: 49 of 62 ends and 79 of 83 begins. Four of the five slow drives also gave 20 pictures each as backgrounds for
the training, the four other drives gave none.

| Drawn | Before | Now |
|---|---|---|
| **End of a zone, right**, five slow drives, seeds 12001-12003 | 28 of 62 (45 %) | **48 of 62 (77 %)** |
| The same, seeds 9801-9802 of the check before | 18 of 37 | 29 of 37 |
| The same, four other drives, two of them at night, seeds 9801-9802 | 28 of 50 | 35 of 50 |
| End of a zone, another limit shown there, the three rows above | 2 of 149 | 0 of 149 |
| Begin of a zone, right, the same seeds in the same order | 65 of 83, 45 of 59, 61 of 73 | 76 of 83, 51 of 59, 67 of 73 |
| Zones for something else and their ends, limit changed or deleted, seeds 12051-12052 | 6 of 79 | 0 of 79 |
| Drawings of `artwork.py`, more worn and turned (`test_sequences.py --zones`), slow drives, seed 12701: end, begin of a zone, right | 3 of 13, 8 of 14 | **8 of 13**, 9 of 14 |
| The same: zones for something else and their ends, wrong | 1 of 14 | 0 of 14 |
| **10 pictures per second**, slow drives, seed 12011: end of a zone, right | 14 of 21 | **21 of 21** |
| The same: begin of a zone, right | 17 of 28 | 26 of 28 |

**With 2.5 pictures per second one of four ends is still missed**, of the worn ones more. 85 % right was the aim. With 10
pictures per second none of these 21 was missed, but the independent check below missed 11 of 42. The app looks for signs in every second picture that
it analyses. That is about 7 times per second with a camera of 30 pictures per second, on a fast phone up to 30 times, but only about 2.5 times on a
phone that is too hot or too slow. In 8 of the 14 missed ones of seeds 12001-12003 the network saw an end in one picture or in none. In the others
the place or the size was too uncertain, once with 13 readings that all said "end".

**Single views**, 1500 drawn zone signs of 12 to 64 pixels, blurred, turned and noisy, new for both versions:

| | Before | Now |
|---|---|---|
| End read as an end, surely (over 90 %) | 81.2 %, 47.7 % | 99.3 %, 93.8 % |
| End read as a limit | 13.9 % | 0.0 % |
| Begin read right, surely | 99.4 %, 96.4 % | 99.6 %, 96.6 % |

**Real signs** in 8 pictures from Panoramax (CC BY-SA 4.0, tests only), found and read by the code of the app:

| | Before | Now |
|---|---|---|
| Ends of a 30 zone, 10 signs | 4 right, 3 read as 30 | 8 right, 0 read as 30 |
| Begins of a 30 zone, 24 signs | 24 right | 24 right |
| Other round places in these pictures that are read as an end | 1 | 2 |

These pictures were looked at between the steps of the training, so they are not independent. One begin with a red that is nearly white was read as an
end by a version in between, and is read as 30 with only 56 % now. In the drives of the part "Real streets" two ends and three begins of a zone are
shown that were missed before, and one begin is lost. Of 88 French ends of a zone in the validation part, which have other lines, 74 are read as an
end, before it was 2.

### What must not get worse
New seeds for both versions, except those of the check of the training before (9101 to 9302). Drawings from a second program, four drives, two of them
at night, 2.5 pictures per second if nothing else is said. "Wrong" is a changed or deleted limit. Real limits stand between these objects:
434 of 436 are shown, before 433.

| Drawn, may change nothing | Wrong before | Wrong now |
|---|---|---|
| Boards for lanes with other limits and ends, seeds 12301-12302 | 0 of 105 | 0 of 105 |
| "30 t", seeds 12101-12102 | 0 of 106 | 0 of 106 |
| Weights, axle loads, widths, heights, lengths, distances, seeds 12201-12202 | 2 of 104 | 1 of 104 |
| The same, small and blurred, seeds 12211-12212 | 2 of 105 | 1 of 105 |
| "30 t" of the check before, seeds 9101-9103 | 1 of 162 | **2 of 162** |
| Weights and sizes of the check before, seeds 9201-9203 | 2 of 158 | 0 of 158 |
| Zebra crossings, barriers, round clocks, company signs and other things, seeds 12601-12602 | 3 of 105 | 3 of 105 |

| Drawn, has to be shown | Right before | Right now |
|---|---|---|
| End signs, seeds 12401-12402 | 58 of 64 | 58 of 64 |
| Limits that are small, blurred, turned, partly hidden, seeds 12501-12502 | 70 of 88 | 74 of 88 |
| A limit or an end beside a board for lanes, seeds 12411-12412 | 84 of 87 | 83 of 87 |
| A limit on one pole with a weight or a size, seed 12521 | 52 of 53 | 52 of 53 |

| `test_sequences.py`, round signs | Before | Now |
|---|---|---|
| Seeds 421-422, 53 that count: silent, wrong | 2, 2 | 3, 1 |
| Seeds 5101-5102, 56 that count: silent, wrong | 2, 0 | **4, 1** |
| New seeds 12711-12712, 49 that count: silent, wrong | 0, 1 | 1, 0 |
| All three together, 158 that count: silent, wrong | 4, 3 | **8**, 2 |

**That is a little worse than before.** The new silent ones are a 40, a 40 and an 80 "when wet" and a 50 with a harmless text. The new wrong one is a
100 that is only for others. In single views of 3053 drawn plates the versions differ little: read as harmless are 10.4 % of "when wet" (before 10.2
%), 5.5 % of the hours (5.5 %), 9.4 % of the plates for others (9.7 %) and 62.0 % of the harmless texts (59.2 %).

**Not measured again with this version**: weights with 10 pictures per second and drawn town signs. The networks for town signs are the same files as
before.

### Real streets
Real signs in pictures from Panoramax (CC BY-SA 4.0, tests only), labelled by eye. These sets are used after every training, so they are not
independent of the choices any more; A had a say in the last one, too. One picture stands for 4 to 10 m of the way, so more signs are missed than with
the app. The recall of the app on European roads is **not measured yet**.

| Test | Before | Now |
|---|---|---|
| Round signs, sequences A: right, silent, wrong | 30, 8, 0 | 30, 8, 0 |
| Round signs, sequences B: right, silent, wrong | 16, 11, 1 | 17, 10, 0 |
| T, 7267 pictures: entries of 29 towns, ends of 26 | 16, 14 | 16, 14 |
| U, 9146 pictures: entries of 50, ends of 39 | 27, 24 | 27, 24 |
| Second check, 7146 pictures: entries of 48, ends of 49 | 22, 25 | 23, 24 |
| The same for the view of a phone, 2732 pictures: entries of 27, ends of 13 | 17, 8 | 17, 9 |
| Round limits and ends that are shown near signs of road works, 10942 pictures | 68 | 69 |
| 18 development drives (USA) as they are, 2.5 pictures per second: limits shown | 0 | 0 |

**The reader does not call more things an end.** Of all 77276 round places that the finder saw in T, U, both second checks and near road works, it
calls 212 an end, before it was 240. 65 of them are more than 70 % sure and at least 24 pixels large, before it was 71. 23 were passed and counted as an
end, before it was 25. The end of a town that the second check has less is one where a 50 stands: it is shown one picture later than before, too late
for the test.

**Won and lost**, looked at by eye, all of them real signs:

| Round limits and ends | Lost | Won |
|---|---|---|
| T | 1 (end of 50) | 2, one of them an end of a zone |
| U | 3 (80, two 50) | 1 |
| Second check | 1 (begin of a zone) | 2 begins of a zone |
| The same for the view of a phone | 1 (faded 60) | 2, a begin and an end of a zone |
| Near road works | 3 (three 30) | 3, and a "30, 22-6 h" is shown again as if it was always valid |

The lost begin of a zone and the one that was won in the view of a phone are the same sign. The 80 that was lost in U stands beside a town sign, and
50 is shown there now.

### Single pictures of French signs

Only the reader, on signs that were cut out by hand (validation part of `Panoramax/classified_fr_road_signs`). "Before" is the reader before the
training for ends of a zone, "now" the one after it.

| | Pictures | Before: right, right and sure (over 90 %), wrong and sure | Now |
|---|---|---|---|
| Limits | 995 | 86.3 %, 74.2 %, 0.20 % | 87.5 %, 76.6 %, 0.20 % |
| Ends of a limit or of all limits | 301 | 74.1 %, 69.1 %, 0 | 74.8 %, **66.4 %**, 0 |
| Ends of a 30 zone, read as an end | 88 | 2 % | 84 % |
| Begins of a 30 zone, read as 30 | 85 | 76 % | 78 % |

Of 6602 other signs, with these zones among them, 152 are surely read as a limit or an end, before it was 106. 62 of them are the ends of a 30 zone.

## Check of the training for ends of a zone
Made after the training with other drawings, new seeds and street pictures that no test and no training had used. Both versions saw the same pictures.
**The gain is real, but smaller than in the tests above.**

| Check | Before | Now |
|---|---|---|
| **Real ends of a 30 zone**, 31 signs in 31 pictures: right, right and sure (over 90 %) | 15, 7 | **26, 19** |
| The same signs read as a limit | 2 | 0 |
| Real begins of a 30 zone, 63 signs: right | 55 | 56, one is read as 80 |
| Other real limits of 30, 40 and 70, 25 signs: right | 21 | 23 |
| **Drawn ends of a zone, 2.5 pictures per second**: right | 32 of 123 (26 %) | **61 of 123 (50 %)** |
| Only the clean ones of them | 19 of 59 | 31 of 59 |
| **All of them, 7 pictures per second**: right | 17 of 38 | **28 of 38 (74 %)** |
| **All of them, 10 pictures per second**: right | 21 of 42 | **31 of 42 (74 %)** |
| Drawn begins of a zone, 2.5, 7 and 10 pictures per second: right | 125 of 182, 39 of 59, 27 of 54 | 140 of 182, 45 of 59, 38 of 54 |
| Ends behind dark twigs, 2.5 and 10 pictures per second: right | 6 of 59, 16 of 48 | 16 of 59, 15 of 48 |
| Begins behind dark twigs, the same: right | 43 of 83, 40 of 74 | 46 of 83, 51 of 74 |
| `test_sequences.py --zones`, 10 pictures per second, slow drives, seed 24301: end, begin right | 0 of 13, 7 of 18 | 10 of 13, 12 of 18 |
| Drawn ends of a limit or of all limits (278, 282): right | 126 of 132 | 123 of 132 |
| **Boards for lanes with other signs on them**, `--lanes other`, seeds 24101-24109: wrong | 5 of 582 | **8 of 582** |
| Weights, sizes, other boards for lanes, diversions, other zones and other things: wrong | 6 of 679 | 3 of 679 |
| Limits that are small, blurred, without a companion, beside a board or on one pole with a weight: right | 249 of 274 | 249 of 274 |
| Boards for lanes without signs and with those of the official drawings, `--lanes plain` and `printed`: wrong | 0 of 129, 0 of 64 | 0 of 129, 0 of 64 |
| Round signs of `test_sequences.py`: silent, wrong | 5, 0 of 96 | 5, 0 of 96 |
| 18 development drives as they are, 10 pictures per second: limits shown | 0 | 0 |

Half of the drawn zone signs are clean, the others are small, turned, dirty, faded, half hidden or behind twigs. With the new version no end was shown
as another limit.

The real pictures come from Panoramax (CC BY-SA 4.0, tests only): 590 pictures near places where OpenStreetMap has a zone sign, and at exits of streets
with a limit of 30. They were labelled by eye before the answers were looked at. Only places that the finder had found were labelled, so this says how
well the reader works. It does not say how many signs the finder misses. In single drawn
views of 12 to 64 pixels it misses 19 % of the ends and 3 % of the begins.

**Why ends are still missed.** The finder often takes the whole white board for the round sign, for 4 of 10 drawn ends that it sees and for 4 of the 5
real ones that are missed. In such views the reader is even worse than before: it reads 31 % of 174 as an end, before it was 39 %. Where the finder
places the round part well, it reads 89 %, before it was 63 %.

**A new weakness.** Of 650 single views of a begin behind dark twigs 15 are read as an end of a zone, before it was none. In the drives none of 157
begins behind twigs was shown as an end, but two of them made the limit unknown.

**Boards for lanes with other signs on them** are read wrong a little more often: 8 of 582, before 5 of 582. After the training for boards it was 1 of
325 (see `history.md`). With so few cases that can be chance. All but one of the wrong ones are the board 523-30 with a round sign on one of its two
arrows: that sign counts at 7 of 60 boards, before at 4 of 60. It is meant for one lane, so it can be wrong for ours.

**False ends in real streets.** In the sets T, U, both second checks and near road works 65 round places of at least 24 pixels are called an end
with more than 70 %. By eye 21 of them are something else: trees, windows, a satellite dish, a company sign, and one real 30 behind a reflection.
Before it was 31 of 71. None of these places reached the display with either version.

## Pictures of the independent check after the training for ends of a zone

The results are in the part above. The 31 real ends of a 30 zone are in these pictures from Panoramax (CC BY-SA 4.0, tests only, begin of the ids):
`07faac9c`, `0a3e72af`, `1040f872`, `10b6dbba`, `1be9798b`, `2af22dd7`, `2cef3e26`, `39c19878`, `46900c11`, `5ddd2e88`,
`62024dbf`, `6f8f4843`, `721d3c5a`, `75a7c9bc`, `78adefb5`, `7abe8a6f`, `851c32b6`, `9198bea0`, `9a19f3d4`, `a57d0159`,
`b123bf19`, `b7bcb85d`, `ba5cdf6a`, `bfba16e6`, `c7fb6a8b`, `d35233fa`, `d76d4a72`, `dba9600e`, `dd9b5bb6`, `df694233`,
`ebd21a1b`.

## Pictures of the test after the training for the ring on the board of a zone

The results are in `README.md`. The 21 new real ends of a 30 zone are in these pictures from Panoramax (CC BY-SA 4.0, tests only, begin of the ids):
`04116770`, `0d48c062`, `1119d93c`, `1c2f198c`, `1cef9c31`, `26328ee8`, `3eef0a69`, `53826fbb`, `745cbced`, `878a718b`,
`8e67cbcf`, `9edd706c`, `add889bb`, `b2a67e35`, `b6f670f4`, `cd4047d1`, `d52e582b`, `d5a90c05`, `ebc5b8ae`, `ef413e25`,
`f967910b`.

## Pictures of the check after the training for the ring on the board of a zone

The results are in `README.md`, "Check of the last training". The 25 real ends of a 30 zone are in these 24 pictures from Panoramax (CC BY-SA 4.0, tests
only, begin of the ids), the pictures of the way are the ones before them in the same sequences:
`1b1c892c`, `204507cb`, `3ea4db22`, `43bcbc7a`, `4809aaaf`, `4d58a21a`, `4dc8b26a`, `5590d107`, `68458d7a`, `7967bcf2`,
`887cd0e9`, `8e14e032`, `91088585`, `941cc164`, `9b851d6a`, `b8d93fb4`, `bfe99b6a`, `d41c8111`, `d479807d`, `d98fcb19`,
`e21d85bd`, `ee09e66d`, `f9f265c7`, `fea44e6a`.
