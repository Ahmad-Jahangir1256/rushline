#include "sim.hpp"

#include <algorithm>
#include <cmath>
#include <chrono>
#include <limits>

namespace rl {

const char* algoName(Algo a) {
    switch (a) {
        case Algo::Dijkstra: return "Dijkstra";
        case Algo::AStar: return "A*";
        case Algo::Greedy: return "Greedy best-first";
        default: return "BFS (fewest roads)";
    }
}
const char* algoBlurb(Algo a) {
    switch (a) {
        case Algo::Dijkstra: return "Expands the cheapest-so-far node. Always optimal, explores in all directions.";
        case Algo::AStar: return "Dijkstra plus a distance-to-goal hint. Same optimal route, far fewer nodes expanded.";
        case Algo::Greedy: return "Only chases the goal by distance, ignoring cost so far. Fast but walks into jams.";
        default: return "Counts roads, not seconds. Ignores lights and congestion, so routes are often slow.";
    }
}

Light signalFor(const Edge* e) {
    const Node* n = e->to;
    if (n->stub) return Light::Green;
    if (n->phase != (e->horiz ? 0 : 1)) return Light::Red;
    switch (n->sub) {
        case Sub::Green: return Light::Green;
        case Sub::Yellow: return Light::Yellow;
        default: return Light::Red;
    }
}

Vec2 carXY(const Edge* e, float pos) {
    return {e->from->x + e->dx * pos - e->dy * LANE, e->from->y + e->dy * pos + e->dx * LANE};
}

float rushMult(float h) {
    auto g = [](float x, float m, float s) { float z = (x - m) / s; return std::exp(-z * z); };
    return 0.45f + 0.95f * g(h, 8.f, 1.5f) + 1.05f * g(h, 17.5f, 1.7f);
}

static void hslToRgb(float h, float s, float l, unsigned char& R, unsigned char& G, unsigned char& B) {
    float c = (1 - std::fabs(2 * l - 1)) * s, hp = h / 60.f;
    float x = c * (1 - std::fabs(std::fmod(hp, 2.f) - 1)), r = 0, g = 0, b = 0;
    if (hp < 1) { r = c; g = x; } else if (hp < 2) { r = x; g = c; } else if (hp < 3) { g = c; b = x; }
    else if (hp < 4) { g = x; b = c; } else if (hp < 5) { r = x; b = c; } else { r = c; b = x; }
    float m = l - c / 2;
    R = (unsigned char)((r + m) * 255); G = (unsigned char)((g + m) * 255); B = (unsigned char)((b + m) * 255);
}

/* ---------------- construction ---------------- */

World::World(int c, int r, Mode m, unsigned seed) : cols(c), rows(r), globalMode(m), rng(seed) { build(); }

void World::reset(int c, int r) { cols = c; rows = r; build(); }

Node* World::mk(float x, float y, bool stub) {
    auto n = std::make_unique<Node>();
    n->id = (int)nodes.size(); n->x = x; n->y = y; n->stub = stub;
    n->phase = rand01() < .5f ? 0 : 1; n->timer = rand01() * GREEN; n->mode = globalMode;
    nodes.push_back(std::move(n));
    return nodes.back().get();
}

void World::link(Node* a, Node* b, bool closable) {
    auto road = std::make_unique<Road>();
    road->a = a; road->b = b; road->closable = closable;
    Node* ends[2][2] = {{a, b}, {b, a}};
    for (int k = 0; k < 2; k++) {
        Node *p = ends[k][0], *q = ends[k][1];
        auto e = std::make_unique<Edge>();
        float dx = q->x - p->x, dy = q->y - p->y, len = std::hypot(dx, dy);
        e->from = p; e->to = q; e->len = len; e->dx = dx / len; e->dy = dy / len;
        e->horiz = std::fabs(dy) < 1e-6f; e->road = road.get();
        road->edges[k] = e.get(); p->out.push_back(e.get()); q->in.push_back(e.get());
        edges.push_back(std::move(e));
    }
    roads.push_back(std::move(road));
}

void World::build() {
    nodes.clear(); edges.clear(); roads.clear(); stubs.clear();
    hist.clear(); tripStats.clear(); algoStats.clear(); nextId = 1; doneT.clear(); blockedT.clear(); recentTrips.clear();
    simT = 0; hour = 6.5f; totalFinished = 0; rerouteClock = 0;

    std::vector<std::vector<Node*>> g(rows, std::vector<Node*>(cols));
    for (int r = 0; r < rows; r++) for (int c = 0; c < cols; c++) g[r][c] = mk(c * S, r * S, false);
    for (int r = 0; r < rows; r++) for (int c = 0; c < cols; c++) {
        if (c < cols - 1) link(g[r][c], g[r][c + 1], true);
        if (r < rows - 1) link(g[r][c], g[r + 1][c], true);
    }
    for (int c = 0; c < cols; c++) {
        link(mk(c * S, -STUB, true), g[0][c], false);
        link(mk(c * S, (rows - 1) * S + STUB, true), g[rows - 1][c], false);
    }
    for (int r = 0; r < rows; r++) {
        link(mk(-STUB, r * S, true), g[r][0], false);
        link(mk((cols - 1) * S + STUB, r * S, true), g[r][cols - 1], false);
    }
    for (auto& n : nodes) if (n->stub) stubs.push_back(n.get());
}

/* ---------------- routing ---------------- */

float World::timeToGreen(const Node& n, int o) const {
    auto pos = [](float v) { return std::max(0.f, v); };
    if (n.phase == o) {
        if (n.sub == Sub::Green) return 0.f;
        if (n.sub == Sub::Yellow) return pos(YELLOW - n.timer) + ALLRED + GREEN + YELLOW + ALLRED;
        return pos(ALLRED - n.timer) + GREEN + YELLOW + ALLRED;
    }
    if (n.sub == Sub::Green) return pos(GREEN - n.timer) + YELLOW + ALLRED;
    if (n.sub == Sub::Yellow) return pos(YELLOW - n.timer) + ALLRED;
    return pos(ALLRED - n.timer);
}

// Edge weight in seconds = free-flow travel time + congestion penalty + expected wait at the signal ahead.
EdgeCost World::edgeCost(const Edge* e) const {
    EdgeCost c;
    c.travel = e->len / VMAX;
    float occ = std::min(1.f, e->cars.size() * (CARL + 3) / e->len);
    c.congestion = c.travel * (2 * occ + 1.5f * (1 - e->avg));
    if (!e->to->stub) {
        int o = e->horiz ? 0 : 1;
        c.signal = 3.0f + 0.35f * std::min(timeToGreen(*e->to, o), 25.f);   // 3 s average stop + look-ahead on current phase
    }
    return c;
}

RouteResult World::findRoute(Node* start, Node* goal, Node* ban) {
    auto t0 = std::chrono::steady_clock::now();
    const size_t N = nodes.size();
    const float INF = std::numeric_limits<float>::infinity();
    std::vector<float> g(N, INF), pri(N, INF), lenAcc(N, 0.f);
    std::vector<int> hops(N, 0);
    std::vector<Edge*> prev(N, nullptr);
    std::vector<char> done(N, 0), seen(N, 0);
    auto h = [&](const Node* n) { return std::hypot(n->x - goal->x, n->y - goal->y) / VMAX; };
    auto priority = [&](const Node* n, float gv, int hp, float la) {
        switch (algo) {
            case Algo::Dijkstra: return gv;
            case Algo::AStar: return gv + h(n);
            case Algo::Greedy: return h(n);
            default: return hp * 1000.f + la * 0.01f;   // BFS: fewest roads, shorter physical length breaks ties
        }
    };
    RouteResult R;
    g[start->id] = 0; seen[start->id] = 1; pri[start->id] = priority(start, 0, 0, 0);
    for (;;) {
        int u = -1; float best = INF;
        for (size_t i = 0; i < N; i++) if (seen[i] && !done[i] && pri[i] < best) { best = pri[i]; u = (int)i; }
        if (u < 0) break;
        done[u] = 1; R.expanded++; R.explored.push_back(u);
        if (u == goal->id) break;
        for (Edge* e : nodes[u]->out) {
            if (e->road->closed) continue;
            if (u == start->id && e->to == ban) continue;
            if (e->to->stub && e->to != goal) continue;
            int v = e->to->id;
            if (done[v]) continue;
            float cost = g[u] + edgeCost(e).total();
            int hp = hops[u] + 1; float la = lenAcc[u] + e->len;
            float p = priority(e->to, cost, hp, la);
            if (!seen[v] || (algo != Algo::Greedy && p < pri[v])) {
                seen[v] = 1; g[v] = cost; hops[v] = hp; lenAcc[v] = la; pri[v] = p; prev[v] = e;
            }
        }
    }
    if (done[goal->id]) {
        for (Edge* e = prev[goal->id]; e; e = prev[e->from->id]) R.path.insert(R.path.begin(), e);
        R.cost = g[goal->id];
    }
    auto& st = algoStats[(int)algo];
    st.routes++; st.expandedSum += R.expanded; st.costSum += R.cost;
    st.usSum += std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
    return R;
}

bool World::rerouteCar(Car& c) {
    Edge* e = c.e;
    if (e->to == c.dest) return true;
    RouteResult r = findRoute(e->to, c.dest, e->from);
    if (r.path.empty()) return false;
    c.route.clear(); c.route.push_back(e);
    c.route.insert(c.route.end(), r.path.begin(), r.path.end());
    c.ri = 0; c.explored = std::move(r.explored); c.expanded = r.expanded;
    c.routeCost = r.cost; c.routeAt = simT; c.algo = algo;
    return true;
}

void World::setAlgo(Algo a) {
    algo = a;
    for (auto& e : edges) {
        auto copy = e->cars;
        for (auto& c : copy) if (!rerouteCar(*c)) e->cars.erase(std::find(e->cars.begin(), e->cars.end(), c));
    }
}

/* ---------------- signals ---------------- */

float World::pressure(const Node& n, int o) const {
    float q = 0;
    for (const Edge* e : n.in) {
        if ((e->horiz ? 0 : 1) != o) continue;
        for (auto& c : e->cars) if (e->len - c->pos < 50) q += c->v < 2.5f ? 1.f : 0.4f;
    }
    return q;
}

void World::stepSignal(Node& n, float dt) {
    n.timer += dt;
    if (n.sub == Sub::Green) {
        bool sw = false;
        if (n.mode == Mode::Fixed) sw = n.timer >= GREEN;
        else if (n.timer >= MINGREEN) {
            float qg = pressure(n, n.phase), qr = pressure(n, 1 - n.phase);
            sw = n.timer >= MAXGREEN || (qr > 0 && (qg < 0.01f || qr >= qg * 1.5f + 1));
        }
        if (sw) { n.sub = Sub::Yellow; n.timer = 0; }
    } else if (n.sub == Sub::Yellow && n.timer >= YELLOW) { n.sub = Sub::AllRed; n.timer = 0; }
    else if (n.sub == Sub::AllRed && n.timer >= ALLRED) { n.phase = 1 - n.phase; n.sub = Sub::Green; n.timer = 0; }
}

/* ---------------- vehicles ---------------- */

void World::trySpawn() {
    Node* o = stubs[rng() % stubs.size()];
    Node* d; do { d = stubs[rng() % stubs.size()]; } while (d == o);
    RouteResult r = findRoute(o, d, nullptr);
    if (r.path.empty()) return;
    Edge* e = r.path[0];
    if (!e->cars.empty() && e->cars[0]->pos - CARL < CARL + 7) { blockedT.push_back(simT); return; }
    auto c = std::make_shared<Car>();
    c->e = e; c->pos = CARL + 0.5f;
    c->v = e->cars.empty() ? 8.f : std::min(8.f, e->cars[0]->v);
    c->f = 0.85f + rand01() * 0.3f; c->route = r.path; c->ri = 0; c->dest = d; c->origin = o; c->t0 = simT;
    c->id = nextId++;
    c->type = (int)(rng() % 4);
    c->hue = rand01() * 360.f;
    // unique route colour from the golden angle, forced at least 90 degrees away from the car's own hue
    float ph = std::fmod(c->id * 137.508f + 40.f, 360.f);
    float diff = std::fabs(std::fmod(ph - c->hue + 540.f, 360.f) - 180.f);   // 0..180
    if (diff < 90.f) ph = std::fmod(ph + 180.f, 360.f);
    c->pathHue = ph;
    hslToRgb(c->hue, 0.55f + rand01() * 0.2f, 0.55f + rand01() * 0.12f, c->r, c->g, c->b);
    c->explored = std::move(r.explored); c->expanded = r.expanded; c->routeCost = r.cost; c->routeAt = simT; c->algo = algo;
    e->cars.insert(e->cars.begin(), c);
}

float World::accel(const Car& c, const Edge* e, size_t i) const {
    float gap = 1e9f, dv = 0;
    const auto& cs = e->cars;
    if (i + 1 < cs.size()) {
        const Car& l = *cs[i + 1];
        gap = l.pos - CARL - c.pos; dv = c.v - l.v;
    } else if (c.ri + 1 < c.route.size()) {
        const Edge* ne = c.route[c.ri + 1];
        float dist = e->len - STOPOFF - c.pos;
        Light s = signalFor(e);
        if (dist >= 0 && s != Light::Green) {
            float need = c.v * c.v / (2 * std::max(dist, 0.1f));
            if (need <= (s == Light::Red ? 9.f : 4.5f)) { gap = dist; dv = c.v; }
        }
        if (!ne->cars.empty()) {
            const Car& l = *ne->cars[0];
            float g2 = e->len - c.pos + l.pos - CARL;
            if (g2 < gap) { gap = g2; dv = c.v - l.v; }
        }
    }
    float v0 = VMAX * c.f;
    float a = ACC * (1 - std::pow(c.v / v0, 4.f));
    if (gap < 1e8f) {
        float sStar = S0 + std::max(0.f, c.v * HEADWAY + c.v * dv / (2 * std::sqrt(ACC * BRAKE)));
        float q = sStar / std::max(gap, 0.1f);
        a -= ACC * q * q;
    }
    return std::max(a, -9.f);
}

void World::finish(const Car& c) {
    doneT.push_back(simT); totalFinished++;
    float tt = simT - c.t0;
    auto& s = tripStats[modeLabel()]; s.n++; s.sum += tt;
    auto& as = algoStats[(int)c.algo]; as.trips++; as.tripSum += tt;
    recentTrips.push_back(tt); if (recentTrips.size() > 60) recentTrips.pop_front();
}

void World::step(float dt) {
    simT += dt; hour = std::fmod(hour + dt * HOURS_PER_SEC, 24.f);
    float rate = demand * (rush ? rushMult(hour) : 1.f) / 60.f;
    if (rand01() < rate * dt) trySpawn();
    for (auto& n : nodes) if (!n->stub) stepSignal(*n, dt);

    for (auto& e : edges)
        for (size_t i = 0; i < e->cars.size(); i++) e->cars[i]->acc = accel(*e->cars[i], e.get(), i);

    std::vector<std::shared_ptr<Car>> moves;
    for (auto& e : edges) {
        auto& cs = e->cars;
        for (int i = (int)cs.size() - 1; i >= 0; i--) {
            Car& c = *cs[i];
            c.v = std::max(0.f, c.v + c.acc * dt);
            float np = c.pos + c.v * dt;
            if (i + 1 < (int)cs.size()) {
                const Car& l = *cs[i + 1];
                float lim = l.pos - CARL - 0.3f;
                if (np > lim) { np = std::max(c.pos, lim); c.v = std::min(c.v, l.v); }
            }
            c.pos = np;
        }
        if (!cs.empty() && cs.back()->pos >= e->len) moves.push_back(cs.back());
        float k = 1 - std::exp(-dt / 4.f), t = 1;
        if (!cs.empty()) {
            float s = 0; for (auto& c : cs) s += c->v;
            t = std::min(1.f, s / cs.size() / (VMAX * .9f));
        }
        e->avg += (t - e->avg) * k;
    }
    for (auto& cp : moves) {
        Car& c = *cp; Edge* e = c.e;
        e->cars.pop_back();
        if (c.ri + 1 >= c.route.size()) { finish(c); continue; }
        Edge* ne = c.route[c.ri + 1];
        c.done.push_back(e); c.pos -= e->len; c.ri++; c.e = ne;
        auto& a = ne->cars; size_t j = 0;
        while (j < a.size() && a[j]->pos < c.pos) j++;
        a.insert(a.begin() + j, cp);
    }

    if (reroute && (rerouteClock += dt) > 4.f) {
        rerouteClock = 0;
        for (auto& e : edges) for (auto& c : e->cars) if (rand01() < 0.25f) rerouteCar(*c);
    }
    if (hist.empty() || simT - hist.back().t >= 2.f) {
        int n = 0; float s = 0;
        for (auto& e : edges) for (auto& c : e->cars) { n++; s += c->v; }
        hist.push_back({simT, n ? s / n * 3.6f : -1.f, n});
        if (hist.size() > 160) hist.pop_front();
    }
    while (!doneT.empty() && simT - doneT.front() > 60) doneT.pop_front();
    while (!blockedT.empty() && simT - blockedT.front() > 60) blockedT.pop_front();
}

/* ---------------- controls & stats ---------------- */

void World::setAllModes(Mode m) { globalMode = m; for (auto& n : nodes) n->mode = m; }

void World::toggleNodeMode(Node* n) { n->mode = n->mode == Mode::Fixed ? Mode::Adaptive : Mode::Fixed; }

void World::toggleRoad(Road* r) {
    r->closed = !r->closed;
    for (auto& e : edges) {
        auto copy = e->cars;
        for (auto& c : copy)
            if (!rerouteCar(*c)) e->cars.erase(std::find(e->cars.begin(), e->cars.end(), c));
    }
}

void World::reopenAll() { for (auto& r : roads) r->closed = false; }

int World::modeLabel() const {
    bool f = false, a = false;
    for (auto& n : nodes) if (!n->stub) (n->mode == Mode::Fixed ? f : a) = true;
    return f && a ? 2 : (a ? 1 : 0);
}

Stats World::stats() {
    Stats s; float sum = 0;
    for (auto& e : edges) for (auto& c : e->cars) { s.cars++; sum += c->v; if (c->v < 0.5f) s.stopped++; }
    s.avgKmh = s.cars ? sum / s.cars * 3.6f : 0;
    float win = std::min(60.f, std::max(simT, 15.f));
    s.thru = doneT.size() * 60.f / win;
    s.blocked = blockedT.size() * 60.f / win;
    if (!recentTrips.empty()) { float t = 0; for (float x : recentTrips) t += x; s.trip = t / recentTrips.size(); }
    return s;
}

}  // namespace rl
