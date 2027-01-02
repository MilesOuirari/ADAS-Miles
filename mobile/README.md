# ADAS Miles for Android

Turns a phone behind the windscreen into the display of a modern car: a live 3D view of the street, its traffic lights, houses and
trees and everybody on it, with the way they face, drawn from what the camera sees,
warnings when you close in too fast, speed limits, trip cost, a logbook and a 3D replay of every trip.

<p>
<img src="docs/screens/drive.jpg" width="24%" alt="Driving at night">
<img src="docs/screens/drive-critical.jpg" width="24%" alt="Warning: brake">
<img src="docs/screens/trip.jpg" width="24%" alt="A finished trip">
<img src="docs/screens/replay.jpg" width="24%" alt="3D replay of a trip">
</p>

> An assistance display only. It can miss things and warn without reason. The driver stays responsible at all times.

Everything is computed on the phone. The app has no permission to use the internet. A second phone can serve as head-up
display; the two talk by Bluetooth.

| Folder | Content |
|---|---|
| `core/` | C++17: detection, direction and size of road users, tracking, lanes, the street around, self-calibration, traffic signs, warnings, trip file, 3D view. Runs on the phone and on the desktop |
| `android/` | The app (Kotlin, Jetpack Compose) |
| `models/` | Neural networks and their licences |
| `docs/` | Methods, file formats, [the 3D view](docs/view.md), [networks on NPU and GPU](docs/acceleration.md), [the position of the camera](docs/calibration.md), [urgent warnings](docs/warnings.md), [test on the phone](docs/phone-test.md), [the off-road mode](docs/offroad.md), [steps to the store](docs/launch.md) |

## What it sees today

Measured on recorded drives and pictures, not yet on a phone.

| | Result |
|---|---|
| Vehicle ahead, compared with radar on 68 drives in the USA nobody had used before | By day 94, 96, 96 and 94 % seen at 0-15, 15-30, 30-50 and 50-80 m, in the dark 75, 86, 71 and 60 %. The distance is off by 6 to 12 % by day, mostly too near, and by 6 to 9 % in the dark (median) |
| Urgent warnings without a reason | None in 68 drives nobody had used before (48 minutes at night, 20 by day) when the app finds the position of the camera by itself. In many runs of the 68 with small changes and the position up to half a degree wrong: 0.08 "Brake!" per hour by day, none at night. That is little more than an hour of driving, all in the USA. The street network and the second look have changed since: ten of these drives were repeated, still without a false "Brake!". At one arrow painted on the road in another drive it still comes in 3 of 48 runs on a fast phone that gets only 10 pictures per second. A slow phone, on which the street network needs 80 to 150 ms per look, shouts there much more often: in 19 to 40 of 96 runs, without a second look in 69. Version 1.0.2 was about the same there |
| Emergency, made up from recorded drives | "Brake!" comes before the contact in 224 of 232 cases if the phone sits as in the last drive, in 135 of 232 right after the start of the very first drive. In 47 others in 43, in the middle 1.6 s before. People cut out of pictures by day and put into our lane: in all 42 cases by day and all 85 at night (darkened), in the middle 1.6 and 1.2 s before, but from 110 km/h on only 1.2 and 1.0 s. In version 1.0.3, which was silent about people from 110 km/h on, it was 38 and 56. In a second, harder set 1 of 13 by day was missed and at night from 110 km/h on it was 0.9 s. Real people on unlit roads were not measured, and before the position of the camera is confirmed nothing is warned of. Late or missing: people at motorway speed, cars standing across our lane at night (the small network silences 5 of 95 made-up cases), standing motorcycles, cars cutting in, standing vehicles at motorway speed |
| Direction of vehicles | By day median error 2 degrees and about 1 of 250 turned round. A front is drawn for 7 to 9 of 10 cars that drive our way and for 3 of 10 oncoming ones, the others have neither front nor rear. At night that is so for nearly all oncoming and standing cars |
| Traffic lights | By day 8 to 9 of 10 found when at least 20 pixels high. At night only those with a certain colour are shown, so most are missing. Now and then the red light of another lane is shown as ours |
| Speed limit signs (Germany) | 79 % of the real signs read in one test set, 63 % in another, no wrong limit. The pictures lie 4 to 9 m apart, so a real drive should do better |
| End of a 30 zone | Often missed: on the way past 25 real signs that nobody had used before, 12 were read in at least one picture. In drives with drawn signs 1 to 4 of 10 are missed, on a hot or slow phone 2 to 4 of 10, behind twigs more. Then 30 stays until the next sign. If the next begin of a zone is missed, the app shows no 30 where it applies |
| Things that look like a speed limit, drawn | Signs for weight or size shown as a limit: 4 of 635 ("30 t": 2 of 162). Boards for lanes at road works that changed the limit: 8 of 775 |
| Yellow town signs | About half of the real signs read, 1 of 52 shown limits was wrong |
| Edges of the road | Up to 20 m ahead 0.1 to 0.2 m off if the edge is near our lane, 0.3 to 0.5 m if it is farther aside (median, one drive in a German city). In narrow streets of San Francisco up to 1 m, measured with the street network of version 1.0.2 |
| Direction of people | Shown for a third to a half of them; for the others it is not certain |
| Houses, side roads, junctions, street lamps | Mostly missing. A side road that is not drawn can still be there |
| [Off-road mode](docs/offroad.md) | Lean of the car: 0.5 to 0.7 degrees off in half of the moments, 1.2 to 1.3 at most in 19 of 20 (one recorded hill). Way back with GPS in a recorded quarry, the driver made up: he stays within 2.5 to 4 m of the way in 9 of 10 moments. Without GPS the arrow goes after 10 to 13 seconds |

