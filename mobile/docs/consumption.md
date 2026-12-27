# Consumption, cost and CO2

Code: `EnergyModel`, `TripMeter`, `FuelLearning`, `Savings`, `Coach` and `CarCatalogue` in `android/trip`. The app has no
connection to the car. It estimates the use from speed, gradient and a few facts about the car, and learns the rest from
fill-ups. Everything shown is an estimate and must be called one.

## Model

Every second the force at the wheels is

    rolling  mass · g · (0.0072 + 0.00021 · v) · 1.17 · (1 + 0.005 · cold)      v in m/s; electric cars 0.0001 · v
    air      0.5 · density(temperature) · drag area · 1.045 · v²
    gradient mass · g · slope
    inertia  1.03 · mass · acceleration                                         3 % for turning parts

with `cold` = degrees below 20 °C. What the car makes of it depends on its engine.

**Petrol, LPG, diesel.** Willans line: fuel power = (load + friction) / 0.42. Load is the force times speed through the
gearbox plus 1.3 kW for accessories. Friction grows with displacement and engine speed (0.95 bar for diesel, 1.2 bar
for petrol, plus 0.1 bar per 1000/min). The engine speed follows from a typical gearing, or from the power that is
needed. If the sum is negative, the fuel is cut off. At a standstill a running engine takes 0.7 l/h with 1.0 litre and
about 1.0 l/h with 2.0 litres. It is assumed to run in 70 % of that time, because most newer cars stop it: an assumption,
not a measurement.

**Hybrid.** Mean efficiency instead of a map of the engine, because the battery separates the engine from the wheels.
Braking returns 45 %, up to 15 W per kilogram.

**Electric.** 92 % from battery to wheel, 84 % back, no recovery at walking pace, losses that grow with the power of the
motor, 0.6 kW for electronics, and heating or cooling by temperature. Use is counted at the socket, with 10 % charging loss.

**Cold start.** 0.15 kWh per litre of displacement, more in the cold, less if the car stood for only a short time.

**Temperature.** No sensor knows it. The usual one for place, day and hour is taken: 9.3 °C on average in Germany
(German Weather Service, 1991-2020), about 1 °C in January and 18 °C in July. The monthly values are rounded from
general knowledge and not checked against the original table.

