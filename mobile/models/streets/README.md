# Street pictures for the training of `scene` and `users`

Scripts that make a small copy of two public data sets on your own machine. **No picture and no label is in this repository,
and none may be put here.**

| Data | What we take | Licence |
|---|---|---|
| [A2D2](https://www.a2d2.audi), Audi Autonomous Driving Dataset, Audi AG 2020 | Front camera, surface labels, 3D boxes and lidar of 18 drives by day in southern Germany | [CC BY-ND 4.0](https://creativecommons.org/licenses/by-nd/4.0/): has to be named; changed copies (also reduced pictures) stay on the machine where they were made |
| [comma10k](https://github.com/commaai/comma10k), comma.ai | 3500 pictures from the USA, one in five at dusk or night, labels with five classes | [MIT](https://github.com/commaai/comma10k/blob/master/LICENSE) |

    python -I fetch_a2d2.py DATA/a2d2 --fine DATA/fine            # about 6 GB on disk, 70 GB of traffic, some hours
    python -I fetch_comma10k.py DATA/comma10k                     # 0.6 GB
    python lights.py find DATA/a2d2 DATA/fine DATA/lights.json    # traffic lights, then `sheet` and `set`, see lights.py

`a2d2_places.json` says at which byte of the two archives (52 and 177 GB) every drive begins, so only the needed parts are loaded.

**Never used for training or decisions**: 20181204_154421, 20181108_123750 and the later half of 20180925_135056. They lie in
`a2d2/exam`. Drives held back from the training to measure during the work: 20180810_142822 (city by day) and 20181204_170238
(country roads in dull, wet weather).

## What the labels mean here

| A2D2 | Surface |
|---|---|
| RD normal street, Drivable cobblestone, Speed bumper | ROAD |
| RD restricted area (hatched) | ROAD or MARKING, both are right |
| Solid line, Dashed line, Painted driv. instr. | MARKING |
| Zebra crossing | CROSSING |
| Sidewalk, Curbstone, Non-drivable street | SIDEWALK |
| Parking area, Slow drive area | PARKING |
| Nature object | GREEN if the nearest lidar point is less than half a metre above the road, TREE if higher; without a point both are right |
| Buildings | BUILDING |
| Road blocks (guard rails), Grid structure (fences), Traffic guide obj. | BARRIER; high grids are pylons of power lines and count as OTHER |
| Poles, Sidebars (white posts beside the road) | POLE |
| Traffic signal; Signal corpus next to one | TRAFFIC_LIGHT |
| Signal corpus elsewhere: heads of street lamps | LAMP |
| Traffic sign, Irrelevant signs, Electronic traffic | SIGN |
| All vehicles, people, animals | MOVING |
| Sky | SKY |
| Everything else | OTHER |

comma10k does not tell pavement, grass and houses apart. Its class "undrivable" only teaches the network that this is no road.

A2D2 marks where traffic lights are, not what they show. `lights.py` guesses the colour from the glow in the upper, middle and
lower third; arrows were set by eye, light by light. What is not clear stays "unknown" and does not count in the training.
Lights for pedestrians, cyclists and trams are left out.

The pictures are from summer, autumn and December, dry and wet. **There is no labelled night drive with street lamps among
them** (the recording times in the names are not local times), and no snow.
