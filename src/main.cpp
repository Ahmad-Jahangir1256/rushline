// Rushline — SFML front end. The simulation lives in sim.hpp / sim.cpp.
#include <SFML/Graphics.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>

#include "sim.hpp"

using namespace rl;

namespace {

constexpr float PANEL_W = 340.f;
constexpr float PI = 3.14159265f;

sf::Vector2f sv(Vec2 v) { return {v.x, v.y}; }
float clamp01(float x) { return std::max(0.f, std::min(1.f, x)); }
sf::Color rgba(int r, int g, int b, float a) { return sf::Color((sf::Uint8)r, (sf::Uint8)g, (sf::Uint8)b, (sf::Uint8)std::max(0.f, std::min(255.f, a))); }

float nightness(float h) {
    if (h >= 20.5f || h < 5.f) return 1.f;
    if (h >= 18.5f) return (h - 18.5f) / 2.f;
    if (h < 6.5f && h >= 5.f) return (6.5f - h) / 1.5f;
    return 0.f;
}

/* ---------- primitive batching helpers ---------- */
float g_tex = 0.f;   // >0: texCoords = world position * g_tex (for repeating ground textures)
sf::Vertex vtx(sf::Vector2f p, sf::Color c) { return sf::Vertex(p, c, sf::Vector2f(p.x * g_tex, p.y * g_tex)); }
void quad(sf::VertexArray& va, sf::Vector2f p0, sf::Vector2f p1, float w, sf::Color c) {
    sf::Vector2f d = p1 - p0; float l = std::hypot(d.x, d.y);
    if (l < 1e-4f) return;
    sf::Vector2f n(-d.y / l * w / 2, d.x / l * w / 2);
    va.append(vtx(p0 + n, c)); va.append(vtx(p1 + n, c));
    va.append(vtx(p1 - n, c)); va.append(vtx(p0 - n, c));
}
void dashed(sf::VertexArray& va, sf::Vector2f p0, sf::Vector2f p1, float w, sf::Color c, float dash, float gap) {
    sf::Vector2f d = p1 - p0; float l = std::hypot(d.x, d.y);
    if (l < 1e-4f) return;
    sf::Vector2f u = d / l;
    for (float t = 0; t < l; t += dash + gap) quad(va, p0 + u * t, p0 + u * std::min(t + dash, l), w, c);
}
void rect(sf::VertexArray& va, float x, float y, float w, float h, sf::Color c) {
    va.append(vtx({x, y}, c)); va.append(vtx({x + w, y}, c));
    va.append(vtx({x + w, y + h}, c)); va.append(vtx({x, y + h}, c));
}
sf::Color hsl(float h, float s, float l, float a = 255) {
    float c = (1 - std::fabs(2 * l - 1)) * s, hp = std::fmod(h, 360.f) / 60.f;
    float x = c * (1 - std::fabs(std::fmod(hp, 2.f) - 1)), r = 0, g = 0, b = 0;
    if (hp < 1) { r = c; g = x; } else if (hp < 2) { r = x; g = c; } else if (hp < 3) { g = c; b = x; }
    else if (hp < 4) { g = x; b = c; } else if (hp < 5) { r = x; b = c; } else { r = c; b = x; }
    float m = l - c / 2;
    return rgba((int)((r + m) * 255), (int)((g + m) * 255), (int)((b + m) * 255), a);
}

/* ---------- decorative city (buildings / parks) ---------- */
struct Win { float x, y, l; };
struct Bld { float x, y, w, hgt, shade, hue; int type; std::vector<Win> win; };
struct Tree { float x, y, r, k; int type; };
struct Block { bool park = false; std::vector<Bld> blds; std::vector<Tree> trees; };

std::vector<Block> makeDecor(const World& w, std::mt19937& rng) {
    auto R = [&] { return std::uniform_real_distribution<float>(0.f, 1.f)(rng); };
    std::vector<Block> out;
    for (int r = 0; r < w.rows - 1; r++) for (int c = 0; c < w.cols - 1; c++) {
        float x0 = c * S + ROADW / 2 + 3, y0 = r * S + ROADW / 2 + 3, ws = S - ROADW - 6;
        Block b;
        if (R() < 0.22f) {
            b.park = true;
            for (int i = 0; i < 16; i++) b.trees.push_back({x0 + 4 + R() * (ws - 8), y0 + 4 + R() * (ws - 8), 3 + R() * 3.2f, R(), (int)(R() * 2.999f)});
        } else {
            for (int i = 0; i < 2; i++) for (int j = 0; j < 2; j++) {
                float bw = ws / 2 - 3, pad = R() * 5, hgt = 4 + R() * 12, ww = bw - pad;
                Bld d{x0 + i * (ws / 2 + 1.5f) + pad / 2, y0 + j * (ws / 2 + 1.5f) + pad / 2, ww, hgt,
                      22 + hgt * 1.1f + R() * 4, 210 + R() * 40, (int)(R() * 3.999f), {}};
                for (int k = 0; k < 14; k++) d.win.push_back({2 + R() * (ww - 5), 2 + R() * (ww - 5), R() < .55f ? .3f + R() * .7f : 0.f});
                b.blds.push_back(std::move(d));
            }
        }
        out.push_back(std::move(b));
    }
    return out;
}

/* ---------- smooth cornering pose ---------- */
struct Pose { float x, y, ang; };
Pose carPose(const Car& c) {
    const Edge* e = c.e; float cp = c.pos - CARL / 2, T = 9.f;
    sf::Vector2f p = sv(carXY(e, cp)); float dx = e->dx, dy = e->dy;
    const Edge* ne = c.ri + 1 < c.route.size() ? c.route[c.ri + 1] : nullptr;
    const Edge* pe = c.ri > 0 ? c.route[c.ri - 1] : nullptr;
    const Edge* od = nullptr; sf::Vector2f o; float t = 0; bool first = false;
    if (ne && cp > e->len - T) { o = sv(carXY(ne, cp - e->len)); t = (cp - (e->len - T)) / (2 * T); od = ne; first = true; }
    else if (pe && cp < T) { o = sv(carXY(pe, pe->len + cp)); t = 0.5f + cp / (2 * T); od = pe; }
    if (od && (od->dx != e->dx || od->dy != e->dy)) {
        float s = t * t * (3 - 2 * t);
        const Edge *d0 = first ? e : od, *d1 = first ? od : e;
        p = first ? p + (o - p) * s : o + (p - o) * s;
        dx = d0->dx + (d1->dx - d0->dx) * s; dy = d0->dy + (d1->dy - d0->dy) * s;
    }
    return {p.x, p.y, std::atan2(dy, dx)};
}

/* ---------- picking ---------- */
struct Hover { Node* node = nullptr; Road* road = nullptr; Road* any = nullptr; Car* car = nullptr; };
Hover pick(World& w, sf::Vector2f p) {
    Hover h; float best = 3.4f;
    for (auto& e : w.edges) for (auto& c : e->cars) {
        Pose ps = carPose(*c);
        float d = std::hypot(ps.x - p.x, ps.y - p.y);
        if (d < best) { best = d; h.car = c.get(); }
    }
    if (h.car) return h;
    for (auto& n : w.nodes) if (!n->stub && std::hypot(n->x - p.x, n->y - p.y) < 13.f) { h.node = n.get(); return h; }
    for (auto& r : w.roads) {
        float dx = r->b->x - r->a->x, dy = r->b->y - r->a->y;
        float t = clamp01(((p.x - r->a->x) * dx + (p.y - r->a->y) * dy) / (dx * dx + dy * dy));
        if (std::hypot(r->a->x + dx * t - p.x, r->a->y + dy * t - p.y) < ROADW / 2 + 2) {
            h.any = r.get(); if (r->closable) h.road = r.get(); return h;
        }
    }
    return h;
}

sf::Vector2f lanePt(const Edge* e, float pos, float off) {
    Vec2 v = carXY(e, pos);
    return {v.x - e->dy * off, v.y + e->dx * off};
}

const char* compass(const Edge* e) {
    if (std::fabs(e->dx) > .5f) return e->dx > 0 ? "East" : "West";
    return e->dy > 0 ? "South" : "North";
}

std::string gateName(const World& w, const Node* n) {
    char b[24];
    if (n->x < 0) std::snprintf(b, sizeof b, "West gate %d", (int)std::lround(n->y / S) + 1);
    else if (n->x > (w.cols - 1) * S + 1) std::snprintf(b, sizeof b, "East gate %d", (int)std::lround(n->y / S) + 1);
    else if (n->y < 0) std::snprintf(b, sizeof b, "North gate %d", (int)std::lround(n->x / S) + 1);
    else std::snprintf(b, sizeof b, "South gate %d", (int)std::lround(n->x / S) + 1);
    return b;
}

std::vector<std::string> wrap(const std::string& s, size_t maxc) {
    std::vector<std::string> out; std::string line, word;
    for (size_t i = 0; i <= s.size(); i++) {
        if (i == s.size() || s[i] == ' ') {
            if (line.size() + word.size() + 1 > maxc && !line.empty()) { out.push_back(line); line.clear(); }
            line += (line.empty() ? "" : " ") + word; word.clear();
        } else word += s[i];
    }
    if (!line.empty()) out.push_back(line);
    return out;
}

struct Btn { sf::FloatRect r; std::function<void()> fn; std::function<void(float)> drag; };

struct Assets {
    sf::Texture carUnder[4], carBody[4], carOver[4], tree[3], roof[4];
    sf::Texture asphalt, grass, pavement, sigR, sigY, sigG, barrier;
    sf::Image icon;
};
bool loadTex(sf::Texture& t, const std::string& dir, const std::string& name, bool repeat = false) {
    if (!t.loadFromFile(dir + "/" + name)) return false;
    t.setSmooth(true); t.setRepeated(repeat); t.generateMipmap();
    return true;
}
bool loadAssets(Assets& a, const std::string& dir) {
    static const char* types[4] = {"sedan", "hatch", "suv", "van"};
    bool ok = true;
    for (int i = 0; i < 4; i++) {
        ok &= loadTex(a.carUnder[i], dir, std::string("car_") + types[i] + "_under.png");
        ok &= loadTex(a.carBody[i], dir, std::string("car_") + types[i] + "_body.png");
        ok &= loadTex(a.carOver[i], dir, std::string("car_") + types[i] + "_over.png");
        ok &= loadTex(a.roof[i], dir, "roof_" + std::to_string(i) + ".png");
    }
    for (int i = 0; i < 3; i++) ok &= loadTex(a.tree[i], dir, "tree_" + std::to_string(i) + ".png");
    ok &= loadTex(a.asphalt, dir, "tile_asphalt.png", true);
    ok &= loadTex(a.grass, dir, "tile_grass.png", true);
    ok &= loadTex(a.pavement, dir, "tile_pavement.png", true);
    ok &= loadTex(a.sigR, dir, "signal_red.png");
    ok &= loadTex(a.sigY, dir, "signal_yellow.png");
    ok &= loadTex(a.sigG, dir, "signal_green.png");
    ok &= loadTex(a.barrier, dir, "barrier.png");
    a.icon.loadFromFile(dir + "/icon.png");
    return ok;
}
std::string findAssetDir(const std::string& argv0) {
    std::string exeDir = ".";
    size_t slash = argv0.find_last_of("/\\");
    if (slash != std::string::npos) exeDir = argv0.substr(0, slash);
    for (const std::string& d : {exeDir + "/assets", std::string("assets"), exeDir + "/../assets", std::string("../assets")}) {
        sf::Texture probe;
        if (probe.loadFromFile(d + "/car_sedan_body.png")) return d;
    }
    return "";
}

const char* modeName(Mode m) { return m == Mode::Fixed ? "Fixed timing" : "Adaptive"; }

}  // namespace

