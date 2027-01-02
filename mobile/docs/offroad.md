# The off-road mode

Off the road there are no lanes, no signs and often no GPS. The mode shows other things instead: how far the car leans, where it is, the way back
along its own tracks, and what ground lies ahead. Everything else of a drive goes on as always: warnings of people and vehicles, trip, logbook. This
page says how the parts hang together. The recorder has [its own page](offroad-recorder.md).

## Parts

| Part | Where | What it does |
|---|---|---|
| Tilt meter | `core/src/offroad/` | Lean of the car from gyroscope and accelerometer. Works without camera and GPS |
| Own movement | `core/src/slam/` | Place, turn and speed from camera and motion sensors together |
| Way back | `core/src/offroad/` | One point of the way every two metres, arrow and distance back along it, joined with GPS where there is some |
| Ground | `core/src/offroad/` | A network tells kinds of ground and depth, the map puts them together as seen from above |
| `OffRoad` | `core/include/miles/offroad.hpp` | Joins these four. The engine owns one while the mode is on and only passes things on |
| `OffRoadSession` | `android/drive/.../offroad/` | Files, kept values, recorder and everything the screen shows |
| Screen | `android/ui/.../offroad/` | Two tilt dials, the way with its arrow, the ground ahead, recorder |

**Two parts are not there yet, and the app says nothing about what they would know.** `core/src/slam/` is a placeholder: it never says where the car
is. `kTrustSlam` in `offroad_jni.cpp` is false for the same reason, so that a first real SLAM can be recorded and looked at before anybody is led by
it. Until then the way back needs GPS: 10 to 13 seconds without it, and the arrow goes. And no network for the ground is bundled. The app finds it as
`ground.tflite` among the models; without it there is no picture of the ground.

## What changes in a drive

Nothing as long as the mode is off: recorded drives give byte for byte the same trip files, tracks and numbers as before the mode existed
(`drive_test`, see "Results"). While it is on:

- **Sensors:** a second listener gets every sample of accelerometer and gyroscope, 200 per second, each with its own time. The drive itself goes on
  with about 100 per second: samples less than 7 ms after the last one are left out there.
- **Pictures:** 15 to 20 per second, however much the phone could do. SLAM gets every one of them with its exposure and the time from the first row to
  the last, before the engine decides whether the networks look at it. The ground network gets the finished picture, before the street around takes it.
- **The street around rests** (tier 0): there is none, and the ground needs its time.
- **Speed and gradient** of the drive: gradients up to 90 % and a lean of 40 degrees count as ground. On a road the filter would believe that the phone
  has slipped (from 35 % and 14 degrees on) and begin to learn anew.
- **Parked:** shaking, or more than 0.5 m/s, counts as driving, unless the phone is out of its holder. A phone that is carried away in the hand
  shakes too: after 20 minutes of steps, without a charger and without anything faster than 2.5 m/s, the car counts as parked.
- **Sounds:** drifting out of the lane and speeding are neither heard nor shown, not on a second phone either. New is a soft low-high-low when the car
  reaches the driver's own limit of the tilt meter, once each time. It waits for every other sound, and into a phone call it only vibrates.
- **Camera only** ends. Both modes exclude each other, and what was switched on last wins.

The mode can be switched at any time during a drive. Opening takes up to some seconds and happens beside everything else. A new start of the engine
and the end of the drive end it.

## What is shown

The place is *GPS* with a fix that is at most 3 s old and not worse than 15 m. Else it is what SLAM says: starting, estimated, coasting (the camera
sees nothing useful, for seconds only) or lost. Without SLAM a fix of up to 100 m is *rough*: the way is recorded with it, and the arrow is only an
outline. Without GPS the speed comes from SLAM as long as it is sure, because the accelerometer alone runs away
on bad ground. The way is drawn with detours pale: dead ends and rings do not lead home, and the arrow does not follow them. Whatever is not known is empty, never a made-up number: no lean above 5.7 degrees of doubt, no arrow above 25. The time of sunset
comes from place and date alone.

The ground ahead is shown in kinds, with a mark where it is steep. Heights in metres are not shown, because they are not good enough, see "Results".

There is one line of text. Traffic comes first in it, then what is wrong with the way. So that nobody on his way back takes silence for "all clear",
a sign of its own says "not warning" as long as the camera sees nothing, its network does not run or no sound can be heard. It goes only when the
line says the same.

**Forwards or backwards.** GPS gives the same speed and course for a car that backs out of a dead end and for one that drives off. `Rolling` adds up
what the accelerometer feels from the moment the car stood and so tells them apart, mostly within some seconds. Until then, and after a hole in the
sensors, nobody knows where the nose points: no arrow, no heading, and the drawing has north on top and the car as a dot. Nothing is taken from the
compass of the phone, which iron and loudspeakers turn.

