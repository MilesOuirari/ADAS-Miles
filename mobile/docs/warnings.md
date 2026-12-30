# Urgent warnings

Code: `Warner` and `brakingNeeded` in `core/src/drive`, `SecondLook` and `growth` in `core/src/vision`, `SceneWorker::ask`.

## When it warns

For every vehicle, rider or person in our path the app computes how hard the driver must brake, steadily and after one second
of reaction, to stay behind it. From 5 m/s² it shouts "Brake!", from 3 to 3.6 m/s² it gives a milder warning, below that it says nothing. The
measurement may be wrong: even if the vehicle ahead were 1.3 standard deviations faster than measured, half of that braking must
still be needed. The position of the camera must be known, and one picture is never enough.

**People and cyclists on fast roads.** At 110 km/h every tenth of a second is 3 m. So above 70 km/h the app waits less if we would be there in less
than 1.5 s: a clear person or cyclist (score 0.5) is known after 4 pictures and 0.35 s instead of 6 and 0.7 s. If he is also within 0.8 m of the middle
of our path, he has to be there for 0.2 s instead of 0.5 to 0.8 s, and the first picture after that in which hard braking is needed is enough. Whoever is
further away is judged as carefully as ever: there is time, and from afar it is hard to tell whether somebody stands in our path or beside it. From
110 km/h on a person counts only with a score of 0.45, as most mistakes of the network have less. And a person in the middle of our path is never taken for
oncoming traffic, for which stricter rules hold.

## The second look

Distance and closing speed come from the boxes of one network. If a box is wrong, the closing speed is wrong too, and it can be
very large: an arrow on the road comes nearer at our own speed. So before the driver is shouted at, two other witnesses are asked.

**Does anything stand there?** The network that reads the street ("scene") looks at an enlarged part of the picture around the
vehicle and says what every spot shows. Arrows, crosses, zebra crossings and the reflections of lamps on a wet road lie *on* the
road. If at least 90 % of the lowest 30 % of the box and 45 % of the whole box are road, and vehicles fill less than 30 %, nothing
stands there. If vehicles fill more, somebody does. But if the lowest part is road all the same, nobody can tell: that is a high lorry,
or an arrow with a queue far behind it.

The part is enlarged twice at most, for the small network (640 wide) and the large one (960) alike. They have learned from pictures
enlarged 1.2 times at most. Enlarged four times, what is far away becomes a blur, in which they take paint for the cars behind it and
real vehicles for nothing.

**Does it come nearer?** What comes nearer grows. The picture of the vehicle 0.3, 0.5 and 0.8 seconds ago is laid over the present
one, enlarged by many factors. If it fits clearly better hardly enlarged than enlarged as the closing speed demands, it does not
come nearer. "Hardly" is at most a tenth, and what grew by a fifth does come nearer, even if the closing speed is three times too high.
A contradiction happens when a box jumps from one car to the next, or suddenly holds two cars. This needs no network. Brightness
is compared on a logarithmic scale, otherwise a brake lamp that is switched on would count more than the whole car.

Neither of them is enough: paint does grow as it should, and two cars in one box do stand on the road.

**Only a clear contradiction counts.** When there are at least two more contradictions than agreements among the last answers of
one witness (3 of the street network, 6 of the growth, none older than one second), the vehicle gets `Track::refuted`, and the app neither
shouts nor warns that we close in on it, until the answers are even again. "Somebody stands there" of the street network counts for
half a second only: it was said from farther away, where paint and the cars behind it look like one. Distance, speed and the vehicle in
the view stay as they are, and so does the warning about a short distance.

**No answer changes nothing.** If the phone is too slow, a chip fails, the picture is too dark or the vehicle too small, the app
warns as if there were no second look. "Road" therefore counts only where the street network is at least a quarter sure: a chip
that gives nothing but zeros would otherwise call everything road and silence every warning. The other way round, to warn only
after a "yes", would lose warnings: the street network says no clear "vehicle" in 1 of 15 looks at real ones beyond 70 m at night, and in
1 of 8 through wet glass. The price is that a false warning can still come when nobody had time to look.

People and riders are not judged: this was measured for cars and trucks only, and a missed person is worse than a false one.

## Surer speeds and warnings in time

