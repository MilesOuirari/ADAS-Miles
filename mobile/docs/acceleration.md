# Neural networks on NPU, GPU and CPU

All networks run with [LiteRT](https://ai.google.dev/edge/litert) 2.5.0. The C++ class `Net` (`core/include/miles/net.hpp`)
opens a network, runs it and says which chip works. Everything here was built without a phone: **no number for a phone in this
document was measured by us.** "Measure this phone" (below) exists to get them.

## Which phone uses what

| Phone | Expected | Why |
|---|---|---|
| Qualcomm with an NPU of generation v69, v73, v75, v79, v81: Snapdragon 8 Gen 1 to 8 Elite Gen 5, many 7 and 6 series since 2022. Galaxy S25: SM8750, v79 | NPU | The libraries are in the app, the phone compiles the network itself |
| MediaTek Dimensity 8300, 8400, 9000 to 9400 and relatives (MT6895, 6897, 6899, 6983, 6985, 6989, 6991, 6993) | NPU, if the maker of the phone lets apps use it | Uses `libneuronusdk_adapter` of the phone; the app only brings the connection |
| Samsung Exynos, Google Tensor, older Qualcomm and MediaTek with OpenCL | GPU | No library for their NPU that may be shipped, see below |
| All others | CPU, with 8 bits | Always works |

The libraries for Qualcomm and MediaTek both lie in the app, and LiteRT takes the first one it finds in a folder. So the core makes a folder with links
to those of one maker, chosen by the names Android gives the chip (`ro.soc.manufacturer`, `ro.hardware`).

Nothing of this is assumed at run time. Every phone finds out for itself, and a chip that gives other answers than the CPU
is not used.

## How a phone decides

1. **Trial.** After the installation, an update of the app or a new Android version, the app tries every chip with every
   network: about three seconds of work each, while the app is on the screen and no drive runs. It happens in a process
   of its own (`:chips`), so a broken driver cannot take the app with it. A drive needs the phone for itself: when one begins, this
   process is ended at once, even if a driver is just compiling a network (up to two minutes). A mark says that this was wanted, so it does
   not count as a crash. After the drive the trial goes on with the same chip and network.
2. **Right?** Two drawn streets with a car, one by day and one at dusk, go through the chip and through the CPU. The
   answers must agree (see below), at the start and again when the chip is warm.
3. **Fast?** The median time of the second half counts. Being faster than 8 ms brings nothing. With 8 bits a network
   must be 1.5 times faster than with floats, because it is less exact. The NPU may be 1.25 times slower than the
   GPU, because the 3D view needs the GPU. What the CPU does in 3 ms stays there.
4. **Remembered** in one small file per network, together with version of the app, Android build and size of the network.
5. **During the drive** a network starts on the CPU at once and moves to its chip as soon as that is ready.

| Something goes wrong | What happens |
|---|---|
| A driver ends the process | A guard file is written before the first try and removed after it. The next process finds it and never tries this chip again until app or Android change. An end from outside (app closed, too little memory) only counts the third time |
| A driver ends the process later, in a trial or in the middle of a drive | The crash leaves a file. On the thread of the chip it forbids the chip at once, on another thread if it happens in two drives in a row. The drive comes back by itself, see below |
| A driver hangs while it prepares a network | The other chip does not wait for it, and neither does the CPU. After one minute (two in the trial) the network gives up and goes to the next best chip |
| A driver hangs in the middle of a drive | It leaves a mark. With two marks the chip is not used for this network any more until app or Android change. If the answer comes within 5 seconds after all, the chip was only slow and the mark is taken back |
| A chip refuses the network | The reason is kept and shown in the report; the next best chip is used |
| A chip fails during the drive, gives no answer within 0.5 s or numbers that are none | The same picture is computed again on the CPU. The chip is not used until the next drive |
| The network for road users needs a fast chip (`users_large`), but the chip is not ready yet or has failed | `users` with 8 bits works on the CPU meanwhile. The large one would need about twenty times as long there |
| No chip gives an answer any more, not even the CPU | The app says that it sees nothing. An empty road looks different |
| Heat: a chip needs 1.3 times as long as the next best one | The network moves there, without a gap. If that is the CPU, its network is opened in the background first |
| The phone is cool again: Android reports no heat for three minutes, its forecast is below 0.8 and the battery below 40 °C | The network is prepared on its chip in the background, makes ten passes there and moves back if they are quick. At most three times per network and drive |
| Storage is full | The small networks (`yolox_nano`, signs) are unpacked first and need the least room. The app says that lights and directions are missing for lack of room, and tries again at the next start |
| A network was not written completely, for example because the battery was empty | Its length is compared at every start, its checksum once after unpacking. It is unpacked again |

**After a crash in a drive** Android starts `DriveService` again about one second later (`START_STICKY`). Because the drive began on the screen, it may open
camera and location again: in the sources of Android 14, 15 and 16 this right belongs to the service and outlives the process. The documentation
does not promise it, and makers may have changed it. So there is a second way: a small process beside the drive (`:watch`) notices the
end of the first one. If no drive runs again after 6 seconds, it shows "Warnings are off", and one tap goes on. This also covers a second
crash within two minutes, after which Android starts nothing. A drive that has come back uses the CPU only, and after the third return
within a short time the app stays off. The trip before the crash is kept up to its last written block (at most the last two seconds are
missing); what follows is a second trip.

GPU work runs with low priority and the NPU with "sustained" instead of "burst" speed, so that the 3D view stays smooth and
the phone cooler.

## How exact

An answer counts as right if, for every output map, the root of the mean square difference to the CPU is below

    float    0.05 · (size of the numbers) + 0.003
    8 bits   0.30 · (size of the numbers) + 3 steps

Measured on the bit-exact simulation of the NPU that belongs to Qualcomm's tools, compiled for SM8750 (1 = limit). In every network the NPU
does all operators:

| | Float, drawn test pictures | Float, 4 real pictures | 8 bits, drawn | 8 bits, real |
|---|---|---|---|---|
| YOLOX-s | 0.57 and 0.58 | 0.38 to 0.52 | 0.31 and 0.36 | 0.31 to 0.41 |
| users | 0.61 and 0.49 | 0.33 to 0.51 | 0.48 and 0.39 | 0.31 to 0.50 |
| scene | 0.09 and 0.11 | 0.08 to 0.10 | 0.09 and 0.11 | 0.11 to 0.13 |
| facing | 0.11 and 0.11 | 0.12 to 0.55 | 0.14 and 0.27 | 0.09 to 0.47 |

`scene` in this table is the network of version 1.0.2. The one of today was trained longer and has the same operators: all of them go to the NPU of the
SM8750 (161 of 161 with 8 bits, 224 of 224 in `scene_large`). How exact its answers are there has not been measured.

The large tolerance for 8 bits has a reason: compared with the float network, the NPU with 8 bits is as good as the CPU with 8 bits
(boxes: 0.08 to 0.27 on the NPU, 0.09 to 0.26 on the CPU, in units of the raw output). They only round differently, so they differ from
each other by 5 to 14 % of the size of the numbers. A chip that is wrong (zeros, swapped channels, always the first
answer) is above 1.

**Against ONNX Runtime 1.32**, which the app used before, on 42 pictures of comma2k19 drives (development part) with two looks each, one
desktop core:

| | Same detections (score 0.4 and more) | Largest difference of an edge | Time of the processor |
|---|---|---|---|
| YOLOX-s float | 218 of 218 | 0.02 pixels | 181.7 ms instead of 168.3 (+8 %) |
| YOLOX-s 8 bits | 218 of 218, 1 of them another kind | 40 pixels (upper edge of one car), otherwise 5; width 1.7 % (rms), −0.3 % on average | 36.7 ms |
| YOLOX-nano float | 189 of 189 | 0.3 pixels | 33.0 ms instead of 31.7 (+4 %) |
| Finder of signs | 749 of 753, the others lie at the limit of 0.40 | 0.5 pixels | 7.5 ms instead of 4.6: always looks at 1280 × 416. Since it also finds town signs about 2.4 ms more, and 0.33 ms for each yellow board it reads |
| Reader of signs | 427 of 427 pasted signs the same | – | 0.45 ms per sign, as before |

With 8 bits one pass takes 19 ms for users, 18 ms for scene and 1 ms for facing on the same core.

So LiteRT is slightly slower with floats and much faster with 8 bits, and phones without a fast chip use 8 bits. ONNX Runtime
was removed: 36 MB less in the app.

**The whole chain with 8 bits**, detector to distance, on all 18 development drives of comma2k19 against the radar, signs switched off:

| Vehicle ahead | Seen, 8 bits / float | Middle error of the distance | 90 % below |
|---|---|---|---|
| 0 to 15 m | 82.0 / 82.2 % | 5.6 / 5.6 % | 15.2 / 15.3 % |
| 15 to 30 m | 96.6 / 96.6 % | 6.2 / 6.5 % | 12.5 / 13.5 % |
| 30 to 50 m | 87.7 / 88.3 % | 4.0 / 4.1 % | 12.4 / 14.1 % |
| 50 to 80 m | 83.1 / 82.4 % | 1.7 / 1.8 % | 5.9 / 7.1 % |

Two warnings in both cases, both confirmed by the radar. These drives hold no moment with a contact closer than 2.4 s, so they say nothing about
urgent warnings.

Both columns are from the same day and compare the networks. Tracking and the search for the position of the camera have changed since: with 8 bits the vehicle ahead is
now seen in 98.9, 98.2, 92.4 and 83.1 % of the moments, with a middle error of 5.4, 8.5, 5.8 and 2.8 %. Between 15 and 50 m it is shown 5 to 8 % too near.

What 8 bits cost: scores change by 0.02 (rms), those of very large objects by 0.1 to 0.2 (measured on the few cells that say "sure" in
the coarsest map). The network with floats does not have this weakness; an NPU or GPU that is fast enough runs that one.

## Slow phones

A phone without a usable GPU or NPU runs `users` with 8 bits on the CPU. `yolox_nano` (floats, smaller pictures) would be quicker, but not by much: 14.2 instead
of 18.2 ms on one desktop core. It knows neither traffic lights nor directions. Which one is better on a slow phone? Twelve development drives of comma2k19
(12 minutes) on one core, with a made-up phone on which each look takes as long as in the table. Pictures that come while the phone is busy are lost.

| Vehicle ahead, seen in % of the moments of the radar | users, 60 ms | nano, 38 to 47 ms | users, 80 ms | nano, 51 ms |
|---|---|---|---|---|
| 0 to 15 m | 96.8 | 96.4 | 98.0 | 84.5 |
| 15 to 30 m | 90.8 | 85.2 | 96.0 | 84.8 |
| 30 to 50 m | 86.1 | 71.2 | 82.0 | 71.2 |
| 50 to 80 m | 72.7 | 61.5 | 71.3 | 60.7 |
| Looks per second | 7.7 | 8.7 | 6.7 | 7.9 |
| Position of the camera found within the first minute | 11 of 12 | 12 of 12 | 10 of 12 | 11 of 12 |

So `users` stays up to 60 ms in the trial. That leaves room for the network of the scene, which did not run here. If a result takes longer than
200 ms from exposure on in a drive, the next drive takes `yolox_nano`. At 100 ms per look (six of these drives) `users` still saw more between 30 and
50 m (59 instead of 45 %) but less beyond (55 instead of 65 %), and the position of the camera came after 34 instead of 24 seconds. At 200 ms it
never came, and without it there are no distances and no warnings. No drive here has a contact closer than 2.4 s, so this says nothing about
urgent warnings.

Both networks in turn (`yolox_nano` for vehicles, `users` in every third picture) would save only 15 % of the time of `users` alone and need
both in memory: not built.

## Size

The release APK with everything has 108 MB:

| Part | In the APK |
|---|---|
| LiteRT with its GPU part | 4.6 MB |
| Qualcomm, for all generations: 36.9 MB of it is `libQnnHtpPrepare.so`, which compiles networks on the phone | 41.1 MB |
| Qualcomm, for each generation (v69, v73, v75, v79, v81) | 4.9 to 5.6 MB, together 26.1 MB |
| MediaTek | 0.3 MB |
| Networks | 30.9 MB |
| All the rest of the app | 4.9 MB |

| Build | Size |
|---|---|
| All generations | 108 MB, built |
| `-Pmiles.hexagon=79`: only the Galaxy S25 and its relatives | 87 MB, calculated |
| `-Pmiles.qualcomm=false`: these phones use the GPU | 41 MB, calculated |

**Packs.** `users.tflite`, `users.int8.tflite` and `users_large.tflite` hold the same weights three times. The build stores all files of such a
family as one pack (`android/pack`): the 8-bit weights once, and 4 more bits for the files with floats. The app makes the files out of it
once after the installation, in 1 to 3 seconds per pack on a desktop core. YOLOX-s without the additions (last line) stays out of the app. The
road network (`road.tflite`) has no 8-bit file; its pack adds about 26 MB. It is loaded only while "Camera only" is on.

| | Files | Pack |
|---|---|---|
| users, users_large, 8 bits | 49.3 MB | 15.4 MB |
| scene, scene_large, 8 bits | 24.3 MB | 7.6 MB |
| facing, 8 bits | 15.4 MB | 7.9 MB |
| yolox_s, 8 bits | 27.3 MB | 13.9 MB |

The 8-bit files come back byte for byte. Float weights change by less than 1/1500 of the largest one of their channel. On real pictures that
means: YOLOX-s finds the same 218 of 218 (score 0.4 and more, edges within 0.4 pixels); the road users network the same kind in all 610 cells that
say more than 0.2, scores within 0.03; the scene network the same surface in 99.8 % of the places and distances within 0.2 to 0.3 % (rms).

**Compiled ahead or on the phone?** Both work. `name.tflite` is compiled on the phone, for every generation of the NPU; that needs
`libQnnHtpPrepare.so`, a third of the size above. A file `name.SM8750.tflite` beside it is used first on that chip and needs no
compilation, but costs the full size of the network again for every chip. For a store with many phones the way to a small app is
[Play for On-device AI](https://developer.android.com/google/play/on-device-ai): one AI pack per group of chips with the compiled networks and the
libraries for that generation, so that a phone only downloads its own. Then `libQnnHtpPrepare.so` is not needed. It is not
built in, because it only works for apps that come from the store.

To compile ahead (Linux; needs the QAIRT SDK 2.53.0 and the Python package `ai-edge-litert` 2.5.0):

    apply_plugin_main --cmd=apply --model=users.tflite --o=users.SM8750.tflite \
        --soc_manufacturer=Qualcomm --soc_model=SM8750 --libs=<folder with libLiteRtCompilerPlugin_Qualcomm.so>

The message must say that all operators are in one partition. YOLOX-s: 413 of 413 for SM8750.

## Licences

| Part | Licence | May be in the app? |
|---|---|---|
| Google Play Billing with Google Play services (Base, Basement, Location, Places Placereport, Tasks) | Android Software Development Kit License | Yes. It brings Google Data Transport, Firebase Encoders, Dagger, `javax.inject` and Jakarta Inject along (Apache 2.0). All are named in the app (`licences.txt`) |
| LiteRT with GPU and MediaTek parts and the connection to Qualcomm | Apache 2.0 | Yes |
| Qualcomm AI Runtime 2.53.0 (`libQnn*.so`) | Qualcomm AI Stack License | Yes, "solely in object code format and as incorporated in Your software application". **Read it before selling the app:** it can be revoked, you are liable towards Qualcomm for claims about your app, export rules apply, and Qualcomm advises against use where a system makes important decisions about people. Without it: `-Pmiles.qualcomm=false`, then these phones use the GPU. **Ask Qualcomm which text applies:** the package on Maven names another one, the "AI Model Hub License" of Qualcomm Innovation Center. The permission to pass the library on inside an app has the same words. Its list of forbidden uses is another one (it names, among others, "management and operation of critical infrastructure"), and it is not the text shown in the app |
| Google Tensor NPU | Terms of its SDK | No: passing it on needs a written permission. Pixel phones use the GPU |
| Samsung Exynos NPU | Not published for apps in this way | No. These phones use the GPU |

The app holds the notices of these libraries in `assets/notices`. Those of LiteRT are one list for all systems. It names parts under the MPL 2.0
(Eigen) and prints the GPL 2 for "Google Runtime Environment" and for a build script of LLVM. The Android libraries need nothing but libraries of Android
itself, and we found no trace of these two in them, but we did not build them. Have this confirmed before selling the app.

## Measure this phone

Settings → "Chips of this phone" → "Measure this phone" runs every network on every chip for 20 seconds each, about
15 minutes in all; how long a chip needs to compile decides. Then all networks of a drive work at the same time for 20 seconds, as often as a drive with 15 pictures per second needs them:
road users 22, directions 120 and scene 5 times per second (and the road network 5 times on the CPU, if it is built in). These lines show whether they
disturb each other. If one needs more than 1.5 times its time alone, look at the scene less often.
The result is text to copy or share. It is meant to find a fault from a distance:

- phone, Android version with security patch, chip, warmth
- the folder of the libraries with their sizes, which maker was recognised, and for every library of the app and of the phone whether it loads, with the
  message of the system if not. Versions of the interface of LiteRT, of Qualcomm's runtime and of the graphics driver
- what earlier drives have found out, for example that a chip crashed or hung
- for each network the warmth before and after, and one line per chip: the time (median when warm), the first pass, the start with
  compilation, the difference to the CPU (1 = limit), the start again from the compiled file, and the memory this process and the whole phone needed
  for it; or why the chip is not used
- the messages of runtime and drivers, by network and chip: the first ten and the last ten

It holds no position, no name, no serial number and nothing about drives.

    Libraries and drivers
      chip: maker "QTI", model "SM8750", hardware "qcom", ...

    users.tflite (30.0 °C, 0 -> 33.5 °C, 0)
      CPU      38.25 ms, first 41.00, start 80.00, difference 0.00
      NPU      4.13 ms, first 5.00, start 9000, difference 0.40, start again 85.50, memory 120 MB, whole phone 310 MB <- in use
      GPU      not used: gives another answer than the CPU (...)

    All at once, as during a drive
      users        NPU       4.60 ms, 22.0 /s

(An example, not a measurement.) During a drive, "Show measurements" lists for each network the chip, milliseconds and passes per
second in the camera view.

| Reason in the report | Meaning |
|---|---|
| `prepare: error ...` | The driver is missing or cannot do the network. The messages below say more |
| `runs only in part on this chip` | An operator is unknown to the driver |
| `gives another answer than the CPU` | Computed, but wrong. See the difference |
| `crashed` | The driver ended the process |
| `does not come back while it prepares the network` | Nothing within two minutes |
| `does not answer` | No result within five seconds (first pass) |
| `does not answer, twice during a drive` | No result within half a second, and none in the five seconds after it, in two drives |
| `another network does not come back from this chip` | Not tried: the driver was still busy with the network before. The next trial does it |
| `from its own store: ...` | Works after compiling, but not when it is opened again from the compiled file |

## A new network

See [models/convert/README.md](../models/convert/README.md). Put `name.tflite` and, if it exists, `name.int8.tflite` into
`models/bundled` and open it with `Net`. Trial, choice, report and display need no further work. `Net::open` takes the highest chip a network may use: the road
network opens with `Chip::CPU` and one thread, because it is small and keeps the other chips free. A network with a large and a small file
(`users_large.tflite`, `users.tflite`): `ModelPaths` takes the large ones if the network for road users needs less than 12 ms on its chip.
A phone that needs more than 60 ms for `users` even with 8 bits takes `yolox_nano`, which knows neither lights nor directions (see "Slow phones").
