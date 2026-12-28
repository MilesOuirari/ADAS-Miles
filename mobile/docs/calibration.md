# How the app finds the position of the camera

Every distance is computed from the place of a car in the picture, and that needs to know how the phone sits: its height above the road and three
angles. An error of one degree in the pitch makes a car at 40 m appear 20 m too near or too far; a height that is 10 % wrong makes every distance
10 % wrong. Nobody has to measure or enter anything, the app finds it while driving. `Calibrator` (`core/src/road/calibration*.cpp`) does this.
Until it is sure, `CameraPose.valid` is false: no distances, no warnings.

## What tells the position

| Evidence | Tells | Fails |
|---|---|---|
| Vanishing point of the lane borders | Pitch and yaw to a few tenths of a degree | Hilltops, change of lane, no paint |
| Texture of the road: the same patch in two pictures must have moved as far as the car | All four, the height to about 3 % in one second | Little texture at night, on wet or new asphalt |
| Gravity | Roll and pitch roughly, after some seconds of driving | Sloping roads |
| Width of the lanes | Height to 5 % on motorways, to 10 % elsewhere | Narrow lanes, road works |

One second of driving gives one *belief*: a small system of equations that says what was seen and how sure it is. Beliefs are added up; those that
contradict the others count less. So a single wrong second, a hilltop for example, does no harm once there are several.

**In the dark** a picture shows two to four patches instead of twenty, and some of them are reflections. A pair of pictures with fewer than five is
not judged alone. Its patches are kept, and those of one or two seconds are judged together: only if at least 60 % of them moved as one road, they
count. Patches that were wrong at random never reached that in the tests. What fits best where it was in the last picture is no road: the edge of the
own light and reflections go along with the car, and read as road they would mean a camera that sits far too high.

**Motorways** are recognised by the speed (above 108 km/h, faster than country roads allow). Their lanes are 3.50 to 3.75 m wide nearly everywhere,
so there the width tells the height to 5 %. If the texture says something else it wins, because it becomes surer with every second.

## When it is valid

- **First drive:** after four beliefs, and only if pitch is known to 0.3, yaw to 0.4, roll to 1.55 degrees and the height to 6 % (one standard
  deviation). With two or three beliefs one of 31 starts was wrong by more than 0.35 degrees or 8 %.
- **The phone sits as in the last drive:** the stored position is only a claim. Lines or texture have to confirm it, which takes one to two seconds.
  Angles and height are confirmed apart: in another car the angles may be right and the height not. Then the angles stay and the height is measured anew.
- **The phone was turned in its holder:** the motion sensors measure the turn, and the camera checks it.

## Results

Recorded drives of one minute, 54 at night and 49 by day, every second picture, boxes of road users found beforehand. "Before" is the version without
the rules for the dark. A start counts for the times if the car moves faster than 8 m/s.

| | Night before | Night now | Day before | Day now |
|---|---|---|---|---|
| No stored position: valid after (median) | 21 s | 5.2 s | 7.7 s | 5.1 s |
| the same, within 30 s | 62 % | 99 % | 91 % | 100 % |
| the same, right while valid (pitch within 0.35 degrees, height within 8 %) | 99 % | 99 % | 95.5 % | 94 % |
| Right stored position: valid within 3 s | 81 % | 94 % | 81 % | 87 % |
| Stored height 0.2 m too large: drives with distances more than 10 % wrong for over 5 s | 42 of 54 | 5 of 54 | 10 of 49 | 1 of 49 |

The longest time with a wrong stored height is 12 s. In 232 made-up emergencies right after the start (a car ahead brakes or stands) the highest warning
came before the contact in 224 with a right stored position and in 135 without one, where it was 30 before.

## Limits

- The first four to five seconds of the very first drive have no distances and no warnings. With less the pitch is not certain: on a hilltop an
  error of half a degree would let a standing car appear at the wrong distance.
- If the height is stored wrong and the road shows nothing but lines on a road that is no motorway, nothing contradicts it: distances are wrong by the
  same share until some texture appears.
- Cars ahead do not help. Their width varies by 20 % from drive to drive, more than the height does.
- All numbers come from recorded drives of two cars in the USA, not from phones.
