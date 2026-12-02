// Headless check of the simulation core (no SFML needed).
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <algorithm>
#include "sim.hpp"
using namespace rl;

static int overlaps(World& w) {
    int bad = 0;
    for (auto& e : w.edges)
        for (size_t i = 0; i + 1 < e->cars.size(); i++)
            if (e->cars[i + 1]->pos - CARL - e->cars[i]->pos < -0.5f) bad++;
    return bad;
}

static void run(Mode m, const char* name) {
    World w(6, 4, m, 12345);
    w.rush = false; w.demand = 110;
    int maxOverlap = 0;
    for (int i = 0; i < 20 * 600; i++) { w.step(0.05f); maxOverlap = std::max(maxOverlap, overlaps(w)); }
    Stats s = w.stats();
    std::printf("%-9s cars=%3d speed=%5.1f km/h done=%ld trip=%5.1fs stopped=%d blocked/min=%.0f overlaps=%d\n",
                name, s.cars, s.avgKmh, w.totalFinished, s.trip, s.stopped, s.blocked, maxOverlap);
    if (w.totalFinished == 0) { std::puts("FAIL: no trips finished"); std::exit(1); }
}

static void runAlgo(Algo a) {
    World w(6, 4, Mode::Adaptive, 99);
    w.rush = false; w.demand = 110; w.setAlgo(a);
    for (int i = 0; i < 20 * 400; i++) w.step(0.05f);
    const AlgoStat& s = w.algoStats[(int)a];
    // every car's route must be a connected chain ending at its destination, in a unique colour far from the car colour
    int bad = 0;
    for (auto& e : w.edges) for (auto& c : e->cars) {
        if (c->route[c->ri] != c->e || c->route.back()->to != c->dest) bad++;
        for (size_t i = c->ri; i + 1 < c->route.size(); i++) if (c->route[i]->to != c->route[i + 1]->from) bad++;
        float d = std::fabs(std::fmod(c->pathHue - c->hue + 540.f, 360.f) - 180.f);
        if (d < 89.f) bad++;
    }
    std::printf("%-20s routes=%6ld avg-expanded=%5.1f avg-cost=%5.1fs trips=%4d avg-trip=%5.1fs bad=%d\n",
                algoName(a), s.routes, (double)s.expandedSum / s.routes, s.costSum / s.routes, s.trips, s.tripSum / std::max(1, s.trips), bad);
    if (bad) { std::puts("FAIL: inconsistent route/colour"); std::exit(1); }
}

int main() {
    for (int a = 0; a < ALGO_COUNT; a++) runAlgo((Algo)a);
    run(Mode::Fixed, "fixed");
    run(Mode::Adaptive, "adaptive");
    World w(6, 4, Mode::Adaptive, 7);
    w.rush = false; w.demand = 100;
    for (int i = 0; i < 20 * 120; i++) w.step(0.05f);
    w.toggleRoad(w.roads[0].get());
    for (int i = 0; i < 20 * 120; i++) w.step(0.05f);
    std::printf("after closing a road: cars=%d done=%ld\n", w.stats().cars, w.totalFinished);
    std::puts("OK");
}