int main(int argc, char** argv) {
    // Developer options for screenshots: --shot out.png [--sim S] [--zoom Z] [--algo 0-3] [--paths 0-2] [--weights] [--select] [--hour H] [--noheat]
    std::string shotPath; float shotSim = 120.f, shotZoom = 1.f, shotHour = -1.f;
    int shotAlgo = 0, shotPaths = 2, shotTab = 0; bool shotWeights = false, shotSelect = false, shotNoHeat = false;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        auto nextf = [&](float& v) { if (i + 1 < argc) v = (float)std::atof(argv[++i]); };
        if (a == "--shot" && i + 1 < argc) shotPath = argv[++i];
        else if (a == "--sim") nextf(shotSim);
        else if (a == "--zoom") nextf(shotZoom);
        else if (a == "--hour") nextf(shotHour);
        else if (a == "--algo" && i + 1 < argc) shotAlgo = std::atoi(argv[++i]);
        else if (a == "--paths" && i + 1 < argc) shotPaths = std::atoi(argv[++i]);
        else if (a == "--weights") shotWeights = true;
        else if (a == "--tab" && i + 1 < argc) shotTab = std::atoi(argv[++i]);
        else if (a == "--select") shotSelect = true;
        else if (a == "--noheat") shotNoHeat = true;
    }

    sf::ContextSettings cs; cs.antialiasingLevel = 8;
    sf::RenderWindow win(sf::VideoMode(1400, 860), "Rushline", sf::Style::Default, cs);
    win.setFramerateLimit(60);

    sf::Font font; bool haveFont = false;
    for (const char* p : {"/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
                          "/usr/share/fonts/TTF/DejaVuSans.ttf", "/usr/share/fonts/dejavu/DejaVuSans.ttf",
                          "/System/Library/Fonts/Helvetica.ttc", "/Library/Fonts/Arial.ttf", "C:/Windows/Fonts/arial.ttf"})
        if (font.loadFromFile(p)) { haveFont = true; break; }
    if (!haveFont) { std::fprintf(stderr, "error: no system font found (install fonts-dejavu-core)\n"); return 1; }
    sf::Font fontB, fontM, fontMB;   // bold sans for labels, mono for numbers (fall back to the regular font)
    auto loadOr = [&](sf::Font& f, const char* name) {
        for (const char* dir : {"/usr/share/fonts/truetype/dejavu/", "/usr/share/fonts/TTF/", "/usr/share/fonts/dejavu/"})
            if (f.loadFromFile(std::string(dir) + name)) return;
        f = font;
    };
    loadOr(fontB, "DejaVuSans-Bold.ttf"); loadOr(fontM, "DejaVuSansMono.ttf"); loadOr(fontMB, "DejaVuSansMono-Bold.ttf");

    Assets assets;
    std::string adir = findAssetDir(argv[0]);
    if (adir.empty() || !loadAssets(assets, adir)) {
        std::fprintf(stderr, "error: could not load the assets/ folder (run `python3 tools/gen_assets.py` first)\n");
        return 1;
    }
    if (assets.icon.getSize().x) win.setIcon(assets.icon.getSize().x, assets.icon.getSize().y, assets.icon.getPixelsPtr());

    std::mt19937 rng(std::random_device{}());
    World world(6, 4, Mode::Adaptive);
    auto decor = makeDecor(world, rng);

    float speed = 1; bool paused = false, heat = true;
    int pathMode = 2;                       // 0 off, 1 selected car only, 2 every car
    bool showW = false, showMap = true, follow = false, showHelp = false;
    int selId = 0;
    float panelScroll = 0, panelContentH = 1200;
    Hover hover; sf::Clock clock; float acc = 0;
    sf::View worldView; sf::Vector2f baseSize;
    bool dragging = false, mmDrag = false; sf::Vector2i lastMouse;
    std::vector<Btn> panelBtns, overlayBtns;
    Btn dragBtn; bool hasDrag = false; int tab = 0;

    auto vwPx = [&] { return (float)win.getSize().x - PANEL_W; };
    auto cityBounds = [&](float& x0, float& y0, float& x1, float& y1) {
        x0 = -STUB - 16; x1 = (world.cols - 1) * S + STUB + 16; y0 = -STUB - 16; y1 = (world.rows - 1) * S + STUB + 16;
    };
    auto fitView = [&] {
        float W = (float)win.getSize().x, H = (float)win.getSize().y, vw = W - PANEL_W;
        worldView.setViewport(sf::FloatRect(0.f, 0.f, vw / W, 1.f));
        float x0, y0, x1, y1; cityBounds(x0, y0, x1, y1);
        float k = std::max((x1 - x0) / vw, (y1 - y0) / H) / 0.94f;
        worldView.setSize(vw * k, H * k); baseSize = worldView.getSize();
        worldView.setCenter((x0 + x1) / 2, (y0 + y1) / 2);
    };
    auto zoomAt = [&](float f, sf::Vector2i px) {
        float nw = worldView.getSize().x * f;
        if (nw < baseSize.x * 0.05f || nw > baseSize.x * 1.3f) return;
        sf::Vector2f before = win.mapPixelToCoords(px, worldView);
        worldView.zoom(f);
        worldView.move(before - win.mapPixelToCoords(px, worldView));
    };
    auto zoomCenter = [&](float f) { zoomAt(f, sf::Vector2i((int)(vwPx() / 2), (int)(win.getSize().y / 2))); };
    auto findCar = [&](int id) -> Car* {
        if (!id) return nullptr;
        for (auto& e : world.edges) for (auto& c : e->cars) if (c->id == id) return c.get();
        return nullptr;
    };
    fitView();

    auto rebuild = [&](int c, int r) {
        c = std::max(3, std::min(9, c)); r = std::max(2, std::min(6, r));
        world.reset(c, r); decor = makeDecor(world, rng); hover = {}; selId = 0; follow = false; fitView();
    };
    auto cycleAlgo = [&](int d) { world.setAlgo((Algo)(((int)world.algo + d + ALGO_COUNT) % ALGO_COUNT)); };

    if (!shotPath.empty()) {
        world.rush = false; world.demand = 110; world.setAlgo((Algo)shotAlgo);
        world.setAlgo((Algo)shotAlgo);
        for (float t = 0; t < shotSim; t += 0.05f) world.step(0.05f);
        if (shotHour >= 0) world.hour = shotHour;
        tab = shotTab; pathMode = shotPaths; showW = shotWeights; if (shotNoHeat) heat = false;
        if (shotSelect) {
            int best = -1;
            for (auto& e : world.edges) for (auto& c : e->cars)
                if (c->v > 3.f && (int)(c->route.size() - c->ri) > best && c->pos > 20.f && (shotZoom <= 1.f || (!c->e->from->stub && !c->e->to->stub))) { best = (int)(c->route.size() - c->ri); selId = c->id; }
        }
    }
    bool shotFramed = shotPath.empty();

    sf::RectangleShape rs; sf::CircleShape circ;
    auto drawDisc = [&](float x, float y, float r, sf::Color c, sf::RenderStates st = sf::RenderStates::Default) {
        circ.setRadius(r); circ.setOrigin(r, r); circ.setPosition(x, y); circ.setFillColor(c); circ.setOutlineThickness(0); circ.setPointCount(24); win.draw(circ, st);
    };
    auto ring = [&](float x, float y, float r, float th, sf::Color c, size_t pts = 36) {
        circ.setRadius(r); circ.setOrigin(r, r); circ.setPosition(x, y); circ.setFillColor(sf::Color::Transparent);
        circ.setOutlineThickness(th); circ.setOutlineColor(c); circ.setPointCount(pts); win.draw(circ); circ.setOutlineThickness(0);
    };

    while (win.isOpen()) {
        sf::Event ev;
        while (win.pollEvent(ev)) {
            const float vw = vwPx();
            auto inMinimap = [&](int mx, int my, sf::FloatRect& mm) { return showMap && mm.contains((float)mx, (float)my); };
            // minimap rectangle (kept in sync with the drawing code below)
            float bx0, by0, bx1, by1; cityBounds(bx0, by0, bx1, by1);
            float mmW = 230, mmH = mmW * (by1 - by0) / (bx1 - bx0); if (mmH > 170) { mmW *= 170 / mmH; mmH = 170; }
            sf::FloatRect mmRect(vw - mmW - 14, 14, mmW, mmH);
            auto mmCenter = [&](int mx, int my) {
                float ms = mmW / (bx1 - bx0);
                worldView.setCenter(bx0 + (mx - mmRect.left) / ms, by0 + (my - mmRect.top) / ms);
                follow = false;
            };

            if (ev.type == sf::Event::Closed) win.close();
            else if (ev.type == sf::Event::Resized) {
                win.setView(sf::View(sf::FloatRect(0, 0, (float)ev.size.width, (float)ev.size.height))); fitView();
            } else if (ev.type == sf::Event::MouseWheelScrolled) {
                int mx = ev.mouseWheelScroll.x, my = ev.mouseWheelScroll.y;
                if (mx >= (int)vw) panelScroll = std::max(0.f, std::min(std::max(0.f, panelContentH - (float)win.getSize().y), panelScroll - ev.mouseWheelScroll.delta * 45.f));
                else zoomAt(ev.mouseWheelScroll.delta > 0 ? 0.85f : 1.f / 0.85f, {mx, my});
            } else if (ev.type == sf::Event::MouseButtonReleased) {
                dragging = false; mmDrag = false; hasDrag = false;
            } else if (ev.type == sf::Event::MouseButtonPressed || ev.type == sf::Event::MouseMoved) {
                bool moved = ev.type == sf::Event::MouseMoved;
                int mx = moved ? ev.mouseMove.x : ev.mouseButton.x, my = moved ? ev.mouseMove.y : ev.mouseButton.y;
                if (!moved && ev.mouseButton.button != sf::Mouse::Left && mx < (int)vw) { dragging = true; lastMouse = {mx, my}; follow = false; continue; }
                if (moved && dragging) {
                    float k = worldView.getSize().x / vw;
                    worldView.move(-(mx - lastMouse.x) * k, -(my - lastMouse.y) * k); lastMouse = {mx, my}; continue;
                }
                if (moved && hasDrag) { dragBtn.drag((float)(mx - vw)); continue; }
                if (moved && mmDrag) { mmCenter(mx, my); continue; }
                if (mx >= (int)vw) {                                       // side panel
                    hover = {};
                    if (!moved && ev.mouseButton.button == sf::Mouse::Left)
                        for (auto& b : panelBtns) if (b.r.contains((float)(mx - vw), (float)(my + panelScroll))) {
                            if (b.drag) { dragBtn = b; hasDrag = true; b.drag((float)(mx - vw)); } else b.fn();
                            break;
                        }
                    continue;
                }
                if (!moved && ev.mouseButton.button == sf::Mouse::Left) {   // world area
                    bool used = false;
                    for (auto& b : overlayBtns) if (b.r.contains((float)mx, (float)my)) { b.fn(); used = true; break; }
                    if (used) continue;
                    if (inMinimap(mx, my, mmRect)) { mmDrag = true; mmCenter(mx, my); continue; }
                }
                if (inMinimap(mx, my, mmRect)) { hover = {}; continue; }
                hover = pick(world, win.mapPixelToCoords({mx, my}, worldView));
                if (!moved && ev.mouseButton.button == sf::Mouse::Left) {
                    if (hover.car) selId = hover.car->id == selId ? 0 : hover.car->id;
                    else if (hover.node) world.toggleNodeMode(hover.node);
                    else if (hover.road) world.toggleRoad(hover.road);
                    else selId = 0;
                    if (!selId) follow = false;
                }
            } else if (ev.type == sf::Event::KeyPressed) {
                switch (ev.key.code) {
                    case sf::Keyboard::Escape: if (selId || showHelp) { selId = 0; showHelp = false; follow = false; } else win.close(); break;
                    case sf::Keyboard::Space: paused = !paused; break;
                    case sf::Keyboard::Num1: speed = 1; break;
                    case sf::Keyboard::Num2: speed = 2; break;
                    case sf::Keyboard::Num3: speed = 4; break;
                    case sf::Keyboard::Num4: speed = 8; break;
                    case sf::Keyboard::LBracket: world.demand = std::max(10.f, world.demand - 10); break;
                    case sf::Keyboard::RBracket: world.demand = std::min(220.f, world.demand + 10); break;
                    case sf::Keyboard::Equal: case sf::Keyboard::Add: zoomCenter(0.8f); break;
                    case sf::Keyboard::Hyphen: case sf::Keyboard::Subtract: zoomCenter(1.25f); break;
                    case sf::Keyboard::Tab: cycleAlgo(ev.key.shift ? -1 : 1); break;
                    case sf::Keyboard::P: pathMode = (pathMode + 1) % 3; break;
                    case sf::Keyboard::W: showW = !showW; break;
                    case sf::Keyboard::N: showMap = !showMap; break;
                    case sf::Keyboard::G: if (selId) follow = !follow; break;
                    case sf::Keyboard::F1: showHelp = !showHelp; break;
                    case sf::Keyboard::M: world.setAllModes(world.globalMode == Mode::Fixed ? Mode::Adaptive : Mode::Fixed); break;
                    case sf::Keyboard::R: world.reroute = !world.reroute; break;
                    case sf::Keyboard::T: world.rush = !world.rush; break;
                    case sf::Keyboard::H: heat = !heat; break;
                    case sf::Keyboard::O: world.reopenAll(); break;
                    case sf::Keyboard::F: fitView(); follow = false; break;
                    case sf::Keyboard::Backspace: rebuild(world.cols, world.rows); break;
                    case sf::Keyboard::Z: rebuild(world.cols - 1, world.rows); break;
                    case sf::Keyboard::X: rebuild(world.cols + 1, world.rows); break;
                    case sf::Keyboard::C: rebuild(world.cols, world.rows - 1); break;
                    case sf::Keyboard::V: rebuild(world.cols, world.rows + 1); break;
                    default: break;
                }
            }
        }

        float real = std::min(0.1f, clock.restart().asSeconds());
        if (!paused) { acc += real * speed; while (acc >= 0.05f) { world.step(0.05f); acc -= 0.05f; } }
        if (win.hasFocus()) {                                              // smooth keyboard pan
            sf::Vector2f d(0, 0); float k = worldView.getSize().x * real * 0.8f;
            if (sf::Keyboard::isKeyPressed(sf::Keyboard::Left)) d.x -= k;
            if (sf::Keyboard::isKeyPressed(sf::Keyboard::Right)) d.x += k;
            if (sf::Keyboard::isKeyPressed(sf::Keyboard::Up)) d.y -= k;
            if (sf::Keyboard::isKeyPressed(sf::Keyboard::Down)) d.y += k;
            if (d.x != 0 || d.y != 0) { worldView.move(d); follow = false; }
        }
        {   // re-pick every frame: hovered cars can finish their trip (and be destroyed) between mouse moves
            sf::Vector2i m = sf::Mouse::getPosition(win);
            if (shotPath.empty() && win.hasFocus() && !dragging && m.x >= 0 && m.y >= 0 && m.x < (int)vwPx() && m.y < (int)win.getSize().y)
                hover = pick(world, win.mapPixelToCoords(m, worldView));
            else hover = {};
        }
        Car* selCar = findCar(selId);
        if (selId && !selCar) { selId = 0; follow = false; }              // the car reached its destination
        if (follow && selCar) { Pose ps = carPose(*selCar); worldView.setCenter(ps.x, ps.y); }

        if (!shotFramed) {
            shotFramed = true; fitView();
            if (shotZoom > 1.f) {
                worldView.zoom(1.f / shotZoom);
                if (selCar) { Pose ps = carPose(*selCar); worldView.setCenter(ps.x, ps.y); }
                else { const Node* mid = world.nodes[(world.rows / 2) * world.cols + world.cols / 2].get(); worldView.setCenter(mid->x + 20, mid->y + 10); }
            }
        }

        /* ================= render: world ================= */
        const float nf = nightness(world.hour);
        const float W = (float)win.getSize().x, H = (float)win.getSize().y, VW = W - PANEL_W;
        const float upp = worldView.getSize().x / VW;                       // world units per screen pixel
        win.clear(nf > .5f ? sf::Color(8, 11, 20) : sf::Color(13, 17, 25));
        win.setView(worldView);

        sf::VertexArray va(sf::Quads), vaPav(sf::Quads), vaGrass(sf::Quads), shadowVa(sf::Quads), win_va(sf::Quads);
        sf::Sprite spr;
        g_tex = 12.8f;
        size_t bi = 0;
        for (int r = 0; r < world.rows - 1; r++) for (int c = 0; c < world.cols - 1; c++) {
            const Block& blk = decor[bi++];
            float bx = c * S + ROADW / 2 + 1, by = r * S + ROADW / 2 + 1, bs = S - ROADW - 2;
            rect(blk.park ? vaGrass : vaPav, bx, by, bs, bs, sf::Color::White);
            for (const Bld& b : blk.blds) {
                rect(shadowVa, b.x + b.hgt * .22f, b.y + b.hgt * .3f, b.w, b.w, rgba(0, 0, 0, 105));
                if (nf > .05f) for (size_t k = 0; k < 5 && k < b.win.size(); k++)
                    rect(win_va, b.x + 3 + (b.w - 8) * (k % 2), b.y + 3 + (b.w - 8) * ((k / 2) % 2), 2.2f, 2.2f, rgba(255, 214, 130, nf * 230));
            }
        }
        g_tex = 0;
        win.draw(vaPav, sf::RenderStates(&assets.pavement));
        win.draw(vaGrass, sf::RenderStates(&assets.grass));
        win.draw(shadowVa);
        bi = 0;
        for (int r = 0; r < world.rows - 1; r++) for (int c = 0; c < world.cols - 1; c++) {
            const Block& blk = decor[bi++];
            for (const Bld& b : blk.blds) {
                spr.setTexture(assets.roof[b.type], true); spr.setOrigin(0, 0); spr.setRotation(0);
                spr.setPosition(b.x, b.y); spr.setScale(b.w / 192.f, b.w / 192.f);
                spr.setColor(hsl(b.hue, .12f, .58f + b.hgt / 45.f)); win.draw(spr);
            }
            for (const Tree& t : blk.trees) {
                drawDisc(t.x + 1.2f, t.y + 1.6f, t.r * 1.15f, rgba(0, 0, 0, 80));
                spr.setTexture(assets.tree[t.type], true); spr.setOrigin(80, 80); spr.setRotation(t.k * 360.f);
                spr.setPosition(t.x, t.y); float k2 = t.r * 2.7f / 160.f; spr.setScale(k2, k2);
                spr.setColor(rgba(190 + (int)(t.k * 65), 205 + (int)(t.k * 50), 190 + (int)(t.k * 65), 255)); win.draw(spr);
            }
        }
        spr.setRotation(0); spr.setColor(sf::Color::White);
        win.draw(win_va);

        // roads
        va.clear();
        for (auto& r : world.roads) quad(va, {r->a->x, r->a->y}, {r->b->x, r->b->y}, ROADW + 2.4f, rgba(0, 0, 0, 90));
        win.draw(va); va.clear();
        sf::Color asphalt = nf > .5f ? sf::Color(175, 180, 200) : sf::Color::White;
        g_tex = 12.8f;
        for (auto& r : world.roads) quad(va, {r->a->x, r->a->y}, {r->b->x, r->b->y}, ROADW, asphalt);
        for (auto& n : world.nodes) if (!n->stub) rect(va, n->x - ROADW / 2, n->y - ROADW / 2, ROADW, ROADW, asphalt);
        g_tex = 0;
        win.draw(va, sf::RenderStates(&assets.asphalt)); va.clear();
        for (auto& r : world.roads) {
            const Edge* e = r->edges[0];
            float nx = -e->dy * (ROADW / 2 - .8f), ny = e->dx * (ROADW / 2 - .8f);
            float sa = r->a->stub ? 0 : ROADW / 2, sb = r->b->stub ? 0 : ROADW / 2;
            for (int k : {-1, 1})
                quad(va, {r->a->x + e->dx * sa + nx * k, r->a->y + e->dy * sa + ny * k},
                         {r->b->x - e->dx * sb + nx * k, r->b->y - e->dy * sb + ny * k}, .35f, rgba(255, 255, 255, 36));
            float ca = r->a->stub ? 0 : ROADW / 2 + 3, cb = r->b->stub ? 0 : ROADW / 2 + 3;
            dashed(va, {r->a->x + e->dx * ca, r->a->y + e->dy * ca}, {r->b->x - e->dx * cb, r->b->y - e->dy * cb}, .4f, rgba(255, 196, 60, 140), 4, 3);
        }
        for (auto& n : world.nodes) if (!n->stub) for (const Edge* e : n->in) {
            sf::Vector2f c(n->x - e->dx * (ROADW / 2 + 2.2f), n->y - e->dy * (ROADW / 2 + 2.2f));
            sf::Vector2f side(-e->dy * ROADW / 2, e->dx * ROADW / 2);
            dashed(va, c - side, c + side, .7f, rgba(255, 255, 255, 56), .8f, .8f);
            sf::Vector2f s(n->x - e->dx * (ROADW / 2 + .2f), n->y - e->dy * (ROADW / 2 + .2f));
            quad(va, s + sf::Vector2f(-e->dy, e->dx) * .3f, s + sf::Vector2f(-e->dy, e->dx) * (ROADW / 2 - .6f), .45f, rgba(255, 255, 255, 128));
        }
        win.draw(va);

        if (nf > 0) {
            sf::RectangleShape t({(world.cols - 1) * S + STUB * 2 + 80, (world.rows - 1) * S + STUB * 2 + 80});
            t.setPosition(-STUB - 40, -STUB - 40); t.setFillColor(rgba(6, 10, 38, 107 * nf)); win.draw(t);
        }

        if (heat) {
            va.clear();
            for (auto& e : world.edges) {
                if (e->cars.empty() && e->avg > .97f) continue;
                float q = clamp01((e->avg - .15f) / .65f);
                sf::Vector2f a = sv(carXY(e.get(), 0)), b = sv(carXY(e.get(), e->len));
                quad(va, a, b, 8.5f, hsl(q * 125, .9f, .55f, 26));
                quad(va, a, b, 3.4f, hsl(q * 125, .9f, .55f, 80));
            }
            win.draw(va);
        }

        for (auto& r : world.roads) if (r->closed) {
            va.clear();
            quad(va, {r->a->x, r->a->y}, {r->b->x, r->b->y}, ROADW, rgba(239, 71, 111, 70));
            dashed(va, {r->a->x, r->a->y}, {r->b->x, r->b->y}, 1.f, rgba(239, 71, 111, 230), 2, 2);
            win.draw(va);
            float mx = (r->a->x + r->b->x) / 2, my = (r->a->y + r->b->y) / 2;
            const Edge* e0 = r->edges[0];
            spr.setTexture(assets.barrier, true); spr.setOrigin(140, 28); spr.setPosition(mx, my);
            spr.setScale(13.5f / 280.f, 3.4f / 56.f); spr.setRotation(std::atan2(e0->dx, -e0->dy) * 180 / PI); spr.setColor(sf::Color::White);
            win.draw(spr); spr.setRotation(0);
        }
        if (hover.any) {
            va.clear(); quad(va, {hover.any->a->x, hover.any->a->y}, {hover.any->b->x, hover.any->b->y}, ROADW + 3, rgba(255, 184, 48, 50));
            win.draw(va);
        }

        // ---- per-car route overlay: unique colour per car, always >= 90 degrees of hue away from the car itself ----
        struct PC { const Car* c; Pose p; };
        std::vector<PC> poses;
        for (auto& e : world.edges) for (auto& c : e->cars) poses.push_back({c.get(), carPose(*c)});
        if (pathMode > 0) {
            sf::VertexArray caseVa(sf::Quads), coreVa(sf::Quads), trailVa(sf::Quads);
            std::vector<sf::Vector2f> pts;
            for (auto& pc : poses) {
                const Car& c = *pc.c; bool sel = c.id == selId;
                if (pathMode == 1 && !sel) continue;
                float off = ((c.id % 5) - 2) * 0.45f;
                float am = sel ? 1.f : (selId ? 0.28f : 0.7f);
                sf::Color col = hsl(c.pathHue, .95f, .5f, 255 * am), cas = rgba(8, 10, 16, 190 * am);
                float wCore = sel ? 1.8f : 0.95f, wCase = sel ? 3.2f : 1.8f;
                pts.clear(); pts.push_back({pc.p.x, pc.p.y});
                for (size_t i = c.ri; i < c.route.size(); i++) {
                    const Edge* re = c.route[i];
                    if (i > c.ri) pts.push_back(lanePt(re, 0, off));
                    pts.push_back(lanePt(re, re->len, off));
                }
                for (size_t k = 0; k + 1 < pts.size(); k++) { quad(caseVa, pts[k], pts[k + 1], wCase, cas); quad(coreVa, pts[k], pts[k + 1], wCore, col); }
                if (sel) {   // already-driven part, dotted
                    for (const Edge* de : c.done) dashed(trailVa, lanePt(de, 0, off), lanePt(de, de->len, off), 1.1f, hsl(c.pathHue, .95f, .5f, 150), 2.2f, 2.2f);
                    dashed(trailVa, lanePt(c.e, 0, off), pts[0], 1.1f, hsl(c.pathHue, .95f, .5f, 150), 2.2f, 2.2f);
                }
            }
            win.draw(caseVa); win.draw(trailVa); win.draw(coreVa);
            for (auto& pc : poses) {            // start ring + destination diamond
                const Car& c = *pc.c; bool sel = c.id == selId;
                if (pathMode == 1 && !sel) continue;
                float am = sel ? 1.f : (selId ? 0.35f : 0.8f);
                sf::Color col = hsl(c.pathHue, .95f, .5f, 255 * am);
                float rr = sel ? 3.4f : 2.2f;
                ring(c.origin->x, c.origin->y, rr + .5f, 1.5f, rgba(8, 10, 16, 200 * am), 24);
                ring(c.origin->x, c.origin->y, rr, 1.0f, col, 24);
                circ.setPointCount(4); circ.setRadius(rr + .6f); circ.setOrigin(rr + .6f, rr + .6f); circ.setPosition(c.dest->x, c.dest->y);
                circ.setFillColor(col); circ.setOutlineThickness(.7f); circ.setOutlineColor(rgba(255, 255, 255, 230 * am)); win.draw(circ);
                circ.setOutlineThickness(0);
            }
        }

        // ---- cars ----
        auto place = [&](const sf::Texture& tx, const PC& pc, sf::Color col, float ox = 0, float oy = 0) {
            spr.setTexture(tx, true); spr.setOrigin(90, 40);
            spr.setScale(1.22f * CARL / 180.f, 1.22f * CARW / 80.f);
            spr.setPosition(pc.p.x + ox, pc.p.y + oy); spr.setRotation(pc.p.ang * 180 / PI);
            spr.setColor(col); win.draw(spr);
        };
        for (auto& pc : poses) place(assets.carBody[pc.c->type], pc, rgba(0, 0, 0, 95), .6f, .9f);
        for (auto& pc : poses) {
            place(assets.carUnder[pc.c->type], pc, sf::Color::White);
            place(assets.carBody[pc.c->type], pc, sf::Color(pc.c->r, pc.c->g, pc.c->b));
            place(assets.carOver[pc.c->type], pc, sf::Color::White);
        }
        spr.setRotation(0); spr.setColor(sf::Color::White);
        for (auto& pc : poses) {
            const Car& c = *pc.c; bool brk = c.acc < -1.2f || c.v < .3f;
            sf::Transform t; t.translate(pc.p.x, pc.p.y); t.rotate(pc.p.ang * 180 / PI);
            sf::RenderStates st(sf::BlendAdd); st.transform = t;
            if (nf > .15f) {
                sf::VertexArray beam(sf::Triangles, 6);
                sf::Color near_ = rgba(255, 240, 190, 107 * nf), far_ = rgba(255, 240, 190, 0);
                float x0 = CARL / 2, x1 = CARL / 2 + 16;
                beam[0] = sf::Vertex({x0, -.7f}, near_); beam[1] = sf::Vertex({x1, -5.f}, far_); beam[2] = sf::Vertex({x1, 5.f}, far_);
                beam[3] = sf::Vertex({x0, -.7f}, near_); beam[4] = sf::Vertex({x1, 5.f}, far_); beam[5] = sf::Vertex({x0, .7f}, near_);
                win.draw(beam, st);
            }
            if (brk) drawDisc(-CARL / 2 - .3f, 0, 2.2f, rgba(255, 40, 70, 115), st);
        }
        if (selCar) {
            Pose ps = carPose(*selCar);
            float pulse = 0.5f + 0.5f * std::sin(world.simT * 5.f);
            ring(ps.x, ps.y, 4.6f + pulse * .8f, .7f, rgba(255, 255, 255, 235));
            ring(ps.x, ps.y, 5.6f + pulse * .8f, .4f, rgba(255, 255, 255, 110));
        }

        // ---- traffic signals ----
        for (auto& n : world.nodes) {
            if (n->stub) continue;
            if (n->mode == Mode::Adaptive) ring(n->x, n->y, ROADW / 2 + 3, .5f, rgba(255, 184, 48, 150), 40);
            if (hover.node == n.get()) ring(n->x, n->y, ROADW / 2 + 5, .8f, sf::Color::White, 40);
            for (const Edge* e : n->in) {
                Light s = signalFor(e);
                float px = n->x - e->dx * (ROADW / 2 + 1.2f) - e->dy * (ROADW / 2 + 1.1f);
                float py = n->y - e->dy * (ROADW / 2 + 1.2f) + e->dx * (ROADW / 2 + 1.1f);
                int R = s == Light::Green ? 82 : s == Light::Yellow ? 255 : 239, G = s == Light::Green ? 210 : s == Light::Yellow ? 183 : 71,
                    B = s == Light::Green ? 115 : s == Light::Yellow ? 3 : 111;
                const sf::Texture& tx = s == Light::Green ? assets.sigG : s == Light::Yellow ? assets.sigY : assets.sigR;
                spr.setTexture(tx, true); spr.setOrigin(24, 24); spr.setPosition(px, py); spr.setScale(3.4f / 48.f, 3.4f / 48.f); spr.setColor(sf::Color::White);
                win.draw(spr);
                drawDisc(px, py, 5.f, rgba(R, G, B, 70), sf::RenderStates(sf::BlendAdd));
            }
        }

        // ---- road weights (what every router sees) + the selected car's search ----
        auto wtext = [&](const std::string& s, sf::Vector2f p, unsigned px, sf::Color fg, sf::Color bg, sf::Color edge) {
            sf::Text t(s, font, px); t.setScale(upp, upp);
            sf::FloatRect b = t.getLocalBounds(); t.setOrigin(b.left + b.width / 2, b.top + b.height / 2); t.setPosition(p); t.setFillColor(fg);
            sf::RectangleShape pill({(b.width + 9) * upp, (px + 6.f) * upp});
            pill.setOrigin(pill.getSize() / 2.f); pill.setPosition(p); pill.setFillColor(bg); pill.setOutlineThickness(1.1f * upp); pill.setOutlineColor(edge);
            win.draw(pill); win.draw(t);
        };
        auto onSelRoute = [&](const Edge* e) {
            if (!selCar) return false;
            for (size_t i = selCar->ri; i < selCar->route.size(); i++) if (selCar->route[i] == e) return true;
            return false;
        };
        if (showW || selCar) {
            for (auto& r : world.roads) for (int k = 0; k < 2; k++) {
                const Edge* e = r->edges[k];
                bool onSel = onSelRoute(e);
                if (!showW && !onSel) continue;
                if (r->closed) { if (showW) wtext("X", lanePt(e, e->len * .32f, 1.9f), 10, sf::Color(255, 120, 140), rgba(30, 10, 16, 230), rgba(239, 71, 111, 255)); continue; }
                float tot = world.edgeCost(e).total(), tr = e->len / VMAX;
                float q = clamp01((tot / tr - 1.f) / 2.5f);
                sf::Color edge = onSel ? hsl(selCar->pathHue, .95f, .55f) : rgba(60, 70, 90, 255);
                wtext(std::to_string((int)std::lround(tot)), lanePt(e, e->len * .32f, 1.9f), onSel ? 12 : 10, hsl(120 * (1 - q), .85f, .68f), rgba(12, 15, 24, 235), edge);
            }
        }
        if (selCar) {          // nodes the router expanded, in order: shows how differently each algorithm searches
            const auto& ex = selCar->explored;
            for (size_t i = 0; i < ex.size(); i++) {
                const Node* n = world.nodes[ex[i]].get();
                ring(n->x, n->y, 4.6f, 1.f, rgba(255, 255, 255, 190));
                wtext(std::to_string(i + 1), {n->x, n->y - 9.f}, 10, sf::Color(255, 240, 160), rgba(12, 15, 24, 230), rgba(255, 240, 160, 200));
            }
        }

        /* ================= UI (screen space) ================= */
        // Visual system: warm charcoal + road-signal amber. Bold sans for labels, mono for every number.
        win.setView(win.getDefaultView());
        sf::Vector2i mpx = sf::Mouse::getPosition(win);
        std::vector<Btn> nOverlay, nPanel;
        const sf::Color INK(238, 234, 225), MUTE(160, 154, 143), FAINT(104, 100, 93), AMBER(255, 184, 48), SURF(33, 32, 30),
                        BASE(22, 22, 24), LINE(62, 60, 55), ONAMBER(34, 24, 6), OFFTRACK(74, 72, 67);
        enum Face { Body, Bold, Mono, MonoB };
        auto fontOf = [&](Face f) -> sf::Font& { return f == Body ? font : f == Bold ? fontB : f == Mono ? fontM : fontMB; };
        auto text = [&](const std::string& s, float x, float y, unsigned size, sf::Color col, Face f = Body) {
            sf::Text t(s, fontOf(f), size); t.setFillColor(col); t.setPosition(std::floor(x), std::floor(y)); win.draw(t);
        };
        auto textW = [&](const std::string& s, unsigned size, Face f) { sf::Text t(s, fontOf(f), size); return t.getLocalBounds().width; };
        auto textR = [&](const std::string& s, float xr, float y, unsigned size, sf::Color col, Face f = Body) { text(s, xr - textW(s, size, f), y, size, col, f); };
        auto textC = [&](const std::string& s, float cx, float y, unsigned size, sf::Color col, Face f = Body) { text(s, cx - textW(s, size, f) / 2, y, size, col, f); };
        auto fill = [&](float x, float y, float w, float h, sf::Color c) { rs.setOutlineThickness(0); rs.setPosition(x, y); rs.setSize({w, h}); rs.setFillColor(c); win.draw(rs); };
        auto frame = [&](float x, float y, float w, float h, sf::Color edge, sf::Color bg) {
            rs.setPosition(x + .5f, y + .5f); rs.setSize({w - 1, h - 1}); rs.setFillColor(bg); rs.setOutlineThickness(1); rs.setOutlineColor(edge); win.draw(rs); rs.setOutlineThickness(0);
        };
        const sf::Vector2f pm(mpx.x - VW, mpx.y + panelScroll), om((float)mpx.x, (float)mpx.y);
        auto hovered = [&](const sf::FloatRect& r, bool ov) { return r.contains(ov ? om : pm); };
        auto reg = [&](bool ov, sf::FloatRect r, std::function<void()> fn, std::function<void(float)> drag = {}) { (ov ? nOverlay : nPanel).push_back({r, fn, drag}); };

        // ---------- reusable controls ----------
        auto keycap = [&](const std::string& k, float xr, float y) {
            float w = textW(k, 10, Mono) + 10; frame(xr - w, y, w, 17, LINE, BASE); text(k, xr - w + 5, y + 2, 10, MUTE, Mono);
        };
        auto heading = [&](const std::string& t, float& y, float x, float w, const char* key = nullptr) {
            text(t, x, y, 14, INK, Bold); if (key) keycap(key, x + w, y + 1); y += 28;
        };
        auto toggle = [&](const std::string& label, bool on, std::function<void()> fn, float x, float y, float w) {
            sf::FloatRect r(x - 4, y, w + 8, 30); bool hv = hovered(r, false);
            text(label, x, y + 6, 13, hv ? INK : sf::Color(214, 210, 200));
            float sx = x + w - 34, sy = y + 6;
            fill(sx + 9, sy, 16, 18, on ? AMBER : OFFTRACK); drawDisc(sx + 9, sy + 9, 9, on ? AMBER : OFFTRACK); drawDisc(sx + 25, sy + 9, 9, on ? AMBER : OFFTRACK);
            drawDisc(on ? sx + 25 : sx + 9, sy + 9, 6.5f, on ? ONAMBER : INK);
            reg(false, r, fn);
        };
        auto segmented = [&](const std::vector<std::string>& opts, int sel, float x, float y, float w, std::function<void(int)> fn, bool ov = false) {
            float cwd = w / opts.size(); frame(x, y, w, 30, LINE, BASE);
            for (size_t i = 0; i < opts.size(); i++) {
                float cx = x + i * cwd; sf::FloatRect r(cx, y, cwd, 30); bool on = (int)i == sel, hv = hovered(r, ov);
                if (on) fill(cx + 1, y + 1, cwd - (i + 1 == opts.size() ? 2 : 1), 28, AMBER); else if (hv) fill(cx + 1, y + 1, cwd - 1, 28, SURF);
                if (i) fill(cx, y + 4, 1, 22, LINE);
                textC(opts[i], cx + cwd / 2, y + 8, 12, on ? ONAMBER : hv ? INK : MUTE, on ? Bold : Body);
                int idx = (int)i; reg(ov, r, [fn, idx] { fn(idx); });
            }
        };
        auto tbtn = [&](const std::string& label, float x, float y, float w, float h, bool active, std::function<void()> fn, bool enabled = true) {
            sf::FloatRect r(x, y, w, h); bool hv = enabled && hovered(r, false);
            frame(x, y, w, h, active ? AMBER : hv ? sf::Color(120, 112, 96) : LINE, active ? sf::Color(60, 44, 10) : BASE);
            textC(label, x + w / 2, y + (h - 15) / 2, 12, !enabled ? FAINT : active ? AMBER : hv ? INK : sf::Color(205, 200, 190), Body);
            if (enabled) reg(false, r, fn);
        };
        auto stepper = [&](const std::string& label, const std::string& val, std::function<void()> minus, std::function<void()> plus, float x, float y, float w) {
            text(label, x, y + 5, 13, sf::Color(214, 210, 200));
            float bx = x + w - 108;
            tbtn("-", bx, y, 28, 28, false, minus); textC(val, bx + 54, y + 6, 13, INK, MonoB); tbtn("+", x + w - 28, y, 28, 28, false, plus);
        };
        auto slider = [&](const std::string& label, const std::string& val, float t, float x, float y, float w, std::function<void(float)> setT) {
            text(label, x, y, 13, sf::Color(214, 210, 200)); textR(val, x + w, y, 13, AMBER, MonoB);
            fill(x, y + 28, w, 4, OFFTRACK); fill(x, y + 28, w * t, 4, AMBER);
            drawDisc(x + w * t, y + 30, 8, AMBER); drawDisc(x + w * t, y + 30, 5, BASE);
            reg(false, sf::FloatRect(x - 10, y + 16, w + 20, 28), {}, [=](float px) { setT(clamp01((px - x) / w)); });
        };
        auto vline = [&](float x0, float y0, float x1, float y1, float w, sf::Color c) { sf::VertexArray v(sf::Quads); quad(v, {x0, y0}, {x1, y1}, w, c); win.draw(v); };

        /* ---------- minimap ---------- */
        {
            float bx0, by0, bx1, by1; cityBounds(bx0, by0, bx1, by1);
            float mmW = 230, mmH = mmW * (by1 - by0) / (bx1 - bx0); if (mmH > 170) { mmW *= 170 / mmH; mmH = 170; }
            float ms = mmW / (bx1 - bx0), mx0 = VW - mmW - 14, my0 = 14;
            auto M = [&](float wx, float wy) { return sf::Vector2f(mx0 + (wx - bx0) * ms, my0 + (wy - by0) * ms); };
            if (showMap) {
                frame(mx0 - 8, my0 - 8, mmW + 16, mmH + 16, LINE, sf::Color(22, 22, 24, 228));
                sf::VertexArray mv(sf::Quads);
                for (auto& r : world.roads) {
                    sf::Color c = r->closed ? sf::Color(239, 71, 111) : hsl(clamp01((std::min(r->edges[0]->avg, r->edges[1]->avg) - .15f) / .65f) * 125, .75f, .48f, 235);
                    quad(mv, M(r->a->x, r->a->y), M(r->b->x, r->b->y), r->closable ? 2.4f : 1.5f, c);
                }
                for (auto& pc : poses) { sf::Vector2f p = M(pc.p.x, pc.p.y); rect(mv, p.x - 1.1f, p.y - 1.1f, 2.2f, 2.2f, sf::Color(pc.c->r, pc.c->g, pc.c->b)); }
                win.draw(mv);
                if (selCar) {
                    Pose ps = carPose(*selCar); sf::Vector2f p = M(ps.x, ps.y);
                    ring(p.x, p.y, 4.5f, 1.2f, sf::Color::White, 16);
                    sf::Vector2f d = M(selCar->dest->x, selCar->dest->y); ring(d.x, d.y, 3.f, 1.2f, hsl(selCar->pathHue, .95f, .55f), 4);
                }
                sf::Vector2f c = worldView.getCenter(), sz = worldView.getSize();
                sf::Vector2f a = M(c.x - sz.x / 2, c.y - sz.y / 2), b = M(c.x + sz.x / 2, c.y + sz.y / 2);
                a.x = std::max(a.x, mx0); a.y = std::max(a.y, my0); b.x = std::min(b.x, mx0 + mmW); b.y = std::min(b.y, my0 + mmH);
                sf::RectangleShape cam({std::max(2.f, b.x - a.x), std::max(2.f, b.y - a.y)}); cam.setPosition(a);
                cam.setFillColor(sf::Color(255, 184, 48, 8)); cam.setOutlineThickness(1.2f); cam.setOutlineColor(AMBER); win.draw(cam);
            }
        }

        /* ---------- map controls: one joined group with drawn icons ---------- */
        {
            const float cell = 36, gw = 38; float gx = VW - 14 - gw, gy = H - 40 - cell * 6;
            frame(gx, gy, gw, cell * 6, LINE, sf::Color(22, 22, 24, 235));
            struct Ic { int kind; bool on, enabled; std::function<void()> fn; };
            Ic ics[6] = {{0, false, true, [&] { zoomCenter(0.8f); }}, {1, false, true, [&] { zoomCenter(1.25f); }},
                         {2, false, true, [&] { fitView(); follow = false; }}, {3, follow, selId != 0, [&] { if (selId) follow = !follow; }},
                         {4, showMap, true, [&] { showMap = !showMap; }}, {5, showHelp, true, [&] { showHelp = !showHelp; }}};
            for (int i = 0; i < 6; i++) {
                float cy = gy + i * cell; sf::FloatRect r(gx, cy, gw, cell); bool hv = hovered(r, true) && ics[i].enabled;
                if (hv) fill(gx + 1, cy + 1, gw - 2, cell - 2, SURF);
                if (i) fill(gx + 6, cy, gw - 12, 1, LINE);
                sf::Color c = !ics[i].enabled ? FAINT : ics[i].on ? AMBER : hv ? sf::Color::White : INK;
                float mx = gx + gw / 2, my = cy + cell / 2;
                switch (ics[i].kind) {
                    case 0: vline(mx - 6, my, mx + 6, my, 1.8f, c); vline(mx, my - 6, mx, my + 6, 1.8f, c); break;
                    case 1: vline(mx - 6, my, mx + 6, my, 1.8f, c); break;
                    case 2: for (int sx : {-1, 1}) for (int sy : {-1, 1}) { vline(mx + sx * 7, my + sy * 7, mx + sx * 7, my + sy * 3, 1.6f, c); vline(mx + sx * 7, my + sy * 7, mx + sx * 3, my + sy * 7, 1.6f, c); } break;
                    case 3: ring(mx, my, 5.f, 1.5f, c, 20); vline(mx - 9, my, mx - 5, my, 1.5f, c); vline(mx + 5, my, mx + 9, my, 1.5f, c); vline(mx, my - 9, mx, my - 5, 1.5f, c); vline(mx, my + 5, mx, my + 9, 1.5f, c); break;
                    case 4: frame(mx - 7, my - 7, 14, 14, c, sf::Color::Transparent); vline(mx - 7, my + 1, mx + 7, my + 1, 1.2f, c); vline(mx - 1, my - 7, mx - 1, my + 7, 1.2f, c); break;
                    default: textC("?", mx, my - 9, 16, c, Bold); break;
                }
                if (ics[i].enabled) reg(true, r, ics[i].fn);
            }
        }
        /* ---------- status strip ---------- */
        {
            std::string hint = "Click a car to follow its route  -  a road to close it  -  a junction to flip its signal";
            char b[256];
            if (hover.car) { std::snprintf(b, sizeof b, "Car %d   %s  to  %s   |   %s", hover.car->id, gateName(world, hover.car->origin).c_str(), gateName(world, hover.car->dest).c_str(), algoName(hover.car->algo)); hint = b; }
            else if (hover.node) hint = std::string("Signal: ") + modeName(hover.node->mode) + "   -   click to switch";
            else if (hover.any) {
                hint.clear();
                for (int k = 0; k < 2; k++) {
                    const Edge* e = hover.any->edges[k]; EdgeCost c = world.edgeCost(e);
                    std::snprintf(b, sizeof b, "%s%s  %.1f travel + %.1f jam + %.1f light = %.1fs", k ? "      " : "", compass(e), c.travel, c.congestion, c.signal, c.total());
                    hint += b;
                }
                if (hover.road) hint += hover.road->closed ? "      click to reopen" : "      click to close";
            }
            fill(0, H - 28, VW, 28, sf::Color(22, 22, 24, 235)); fill(0, H - 28, VW, 1, LINE);
            text(hint, 14, H - 22, 12, MUTE, Mono);
        }
        if (showHelp) {
            const char* keys[] = {"+  -", "Arrows", "F", "G", "Tab", "P", "W", "N", "H", "M", "[  ]", "1-4", "Space", "T", "R", "O", "Z X C V", "Backspace", "Esc"};
            const char* what[] = {"zoom", "pan", "fit view", "follow selected car", "next routing algorithm", "path mode", "road weights", "minimap", "jam colours", "signal strategy",
                                  "demand", "speed", "pause", "rush hour", "re-routing", "reopen roads", "resize city", "reset city", "deselect / quit"};
            const int n = 19, rowsN = 10; float pw = 560, ph = rowsN * 22 + 74;
            frame(14, 14, pw, ph, LINE, sf::Color(22, 22, 24, 242));
            text("Keyboard", 30, 26, 14, INK, Bold); keycap("F1", 14 + pw - 16, 28);
            for (int i = 0; i < n; i++) {
                float cx = 30 + (i / rowsN) * 270, cy = 56 + (i % rowsN) * 22;
                text(keys[i], cx, cy, 12, AMBER, MonoB); text(what[i], cx + 92, cy, 12, sf::Color(214, 210, 200));
            }
            text("Mouse: click a car, road or junction  |  wheel zoom  |  right-drag pan", 30, 56 + rowsN * 22 + 4, 11, MUTE);
        }

        /* ================= side panel ================= */
        {
            sf::View pv(sf::FloatRect(0, panelScroll, PANEL_W, H));
            pv.setViewport(sf::FloatRect(VW / W, 0.f, PANEL_W / W, 1.f)); win.setView(pv);
            fill(0, panelScroll, PANEL_W, H, BASE); fill(0, panelScroll, 1, H, LINE);

            Stats st = world.stats();
            char buf[200];
            const float x = 20, cw = PANEL_W - 40;
            float y = 18;

            // header: brand mark (a signal head that shows network health), name, clock
            fill(x, y, 18, 34, sf::Color(44, 42, 39));
            { int lit = st.cars < 6 ? 2 : st.avgKmh < 16 ? 0 : st.avgKmh < 27 ? 1 : 2;
              sf::Color cs3[3] = {sf::Color(239, 71, 111), AMBER, sf::Color(82, 210, 115)};
              for (int i = 0; i < 3; i++) { sf::Color c = cs3[i]; if (i != lit) c = sf::Color(c.r / 4, c.g / 4, c.b / 4); drawDisc(x + 9, y + 7 + i * 10, 3.6f, c); } }
            text("Rushline", x + 28, y + 3, 22, INK, Bold);
            int hh = (int)world.hour, mm = (int)((world.hour - hh) * 60); float hr = world.hour;
            const char* ph = hr < 5 ? "night" : hr < 7 ? "early morning" : hr < 10 ? "morning rush" : hr < 16 ? "midday" : hr < 19.5f ? "evening rush" : "night";
            std::snprintf(buf, sizeof buf, "%02d:%02d", hh, mm);
            textR(buf, x + cw, y - 2, 22, INK, MonoB); textR(ph, x + cw, y + 24, 11, MUTE);
            y += 52;

            // transport: play/pause + joined speed control
            { sf::FloatRect r(x, y, 40, 30); bool hv = hovered(r, false);
              frame(x, y, 40, 30, paused ? AMBER : hv ? sf::Color(120, 112, 96) : LINE, paused ? sf::Color(60, 44, 10) : BASE);
              sf::Color ic = paused ? AMBER : INK;
              if (paused) { sf::CircleShape tri(7, 3); tri.setOrigin(7, 7); tri.setRotation(90); tri.setPosition(x + 21, y + 15); tri.setFillColor(ic); win.draw(tri); }
              else { fill(x + 14, y + 8, 4, 14, ic); fill(x + 22, y + 8, 4, 14, ic); }
              reg(false, r, [&] { paused = !paused; });
              int si = speed == 1 ? 0 : speed == 2 ? 1 : speed == 4 ? 2 : 3;
              segmented({"1x", "2x", "4x", "8x"}, si, x + 48, y, cw - 48, [&speed](int i) { static const float v[4] = {1, 2, 4, 8}; speed = v[i]; });
              y += 42; }

            // tabs
            { const char* names[3] = {"Route", "Traffic", "Stats"}; float tw = cw / 3;
              for (int i = 0; i < 3; i++) {
                  sf::FloatRect r(x + i * tw, y, tw, 32); bool on = tab == i, hv = hovered(r, false);
                  textC(names[i], x + i * tw + tw / 2, y + 7, 14, on ? INK : hv ? sf::Color(214, 210, 200) : MUTE, on ? Bold : Body);
                  if (on) fill(x + i * tw + 8, y + 31, tw - 16, 3, AMBER);
                  reg(false, r, [&tab, i] { tab = i; });
              }
              fill(x, y + 33, cw, 1, LINE); y += 48; }

            if (tab == 0) {
                // ---- routing algorithm: radio rows with visual comparison bars ----
                heading("Routing algorithm", y, x, cw, "Tab");
                double maxExp = 1, maxTrip = 1;
                for (int i = 0; i < ALGO_COUNT; i++) { auto it = world.algoStats.find(i); if (it == world.algoStats.end() || !it->second.routes) continue;
                    maxExp = std::max(maxExp, (double)it->second.expandedSum / it->second.routes); if (it->second.trips) maxTrip = std::max(maxTrip, it->second.tripSum / it->second.trips); }
                static const char* names[4] = {"Dijkstra", "A*", "Greedy best-first", "BFS, fewest roads"};
                for (int i = 0; i < ALGO_COUNT; i++) {
                    Algo a = (Algo)i; bool on = world.algo == a; float rh = 56;
                    sf::FloatRect r(x - 6, y, cw + 12, rh); bool hv = hovered(r, false);
                    if (on) { fill(x - 6, y, cw + 12, rh, SURF); fill(x - 6, y, 3, rh, AMBER); } else if (hv) fill(x - 6, y, cw + 12, rh, sf::Color(28, 28, 28));
                    ring(x + 10, y + 14, 6, 1.5f, on ? AMBER : FAINT, 20); if (on) drawDisc(x + 10, y + 14, 3, AMBER);
                    text(names[i], x + 26, y + 6, 14, on ? INK : sf::Color(214, 210, 200), on ? Bold : Body);
                    auto it = world.algoStats.find(i); bool has = it != world.algoStats.end() && it->second.routes;
                    float bx = x + 26 + 46, bwMax = cw - 26 - 46 - 54;
                    for (int m = 0; m < 2; m++) {
                        float ly = y + 26 + m * 15; text(m ? "trip" : "search", x + 26, ly - 1, 11, MUTE);
                        fill(bx, ly + 5, bwMax, 3, sf::Color(48, 46, 43));
                        double v = 0; bool ok = false; std::string label = "-";
                        if (has) { const AlgoStat& s = it->second;
                            if (m == 0) { v = (double)s.expandedSum / s.routes / maxExp; ok = true; std::snprintf(buf, sizeof buf, "%.1f", (double)s.expandedSum / s.routes); label = buf; }
                            else if (s.trips) { v = s.tripSum / s.trips / maxTrip; ok = true; std::snprintf(buf, sizeof buf, "%.0fs", s.tripSum / s.trips); label = buf; } }
                        if (ok) fill(bx, ly + 5, (float)(bwMax * v), 3, on ? AMBER : sf::Color(150, 144, 133));
                        textR(label, x + cw, ly - 1, 11, ok ? INK : FAINT, Mono);
                    }
                    reg(false, r, [&world, a] { world.setAlgo(a); });
                    y += rh + 2;
                }
                y += 4;
                for (auto& ln : wrap(algoBlurb(world.algo), 42)) { text(ln, x, y, 13, sf::Color(214, 210, 200)); y += 19; }
                text("bars: nodes expanded per plan / average trip", x, y + 2, 10, FAINT); y += 24;

                heading("Selected car", y, x, cw);
                if (selCar) {
                    float ch = 156; fill(x - 6, y, cw + 12, ch, SURF);
                    float cx = x + 6, cy = y + 10;
                    sf::Color pc = hsl(selCar->pathHue, .95f, .5f), bc(selCar->r, selCar->g, selCar->b);
                    fill(cx, cy + 1, 22, 12, bc); fill(cx + 2, cy + 3, 5, 8, sf::Color(20, 24, 34, 200)); fill(cx + 10, cy + 3, 6, 8, sf::Color(20, 24, 34, 200));
                    std::snprintf(buf, sizeof buf, "Car %d", selCar->id); text(buf, cx + 32, cy - 1, 14, INK, Bold);
                    // route glyph: ring -- line -- diamond, in the route colour
                    float gx0 = x + cw - 92, gy = cy + 7; ring(gx0 + 4, gy, 3.5f, 1.4f, pc, 16); vline(gx0 + 9, gy, gx0 + 74, gy, 2.f, pc);
                    sf::CircleShape dm(4.5f, 4); dm.setOrigin(4.5f, 4.5f); dm.setPosition(gx0 + 80, gy); dm.setFillColor(pc); win.draw(dm);
                    text(gateName(world, selCar->origin), cx, cy + 26, 13, INK); textR(gateName(world, selCar->dest), x + cw - 6, cy + 26, 13, INK);
                    float left = 0; for (size_t i = selCar->ri; i < selCar->route.size(); i++) left += world.edgeCost(selCar->route[i]).total();
                    float cw3 = (cw - 12) / 3;
                    auto cell = [&](int i, const char* k, const std::string& v) { text(v, cx + i * cw3, cy + 52, 17, INK, MonoB); text(k, cx + i * cw3, cy + 74, 11, MUTE); };
                    std::snprintf(buf, sizeof buf, "%.0fs", world.simT - selCar->t0); cell(0, "elapsed", buf);
                    std::snprintf(buf, sizeof buf, "%.0fs", left); cell(1, "est. left", buf);
                    std::snprintf(buf, sizeof buf, "%.0f", selCar->v * 3.6f); cell(2, "km/h", buf);
                    static const char* shortA[4] = {"Dijkstra", "A*", "Greedy", "BFS"};
                    std::snprintf(buf, sizeof buf, "%s: %d nodes expanded, %d roads left", shortA[(int)selCar->algo], selCar->expanded, (int)(selCar->route.size() - selCar->ri));
                    text(buf, cx, cy + 96, 11, MUTE);
                    float bw = (cw - 12 - 12) / 3;
                    tbtn(follow ? "Following" : "Follow", cx, cy + 120, bw, 26, follow, [&] { follow = !follow; });
                    tbtn("Re-plan", cx + bw + 6, cy + 120, bw, 26, false, [&] { if (Car* c = findCar(selId)) world.replan(*c); });
                    tbtn("Deselect", cx + 2 * (bw + 6), cy + 120, bw, 26, false, [&] { selId = 0; follow = false; });
                    y += ch + 8;
                } else { text("Click a car on the map to follow its route.", x, y, 13, MUTE); y += 26; }
                heading("Overlays", y, x, cw, "P");
                segmented({"No paths", "Selected", "All cars"}, pathMode, x, y, cw, [&pathMode](int i) { pathMode = i; }); y += 40;
                toggle("Road weights", showW, [&] { showW = !showW; }, x, y, cw); y += 30;
                toggle("Jam colours", heat, [&] { heat = !heat; }, x, y, cw); y += 30;
                toggle("Minimap", showMap, [&] { showMap = !showMap; }, x, y, cw); y += 34;
                for (auto& ln : wrap("Weight = travel + jam + light wait, in seconds. A route is never drawn in its own car's colour.", 50)) { text(ln, x, y, 11, MUTE); y += 15; }
                y += 14;

            } else if (tab == 1) {
                heading("Demand", y, x, cw, "[ ]");
                std::snprintf(buf, sizeof buf, "%.0f / min", world.demand);
                slider("Vehicles entering", buf, (world.demand - 10) / 210.f, x, y, cw, [&](float t) { world.demand = std::round((10 + t * 210) / 5) * 5; }); y += 50;
                toggle("Rush-hour cycle", world.rush, [&] { world.rush = !world.rush; }, x, y, cw); y += 30;
                toggle("Drivers re-route around jams", world.reroute, [&] { world.reroute = !world.reroute; }, x, y, cw); y += 44;

                heading("Signals", y, x, cw, "M");
                int ml = world.modeLabel();
                segmented({"Fixed timing", "Adaptive"}, ml == 1 ? 1 : 0, x, y, cw, [&world](int i) { world.setAllModes(i ? Mode::Adaptive : Mode::Fixed); }); y += 38;
                for (auto& ln : wrap(ml == 2 ? "Mixed: some junctions are on a different strategy. Pick one above to set all." : "Click any junction on the map to flip just that one.", 50)) { text(ln, x, y, 11, MUTE); y += 15; }
                y += 22;

                heading("City", y, x, cw);
                std::snprintf(buf, sizeof buf, "%d", world.cols);
                stepper("Columns", buf, [&] { rebuild(world.cols - 1, world.rows); }, [&] { rebuild(world.cols + 1, world.rows); }, x, y, cw); y += 36;
                std::snprintf(buf, sizeof buf, "%d", world.rows);
                stepper("Rows", buf, [&] { rebuild(world.cols, world.rows - 1); }, [&] { rebuild(world.cols, world.rows + 1); }, x, y, cw); y += 44;
                float bw = (cw - 8) / 2;
                tbtn("Reopen closed roads", x, y, bw, 30, false, [&] { world.reopenAll(); });
                tbtn("Rebuild city", x + bw + 8, y, bw, 30, false, [&] { rebuild(world.cols, world.rows); }); y += 46;
            } else {
                heading("Right now", y, x, cw);
                struct Big { const char* k; std::string v; };
                std::snprintf(buf, sizeof buf, "%d", st.cars); std::string a1 = buf;
                std::snprintf(buf, sizeof buf, "%.0f", st.avgKmh); std::string a2 = buf;
                std::snprintf(buf, sizeof buf, "%.0f", st.thru); std::string a3 = buf;
                if (st.trip >= 0) std::snprintf(buf, sizeof buf, "%.0f", st.trip); else std::snprintf(buf, sizeof buf, "-"); std::string a4 = buf;
                std::snprintf(buf, sizeof buf, "%d", st.stopped); std::string a5 = buf;
                std::snprintf(buf, sizeof buf, "%.0f", st.blocked); std::string a6 = buf;
                Big bigs[6] = {{"cars on the road", a1}, {"average km/h", a2}, {"trips finished / min", a3}, {"average trip, seconds", a4}, {"cars stopped", a5}, {"entries blocked / min", a6}};
                for (int i = 0; i < 6; i++) {
                    float bx = x + (i % 2) * (cw / 2 + 4), by = y + (i / 2) * 66;
                    text(bigs[i].v, bx, by, 30, INK, MonoB); text(bigs[i].k, bx, by + 38, 11, MUTE);
                    if (i % 2 == 0) fill(x + cw / 2 - 2, by + 4, 1, 50, LINE);
                    if (i < 4 && i % 2 == 0) fill(x, by + 60, cw, 1, LINE);
                }
                y += 3 * 66 + 12;

                heading("Average speed", y, x, cw);
                float chH = 96; fill(x, y, cw, chH, SURF);
                for (int g = 1; g < 4; g++) fill(x, y + chH * g / 4, cw, 1, sf::Color(44, 42, 39));
                if (world.hist.size() > 1) {
                    sf::VertexArray area(sf::TriangleStrip), ln(sf::LineStrip); bool any = false;
                    for (size_t i = 0; i < world.hist.size(); i++) {
                        if (world.hist[i].kmh < 0) continue; any = true;
                        float px = x + (float)i / 159.f * cw, py = y + chH - world.hist[i].kmh / (VMAX * 3.6f) * chH * .95f;
                        area.append(sf::Vertex({px, py}, sf::Color(255, 184, 48, 60))); area.append(sf::Vertex({px, y + chH}, sf::Color(255, 184, 48, 6)));
                        ln.append(sf::Vertex({px, py}, AMBER));
                    }
                    if (any) { win.draw(area); win.draw(ln); }
                }
                text("50", x + 4, y + 2, 10, FAINT, Mono); text("0", x + 4, y + chH - 14, 10, FAINT, Mono);
                y += chH + 22;

                heading("Signal strategy, finished trips", y, x, cw);
                if (world.tripStats.empty()) { text("Nothing finished yet.", x, y, 13, MUTE); y += 24; }
                for (auto& kvp : world.tripStats) {
                    const char* nm = kvp.first == 0 ? "Fixed timing" : kvp.first == 1 ? "Adaptive" : "Mixed";
                    text(nm, x, y, 13, INK);
                    std::snprintf(buf, sizeof buf, "%d", kvp.second.n); textR(buf, x + cw - 80, y, 13, MUTE, Mono);
                    std::snprintf(buf, sizeof buf, "%.1fs", kvp.second.sum / kvp.second.n); textR(buf, x + cw, y, 13, AMBER, MonoB);
                    fill(x, y + 24, cw, 1, sf::Color(44, 42, 39)); y += 30;
                }
                y += 10;
            }
            panelContentH = y + 16;
        }
        panelBtns = std::move(nPanel); overlayBtns = std::move(nOverlay);

        if (!shotPath.empty()) {
            sf::Texture grab; grab.create(win.getSize().x, win.getSize().y); grab.update(win);
            grab.copyToImage().saveToFile(shotPath); win.close(); break;
        }
        win.display();
    }
    return 0;
}
