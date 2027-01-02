# Off-road recorder: what the files mean

The off-road mode can record a drive for later training: video, motion sensors, GPS, air pressure and the result of SLAM. It starts only when
the driver touches the button, and a recording leaves the phone only when somebody shares it. It lies in `noBackupFilesDir/offroad/`, one folder
per recording, named after its start in UTC. Code: `mobile/android/drive/.../offroad/`, tests beside it.

**A recording shows faces, number plates and private ground, and `gps.csv` tells where the car was.** Treat it like that before passing it on.

| File | Columns | Content |
|---|---|---|
| `video_000.mp4`, `video_001.mp4` ... | | H.264, 8 Mbit/s, one minute each, every one can be opened alone. No sound |
| `frames.csv` | `t,exposure,readout,video,index` | One line per picture. `video` is the number in the name of the file, `index` counts its pictures from 0. `t`: middle of the exposure of the middle row. `exposure` of a row and `readout` from the first to the last row in seconds, 0 = not known |
| `accel.csv`, `gyro.csv` | `t,x,y,z` | As the sensors deliver them, 200 per second: m/s² and rad/s. x viewing direction, y right, z down; at rest the accelerometer shows (0, 0, -9.81) |
| `gps.csv` | `t,lat,lon,speed,altitude,heading,accuracy,speed_accuracy` | Degrees, m/s, metres, radians clockwise from north |
| `pressure.csv` | `t,hpa` | |
| `slam.csv` | `t,state,piece,x,y,z,qw,qx,qy,qz,vx,vy,vz,place_sigma,heading_sigma,size_sigma` | `SlamPose` of `core/include/miles/slam.hpp`, about 20 per second: place in level axes, turn from body to level, speed in body axes |
| `info.json` | | Below |

`t` is in seconds of the phone's elapsed clock (it does not stand still while the phone sleeps), the same in all files. `nan` = the phone did not
say it, `inf` = completely uncertain. A file without data has only its first line.

## Pictures

* The pictures lie in the video as the sensor delivers them. The file says how to turn them upright, and most programs do that by themselves; the
  rows that are exposed one after the other are then columns. `ffmpeg -noautorotate` leaves them as they are.
* They are not spaced evenly, so ffmpeg must not fill gaps or drop pictures. All pictures of a recording in the order of `frames.csv`:

  ```
  for v in video_*.mp4; do ffmpeg -v error -noautorotate -i $v -fps_mode passthrough -f rawvideo -pix_fmt gray -; done
  ```

* Brightness uses the full range from 0 to 255 (BT.601), and the files say so.
* A picture that the phone had to leave out has no line. After a kill the last file may hold up to about a second of pictures more than `frames.csv` lists.
* A new file begins every 60 seconds, and also when the phone is turned, after a pause, after 5 seconds without pictures, and when the video chip stumbled.

## info.json

| Entry | Meaning |
|---|---|
| `format` | 1 |
| `app`, `phone` | Version of the app, maker and model of the phone. No names |
| `rotation` | How the phone sat in its holder at the start, in degrees as Android counts them for the display |
| `start`, `startMillis`, `t0` | The start in UTC, and the same moment on the clock of the files |
| `end` | `stopped` by the driver; `longest time reached` (2 h), `largest size reached` (8 GB), `no room left` (less than 2 GB free); `the video chip does not work`, `error ...`; `killed` = the app ended in the middle and the files were completed later; `null` = nobody has looked at it since then |
| `seconds`, `t` | Recorded time without pauses, up to the time `t` |
| `videos` | Per file: size, `rotation` (clockwise degrees that turn the sensor's rows upright), `lens` in pixels of the **upright** picture, time of the first picture, number of pictures |
| `pauses` | `from`, `to`: the phone was hot and nothing was recorded |
| `lost` | `picturesBusy`: the recorder was behind. `picturesChip`: the video chip had no room or failed. `numbers`: lines of the other files |

## When the app is killed

Numbers go to the storage twice per second. Video does once per second, each time with its own list of pictures, so that an unfinished file can be
opened too. When the list of recordings is opened the next time, half lines are cut off, and the last video gets the usual complete list.

On a desktop with a made-up camera the process was killed (`kill -9`) twelve times at random moments: at most 1.05 seconds of pictures were lost, and
of every other file less than 2 seconds (`SegmentRecorderTest`). On a phone this was not tried yet. An empty battery is something else: what Android
has not written yet, possibly the last half minute, can be lost. That was not tested.

## Sharing

A recording is shared as one zip file. It is made while the other app reads it, so 8 GB need no second 8 GB. Nothing in it is packed smaller. The
app has to stay alive until the other one has read everything.