**The tilt meter begins empty.** The first look is wrong if the car brakes or drives a bend at that moment. So the dials show nothing until the car
has stood for a second, or GPS has told the speed for 2 s, or 10 s have passed.

What the mode cannot do is said once, when it is switched on for the first time. The notice of the recorder comes once per drive, and its red dot is
also in the small window above a map app.

## What is kept

| What | How long |
|---|---|
| Way (`way/way.bin`, not in any backup) | For one tour: the next drive goes on with it if the way began less than 24 hours ago, however often it was written to since. Older ones are deleted when a drive ends and when the app is opened (`WayTidy`); a phone on which nobody opens the app keeps it longer. Without "Save places" it is deleted at the end of the drive, and after a crash as soon as it is clear that the drive does not come back. Also deleted by "Delete all trips" and by a new way |
| Zero of the tilt meter, offsets of the sensors, clock of the camera | Per car and position of the phone, until the phone is turned in its holder or the driver calibrates anew. Stored at once when he sets zero, every minute, and at the end |
| Recordings | Until the driver deletes them, see [offroad-recorder.md](offroad-recorder.md) |

**The phone was turned.** Only what is certain counts: the sensors measured the turn itself, or somebody had the phone in his hand in the minute
before. Then zero and mounting are forgotten, and the way stays. A car that creeps over a ledge tips by 20 degrees in a second, which feels like a
phone that is tipped. So without a hand gravity has to confirm a turn forwards or sideways: 15 seconds before and after it are compared
(`MountGravity`), and until then the tilt meter still trusts its old zero. Turns to the side do not change gravity and count at once. A phone that
slips while nothing is measured is *not* noticed; the driver sees it at the next level place and sets zero again.

**The zero of an earlier drive** is used at once, but nobody knows whether the phone was taken out meanwhile. Until the driver confirms it or sets it
anew, the screen says "check zero".

**An old way that lies elsewhere** is not gone on with: who starts a drive more than 500 m from every point of it, or back at its start, begins a new
one. Within one drive, also after a crash or a while on the road screen, the way always goes on, with a gap, and who was going back still is.

**A new way** deletes the file and begins with an empty one at the place of the car. Everything else goes on: zero, SLAM, ground, recorder. "Delete all
trips" does the same while a drive runs.

**Recordings** pause while the phone is too hot, but not because the driver chose power saving: what he starts himself has to run.

## Interface

Kotlin asks for the packet of `OffRoadField` (`offroad.hpp`, mirrored in `OffRoadPacket.kt`; a test compares both). Way and ground are larger and come as
lists of their own, at most 2000 points of the way; a gap or a piece without GPS is never lost by leaving points out
(`core/src/jni/offroad_arrays.hpp`).

## Results

Checked on a desktop, **not on a phone**, and with the placeholder of SLAM.

### The drive around it

Measured with the finished tilt meter, way and recorder, except for the two last rows, which are about the filter of the drive alone.

| Check | Result |
|---|---|
| Mode off: three recorded road drives of 60 s with all networks, old and new program | Every number, detector file and trip file the same, byte for byte. Likewise for 20 s with every picture in the lowest tier |
| Mode on: the same drives against the mode off with the street at rest | The same warnings at the same moments in all 3599 rows, one of the drives with warnings in 237 of them; speed differs by 0.02 m/s at most; no picture lost. Distances to cars differ a little, because gradient and position of the camera are learned with other limits |
| Work of the vision thread per picture | 83, 113 and 105 ms without, 82, 112 and 108 ms with the mode, on a busy machine whose own spread is as large. What SLAM adds is *not* in there |
| 50 switches within a drive, with pictures, sensors, turned phone and display on threads of their own | No crash, no mode left open, no data race found by the thread sanitizer |
| Own movement on a simulated hill of 50 % with a lean of 20 degrees | On a road the filter cuts the gradient at 39 % and once believes that the phone has slipped. Off the road: never, gradient 3 % off in the middle and 6 % at most in 95 % of the time, speed 0.2 m/s |
| Three recorded off-road drives (a quarry, sand, a steep hill; 15 minutes) | Nobody touched the camera there. On the hill the road limits lose the mounting 5 times, the off-road limits never. In the quarry the filter was fooled once, when the vehicle tipped quickly at 1 m/s; gravity said no. Once it turned on the spot (radius 0.6 m), which felt like a phone in a hand: there the zero would have been lost. A car cannot turn like that. Speed 0.1 to 0.4 m/s off in the middle, 0.5 to 2.1 m/s in 95 % |

### Tilt meter and way back

Two error figures per start: half of the time below the first, 95 % below the second. "Middle": median of several starts.