The closing speed comes from three cues in the boxes: the width, the height and the lower edge. The tracker lets it change slowly while they show
nothing special, and three times as fast as usual as soon as more than one of them says for a while that it changes. A single
cue cannot do that alone, however large it is: a box that only gets wider is no approach. At night the lower edge ends at the
bumper and the height shows little more than the lamps, so there the speed is less certain and the app says so.

Two safeguards in a row can make a warning too late: a speed that waits until it is sure and a warning that waits for a second look. So with
the second look in place the first one is loosened: without this, "Brake!" came 0.2 s later in the dark when the car ahead
brakes. Nearly all false warnings that come in through that are of the kind that the second look takes back.

## When it looks

As soon as a vehicle in our path needs half the braking of a warning (1.5 m/s²), in the cases below 0.5 to 1 s before the warning. The
growth is measured at most every 0.09 s for two vehicles at a time. The street network looks closer at one vehicle per picture, on its own
thread, so no picture and no warning waits for it. The same vehicle is looked at every 0.09 s at most. If several are dangerous they take
turns. One contradiction alone changes nothing, so first comes a vehicle for which the next answer decides. Then come those of which
nothing was heard for a second, then the others. In each group whoever has waited longest comes first, and among equals the worst. On a slow
phone the network rests three times as long as a look takes, as always, and the usual look at the street waits meanwhile. Nobody loses a
turn because the network rests. While it is loading nobody is looked at. When nothing is dangerous, the app only keeps small copies of the
vehicles of the last second, each at most 48 points wide, in memory.

A slow phone has no time for everybody. An answer counts for a second at most, so with 0.4 s between two looks there is time for two vehicles,
with 0.5 s only for the worst one. A false warning about another one is then taken back by the growth or not at all. Calculated for 5 to 30
pictures per second, 5 to 110 ms per look and two or three pieces of paint at once, 60 cases: the worst one is found out in all of them, after
0.3 s on average, the second one too, after 0.75 s, the third one in 23 of 30. In version 1.0.3, where all looks could go to the worst one, these
were 57, 29 and 9. In the whole engine, with two dangerous vehicles made up in 1974 runs, false "Brake!" fell from 157 to 110. No real vehicle was
silenced by it. "Brake!" for a real one came sooner in 32 runs and later in 3, by 0.3 to 0.75 s.

As long as the position of the camera is not confirmed, there are no urgent warnings, about nobody, so nobody is asked. That is 1 to 2 seconds if the
phone sits as in the last drive, now and then much longer. The small copies are kept already.

## What it does

Measured on recorded drives in the USA with the radar as truth, and on one desktop core. Not yet on a phone, in Europe or in snow.
The numbers were measured with the first street network and the rules of that time, except where today's are named. What has changed since is
under "Trained longer, enlarged less".

**False warnings.** 138 drives of one minute, each 40 times with small changes: the position of the camera up to a few tenths of a
degree off, edges of the boxes moved by 0.4 pixels, 5 % of the boxes missing, in a quarter of the runs every second picture left out. The position is known
from the start, which is the hard case.

| Per hour | Night, 1.07 h: boxes alone | with the second look | Day, 1.20 h: boxes alone | with the second look |
|---|---|---|---|---|
| "Brake!" without a reason | 2.0 | 0.12 | 0.61 | 0.08 |
| Milder warning without a reason | 0.14 | 0 | 0.13 | 0 |

The tracker of the version before gave 2.7 and 0.59 per hour of "Brake!" and 0.02 and 0.36 of the milder ones, without a second look.

| Runs of 40 with "Brake!" | Boxes alone | Growth alone | Street network alone | Both |
|---|---|---|---|---|
| Arrow on the road, night | 40 | 40 | 1 | 1 |
| Box around two cars, night | 15 | 0 | 15 | 0 |
| Cars half hidden behind the one ahead, day | 14 | 0 | 14 | 0 |
| Tip of the paint where an exit splits off, night | 8 | 8 | 0 | 0 |
| Reflection of tail lamps on a wet road | 6 | 5 | 0 | 0 |
| Second box in the own light behind the car ahead, night | 4 | 4 | 4 | 4 |
| Oncoming car in a bend, day | 3 | 3 | 3 | 3 |

So what is left is mostly two things. A second, faint box behind the car ahead becomes a vehicle of its own for a second: it does stand on the road and it does grow. And
an oncoming car in a bend counts as in our path: it does come nearer, so no second look can help.

