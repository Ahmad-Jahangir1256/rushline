# Rushline

A C++17 / SFML traffic simulator. A grid city with signalised junctions, car-following physics,
and live comparison of routing algorithms (Dijkstra, A*, greedy best-first, BFS).

## Build

    sudo apt-get install libsfml-dev
    python3 tools/gen_assets.py        # only needed to regenerate assets/
    cmake -B build && cmake --build build -j
    ./build/rushline

`./build/sim_test` runs the headless simulation checks (no SFML needed).

## Controls

Click a car to follow its route, a road to close it, a junction to flip its signal.
Wheel zoom, right-drag pan, `Tab` next algorithm, `P` path mode, `W` road weights, `F1` help.
