# The 3D view

Code: `LiveView` (`core/include/miles/live_view.hpp`, `core/src/view`). It draws one `LiveState` with OpenGL ES 3: our car
and its path, lane lines, other road users, and the street with everything beside it. It decides nothing and warns of
nothing. It shows what the other parts know.

<img src="screens/street.jpg" width="60%" alt="The same view at night, by day and from above; the streets are made up">

## What is drawn from what

| In the picture | From | When it is not sure |
|---|---|---|
| Road, pavement, grass | `Surroundings::ground`, cells of 0.4 m | Paler. Never seen: empty ground with a grid |
| Edge of the road, kerb | `Surroundings::left`, `right` | Paler from 0.45 m standard deviation, gone at 1.2 m. Open at the mouths of side roads |
| Side roads, junctions | The ground itself; `RoadArm` only continues a mouth by up to 11 m where the map says little | Fades into the empty ground |
| Zebra crossings, stop lines, arrows | Cells CROSSING and MARKING that fill a rectangle | A patch that fills no rectangle is left out |
| Lane lines | `LiveState::lanes`; they win over MARKING cells beside them | Paler, then away |
| Traffic lights | `Thing` TRAFFIC_LIGHT. White rim and larger: meant for our lane | Colour not known: all lamps dark. In the dark a light that has not proven a colour yet is not shown at all |
| Street lamps, poles, signs | `Thing`, after four looks on at least six metres of way that all fit its place. None between the edges of our road: lamps on wires above it are left out | Paler. A sign is drawn as a post without a plate (`kSignPlates` in `street_art.cpp`): too many of them are none. A traffic sign that was read is shown elsewhere |
| Trees, houses, walls, guard rails | `Thing` | Paler. Nobody saw how deep a house is, so its back has no edges and ends softly. A house whose foot was hidden (confidence up to 0.45) has no edges and windows at all. The windows are a rhythm, not a real front |
| Direction of cars, cycles, people | `Track::heading` while `heading_sigma` is below 0.5 rad (0.8 once it is shown), the shortest way round | Above 1 rad: it is known how the vehicle stands, but not which end is the front. It gets a body without front and rear (`neutral.cpp`): no lamps, no windscreen, the same after half a turn. Infinite: the same body, as deep as wide. The direction of the road is never taken for its own |
| Size and place of cars | `Track::body` | Usual size of the kind, placed by its nearest point |

## Rules

- **Nothing is invented.** Without a `Surroundings` the view looks as it did before there was one.
- **What contradicts our own driving is wrong.** The ground below our car is road if road is seen ahead. A house or wall
  on the way of the next 1.5 seconds (18 m at most) is not drawn. A traffic light that we have passed goes away.
- **Nothing hides the road.** Where the road lies behind a house or tree, 90 % of it is transparent. Cars and people are
  always drawn over them. Trees above 6 m are drawn lower than they are, near trees do not lean over our lane, and one
  right beside the eye fades away.
- **Front and rear are shown only if they are known.** In the dark and on small cars the picture cannot tell them apart,
  only the movement can, and at night it must be clearer than by day. An oncoming car drawn from behind would be worse than
  one without a direction. At night nearly all oncoming and standing cars are drawn that way.
- **At night a colour needs more.** Five looks in a row that agree, within two seconds, on a light that was followed for
  one second; yellow only after green, red with yellow only after red. Green ends half a second after the last look that
  confirms it, every colour ends after four metres of way without one.
- **Night does not end between two street lamps, and a dark bonnet is no night.** What counts is how bright a fifth of
  the upper half of the picture is at least: by day that is sky or stands in the sun, at night lamps and headlights fill
  less. Below 70 of 255 it is night at once. Above 85 it becomes day, the sooner the brighter: after 5 seconds at 105,
  after one at 185, so soon after an underpass (`Night` in `letterbox.hpp`).
- **Rather no light for our lane than a wrong one.** Ours hangs above our lane or stands on its right. Where it stands is
  known to some metres only, so all lights that are seen at the same junction have a say: from the left edge of our lane to
  6.5 m on its right, and a quarter and 5 m further away than ours at most. If one of them shows another colour, none is
  marked as ours. The same if it is not sure of its colour, but looks red or green: near lights are often too bright for a
  sure look, and they are the most likely ones. Yellow does not count then, street lamps look like it. Lights left of our
  lane have no say: while those who turn left have green, we often have red. Every light keeps the colour it shows.
- **An alert comes first.** The surroundings step back while one is on. Nothing in them has an alert colour except the
  lamp of a traffic light.
- **Nothing pops.** The ground takes 0.35 s to change, things fade in and out. A map older than 2.5 s fades away.
- Car parks are not drawn: the networks cannot tell them from roads and pavements.
- A traffic light is no warning. The view does not judge whether we stop at a red one.

## Detail

| Level | Without | Limits |
|---|---|---|
| 0 (weak phones) | Reflections, smoothing of edges (MSAA), light of street lamps | 20 large things, 24 posts |
| 1 | Finest models in the reflections | 48 and 48 |
| 2 | – | 48 and 48 |

The nearest things are kept. A house has 10 triangles, a tree 309, a traffic light 40.

## What it costs

Measured on a desktop; **nothing here was measured on a phone.**

| | Street and surroundings, on top of the rest |
|---|---|
| Processor, one desktop core | 0.2 ms per picture on average, 1.7 ms in the picture in which the ground is computed anew |
| Texture | 125 kB for each change of the ground, at most 20 times per second |
| Drawn area, upright | 0.05 to 0.8 of the screen; four moments of recorded drives 0.04 to 0.5 |
| Drawn area, landscape | 0.2 to 1.0 of the screen; recorded drives 0.1 to 0.85 |
| Ground | One texture read more and a longer shader for each pixel of the ground. This is not in the drawn area above |
| Software renderer, 1080 x 2340 | Level 0: 1 to 46 % more time per picture. Level 1: 4 to 23 %. Level 2: 8 to 28 %. Uncertain by 15 %: the computer was busy |

From these numbers, about 1 to 1.5 ms per picture follow for a phone of the middle class at level 1. That is an estimate.
At level 0 there is little else to draw, so the street weighs most there. If a weak phone becomes too slow, look there
first. Both need the [test on the phone](phone-test.md).

## Pictures without a car

`view_shot` draws made-up scenes to a file. `streets.hpp` holds the streets: junctions, side roads, a village, a motorway,
a country road, and bad data (holes, flicker, wrong labels).

    view_shot --list
    view_shot town.png --scene junction --size 1080x2340 --day

The scene `faceless` shows the bodies without front and rear.

`tests/view` checks numbers (`test_street`, `test_scene`) and pixels (`test_view`; needs OpenGL ES 3, a software renderer
is enough).
