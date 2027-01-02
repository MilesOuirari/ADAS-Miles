# Test on a real phone

The app was built without a phone. Everything in this list can only be judged on one. Do steps 1 to 3
at home, the rest with **somebody else watching the phone** while you drive.

## Install

1. Copy the APK to the phone and open it. Android asks once whether this source may install apps.
2. Needed: Android 8 or later, a 64-bit phone, about 500 MB of free space.
3. For error messages connect the phone to a computer: `adb logcat -s miles AndroidRuntime`.

## 1. At the desk, 10 minutes

| Do | Expect |
|---|---|
| Open the app, go through the welcome pages, allow everything | No crash. The 3D car moves smoothly |
| Start the **demo** | Road and cars in 3D, the speed limit, houses, trees, junctions with traffic lights and people beside them; a warning now and then, with sound |
| In the demo, wait for a junction with traffic lights. Once as it is, once with Settings → "Save power" | The view stays smooth, at the junction too. Note where it stutters, and the level under "Show measurements" (0, 1 or 2) |
| Settings → "Surroundings" off, demo again | Only road, lanes, cars, people and signs |
| Change the view, turn the phone upright and sideways | The picture stays correct, nothing is cut off |
| Leave the app during the demo and come back | The demo has ended, no crash |
| Settings → colours, units, language of the phone (German, English) | Everything readable |
| Settings → "Chips of this phone" → "Measure this phone": no drive, phone charged more than half. Runs about 15 minutes by itself; leave the page open | No crash. **Copy the text and send it to us**: it holds times and reasons, nothing personal. See [acceleration.md](acceleration.md) |
| Start the app again after the measurement, play the demo | The 3D view stays smooth |
| Settings → "Show measurements", start a drive, view "camera" | Your room, the right way up, in both orientations. Note pictures/s, ms and level. Below, every network with its chip: on a Galaxy S25 "NPU" is expected, "CPU" means that something was refused |

## 2. In the parked car, 10 minutes

| Do | Expect |
|---|---|
| Put the phone into the holder, start a drive, open the camera view | Road in the middle, bonnet only at the lower edge |
| Look at people and cars around you | Boxes on them. An arrow on the road shows where each one faces. Solid = sure, dashed and pale = not sure. Note solid arrows that point the wrong way |
| Look at a traffic light | A frame around it and a point in its colour. Note wrong colours |
| Enter a destination | Google Maps opens and guides; ours goes on in the small window |
| Switch the screen off for a minute | The notification stays, the drive goes on |
| Open the camera app, close it, come back | "Camera is off" appears, then disappears by itself. Meanwhile the notification says that there are no warnings |
| Cover the lens for ten seconds | The notification says that the camera sees nothing |
| Let another phone play music over the car's Bluetooth | Warnings can still be heard |
| Connect the phone to the car and let the car play its **radio**; start the demo. Once with Bluetooth, once with USB or AUX, once with Android Auto if the car has it | Every warning is heard, because it also comes from the phone itself. Note whether it is loud enough, and how often it is heard twice |
| Turn the phone's volume down to nothing, start a drive | "Sound is too low" appears. The volume keys change the volume of the warnings |
| The same with the demo | "Brake!" is heard all the same, as loud as the alarm clock is set; the other warnings are not |
| Leave the drive running with the engine off and the charger unplugged | After five minutes "Waiting" on the screen and in the notification, without a tone, and the camera is off. Half a minute later the display is dim; a touch makes it bright |
| Then drive a few metres. Once with the app on the screen, once with the screen off for a while | Within about five seconds the notification says again that warnings are on, and the camera view shows the road |
| The same, but take the phone out and walk around with it before you drive on. Once put it back into the holder, once keep it in the pocket | Back in the holder everything goes on. In the pocket a tone and "Drive ended" come at about 25 km/h |
| Leave it waiting for 40 more minutes, note the battery before and after | A tone and "Drive ended", 45 minutes after the car stopped. A tap on it starts the next drive |
| Settings → choose the car's Bluetooth, start a drive, switch the car off. Leave the phone in its holder for two minutes | The drive goes on, the camera view still shows the street |
| Then take the phone and walk away from the car | About half a minute later the drive has ended, without a tone |
| Drive, then on a computer `adb shell am crash com.adasmiles.app` | Warnings are on again within some seconds, and the notification says so. Crash it again within two minutes: "Warnings are off", one tap goes on. Both parts are in the list of trips |

## 3. First drive, 20 minutes, dry and by day