The 17 milder warnings that the radar confirmed before came nearly all from one queue at 35 km/h, where the driver
was about to brake by himself, with 2.3 m/s² at most. Two of the 40 runs still warn there. Nobody was in danger, but it shows that the milder warning
now needs more than before.

With the whole core instead (all networks, position of the last drive, sometimes a little wrong, picture shifted by some pixels,
brightness changed by 10 %), 72 runs at six such places gave "Brake!" 12 times before and never now. And when the app has to find
the position by itself, there is no urgent warning at all in 60 drives in the dark (59 minutes) and in the 18 drives used for
development. In 28 of those 60 there were four false ones before, three of them "Brake!". All these drives were known while the
rules were made.

**Drives nobody had used.** 48 minutes at night and 20 by day, also from the USA. When the app finds the position by itself there
was no "Brake!" at all and one "too close", which the radar confirms. With the position given and 40 runs with the same small
changes:

| Per hour | Night, 0.80 h: version before | now | Day, 0.33 h: version before | now |
|---|---|---|---|---|
| "Brake!" without a reason, position right | 0.63 | 0 | 0.45 | 0 |
| The same, position up to half a degree wrong | 0.41 | 0 | 0.75 | 0.08 |
| Milder warning without a reason, position right | 0.06 | 0 | 0.30 | 0 |
| The same, position up to half a degree wrong | 0.06 | 0 | 0.53 | 0.38 |

They come from about ten places only, so another hour can look different. The last number is one lorry in the next lane.

**Slow phones.** Paint needs two looks of the street network before the warning, so on a slow phone they often come too late. The whole core was run
past the arrow 96 times with small changes, 48 times at 10 pictures per second and 16 times each at 5, 15 and 20, with a street network that takes a
fixed time per look, also for the usual look at the street:

| "Brake!" at the arrow in 96 runs, small network | up to 30 ms per look | 60 ms | 80 ms | 110 ms | 150 ms | no second look |
|---|---|---|---|---|---|---|
| Today | 0 | 4 | 19 | 26 | 40 | 69 |
| Version 1.0.2, the same runs | 0 | 1 | 15 | 23 | 37 | 69 |

So today's app is no better there than the last one, from 60 ms on even a little worse, by 3 or 4 runs, which may be chance. Slow looks do not silence
real vehicles: with 30 to 150 ms per look it was none of those followed below (calculated), and in the 258 emergencies with cut-outs "Brake!" came at
the same time. The growth works as on any phone.

**Emergencies.** In 232 emergencies made up from recorded drives, with the position known and the car painted into the picture, "Brake!" comes before
the contact in 224 cases, as in the version before, and in the middle at the same time: 1.4 s before when the car ahead brakes, 2.6 s when it stands.
In the very first drive, right after the start, it comes in 135 of 232, because the position has to be found first. In 101 emergencies with cut-outs
of real cars and the real networks, 53 of them at night, it comes in 95, with and without the second look, 1.2 to 1.3 s before. With the street
network and the rules of today these are the same 95. With the cars at night darkened to 35 % it comes in 50 of the 53. In 246 more, partly at the
same places and with darkness, rain and glare painted in, it comes in 221: as many as without a second look, none later by more than 0.1 s. All 48
with people, a cyclist and lorries by day were warned of.

**People at high speed.** Up to version 1.0.3 "Brake!" came for only 8 of 14 people put into drives at night. The darkness was not the main reason. Five
of the six were silenced by an old rule: no warning about a person from 110 km/h on, because a "person" on a motorway was taken for a mistake of the
network. The drives at night are simply faster than those by day. In the sixth case the position of the camera was not confirmed yet, as the test
began too late, and most likely that is also why one cyclist and two lorries were missing. The rule is lifted now, and on fast roads people and cyclists
are known sooner (see "When it warns"). To measure it, 12 people cut out of pictures by day stand in our lane in recorded drives, at night darkened to
35 %. The position is confirmed before each case begins.

| People standing in our lane, small network | Cases | "Brake!" in 1.0.3 | today | 1 s or more before the contact in 1.0.3 | today | In the middle today |
|---|---|---|---|---|---|---|
| Night, below 110 km/h | 43 | 42 | 43 | 27 | 32 | 1.4 s |
| Night, 110 to 128 km/h | 42 | 14 | 42 | 2 | 26 | 1.0 s |
| Day, below 110 km/h | 33 | 33 | 33 | 26 | 31 | 1.8 s |
| Day, from 110 km/h on | 9 | 5 | 9 | 1 | 6 | 1.2 s |
| Night, lit only as by our low beam, below 110 km/h | 29 | 25 | 28 | 12 | 19 | 1.2 s |
| Night, lit only as by our low beam, from 110 km/h on | 30 | 10 | 30 | 0 | 11 | 0.8 s |