**Official value.** If the driver enters the combined value from the papers, the model moves towards 1.19 times that value,
with a weight of 0.45. 1.19: cars in the EU use 19 % more than the WLTP value according to their on-board meters
([ICCT 2026](https://theicct.org/publication/real-world-co2-emission-values-vehicles-europe-jun26/), registrations of 2023).
The weight comes from 572 cars of the EPA lists: how much of a car's deviation in one test shows up in another.
Values that cannot belong to the engine, such as those of plug-in hybrids, are ignored.

## Where the constants come from

- Engine, gearbox and air: laboratory tests of cars with measured resistance, test car lists 2010 to 2024 of the
  [US Environmental Protection Agency](https://www.epa.gov/compliance-and-fuel-economy-data/data-cars-used-testing-fuel-economy) (public domain).
- Rolling resistance on real roads, idling, warm-up, hybrid and electric cars: half of the cars in the
  [Vehicle Energy Dataset](https://github.com/gsoh/VED) (Apache License 2.0): real drives in Ann Arbor, Michigan,
  November 2017 to November 2018, with speed, position and engine data once a second or slower. Heights came from the
  SRTM elevation model (public domain).

## Accuracy on real drives

The finished Kotlin code was run on drives of cars that were **not** used for fitting. Only class of weight and
displacement of these cars are known; drag area and power are typical values, as when a driver picks a car from the list.
Error = difference to the measured use of the trip, without sign.

| Unseen cars | Trips | | Bias | Median | 75 % below | 90 % below |
|---|---|---|---|---|---|---|
| Petrol, 116 cars, 17 415 km | 3163 | before learning | 0.0 % | **8.8 %** | 15.5 % | 22.6 % |
| | 3124 | factor from the other trips of the car | +1.0 % | **6.0 %** | 10.4 % | 15.8 % |
| | 1371 | `FuelLearning`, fill-up every 100 km | +1.5 % | 6.7 % | 11.8 % | 17.6 % |
| Hybrid, 46 cars, 8103 km | 2306 | before learning | -0.4 % | **12.5 %** | 21.3 % | 31.7 % |
| | 2306 | factor from the other trips | +1.4 % | **10.9 %** | 19.2 % | 30.0 % |
| | 1081 | `FuelLearning`, fill-up every 100 km | -2.1 % | 11.4 % | 20.9 % | 30.9 % |
| Electric, 5 cars, 2503 km | 639 | before learning | -15.8 % | **16.3 %** | 25.4 % | 38.0 % |
| | 639 | factor from the other trips | +0.8 % | **10.3 %** | 18.4 % | 28.5 % |
| | 511 | `FuelLearning`, fill-up every 100 km | -7.1 % | 10.2 % | 20.5 % | 32.4 % |

Per car (median of its trips, before learning): petrol 7.0 % for half of the cars and 18.2 % for nine of ten; hybrid 5.8 %
and 15.9 %; electric 14.7 % and 17.7 %. The goals were 25 % before and 12 % after learning. One trip in ten stays more than
16 % (petrol) to 30 % (hybrid) wrong even after learning: weather, wind, load, heating and tyres are not known.

The cars used for fitting give 9.9 / 6.0 % (petrol), 12.8 / 10.8 % (hybrid) and 14.0 / 10.5 % (electric), so there is
no sign that the constants only fit their own cars.

How to read these numbers:

- "Measured" is computed from air flow and fuel trims for engines, and from current and voltage of the battery for
  electric cars. There was no fuel meter. The formula published with the data ignores that no fuel flows while a car
  coasts in gear; here this is taken out. With the published formula petrol gives 8.6 % and hybrid 12.8 % before learning.
- Two constants (efficiency of the hybrid, warm-up) were corrected after a first look at the results of the unseen cars,
  in the direction the fitting cars demanded. The petrol and hybrid numbers before learning are therefore slightly less independent than those after it.
- The electric cars are three models of 2012 to 2017, partly plug-in hybrids on battery. Charging losses could not be checked.
- The cars are American: larger engines, automatic gearboxes, no engine stop, hardly any driving above 120 km/h.

To repeat it, see `android/trip/validation/prepare_ved.py` and `RealDrivesTest`.

### Diesel and LPG: not tested on real drives

No free data of real diesel drives was found. The diesel constants come from laboratory tests of 86 cars (median error 2 %
at highway speed, 6 to 9 % in the other cycles, with measured road resistance). Against consumption measured by the German
automobile club ADAC, the model for a mixed drive is clearly higher:

| ADAC Ecotest, l/100 km | Measured | Model |
|---|---|---|
| VW Golf VIII 2.0 TDI | 4.8 | 5.7 |
| Škoda Octavia IV 2.0 TDI, estate | 4.9 | 5.8 |
| Škoda Octavia III 2.0 TDI, estate | 4.5 | 6.0 |
| VW Tiguan II 2.0 TDI | 6.2 | 7.0 |
| Mercedes C 220 d (W205) | 5.2 | 6.3 |
| Mercedes E 220 d (W213) | 5.0 | 6.5 |
| BMW 320d (G20) | 5.1 | 6.1 |
| VW Golf VIII 1.5 TSI, petrol, for comparison (measured with 85 kW, model with 96 kW) | 5.6 | 7.2 |
| Toyota Yaris 1.5 Hybrid, for comparison | 4.7 | 4.8 |

The diesels lie 13 to 33 % above, half of them more than 20 %. Part of this is expected: the test is done in a laboratory and
lies about 10 % above the official value, everyday driving 19 %. The petrol Golf shows the same gap although the petrol model fits
real drives, so the gap alone does not prove an error of the diesel model. Until it is checked on real drives, diesels must
be expected to be shown up to 10 % too high before the first fill-ups. LPG uses the petrol engine with
the energy content of LPG.

## Learning from fill-ups

An interval lies between two fillings to the top. Factor = litres filled / litres expected without any factor. If the odometer
moved further than the app recorded, the missing kilometres count like the recorded ones; below 60 % recorded the interval is
not used. The mean of the logarithms is weighted by distance and age (0.8 per interval, ten at most); the model itself counts
like 100 km. From three intervals on, outliers are dropped (2.5 times the usual spread): one forgotten or half filling spoils
two intervals in opposite directions. The factor stays within 0.6 to 1.6.

## CO2

| | kg | Source |
|---|---|---|
| Petrol, litre | 2.37 | Research services of the German Bundestag, [WD 8 - 056/19](https://www.bundestag.de/resource/blob/660794/dfdee26b00e44b018b04a187f0c6843e/WD-8-056-19-pdf-data.pdf) |
| Diesel, litre | 2.65 | same |
| LPG, litre | 1.64 | Computed for equal parts of propane and butane; published values reach from 1.57 to 1.79 |
| Electricity, kWh | 0.344 | German grid 2025, estimate of the [German Environment Agency](https://www.umweltbundesamt.de/themen/co2-emissionen-pro-kilowattstunde-strom-2025-nur) |

Fuels: burning only, without production. Electricity: power stations only; with all greenhouse gases and the supply of the
fuels the agency gives 0.406.

## Trip meter

- Readings at 1 to 20 per second give the same result within 1 % (distance) and 2 % (energy); the model works in steps of a second.
- Up to 10 seconds without speed are bridged evenly. For a longer gap the straight line between both places counts, or
  without places the speeds before and after for at most five minutes. These metres lower `coverage`.
- A clock that jumps starts a new row of readings; nothing is invented for the time in between.
- Hard events need 3.5 (braking), 3.0 (starting) or 4.0 m/s² (corner) for 0.4 s and must show in the speed.
- Too close: less than one second behind another vehicle for longer than three seconds, above 30 km/h.
- Motorway: more than 80 km/h for three minutes, or at once where a sign allows 120 or more. A fast country road can be
  counted by mistake.

## Coach

A score needs 3 km, five minutes of driving, 70 % coverage and two of the four parts: distance (weight 35 %), smoothness
(25 %), limits (25 %), economy (15 %). A part without two minutes of data stays empty.

Savings are not rules of thumb: the model runs again over the same road with an earlier and softer braking, a gentler start,
120 km/h at most, or no engine during waits of more than a minute. On 3810 real drives with petrol cars of more than 3 km this would
have saved 0.5 % in the middle and 5 % or more on one trip in twenty; the economy score is scaled by that. The app only names
an amount from 0.05 per 100 km on.

## List of cars

`CarCatalogue` holds 14 types and 83 models that are common in Germany. **All values are approximate** technical facts of one
common version, rounded and collected from general knowledge, not copied from a database. Checks: mass, power, width or official value
of ten models were compared with the pages of the ADAC as far as given there and agree within about 6 %; and for all cars 1.19 times the official value lies within
0.8 to 1.25 of the model, 1.0 in the middle.

Official values until about 2018 come from the older NEDC test. They are raised by the gap between that test and real driving
in the years the model was built, 8 % in 2001 to 39 % in 2017
([ICCT 2018](https://theicct.org/publication/from-laboratory-to-road-a-2018-update/)). With one factor for all years the
older cars were up to 25 % off.
