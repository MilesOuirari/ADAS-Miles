# ADAS-Miles

A real-time autonomous driving simulator in C++17 and OpenGL 3.3. A simulated car drives itself through eight traffic scenarios: it follows, overtakes, stops for lights and pedestrians, and brakes in an emergency. The software is split into components that talk over typed, AUTOSAR-style ports.

![Eight scenarios](docs/scenarios.jpg)

## Build and run

Needs CMake 3.16+, a C++17 compiler, OpenGL 3.3, GLFW 3, GLEW and GLM.

```bash
# Debian / Ubuntu
sudo apt install cmake g++ libglfw3-dev libglew-dev libglm-dev libgl1-mesa-dev

cmake -S . -B build
cmake --build build -j
./build/adas_miles
```

It can be started from any directory. If you move the binary, set `ADAS_ASSETS` to the path of the `assets` folder.

| Key | Action | Key | Action |
|-----|--------|-----|--------|
| `1` – `8` | Pick a scenario | `Space` | Auto-cycle on/off |
| `N` / `→` | Next scenario | `R` | Restart scenario |
| `P` / `←` | Previous scenario | `C` | Camera: chase, bird's eye, driver |
| `Esc` | Quit | | |

```
--scenario N        start with scenario N (1-8) and stay on it
--seed N            random seed; the same seed gives the same traffic
--camera MODE       chase | top | driver
--size WxH          window size, default 1280x720, at least 640x480
--screenshot FILE   write one PNG and exit
--at SECONDS        simulated time of the screenshot, default 10
```

## Scenarios

| # | Name | What happens |
|---|------|--------------|
| 1 | Highway cruise | Light traffic on sweeping bends |
| 2 | City driving | Dense traffic between signalled junctions |
| 3 | Emergency brake | The car ahead brakes to a standstill, both neighbouring lanes are taken |
| 4 | Lane change | A slow truck blocks the lane |
| 5 | Traffic jam | Stop-and-go waves |
| 6 | Pedestrian crossing | People step onto zebra crossings |
| 7 | Intersection | Red light with crossing traffic |
| 8 | Highway merge | Vehicles join from an on-ramp |

## Architecture

Each component derives from `ComponentBase` and has a fixed lifecycle (created, initialised, configured, running, shut down). Components never call each other. They exchange signals through `SenderPort<T>` / `ReceiverPort<T>`, connected on a `SignalBus` that checks the types.

```
ScenarioSWC ─► EgoVehicleSWC ─► EnvironmentModelSWC ─► PlannerSWC ─► HudSWC ─► RenderingSWC
                    ▲                                      │
                    └────── ControlCommand (E2E) ──────────┘
```

| Component | Responsibility |
|-----------|----------------|
| `ScenarioSWC` | Active scenario, auto-cycle, random seed |
| `EgoVehicleSWC` | Vehicle dynamics, actuator limits, safe stop |
| `EnvironmentModelSWC` | Road, traffic, pedestrians, signals |
| `PlannerSWC` | Speed, lane changes, emergency braking |
| `HudSWC` | What the driver is told |
| `RenderingSWC` | Draws the world and the instruments |

The first five form the `Simulation` class, which contains no OpenGL. It advances in fixed steps of 1/60 s, and the renderer extrapolates between steps, so speed does not depend on the frame rate. Below 10 images per second the simulation slows down instead of skipping. The signals and their units are defined in `include/data/DataModels.hpp`.

**Coordinates.** Everything is expressed along the road: `s` is the distance driven, `d` the lateral offset, positive to the right. `RoadGeometry` maps this onto the curved road.

## How it drives

- **Following.** Speed is set by the real bumper-to-bumper gap to whatever limits it: the vehicle ahead, one cutting in, a red light, an occupied crossing or a bend.
- **Lane changes.** Only for a clear benefit, with a keep-right rule. The whole manoeuvre is checked against vehicles ahead, alongside and approaching from behind. The car signals first, and backs out if the gap closes early enough.
- **Emergency braking.** Runs independently of the comfort logic, triggered by required deceleration and time to collision. It can use the full 9 m/s².
- **Yellow lights.** The car stops if it can do so comfortably, otherwise it clears the junction.

Other vehicles use the Intelligent Driver Model for following and MOBIL for lane changes, with individual driver parameters.

## Protected control path

The control command from planner to vehicle travels in a `SafePacket` with a CRC-8 (SAE J1850) and a 4-bit sequence counter. Corrupt, repeated or out-of-sequence commands are never executed. After more than six missed cycles, about 100 ms, the vehicle brakes to a standstill without steering any further. Until it stands, all it accepts from the planner is a request to brake harder.

This follows the idea of the AUTOSAR E2E profiles. It is a demonstration, not a certified implementation.

## Tests

```bash
cd build && ctest --output-on-failure -j4
```

| Test | Covers |
|------|--------|
| `test_signal_bus`, `test_e2e`, `test_road` | Ports, protection, road geometry |
| `test_environment` | Traffic behaviour in every scenario |
| `test_planner` | Planner and vehicle in staged situations |
| `test_closed_loop` | The complete system: no contact, no red light run, limits kept, every scenario does what its name says |

`./build/test_closed_loop 50 120` runs 50 seeds of 120 s per scenario. To build only the simulation and its tests, without OpenGL, use `-DADAS_BUILD_APP=OFF`.

## Legacy version

`adas_miles_legacy` is the original monolithic program, kept for reference. Start it from the repository root. Skip it with `-DADAS_BUILD_LEGACY=OFF`.

## Third-party

[Kenney Car Kit](https://www.kenney.nl) (CC0) · [Inter](https://rsms.me/inter/) (SIL OFL 1.1, `assets/fonts/OFL.txt`) · [stb](https://github.com/nothings/stb) (public domain / MIT) · [tinyobjloader](https://github.com/tinyobjloader/tinyobjloader) (MIT)

---

*Selim Ouirari — 2026*