Where 1.0.3 did warn from 110 km/h on, the app had measured its own speed a little too low or taken the person for a rider or a vehicle.

With the large network of fast phones "Brake!" comes in 45 of 45 cases by day and at night instead of 33, in 35 instead of 21 at least 1 s before, and from
110 km/h on at night in the middle 1.0 s before. A cyclist who rides in front of us at night with 18 km/h is warned of in all 59 cases as before, but in 48
instead of 30 at least 1 s before. For the cyclist who brakes and the lorries it comes in all 42 cases at night, in 1.0.3 as well. In 10 runs of
each case, nine of them with small changes, the warning never came later than in 1.0.3.

**From 110 km/h on this warning is late.** One second is 31 m there, and that second is what a driver needs to react. So the warning can take away some
speed or make the driver steer, but he can no longer stop. At night the small network finds a person only from about 1.7 s before the contact on. Then
he has to be seen in three pictures, to be in our path and to be known, which takes 0.7 s. At the same speed the darkness costs 0.1 to 0.4 s.

**People beside the road.** People were also made up beside our way in 200 recorded drives, as boxes without pictures. Seen from 40 to 70 m on, somebody
who stands 1.6 m from the middle of our path gets a "Brake!" in 2.0 % of the cases at 70 to 110 km/h and in 0.3 % above, at 1.9 m in 0.4 % and
never. Seen from 80 to 150 m on it is far more: 25 and 17 % at 1.6 m, 12 and 6 % at 1.9 m. Below 110 km/h that is as in 1.0.3, above it is the
price of the lifted rule. These tests know no lines on the road, which would help to tell. In 206 recorded drives of one minute, each 30 times with small
changes, there is no warning about a person at all, before and now, and those about vehicles are the same. But hardly anybody walks near the road there.

**Nobody has measured real people on unlit roads.** None of our recordings at night has one in our path. A real one may be darker than a cut-out, may move or
wear something that shines, and we do not know from how far the network sees him. And before the position of the camera is confirmed the app warns of
nothing at all. In 27 drives at night that began with the position of the last drive this took 1.7 s in the middle, more than 5 s in 4 and 47 s in one.

**What a second set of such cases showed.** Other people, 0.5 m beside the middle of our path, in the same drives: at night from 110 km/h on "Brake!" came
in 13 of 13 cases, but in the middle 0.9 s before the contact and only in 4 of them at least 1 s before. By day it came in 12 of 13. The small network
often takes somebody with a pram for a motorcycle, for which none of the faster rules hold: two of 63 cases were never warned of because of that, in 1.0.3
as well. At the edge of our car, 1.2 m from the middle, somebody seen from near gets a "Brake!" in 58 % of the cases from 110 km/h on, in 1.0.3 in 10 %.

**A car standing or creeping across our lane at night can be taken for empty road.** Its dark side has no lamps, and the closeup of the street network
then says "nothing stands there". Of 95 such cases made up from cut-out cars that are warned of without a second look, the small network of slower phones
silences "Brake!" in 5 and delays it in 17, the large one of fast phones in 0 and 4. In 168 others it was 0 and 6 with the small one, 0 and 0 with the
large one. This is so since version 1.0.3 at the latest and is not repaired. The networks have to learn from more cars seen from the side at night.

**Dirt on the glass.** Specks on the windscreen do not grow when a car comes nearer. In 40 emergencies with rain, dirt, specks,
low sun or a shaking phone painted in, the second look delayed one "Brake!": by 0.9 s, with sharp specks right in front of the
car. With the same specks out of focus, as a phone sees them, none of 8.

