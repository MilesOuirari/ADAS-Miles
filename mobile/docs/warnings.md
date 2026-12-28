# Urgent warnings

Code: `Warner` and `brakingNeeded` in `core/src/drive`, `SecondLook` and `growth` in `core/src/vision`, `SceneWorker::ask`.

## When it warns

For every vehicle, rider or person in our path the app computes how hard the driver must brake, steadily and after one second
of reaction, to stay behind it. From 5 m/s² it shouts "Brake!", from 3 to 3.6 m/s² it gives a milder warning, below that it says nothing. The
measurement may be wrong: even if the vehicle ahead were 1.3 standard deviations faster than measured, half of that braking must
still be needed. The position of the camera must be known, and one picture is never enough.

## The second look

Distance and closing speed come from the boxes of one network. If a box is wrong, the closing speed is wrong too, and it can be
very large: an arrow on the road comes nearer at our own speed. So before the driver is shouted at, two other witnesses are asked.

**Does anything stand there?** The network that reads the street ("scene") looks at an enlarged part of the picture around the
vehicle and says what every spot shows. Arrows, crosses, zebra crossings and the reflections of lamps on a wet road lie *on* the
road. If at least 90 % of the lowest 30 % of the box and 45 % of the whole box are road, and vehicles fill less than 30 %, nothing
stands there.

**Does it come nearer?** What comes nearer grows. The picture of the vehicle 0.3, 0.5 and 0.8 seconds ago is laid over the present
one, enlarged by many factors. If it fits clearly better hardly enlarged than enlarged as the closing speed demands, it does not
come nearer. "Hardly" is at most a tenth, and what grew by a fifth does come nearer, even if the closing speed is three times too high.
A contradiction happens when a box jumps from one car to the next, or suddenly holds two cars. This needs no network. Brightness
is compared on a logarithmic scale, otherwise a brake lamp that is switched on would count more than the whole car.

Neither of them is enough: paint does grow as it should, and two cars in one box do stand on the road.

**Only a clear contradiction counts.** When there are at least two more contradictions than agreements among the last answers of
one witness (3 of the street network, 6 of the growth, none older than one second), the vehicle gets `Track::refuted`, and the app neither
shouts nor warns that we close in on it, until the answers are even again. Distance, speed and the vehicle in the view stay as
they are, and so does the warning about a short distance.

**No answer changes nothing.** If the phone is too slow, a chip fails, the picture is too dark or the vehicle too small, the app
warns as if there were no second look. "Road" therefore counts only where the street network is at least a quarter sure: a chip
that gives nothing but zeros would otherwise call everything road and silence every warning. The other way round, to warn only
after a "yes", would lose warnings: at night the street network says clearly "vehicle" for only 3 of 4 real ones beyond 50 m. The
price is that a false warning can still come when nobody had time to look.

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
growth is measured at most every 0.09 s for two vehicles at a time. The street network looks closer at most every 0.19 s, on its own
thread, so no picture and no warning waits for it. On a slow phone it rests three times as long as a look takes, as always, and the
usual look at the street waits meanwhile. When nothing is dangerous, the app only keeps small copies of the vehicles of the last
second, each at most 48 points wide, in memory.

In the first seconds, while the position of the camera is not known, there are no urgent warnings, so nobody is asked. The small
copies are kept already.

## What it does

Measured on recorded drives in the USA with the radar as truth, and on one desktop core. Not yet on a phone, in Europe or in snow.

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

**Slow phones.** Paint needs two looks of the street network before the warning. With up to 80 ms per look the arrow was recognised in
time in all of 20 runs. From 110 ms on the driver was still shouted at in 13 of 20, before in 19. The growth works as on any phone.

**Emergencies.** In 232 emergencies made up from recorded drives, with the position known and the car painted into the picture,
"Brake!" comes before the contact in 224 cases, as in the version before, and in the middle at the same time: 1.4 s before when the car ahead brakes, 2.6 s when it stands.
In the very first drive, right after the start, it comes in 135 of 232, because the position has to be found first. In 101 emergencies with cut-outs of
real cars and the real networks, 53 of them at night, it comes in 95, with and without the second look, 1.2 to 1.3 s before.

**Dirt on the glass.** Specks on the windscreen do not grow when a car comes nearer. In 40 emergencies with rain, dirt, specks,
low sun or a shaking phone painted in, the second look delayed one "Brake!": by 0.9 s, with sharp specks right in front of the
car. With the same specks out of focus, as a phone sees them, none of 8.

**Real vehicles.** Of 640 looks at vehicles that the radar confirms, the street network said "nothing stands there" in none by day,
in 1 of 82 at 30 to 50 m at night and in 6 of 125 beyond. At least two contradictions are needed.

**Cost.** Something is dangerous enough to look again in 1 % of the pictures at night and 2 % by day. The growth then takes 1 to 3 ms per
picture. The street network looks closer 220 to 480 times per hour of driving, 18 ms each with 8 bits. The small copies take 0.02 ms
per picture.
