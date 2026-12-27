# ADAS Miles for Android

Turns a phone behind the windscreen into a driving display: a live 3D view drawn from what the
camera sees, distance and closing-speed warnings, speed limits, trip cost and a 3D replay.

> Work in progress. An assistance display only: the driver stays responsible at all times.

| Folder | Content |
|---|---|
| `core/` | C++17: detection, tracking, calibration, warnings, trip file, 3D view. Runs on the phone and on the desktop |
| `android/` | The app (Kotlin, Jetpack Compose) |
| `models/` | Neural networks, training scripts and their licences |
| `docs/` | File formats and methods |

## Build

Android: install the Android SDK (platform 37.2, NDK 29.0.14206865, CMake 3.31.6), then

    cd mobile/android
    ./gradlew :app:assembleDebug

Core on the desktop: ONNX Runtime 1.32 with `include/` and `lib/` in one folder, then

    cmake -S mobile/core -B build -DMILES_ORT_DIR=<that folder>
    cmake --build build && ctest --test-dir build