Distances, warnings, houses, road edges and junctions need the position of the camera. The app finds it in about 5 seconds of driving, by day and at
night, and in 1 to 2 seconds if the phone sits as in the last drive (see [calibration.md](docs/calibration.md)). How a warning comes about and how often it is
wrong: [warnings.md](docs/warnings.md).

## Build

**App.** Install the Android SDK (platform 37.2, NDK 29.0.14206865, CMake 3.31.6), then

    cd mobile/android
    ./gradlew :app:assembleDebug        # app/build/outputs/apk/debug
    ./gradlew testDebugUnitTest test    # all tests; no phone needed

It runs on phones with Android 8 or later and a 64-bit ARM processor. `assembleRelease` makes the small and fast build for
the store; put your key into `android/keystore.properties` first (see [launch.md](docs/launch.md)).

**Core on the desktop.** `libLiteRt.so` 2.5.0 for the desktop in a folder `lib/` (it is part of the Python package
`ai-edge-litert` 2.5.0), then

    cmake -S mobile/core -B build -DMILES_LITERT_DIR=<folder that holds lib/>
    cmake --build build && ctest --test-dir build

`core/tools` holds programs that run recorded drives through the same code as the phone and compare the result with radar.

**App with the real core, without a phone.** Build the core once more in a second folder with `-DMILES_JNI=ON`, then

    ./gradlew testDebugUnitTest -Pmiles.desktop=<build folder with libmiles.so>

`WholeAppTest` then goes through the first start, the demo, all pages and a drive that is saved and played back.

## How the parts fit

```
camera ─┐                                                      ┌─ 3D view (OpenGL ES 3)
GPS ────┼─ :drive (service) ─ :native ─ core: DriveEngine ─────┼─ warnings (sound, vibration)
motion ─┘                                                      ├─ :ui (screens)
                                                               └─ trip file ─ :trip (cost, logbook, score)
```

`:contracts` holds the types all modules share and depends on nothing. `:ui` knows only `:contracts` and `:trip`, so every
screen can be tested with made-up data. `:app` joins the parts.
