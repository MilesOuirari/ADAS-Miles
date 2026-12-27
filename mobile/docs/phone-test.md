# Test on a real phone

The app was built without a phone. Everything in this list can only be judged on one. Do steps 1 to 3
at home, the rest with **somebody else watching the phone** while you drive.

## Install

1. Copy the APK to the phone and open it. Android asks once whether this source may install apps.
2. Needed: Android 8 or later, a 64-bit phone, about 200 MB of free space.
3. For error messages connect the phone to a computer: `adb logcat -s miles AndroidRuntime`.

## 1. At the desk, 10 minutes

| Do | Expect |
|---|---|
| Open the app, go through the welcome pages, allow everything | No crash. The 3D car moves smoothly |
| Start the **demo** | Road, cars and signs in 3D; a warning now and then, with sound |
| Change the view, turn the phone upright and sideways | The picture stays correct, nothing is cut off |
| Leave the app during the demo and come back | The demo has ended, no crash |
| Settings → colours, units, language of the phone (German, English) | Everything readable |
| Settings → "Show measurements", start a drive, view "camera" | Your room, the right way up, in both orientations. Note pictures/s, ms and level |

## 2. In the parked car, 10 minutes

| Do | Expect |
|---|---|
| Put the phone into the holder, start a drive, open the camera view | Road in the middle, bonnet only at the lower edge |
| Look at people and cars around you | Boxes on them, with sensible kinds |
| Enter a destination | Google Maps opens and guides; ours goes on in the small window |
| Switch the screen off for a minute | The notification stays, the drive goes on |
| Open the camera app, close it, come back | "Camera is off" appears, then disappears by itself |
| Let another phone play music over the car's Bluetooth | Warnings can still be heard |

## 3. First drive, 20 minutes, dry and by day

| Look at | Expect |
|---|---|
| The first kilometres | "Camera is still learning", then distances. Should take 1 to 3 minutes of straight driving |
| Speed | Within 2 km/h of a navigation app. Speedometers show more on purpose |
| Distance to a standing car | Stop behind one, estimate or measure, compare. Below 15 m it should be right within 2 m |
| Speed limits | Note every sign: read, missed or wrong |
| Warnings | Note every one: right, too late, or without a reason |

## 4. Longer drives

* **Heat:** 30 minutes in the sun with the display on. Is the picture rate still above 10 per second? Does "Phone is too hot" appear?
* **Battery:** does the phone still charge in the holder?
* **Night, rain, low sun:** does the app say that it sees less?
* **Motorway and country road,** a traffic jam, a roundabout, a tunnel.
* **Head-up display** at night: is it readable, or do you see it twice?
* **Consumption:** compare a few trips with the display of the car; then fill up twice and enter both.
* **Purchases:** only work after the products exist in the Play Console and the app comes from a test track.

## What to send back

Phone model, Android version, the notes above, the log if it crashed, and for wrong distances or
warnings the shared trip file (trip → share, without places). A trip file contains no pictures.