| Check | Wanted | Reached |
|---|---|---|
| Lean on the recorded hill with GPS, sideways; nose | 0.8 / 1.8; 0.6 / 1.5 degrees | 0.65 / 1.31; 0.47 / 1.15 |
| The same without GPS | 1.0 / 3.0 degrees | 0.82 / 2.35; 0.50 / 1.95 |
| Way back in the quarry, **GPS alone** (what this version does), middle of 7 | none set | off the way by 2.4 m in 90 %, arrow off by 34 degrees in 98 %, always arrived, 13 m before the start. Over 105 drives with other made-up errors of GPS: 2.5 m, 23 degrees |
| The same with the part of the quarry that was looked at only at the end | none set | 4.2 m, 61 degrees, always arrived; over 105 drives 3.8 m, 72 degrees. Hairpins and rings narrower than 12 m are hard for GPS alone |
| Way back in the quarry with SLAM, its drift made up | 1.5 m, 30 degrees, 20 m | 1.1 m, 13 degrees, 15 m. With the part from the end 1.5 m, 25 degrees, 15 m; with GPS at the same time 1.6 m and 30 degrees: **only just not reached** |
| The same with the recorded track of a real SLAM | as above | 1.4 m, 15 degrees, 18 m (the test allows 2.0 m: a small change of the way makes it 1.6) |
| 24 made-up ways, GPS alone, accuracy 5 m, the driver sees only the arrow | none set | all arrived, off the way by 5.1 m in 90 % |
| Serpentines 8 m apart, GPS alone | none set | wrongly cut short in 9 of 40 drives; 10 m apart in 2, 12 m and more in none |
| File of a way of 50 km | below 3 MB, open in 50 ms | 1.0 MB, 10 to 16 ms |
| Backing out of a dead end, then home, made up with GPS alone: arrow that points the wrong way | never | 0 of about 15,000 looks; back within 4 s where the accelerometer can tell, otherwise only above 4 m/s |
| A narrow half circle at the turning point: arrow more than 60 degrees off | none set | for 1.8 s at most |
| Tilt meter switched on while the car brakes: what it shows then | below 8 degrees off | empty for 3 s and 10 s, then 4.1 and 7.3 degrees at most |
| Memory card that needs 2 s for every record: button and screen wait | not at all | 0 ms |
| An hour with idling engine, GPS wandering by 2.5 m, before that a way of 303 m | 303 m | 323 m |

The recorded drives are one quarry for the way, and a hill for the tilt meter: not much. In the quarry the driver was simulated on the recorded places.

### Ground

The map turns the depth of a network and the points of SLAM into heights. Compared with the height the wheels drove over later, 68 % of the errors were
below:

| | 4 to 8 m | 8 to 15 m | 15 to 25 m |
|---|---|---|---|
| Wanted | 0.15 m | 0.30 m | 0.45 m |
| Drives it was tuned on | 0.13 to 0.30 | 0.25 to 0.47 | 0.41 to 0.80 |
| Quarry, a part never tuned on | 0.49 | 0.57 | too few |
| The same part, if the ground is simply taken as level | 0.30 | 0.53 | |

**Not reached**, so the app shows no heights. The size of the depth hangs on points of SLAM on the ground ahead, and there are hardly any. The slope over
2.5 metres is better: 2 to 4.4 degrees off up to 15 m ahead, 3.3 to 6.4 in the part never tuned on. More than that is not told. A made-up ditch of one
metre was never shown as flat. No kind of ground was checked on real pictures, because the app has no such network yet.

### Run them

With `tools/drive/drive_test.cpp --offroad <way file>` (`--street 0` lets the street rest), `tools/offroad/offroad_drive.cpp` for a folder of the
recorder, and the tests in `core/tests/offroad`. Some of these need recorded drives: `MILES_OFFROAD=<folder>` and `MILES_TRACKS=<folder>`. **Without them
they skip themselves and still count as passed.** The whole story of a driver (out, home along his own track, recorder, sharing, deleting) is in
`WholeAppTest` with a made-up drive and the real core.

## Still to be checked on a phone

- Do both motion sensors really deliver 200 samples per second while the networks compute, and in order?
- Does the camera keep 15 pictures per second, also in the dark, where a long exposure slows it down?
- How warm does the phone get in an hour of off-road driving in the sun, and how long does the battery last without a charger?
- Is a parked car with running engine recognised as driving, and one without as parked? The limit of 0.3 m/s² was not tried in a car.
- Level ground, set zero, then a measured slope: does the tilt meter show it?
- Drive some hundred metres with bends out and back: does the arrow lead along the own tracks, and how far beside them is the line? Then again
  between trees or rocks, where GPS is bad.
- Is the soft tone at the limit of the tilt meter heard over engine and gravel, and can it be told from the warnings?
- Record ten minutes. Do the videos play, does `info.json` count lost pictures, and does sharing work with a large recording?
