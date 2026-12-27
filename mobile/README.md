# ADAS Miles for Android

Turns a phone behind the windscreen into the display of a modern car: a live 3D view drawn from what the camera sees,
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
| `core/` | C++17: detection, tracking, lanes, self-calibration, traffic signs, warnings, trip file, 3D view. Runs on the phone and on the desktop |
| `android/` | The app (Kotlin, Jetpack Compose) |
| `models/` | Neural networks and their licences |
| `docs/` | Methods, file formats, [test on the phone](docs/phone-test.md), [steps to the store](docs/launch.md) |

## Build

**App.** Install the Android SDK (platform 37.2, NDK 29.0.14206865, CMake 3.31.6), then

    cd mobile/android
    ./gradlew :app:assembleDebug        # app/build/outputs/apk/debug
    ./gradlew testDebugUnitTest test    # all tests; no phone needed

It runs on phones with Android 8 or later and a 64-bit ARM processor. `assembleRelease` makes the small and fast build for
the store; put your key into `android/keystore.properties` first (see [launch.md](docs/launch.md)).

**Core on the desktop.** ONNX Runtime 1.32 with `include/` and `lib/` in one folder, then

    cmake -S mobile/core -B build -DMILES_ORT_DIR=<that folder>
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