**Real vehicles.** With the network and the rules of today, 649 vehicles that the radar confirms were followed picture by picture in 113 drives at
night, and 267 beyond 25 m in every third drive by day, each for 0.9 s at most. The street network alone would have silenced a warning about none of
them, neither the small nor the large one. Followed for as long as they were seen, it was none either: at night 2014 pieces in the same 113 drives,
half of them only two pictures long, but 240 of them 1 s or longer, and by day 170 pieces in 13 drives. Twice the small one did not believe a piece of
paint that had been matched with the radar of the cars behind it, and was right. The small network of version 1.0.2 did not believe 6 real cars at
night, 36 to 54 m away, for up to 0.7 s, and one by day at 112 m. The large one of 1.0.2 was not tried there. In pictures darkened to 35 % (230
vehicles) the small one did not believe one real car at 59 m for a tenth of a second. With wet glass painted in there was none, but one if the looks
fall on other pictures (calculated). A single look can be wrong: of 1016 labelled vehicles in single pictures of another set (comma10k), 209 of them
in the dark, the large network calls 3 "nothing" and the small one 7. In version 1.0.2 both called 7; the networks of today with the old rules 10 and
12. So at least two contradictions are needed.

**Trained longer, enlarged less.** The street network of today has learned from about fifteen times as many pictures as the first one.
With the rules of that time it saw real vehicles better, but shouted at the arrow again, above all the large one. So the rules were changed:

| | Before | Now |
|---|---|---|
| Enlarged at most | 4.1 times (large network), 2.7 times (small) | twice |
| Spots of the answer needed in the lowest part of the box | 12 | 8 |
| Vehicles above clear road | somebody | nobody can tell |
| "Somebody" counts for | 1 s | 0.5 s |
| Looks at the same vehicle | every 0.19 s | every 0.09 s |

Three stages, for each size of the network: version 1.0.2 (first network, old rules), the network of today with the old rules, which was never in the
app, and the app of today:

| | Small: 1.0.2 | new network, old rules | today | Large: 1.0.2 | new network, old rules | today |
|---|---|---|---|---|---|---|
| "Nothing stands there" at real vehicles, 664 looks at night | 9 | 0 of 645 | 0 | 17 | 7 | 0 |
| The same, 1313 looks by day | 1 | not measured | 0 | 3 | 2 | 0 |
| "Somebody stands there", the same looks at night | 84.8 % | 97.5 % | 96.5 % | 74.8 % | 91.4 % | 98.0 % |
| "Brake!" at the arrow, detector running, 10 pictures per second, 48 runs | – | 15 | 0 | – | 26 | 3 |
| The same in 48 other runs | 0 | – | 0 | 2 | – | 2 |
| In the first 48 runs if "somebody" counts for 1 s | – | – | 4 | – | – | 10 |
| "Brake!" at the arrow, 15 pictures per second, 32 runs | – | 2 | 0 | – | 2 | 0 |
| 96 other pieces of paint at night, recognised by 43 m | 26 | 26 | 41 | 25 | 23 | 39 |
| False "Brake!" in the 18 drives in which the boxes alone give some, 10 runs each, night + day | 1 + 3 | 3 + 3 | 1 + 3 | 3 + 3 | 11 + 3 | 1 + 3 |

Without a second look the arrow gives "Brake!" in 41 of the 48 runs, in 39 of the 48 others and in 18 of the 32.

So against version 1.0.2 nothing is gained at the arrow. What is gained: real vehicles are believed more surely, other paint is recognised more often, and
with the large network one known false place at night is gone.

The half second was found in 16 of the first 48 runs at the arrow; the other 32 and the 48 others came afterwards. At 15 pictures per second only 16
runs had it. The other paint and the false places were measured with it, and at the real vehicles above and in 207 of the 246 emergencies it changed
nothing.

**The arrow is not solved.** A phone that is fast enough for the large network but gets only 10 pictures per second still shouts there in 3 of 48
runs, in 48 others in 2, and a slow phone much more often. Where it stays quiet, it is often close: at 10 pictures per second the doubt comes 0.3 to
0.4 s before the warning would (median), and in 12 of 39 runs with the large network less than 0.15 s before or too late, in 7 of 39 with the small
one. It is one place in California. An arrow with a queue behind it elsewhere can do the same.

**Network and rules belong together.** The first large network with the old rules never shouted at the arrow in 40 runs with recorded
boxes, but it called real vehicles "nothing" in 20 of 1977 looks. With the new rules that is 3, but it shouts at the arrow in 6 of 40. Whoever
changes the network must measure the arrow and the real vehicles again.

**Cost.** Something is dangerous enough to look again in 1 % of the pictures at night and 2 % by day. The growth then takes 1 to 3 ms per
picture. The street network looks closer 350 to 770 times per hour of driving on a fast phone (calculated; 220 to 480 with the old rules), 18 ms
each with 8 bits. The small copies take 0.02 ms per picture.
