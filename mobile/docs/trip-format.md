# Trip file

One file per drive, written while driving by `TripWriter`, played by `TripReader`
(`core/include/miles/trip.hpp`, code in `core/src/drive/trip_*`). It holds the states shown to the
driver ten times per second and the averaged sensor values, never pictures. In 18 recorded drives of
one minute, with the street around, it needed 1.7 to 5.4 MB per hour, 3.8 on average; the more road
users, the more. In the centre of a large city, with 16 road users at a time, it came to 6.0 MB per
hour over 100 seconds.

All numbers in headers are unsigned and little-endian.

## File header, 16 bytes

| Bytes | Content |
|---|---|
| 0–7 | `MILESTRP` |
| 8–9 | Version, now 1. A reader refuses other versions |
| 10–11 | Flags. Bit 0: places and absolute time were removed |
| 12–15 | CRC-32 of bytes 0–11 |

## Chunks

The rest is a sequence of chunks. They are only appended, each with one write and `fsync`, about
every 1.5 seconds. A crash or an empty battery therefore costs less than two seconds.

| Bytes | Content |
|---|---|
| 0 | Type: `I`, `S`, `R`, `F` or `W` |
| 1–4 | Size of the content, at most 1 MiB |
| 5–8 | Time of the first state in the chunk, milliseconds since the start of the trip |
| 9–12 | Time of the last state |
| 13–16 | CRC-32 (polynomial 0xEDB88320, as in zip) of bytes 0–12 and the content |

Reading stops at the first chunk that is cut off or has a wrong checksum: the trip then ends with the
last good chunk. If a write fails, for example because the storage is full, the writer cuts the file back
to its last good end and tries again with later chunks; the missing part is played as a pause. Chunks of unknown type are skipped, so later versions can add some. Every chunk can be
decoded alone, which makes jumping quick: the reader checks all chunks once when it opens the file and
remembers where they are, then decodes only the one that is needed.

- **`I` information** comes first and exactly once: the JSON text given to `TripWriter::open()`, unchanged.
- **`S` states**: moments, then states.
- **`R` sensors** stands before the `S` chunk with the same times. Not needed for playing.
- **`F` facing**: direction and size of the road users in the `S` chunk with the same times, which follows. Left out if nothing
  is known. A damaged one costs only the directions.
- **`W` street**: what stands beside the road and the ground. Its times need not be those of an `S` chunk.

`F` and `W` came later. Files without them play as before, and an older app skips both, so the version is still 1.

Time 0 is the first state. The clock of the phone and the date are not stored, except in the
information text if the app puts them there.

### Content of `S`

1. Number of moments (1 byte), then for each: time relative to the chunk (signed, 4 bytes) and
   `AlertKind` (1 byte). A moment is the start of an alert; a rising level of the same alert is none.
2. Number of states (2 bytes, 1–1000).
3. The states as one range-coded stream (below). Per state: time step, number of road users (at most
   64), all members of `LiveState`, then the road users.

### Content of `R`

One range-coded stream with three lists; each starts with its length (10 bits).

| List | Content | Rate |
|---|---|---|
| Inertial | time, acceleration (0.02 m/s²), rotation (0.001 rad/s), mean of the samples | 20 per second |
| GPS | time and all members of `GpsFix`; latitude and longitude in 1e-7 degrees | as received |
| Pressure | time, pressure (0.01 hPa), mean | 2 per second |

### Content of `F`

One range-coded stream. For the first, third, fifth … state of the `S` chunk and every road user in its order: standard
deviation of the direction (0.1 rad; unknown is allowed), direction (0.03 rad), then whether the size is known and, if so,
place and size of the body (0.1 m). The states between take over what the one before says about the same road user.

### Content of `W`

Shots of the street: one per second, and 0.2 s after a traffic light has changed one more without the ground. A chunk holds
ten seconds, at most 60 shots, plus one that only tells where the car is when the next chunk begins.

Nothing beside the road moves, only the car does. So everything is stored in axes that lie still on the road, and each shot is compared
with the one before:

| Part | Stored as |
|---|---|
| Our car | Place (2 cm) and direction (0.0005 rad) in these axes, speed, turning |
| Ground | Cells of 0.4 m with their surface. The field moves by whole cells, so most cells are the same as before. Single cells that waver are left out. How sure they are: four levels for squares of 4 x 4 cells |
| Things (lights, lamps, houses, trees, ...) | Found again by their number. Place and size 0.1 m, direction 0.04 rad, colour and arrow of lights |
| Side roads | Mouth, direction, width |
| Edges of the road | Points (5 cm), each compared with the straight line through the two before; standard deviation, gaps |

A chunk whose axes change begins anew.

## Range-coded stream

Fields are rounded to whole steps, for example 0.05 m for the distance of a road user. The full
list with all steps is `visitState()` and `visitTrack()` in `trip_format.cpp`; the same code writes and
reads, so the order cannot differ.

- Only the difference to a prediction is stored: the value in the state before, or for steadily moving
  fields (distance, position, age) that value plus its last change.
- Road users are compared with themselves in the state before, wherever they stood in the list. A bit
  tells whether the road user is new, otherwise a number gives its place relative to the predecessor.
- A difference is coded as: zero or not, sign, number of binary digits, digits. The first three and the
  highest digit use an adaptive binary range coder with separate probabilities for every field; the
  other digits are stored as they are. First values share one common set of probabilities.
- Unknown (infinite) values have their own bit. Times to contact are stored as 1/t in steps of 0.005 1/s.
- All predictions and probabilities start again in every chunk.

The coder is the carry-propagating one known from LZMA, with 15-bit probabilities that adapt faster at
the start of a chunk (`range_coder.hpp`). A chunk is valid only if decoding uses exactly all of its bytes.

## Playing

`stateAt(t)` mixes the two states around `t`: positions, speeds and lines linearly, angles the shorter
way round, unknown values and yes/no values from the nearer state. Road users that exist in only one of
the two are moved on with their own speed and appear or disappear half way. Lane lines that jump by more
than a metre (lane change) are not mixed. In pauses of more than a second nothing is shown.

The street comes from the last shot before `t`, seen from where the car was at `t`: on a smooth curve between the two shots, with the
speeds stored in them. A shot without a next one is shown for two seconds.

## Damaged and hostile files

A trip can come from somebody else, so every byte is checked: sizes and counts have limits, times must
increase, enumerations must be in range, and at most 1 GiB is read. `tests/drive/test_trip_fuzz.cpp`
damages files in many ways and repairs the checksums afterwards, so that the decoder itself is tested.

## Sharing

`TripReader::exportCopy()` decodes the wanted part and writes a new file; nothing is copied blindly.
The copy starts at time 0 again. With `keep_places` false

- latitude, longitude, altitude, heading and GPS accuracy are removed from all states,
- `R` and `W` chunks are left out: junctions and houses are a place that somebody could find again,
- the information text is replaced by `{}`, because it holds the start time and may hold more.

What remains is how the car moved: speed, turning, gradient, lanes and road users. Whoever has a map and
a lot of time could compare the bends with real roads; the app must say this when a trip is shared.

If only a part is copied with places, the information text is unchanged and still describes the whole trip.
