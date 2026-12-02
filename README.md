# Rushline

**A C++17 / SFML traffic simulator where you can watch four routing algorithms drive the same city differently.**

![Rushline overview: a grid city with every car's route drawn in its own colour, a selected car's weighted path, and the routing panel](docs/overview.png)

Rushline simulates a grid city: signalised junctions, cars that brake and queue like real traffic, and drivers who
plan routes with a choice of **Dijkstra, A\*, greedy best-first or BFS**. Every car carries its own coloured route
from start to destination, every road shows the weight the router sees, and you can break the network by closing roads
and watch the algorithms cope.

It started as a look at the idea behind [jsimell/TrafficSimulator](https://github.com/jsimell/TrafficSimulator)
(a C++/SFML city simulator) and went in its own direction: less about modelling people and buildings, more about
**why a route is chosen**.

## Highlights

- **Car-following physics.** Cars use the Intelligent Driver Model, so you get real braking, queues and stop-and-go waves
  rather than cars sliding along rails.
- **Two signal strategies.** Fixed timing, or adaptive junctions that extend green for the busier approach. Switch the whole
  city or flip a single junction with a click.
- **One router, four algorithms.** Swap the algorithm live; every car on the road is re-planned immediately.
- **A route for every car.** Each car gets a unique route colour, always at least 90° of hue away from the car's own colour
  so the car stays visible on its path. Rings mark starts, diamonds mark destinations.
- **Visible weights.** Each road shows its cost in seconds: free-flow travel time + congestion penalty + expected wait at the
  next signal.
- **See the search.** Select a car to see the nodes its router expanded, numbered in order.
- **Break things.** Close a road and cars re-route around it. Crank demand into a rush-hour cycle and watch the jams form.
- **Navigation.** Zoom, pan, follow-a-car, and a clickable minimap coloured by congestion.
- **Day and night.** A 24-hour clock drives the demand curve and the lighting, with headlight beams after dark.

## Screenshots

| | |
|---|---|
| ![Close-up of a selected car's route with road weights](docs/route-close-up.png) | ![BFS routing a car around the edge of the city](docs/bfs-route.png) |
| **Close-up.** A selected car's route, the weight on each road, and the junctions it must cross. | **BFS.** Counting roads instead of seconds sends this car around the perimeter. |
| ![Road weights shown on every road](docs/weights.png) | ![Night view with headlights and the stats tab](docs/night.png) |
| **Weights.** The cost every router sees, coloured green to red. | **Night.** Headlights, plus the Stats tab with live speed history. |

![The Traffic tab: demand slider, rush-hour and re-routing switches, signal strategy and city size](docs/traffic-tab.png)

## The routing algorithms

All four share one graph and one edge-cost function. They differ only in *which node they expand next*:

| Algorithm | Next node chosen by | Optimal? | Behaviour in practice |
|---|---|---|---|
| **Dijkstra** | cheapest cost so far | yes | Explores outward in every direction. |
| **A\*** | cost so far + straight-line distance to goal | yes | Same routes as Dijkstra, fewer nodes expanded. |
| **Greedy best-first** | straight-line distance to goal only | no | Expands the fewest nodes but walks into jams. |
| **BFS** | fewest roads | no | Ignores lights and congestion entirely. |

The A\* heuristic is `distance / free-flow speed`, which never overestimates the real cost, so A\* stays optimal.

**Measured result.** Headless runs on a 6×4 city, 110 vehicles/min, 400 simulated seconds, same seed for each algorithm
(`./build/sim_test` reproduces this):

| Algorithm | Nodes expanded / plan | Predicted route cost | Avg finished trip |
|---|---|---|---|
| Dijkstra | 12.9 | 53.8 s | 76.8 s |
| A\* | 9.3 | 53.8 s | 76.8 s |
| Greedy best-first | 4.9 | 56.8 s | 79.0 s |
| BFS (fewest roads) | 11.8 | 64.0 s | 87.4 s |

A\* finds Dijkstra's routes while expanding about 28% fewer nodes. BFS is clearly the slowest in real trip time.
This is a single seeded run, so read it as indicative rather than a rigorous benchmark.

### The edge weight

```
weight = free-flow travel time            (length / 14 m/s)
       + congestion penalty               (scales with how full the road is and how slowly cars are moving)
       + signal wait                      (3 s average stop + 0.35 x time until this direction is green, capped)
```

Hover any road to see its weight broken down, or press `W` to label every road.

## Controls

| Input | Action |
|---|---|
| Click a **car** | Select it: bold route, numbered search nodes, details in the panel |
| Click a **road** | Close or reopen it |
| Click a **junction** | Flip that signal between Fixed and Adaptive |
| Wheel / `+` `-` | Zoom |
| Right-drag / arrow keys | Pan |
| `F` / `G` | Fit view / follow the selected car |
| `Tab` | Next routing algorithm |
| `P` | Path mode: none, selected car, all cars |
| `W` | Road weights |
| `H` / `N` | Congestion colours / minimap |
| `M` | Signal strategy for the whole city |
| `[` `]` | Demand |
| `1`-`4`, `Space` | Speed, pause |
| `T` / `R` | Rush-hour cycle / drivers re-route |
| `O` | Reopen all roads |
| `Z` `X` `C` `V` | Resize the city |
| `Backspace` | Reset city |
| `F1` | In-app key reference |
| `Esc` | Deselect, then quit |

Everything above is also available from the side panel and the control strip on the map.

## Build and run

Requires a C++17 compiler, CMake 3.16+ and SFML 2.5 or newer (developed against 2.6).

```bash
# Debian / Ubuntu
sudo apt-get install build-essential cmake libsfml-dev

# macOS
brew install sfml cmake

cmake -B build
cmake --build build -j
./build/rushline
```

The build copies `assets/` next to the executable. If SFML isn't found, CMake still builds the headless simulation and
its test.

The UI loads DejaVu fonts from the system (`fonts-dejavu-core` on Debian/Ubuntu).

### Tests

```bash
./build/sim_test
```

The test runs the simulation without a window. It fails if any car's route isn't a connected chain ending at its
destination, or if a route colour comes within 90 degrees of its car's colour. It also reports car overlaps and how
traffic copes after a road is closed, and prints the algorithm comparison above.

### Regenerating assets

All sprites and textures in `assets/` are generated by a script, so none of them are borrowed:

```bash
pip install pillow
python3 tools/gen_assets.py
```

It produces four car body types (layered: wheels, tintable body, glass and lights), trees, rooftops, seamless ground
textures, signal lamps and a road barrier.

## Project layout

```
src/sim.hpp, sim.cpp    simulation core: city graph, cars, signals, routing. No SFML dependency.
src/main.cpp            SFML front end: rendering, input, side panel, minimap.
src/sim_test.cpp        headless checks and the algorithm benchmark.
tools/gen_assets.py     procedural asset generator.
assets/                 generated sprites and textures.
docs/                   screenshots used in this README.
```

The simulation core knows nothing about SFML, which is what makes the headless test possible.

## How the simulation works

- **City.** A grid of signalised junctions with a two-way road between neighbours. Cars enter and leave through gates on
  the four edges.
- **Cars.** Intelligent Driver Model for car-following. A car's "leader" is the car ahead on its road, the car at the start
  of the next road, or an invisible stopped car at a red light.
- **Signals.** Each junction alternates between horizontal and vertical phases with yellow and all-red clearance.
  *Fixed* switches on a timer; *Adaptive* switches early when the red side has more queued cars than the green side.
- **Re-routing.** Every few seconds a random quarter of cars re-plan using current road weights. Closing a road re-plans
  everyone immediately.

## Known limitations

- Left-turning cars don't yield to oncoming traffic, so conflicting turns can briefly overlap at a junction.
- Cars never change lanes or overtake.
- Closing roads can cut off part of the grid; cars that no longer have any route are removed.
- The algorithm comparison in this README is one seeded configuration, not a statistical study.

## Credits

Idea inspired by [jsimell/TrafficSimulator](https://github.com/jsimell/TrafficSimulator). Rushline shares no code with it.