| Look at | Expect |
|---|---|
| The very first drive | "Camera is still learning", then distances. Should take 15 seconds to a minute of driving at more than 30 km/h |
| End the drive at a stop, start the next one without touching the phone | Distances within about five seconds of driving at more than 30 km/h. Note it when it takes longer: night, rain, a road without lines? |
| The same, but turn the phone in its holder a little before, once by about a finger's width, once much more | "Camera is still learning" again, for up to a minute. **No warning without a reason** in that time |
| Speed | Within 2 km/h of a navigation app. Speedometers show more on purpose |
| Distance to a standing car | Stop behind one, estimate or measure, compare. Below 15 m it should be right within 2 m |
| Speed limits | Note every sign: read, missed or wrong |
| Streets, 3D view | Which junctions, side roads, lights, houses, trees and lamps appear, which are missing or stand in the wrong place? Do they stand still while you pass? |
| Our own traffic light in the sun | It stands out from the others, and its colour can be read at a glance |
| Warnings | Note every one: right, too late, or without a reason |

## 4. Camera only

Shows how good the vision is without any help. Settings → "Camera only", or the button in the camera view during a drive. Speed,
turns, distances and warnings then come from the camera; GPS and motion sensors only note the way on the map and notice a parked car.
**Do not rely on the warnings in this mode**, and let somebody else watch the phone.

| Do | Expect |
|---|---|
| Make one normal drive first | The height of the phone above the road is measured with the sensors. Without that the speed can be wrong by more |
| Switch it on, drive | "Camera · GPS 52" at the top: the large number is the speed of the camera, the small one that of GPS. Note both at 30, 50, 100 |
| Stop at a light | 0 within about a second, and it stays 0 while others pass |
| A dark road, rain, a tunnel, a bend | Note where the two numbers part |
| Switch back while driving | "Camera is still learning" for some seconds, then as before |

## 5. Longer drives

* **Heat:** 30 minutes in the sun with the display on. In heat the surroundings go first: note when they do and whether warnings and distances go on. Which chip do the networks show at the end, with how many ms? Is the picture rate still above 10 per second? Does "Phone is too hot" appear?
* **Battery:** does the phone still charge in the holder?
* **Night, rain, low sun:** does the app say that it sees less?
* **Motorway and country road,** a traffic jam, a roundabout, a tunnel.
* **Traffic jam:** does the drive go on while the cars only creep, with and without a charger? After a long stop: did it go on by itself?
* **Incident video** switched on: is one saved after very hard braking (empty road, nobody behind you), and none after potholes?
* **Head-up display** at night: is it readable, or do you see it twice?
* **Consumption:** compare a few trips with the display of the car; then fill up twice and enter both.
* **Purchases:** only work after the products exist in the Play Console and the app comes from a test track.

## 6. Second phone, 15 minutes

Both phones have the app and are paired in Android's Bluetooth settings. **A** stays in the holder, **B** lies on the dashboard.
Do the first five lines at home with the demo on A.

| Do | Expect |
|---|---|
| A: Settings → Second phone → send. B: the same page → tap A | Android asks once for "Nearby devices" on each |
| Start the demo on A, compare both screens | B connects within about 10 seconds. Speed and warnings change on both at the same time, as far as the eye can tell |
| Carry B through the flat until it says "No connection", then come back | The numbers disappear about a second after the link breaks, never freeze. They return by themselves |
| Switch Bluetooth off and on again, first on B, then on A | The same |
| End the demo on A, start it again | "Drive ended", then the new demo appears |
| Play music from A over the car's Bluetooth while B is connected | Music without gaps, B without "No connection" |
| B in the windscreen, by day and at night | Speed and warnings can be read at a glance, nothing dazzles |
| One hour with both | A is not hotter than without B. Note the battery of B |

## 7. Accident help, 10 minutes, at home

Nothing here calls anybody by itself, but the phone app opens with real emergency numbers: **do not press call.**

| Do | Expect |
|---|---|
| Home → "Accident help" → start, outside or at a window | The address appears within about half a minute, with coordinates below it |
| Tap "Call 112", then come back | The phone app shows 112 and does not call. The report is where you left it |
| Take three photos: upright, sideways, and one cancelled | Two photos, both the right way up |
| Settings of Android → developer options → "Don't keep activities" on, take a photo | It arrives all the same. Switch the option off again |
| Take the camera permission away, tap "Take a photo" | Android asks for it, then the camera opens at the next tap |
| Type a few words, close the app from the list of recent apps, open it again | "Continue the report", every word is there |
| Create the PDF with ten or more photos and send it to yourself | Ready after a few seconds, readable, photos upright. Note the size of the file |
| Aeroplane mode, all permissions away, start again | Everything works; only position and address stay empty |

## What to send back

Phone model, Android version, the notes above, the log if it crashed, and for wrong distances or
warnings the shared trip file (trip → share, without places). A trip file contains no pictures.
