// Rushline simulation core — pure C++17, no SFML dependency.
// Units: metres and seconds.
#pragma once
#include <deque>
#include <map>
#include <memory>
#include <random>
#include <vector>

namespace rl {

constexpr float S = 100.f, STUB = 70.f, ROADW = 11.f, LANE = 2.9f, CARL = 4.5f, CARW = 2.0f;
constexpr float VMAX = 14.f, ACC = 1.6f, BRAKE = 2.6f, S0 = 2.f, HEADWAY = 1.3f;
constexpr float GREEN = 14.f, YELLOW = 2.5f, ALLRED = 1.2f, MINGREEN = 5.f, MAXGREEN = 30.f;
constexpr float STOPOFF = ROADW / 2 + 1;
constexpr float HOURS_PER_SEC = 0.1f;  // one simulated day = 240 s

enum class Mode { Fixed = 0, Adaptive = 1 };
enum class Light { Red, Yellow, Green };
enum class Sub { Green, Yellow, AllRed };
enum class Algo { Dijkstra = 0, AStar = 1, Greedy = 2, BFS = 3 };
constexpr int ALGO_COUNT = 4;
const char* algoName(Algo a);
const char* algoBlurb(Algo a);

struct Vec2 { float x = 0, y = 0; };

struct Edge; struct Road;

struct Node {
    int id = 0;
    float x = 0, y = 0;
    bool stub = false;
    std::vector<Edge*> in, out;
    int phase = 0;           // 0: horizontal green, 1: vertical green
    Sub sub = Sub::Green;
    float timer = 0;
    Mode mode = Mode::Adaptive;
};

struct Car {
    Edge* e = nullptr;
    float pos = 0, v = 0, f = 1, acc = 0;   // pos = front bumper along edge
    std::vector<Edge*> route;
    size_t ri = 0;
    Node* dest = nullptr;
    float t0 = 0;
    unsigned char r = 200, g = 200, b = 200;
    int type = 0;            // sprite variant (0..3)
    int id = 0;
    float hue = 0, pathHue = 0;   // car body hue / its (always clearly different) route colour
    Node* origin = nullptr;
    std::vector<Edge*> done;      // edges already driven
    std::vector<int> explored;    // node ids the router expanded for the current route (in order)
    int expanded = 0;
    float routeCost = 0, routeAt = 0;   // predicted cost (s) of current route and when it was computed
    Algo algo = Algo::Dijkstra;
};

struct Edge {
    Node* from = nullptr; Node* to = nullptr;
    float len = 0, dx = 0, dy = 0;
    bool horiz = false;
    std::vector<std::shared_ptr<Car>> cars;   // ordered rear -> front
    Road* road = nullptr;
    float avg = 1;                            // smoothed speed / free-flow
};

struct Road {
    Node* a = nullptr; Node* b = nullptr;
    bool closable = false, closed = false;
    Edge* edges[2] = {nullptr, nullptr};
};

struct EdgeCost {
    float travel = 0, congestion = 0, signal = 0;
    float total() const { return travel + congestion + signal; }
};
struct RouteResult { std::vector<Edge*> path; int expanded = 0; float cost = 0; std::vector<int> explored; };
struct AlgoStat { long routes = 0, expandedSum = 0; double costSum = 0, usSum = 0; int trips = 0; double tripSum = 0; };

struct Stats { int cars = 0; float avgKmh = 0; float thru = 0; float trip = -1; int stopped = 0; float blocked = 0; };
struct TripStat { int n = 0; double sum = 0; };
struct Sample { float t, kmh; int n; };

Light signalFor(const Edge* e);
Vec2 carXY(const Edge* e, float pos);
float rushMult(float hour);

class World {
public:
    World(int cols, int rows, Mode m, unsigned seed = std::random_device{}());
    void reset(int cols, int rows);
    void step(float dt);

    void setAllModes(Mode m);
    void toggleNodeMode(Node* n);
    void toggleRoad(Road* r);
    void reopenAll();
    Stats stats();
    int modeLabel() const;   // 0 fixed, 1 adaptive, 2 mixed
    EdgeCost edgeCost(const Edge* e) const;   // the weight every router uses
    float timeToGreen(const Node& n, int orientation) const;
    bool replan(Car& c) { return rerouteCar(c); }   // recompute one car's route with the current algorithm
    void setAlgo(Algo a);                      // switches router and re-plans every car on the road

    // --- state (public for the renderer) ---
    int cols, rows;
    std::vector<std::unique_ptr<Node>> nodes;
    std::vector<std::unique_ptr<Edge>> edges;
    std::vector<std::unique_ptr<Road>> roads;
    std::vector<Node*> stubs;
    float simT = 0, hour = 6.5f;
    std::deque<Sample> hist;
    std::map<int, TripStat> tripStats;
    long totalFinished = 0;
    std::map<int, AlgoStat> algoStats;
    Algo algo = Algo::Dijkstra;

    // --- settings ---
    float demand = 70;      // vehicles / minute
    bool rush = true, reroute = true;
    Mode globalMode;

private:
    std::mt19937 rng;
    std::deque<float> doneT, blockedT;
    std::deque<float> recentTrips;
    float rerouteClock = 0;

    float rand01() { return std::uniform_real_distribution<float>(0.f, 1.f)(rng); }
    void build();
    void link(Node* a, Node* b, bool closable);
    Node* mk(float x, float y, bool stub);
    RouteResult findRoute(Node* start, Node* goal, Node* ban);
    int nextId = 1;
    bool rerouteCar(Car& c);
    void trySpawn();
    float accel(const Car& c, const Edge* e, size_t i) const;
    void stepSignal(Node& n, float dt);
    float pressure(const Node& n, int o) const;
    void finish(const Car& c);
};

}  // namespace rl
