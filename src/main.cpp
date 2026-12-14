#include "renderer.h"
#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_vulkan.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <stdexcept>

using glm::dvec3;
using Clock = std::chrono::steady_clock;

struct Options {
    std::string shots, descent;
    VkExtent2D size{1600, 900};
    bool vsync = true, validate = false;
};

// The places of keys 1 to 6 and of --shots.
struct Place {
    const char* name;
    Camera cam;
};
// The highest ground found within `spread` radians around a direction.
static dvec3 peak(const Body& b, const dvec3& around, double spread) {
    const dvec3 a = glm::normalize(glm::cross(around, dvec3(0.3, 1, 0.2))), c = glm::cross(around, a);
    dvec3 best = around;
    for (int i = 0; i < 4000; ++i) {   // a sunflower spiral
        const double r = spread * std::sqrt(i / 4000.0), t = i * 2.39996323;
        const dvec3 d = glm::normalize(around + (a * std::cos(t) + c * std::sin(t)) * r);
        if (b.height(d) > b.height(best)) best = d;
    }
    return best;
}
// The most level ground within `spread` metres, for standing and piling things up.
static dvec3 level(const Body& b, const dvec3& around, double spread) {
    const dvec3 a = glm::normalize(glm::cross(around, dvec3(0.3, 1, 0.2))), c = glm::cross(around, a);
    dvec3 best = around;
    double least = 1e30;
    for (int i = 0; i < 1500; ++i) {
        const double r = spread / b.radius * std::sqrt(i / 1500.0), t = i * 2.39996323;
        const dvec3 d = glm::normalize(around + (a * std::cos(t) + c * std::sin(t)) * r);
        double lo = 1e30, hi = -1e30;
        for (int k = 0; k < 9; ++k) {
            const double h = b.height(glm::normalize(d + (a * double(k % 3 - 1) + c * double(k / 3 - 1)) * (7 / b.radius)));
            lo = std::min(lo, h), hi = std::max(hi, h);
        }
        if (hi - lo < least) least = hi - lo, best = d;
    }
    return best;
}
// Looks at a peak from `away` metres off, where the sun is to one side and the ground lowest.
static Camera before(const Body& b, const dvec3& top, double away, double above, double down) {
    const dvec3 sun = glm::normalize(-b.pos), side = glm::normalize(glm::cross(top, sun)), front = glm::cross(side, top);
    dvec3 best = top;
    double lowest = 1e30;
    for (int i = -8; i <= 8; ++i) {
        const double t = (i < 0 ? -1 : 1) * (0.9 + std::abs(i) * 0.08);
        const dvec3 d = glm::normalize(top + (front * std::cos(t) + side * std::sin(t)) * (away / b.radius));
        if (b.height(d) < lowest) lowest = b.height(d), best = d;
    }
    if (above < 10) best = level(b, best, 2000);
    return camera_at(b, best, above, top - best, down);
}
static std::vector<Place> places(const World& w) {
    const Body &p = w.bodies[0], &m = w.bodies[1];
    const dvec3 sun = glm::normalize(-p.pos), north(0, 1, 0), side = glm::normalize(glm::cross(sun, north));
    const dvec3 day = glm::normalize(sun + side * 0.9 + north * 0.35), late = glm::normalize(sun * 0.75 + side + north * 0.2);
    std::vector<Place> out;
    Camera c;
    c.pos = p.pos + glm::normalize(sun + side * 0.9 + north * 0.3) * 3.2e6;
    c.look_along(p.pos - c.pos, north);
    out.push_back({"planet from space", c});
    out.push_back({"planet, 40 km up", before(p, peak(p, day, 0.3), 150e3, 40e3, 0.30)});
    const dvec3 top = peak(p, late, 0.25);
    out.push_back({"planet, 1500 m up", before(p, top, 30e3, 1500, 0.05)});
    out.push_back({"planet, standing", before(p, top, 14e3, 1.7, -0.10)});
    const dvec3 msun = glm::normalize(-m.pos), facing = glm::normalize(p.pos - m.pos);
    const dvec3 msite = glm::normalize(facing * 0.22 + glm::normalize(msun - facing * glm::dot(msun, facing)) * 0.5 + glm::cross(msun, facing) * 0.8);
    out.push_back({"moon from space", c});
    out.back().cam.pos = m.pos + glm::normalize(msun + glm::cross(msun, north) * 0.9) * 8.0e5;
    out.back().cam.look_along(m.pos - out.back().cam.pos, north);
    out.push_back({"moon, standing, planet in the sky", camera_at(m, level(m, msite, 2000), 1.7, facing, -0.12)});
    return out;
}

static glm::vec3 paint(uint32_t i) {
    static const glm::vec3 c[] = {{0.45f, 0.30f, 0.13f}, {0.10f, 0.22f, 0.36f}, {0.50f, 0.12f, 0.06f}, {0.34f, 0.36f, 0.36f}, {0.12f, 0.28f, 0.16f}, {0.62f, 0.46f, 0.08f}};
    return c[i % std::size(c)];
}
// A pyramid of crates on the ground `ahead` metres before a camera, with a few balls on top.
static void pile(Sim& sim, const World& w, const Camera& c, double ahead) {
    const Body& b = w.nearest(c.pos);
    const dvec3 up = glm::normalize(c.pos - b.pos);
    dvec3 front = c.forward() - up * glm::dot(c.forward(), up);
    front = glm::length(front) > 1e-3 ? glm::normalize(front) : glm::normalize(glm::cross(up, dvec3(0.3, 1, 0.2)));
    const dvec3 right = glm::cross(front, up), mid = c.pos + front * ahead;
    const glm::dquat rot = glm::normalize(glm::quat_cast(glm::dmat3(right, up, -front)));
    auto ground = [&](const dvec3& p) { return glm::normalize(p - b.pos); };
    double high = -1e30;
    for (int x = -2; x <= 2; ++x) high = std::max(high, b.height(ground(mid + right * double(x))));
    const dvec3 base = b.pos + ground(mid) * (b.radius + high);
    constexpr float H = 0.45f;
    uint32_t n = 0;
    for (int row = 0; row < 5; ++row)
        for (int i = 0; i < 5 - row; ++i, ++n)
            sim.add({.pos = base + right * ((i - (4 - row) * 0.5) * (2 * H + 0.06)) + up * (H + 0.02 + row * (2 * H + 0.005)), .rot = rot, .half = glm::vec3(H), .color = paint(n * 7 + row), .density = 150});
    for (int i = 0; i < 3; ++i)
        sim.add({.kind = Thing::Ball, .pos = base + right * (i * 1.3 - 4.5) + up * (0.5 + i), .half = glm::vec3(0.3f + 0.1f * i), .color = paint(i + 2), .density = 200});
}
static uint32_t hurl(Sim& sim, const Camera& c, Thing::Kind kind, double speed) {
    static uint32_t n = 0;
    ThingSpec s;
    s.kind = kind;
    s.half = glm::vec3(kind == Thing::Ball ? 0.2f : 0.25f);
    s.pos = c.pos + c.forward() * 1.0;
    s.vel = c.vel + c.forward() * speed;
    s.rot = c.rot;
    s.color = paint(++n);
    s.density = kind == Thing::Ball ? 1200 : 300;
    return sim.add(s);
}

// Puts the ship on level ground `ahead` metres before a camera, with its ramp towards it.
static void call_ship(Sim& sim, const World& w, const Camera& c, double ahead) {
    const Body& b = w.nearest(c.pos);
    const dvec3 up = glm::normalize(c.pos - b.pos);
    dvec3 front = c.forward() - up * glm::dot(c.forward(), up);
    front = glm::length(front) > 1e-3 ? glm::normalize(front) : glm::normalize(glm::cross(up, dvec3(0.3, 1, 0.2)));
    sim.put_ship(c.pos + front * ahead, front);
}
// Into the pilot's seat of a ship that hangs `above` metres over a place.
static void take_off(Sim& sim, const World& w, const dvec3& from, const dvec3& front, double above) {
    sim.put_ship(from, front, above);
    const ShipState h = sim.ship_now();
    sim.enter(h.pos + h.rot * dvec3(0, 0.05, -2.3), h.rot * dvec3(0, 0, -1));
    for (int i = 0; i < 12; ++i) sim.step();
    sim.sit();
    (void)w;
}

static void save_png(const std::string& path, VkExtent2D s, const std::vector<uint8_t>& rgba) {
    SDL_Surface* f = SDL_CreateSurfaceFrom(int(s.width), int(s.height), SDL_PIXELFORMAT_RGBA32, const_cast<uint8_t*>(rgba.data()), int(s.width) * 4);
    const bool ok = f && SDL_SavePNG(f, path.c_str());
    SDL_DestroySurface(f);
    if (!ok) throw std::runtime_error("cannot write " + path + ": " + SDL_GetError());
}

// Pictures of every place, each taken once its ground is complete.
static void shots(const Options& o, const World& world) {
    std::filesystem::create_directories(o.shots);
    Gpu gpu(nullptr, o.size, false, o.validate);
    Renderer r(gpu, world);
    int n = 0;
    struct Shot {
        std::string name;
        Scene scene;
    };
    std::vector<Shot> all;
    const auto spots = places(world);
    for (const Place& p : spots) all.push_back({p.name, {p.cam, {}, nullptr}});
    Person people[2];
    for (int k = 0; k < 2; ++k) {
        // Someone stands before a pile and has thrown a ball into it.
        Camera c = spots[k ? 5 : 3].cam;
        const Body& b = world.nearest(c.pos);
        const dvec3 up = glm::normalize(c.pos - b.pos), sun = glm::normalize(-c.pos);
        const dvec3 low = glm::normalize(sun - up * glm::dot(sun, up)), across = glm::cross(up, low);
        c.look_along(glm::normalize(across - low * 0.5 - up * 0.12), up);
        Sim sim(world);
        sim.enter(c.pos - up * Sim::EYES, c.forward());
        pile(sim, world, c, 8);
        for (int i = 0; i < 180; ++i) sim.step();
        hurl(sim, c, Thing::Ball, 16);
        for (int i = 0; i < 75; ++i) sim.step();
        people[k] = sim.person();
        c.pos = people[k].eyes;
        all.push_back({k ? "moon, a ball into crates" : "planet, a ball into crates", {c, sim.things(), &people[k]}});
    }
    // The ship: landed, from its seat, its hold, and from outside in flight.
    Person seen[6];
    int k = 0;
    auto keep = [&](const char* name, const Sim& sim, const Camera& c, bool person) {
        seen[k] = sim.person();
        all.push_back({name, {c, sim.things(), person ? &seen[k] : nullptr, sim.ship_parts(), sim.ship()}});
        ++k;
    };
    auto steps = [](Sim& sim, double seconds) {
        for (int i = 0; i < int(seconds / Sim::STEP); ++i) sim.step();
    };
    auto from_ship = [](const Sim& sim, const dvec3& eye, const dvec3& at) {
        const ShipState h = sim.ship();
        Camera c;
        c.pos = h.pos + h.rot * eye;
        c.look_along(h.rot * (at - eye), h.rot * dvec3(0, 1, 0));
        return c;
    };
    for (int m = 0; m < 2; ++m) {
        Sim sim(world);
        Camera c = spots[m ? 5 : 3].cam;
        call_ship(sim, world, c, 18);
        sim.toggle_ramp();
        sim.toggle_door();
        steps(sim, 5);
        keep(m ? "moon, the ship has landed" : "planet, the ship has landed", sim, from_ship(sim, {-8.5, 1.5, 13.5}, {0.6, 0.9, 0}), false);
        if (m) continue;
        for (int i = 0; i < 5; ++i) {
            const ShipState h = sim.ship_now();
            sim.add({.pos = h.pos + h.rot * dvec3(i < 3 ? 1.25 : 1.2, i < 3 ? 0.36 : 1.1, i < 3 ? 0.2 + i * 0.95 : 0.6 + (i - 3) * 1.0), .rot = h.rot, .half = glm::vec3(0.35f), .color = paint(i + 1)});
        }
        steps(sim, 2);
        keep("inside the hold", sim, from_ship(sim, {-1.2, 1.68, 4.4}, {0.25, 1.0, -1.7}), false);
    }
    {
        Sim sim(world);
        const Body& b = world.bodies[0];
        take_off(sim, world, spots[2].cam.pos, spots[2].cam.forward(), 900);
        (void)b;
        sim.computer().limit = 160;
        sim.computer().gear_down = false;
        sim.fly({.move = {0, 0.1, -1}, .turn = {0, 0, 0}});
        steps(sim, 12);
        sim.fly({.move = {0, 0.1, -1}, .turn = {0.0, 0.3, 0.35}});
        steps(sim, 0.8);
        Camera c;
        c.pos = sim.person().eyes;
        c.rot = sim.person().rot;
        keep("from the pilot's seat", sim, c, false);
        sim.fly({.move = {0, 1, -1}});
        steps(sim, 0.4);
        keep("the ship in flight", sim, from_ship(sim, {-11, 4.5, 17}, {0.5, 0.8, 0}), false);
    }
    for (const Shot& p : all) {
        const auto t0 = Clock::now();
        int settled = 0;
        while (settled < 3) {
            r.draw(p.scene, [](VkCommandBuffer) {});
            settled = r.stats.missing ? 0 : settled + 1;
            if (Clock::now() - t0 > std::chrono::seconds(30)) throw std::runtime_error(("ground never completes: " + p.name));
        }
        const double ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
        std::vector<uint8_t> rgba;
        gpu.read_back(rgba);
        const std::string path = o.shots + "/" + std::to_string(++n) + ".png";
        save_png(path, gpu.size, rgba);
        printf("%s  %-34s %4zu patches, complete after %4.0f ms, %.2f ms on the card\n", path.c_str(), p.name.c_str(), r.stats.patches, ms, gpu.gpu_ms);
    }
}

// Flies from space to the ground at 60 steps a second and says how well it kept up.
static void descent(const Options& o, const World& world) {
    std::filesystem::create_directories(o.descent);
    Gpu gpu(nullptr, o.size, false, o.validate);
    Renderer r(gpu, world);
    const Body& b = world.bodies[0];
    const dvec3 sun = glm::normalize(-b.pos), side = glm::normalize(glm::cross(sun, dvec3(0, 1, 0)));
    Camera c = camera_at(b, sun * 0.5 + side, 3e6, sun, 0);
    c.look_along(b.pos - c.pos, dvec3(0, 1, 0));
    for (int i = 0; i < 60; ++i) r.draw({c, {}, nullptr}, [](VkCommandBuffer) {});

    const int frames = 60 * 22;
    const double dt = 1 / 60.0;
    std::vector<double> cpu, card;
    size_t worst_missing = 0;
    int waiting = 0;
    auto next = Clock::now();
    for (int i = 0; i < frames; ++i) {
        // Down, then pulling up until the horizon is ahead.
        const double alt = b.altitude(c.pos);
        const dvec3 up = glm::normalize(c.pos - b.pos), ahead = glm::normalize(sun - up * glm::dot(sun, up));
        const double tilt = glm::smoothstep(std::log(3e6), std::log(300.0), std::log(std::max(alt, 1.0)));
        const double down = glm::mix(1.5, 0.12, tilt);
        c.look_along(ahead * std::cos(down) - up * std::sin(down), up);
        Camera::Input in;
        const dvec3 want = glm::normalize(ahead * 0.35 - up);
        in.move = alt > 30 ? glm::inverse(c.rot) * want : glm::inverse(c.rot) * ahead;
        c.step(world, in, dt);
        const auto t0 = Clock::now();
        r.draw({c, {}, nullptr}, [](VkCommandBuffer) {});
        cpu.push_back(std::chrono::duration<double, std::milli>(Clock::now() - t0).count());
        card.push_back(gpu.gpu_ms);
        worst_missing = std::max(worst_missing, r.stats.missing);
        waiting += r.stats.missing > 0;
        if (i % 120 == 0) {
            std::vector<uint8_t> rgba;
            gpu.read_back(rgba);
            char name[64];
            snprintf(name, sizeof name, "/descent_%02d.png", i / 120);
            save_png(o.descent + name, gpu.size, rgba);
            printf("%5.1f s  %10.0f m up, %4zu patches, %3zu awaited\n", i * dt, b.altitude(c.pos), r.stats.patches, r.stats.missing);
            next = Clock::now();
        }
        next += std::chrono::microseconds(16667);   // as a 60 Hz screen would
        std::this_thread::sleep_until(next);
    }
    std::sort(cpu.begin(), cpu.end());
    std::sort(card.begin(), card.end());
    auto at = [](auto& v, double q) { return v[size_t(double(v.size() - 1) * q)]; };
    printf("processor ms: middle %.2f, 99%% %.2f, worst %.2f\n", at(cpu, 0.5), at(cpu, 0.99), cpu.back());
    printf("card ms:      middle %.2f, 99%% %.2f, worst %.2f\n", at(card, 0.5), at(card, 0.99), card.back());
    printf("frames that waited for finer ground: %d of %d, most patches awaited %zu\n", waiting, frames, worst_missing);
}

static std::string metres(double m) {
    char s[48];
    if (m < 10e3)
        snprintf(s, sizeof s, "%.1f m", m);
    else if (m < 1e7)
        snprintf(s, sizeof s, "%.1f km", m / 1e3);
    else
        snprintf(s, sizeof s, "%.0f km", m / 1e3);
    return s;
}

// What a pilot needs to know, drawn over the picture.
static void flight_display(const World& world, Sim& sim, const Camera& cam, const glm::dvec2& stick, bool outside) {
    const ShipState h = sim.ship();
    const ship::Computer& pc = sim.computer();
    const Body& b = world.nearest(h.pos);
    const dvec3 up = glm::normalize(h.pos - b.pos);
    const ImVec2 size = ImGui::GetIO().DisplaySize;
    ImDrawList* d = ImGui::GetForegroundDrawList();
    const ImU32 on = IM_COL32(150, 240, 255, 255), dim = IM_COL32(150, 240, 255, 150), bad = IM_COL32(255, 120, 70, 255);
    const float x = size.x / 2, y = size.y / 2;
    // Where a direction of the world is on the screen.
    auto spot = [&](const dvec3& dir, ImVec2& out) {
        const dvec3 v = glm::conjugate(cam.rot) * dir;
        if (v.z > -0.05) return false;
        const double f = y / std::tan(cam.fov / 2);
        out = {float(x + v.x / -v.z * f), float(y - v.y / -v.z * f)};
        return true;
    };
    ImVec2 p;
    const double speed = glm::length(h.vel);
    if (speed > 2 && spot(h.vel / speed, p)) {   // the way it really goes
        d->AddCircle(p, 8, on, 0, 1.5f);
        d->AddLine({p.x - 16, p.y}, {p.x - 8, p.y}, on, 1.5f);
        d->AddLine({p.x + 8, p.y}, {p.x + 16, p.y}, on, 1.5f);
        d->AddLine({p.x, p.y - 8}, {p.x, p.y - 14}, on, 1.5f);
    }
    if (!outside) {
        const dvec3 nose = h.rot * dvec3(0, 0, -1);
        if (spot(nose, p)) {
            d->AddLine({p.x - 6, p.y}, {p.x + 6, p.y}, on);
            d->AddLine({p.x, p.y - 6}, {p.x, p.y + 6}, on);
        }
        // The horizon, every ten degrees a line.
        dvec3 flat = nose - up * glm::dot(nose, up);
        if (glm::length(flat) > 0.05) {
            flat = glm::normalize(flat);
            const dvec3 side = glm::cross(flat, up);
            for (int deg = -60; deg <= 60; deg += 10) {
                const dvec3 at = flat * std::cos(glm::radians(double(deg))) + up * std::sin(glm::radians(double(deg)));
                const double wide = deg ? 0.07 : 0.22;
                ImVec2 l, r;
                if (glm::dot(at, nose) > 0.93 && spot(at - side * wide, l) && spot(at + side * wide, r)) d->AddLine(l, r, deg ? dim : on, 1);
            }
        }
        d->AddCircle({x, y}, 70, dim);
        d->AddCircleFilled({x + float(stick.x) * 70, y + float(stick.y) * 70}, 4, on);
    }
    char s[400];
    auto line = [&](float px, float& py, ImU32 c, const char* text) {
        const ImVec2 wide = ImGui::CalcTextSize(text);
        d->AddRectFilled({px - 6, py - 2}, {px + wide.x + 6, py + wide.y + 1}, IM_COL32(0, 10, 16, 150));
        d->AddText({px, py}, c, text);
        py += ImGui::GetTextLineHeight() + 3;
    };
    const double weight = h.mass * glm::length(world.gravity(h.pos)), lift = pc.most_up();
    float py = y - 60;
    snprintf(s, sizeof s, "%.0f m/s   of %.0f", speed, pc.limit);
    line(x - 330, py, on, s);
    snprintf(s, sizeof s, "up %+.1f m/s", glm::dot(h.vel, up));
    line(x - 330, py, on, s);
    snprintf(s, sizeof s, "air %.3f kg/m3", world.air(h.pos));
    line(x - 330, py, on, s);
    py = y - 60;
    line(x + 220, py, on, (metres(std::max(h.height, 0.0)) + " high").c_str());
    snprintf(s, sizeof s, "%.1f t, can lift %.1f t", h.mass / 1000, lift / std::max(weight, 1.0) * h.mass / 1000);
    line(x + 220, py, lift < weight ? bad : on, s);
    snprintf(s, sizeof s, "carried: jets %.0f%%, wings %.0f%%", 100 * h.jet_lift / std::max(weight, 1.0), 100 * h.air_lift / std::max(weight, 1.0));
    line(x + 220, py, on, s);
    py = size.y - 92;
    const bool broken = std::any_of(pc.jets.begin(), pc.jets.end(), [](auto& j) { return j.works <= 0; });
    snprintf(s, sizeof s, "engines %s    assist %s    legs %s%s    ramp %s%s", pc.engines ? (pc.resting ? "idle" : "on") : "OFF", pc.assist ? "on" : "OFF",
             h.gear > 0.99 ? "out" : h.gear < 0.01 ? "in" : "moving", h.legs ? ", on the ground" : "", h.ramp_wanted ? "OPEN" : "shut", broken ? "    THRUSTER DEAD" : "");
    line(x - ImGui::CalcTextSize(s).x / 2, py, !pc.engines || !pc.assist || broken ? bad : on, s);
    const char* keys = "W S A D Space Ctrl: push    mouse: turn    Q E: roll    wheel: speed    X: stand up    I: engines    C: assist    G: legs    O: ramp    T: outside    Alt: look round    K: break a thruster";
    line(x - ImGui::CalcTextSize(keys).x / 2, py, dim, keys);
}

struct Window {   // goes last, after everything that draws into it
    SDL_Window* window = nullptr;
    ~Window() {
        if (window) SDL_DestroyWindow(window);
        SDL_Quit();
    }
};

static void play(const Options& o, const World& world) {
    Window w;
    if (!SDL_Init(SDL_INIT_VIDEO)) throw std::runtime_error(SDL_GetError());
    w.window = SDL_CreateWindow("YD", int(o.size.width), int(o.size.height), SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!w.window) throw std::runtime_error(SDL_GetError());
    Gpu gpu(w.window, o.size, o.vsync, o.validate);
    Renderer r(gpu, world);

    ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr;
    ImGui_ImplSDL3_InitForVulkan(w.window);
    ImGui_ImplVulkan_InitInfo ii{};
    ii.ApiVersion = VK_API_VERSION_1_3;
    ii.Instance = gpu.instance;
    ii.PhysicalDevice = gpu.physical;
    ii.Device = gpu.device;
    ii.QueueFamily = gpu.family;
    ii.Queue = gpu.queue;
    ii.DescriptorPoolSize = 16;
    ii.MinImageCount = 2;
    ii.ImageCount = std::max(gpu.image_count, 2u);
    ii.UseDynamicRendering = true;
    ii.MinAllocationSize = 1024 * 1024;
    const VkFormat format = gpu.format;
    ii.PipelineInfoMain.PipelineRenderingCreateInfo = {VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    ii.PipelineInfoMain.PipelineRenderingCreateInfo.colorAttachmentCount = 1;
    ii.PipelineInfoMain.PipelineRenderingCreateInfo.pColorAttachmentFormats = &format;
    ii.CheckVkResultFn = [](VkResult e) { vk_check(e, "Dear ImGui"); };
    ImGui_ImplVulkan_Init(&ii);

    const auto spots = places(world);
    Camera cam = spots[0].cam;
    Sim sim(world);
    glm::dvec2 stick{0}, round{0.35, 0.2};   // the pilot's stick; the view from outside
    bool outside = false;
    auto land = [&] { sim.enter(cam.pos - glm::normalize(-world.gravity(cam.pos)) * Sim::EYES, cam.forward()); };
    bool run = true, held = false, info = true;
    auto hold = [&](bool on) {
        held = on;
        SDL_SetWindowRelativeMouseMode(w.window, on);
    };
    auto last = Clock::now();
    double smooth = 1 / 60.0;
    while (run) {
        Camera::Input in;
        Walk walk;
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            ImGui_ImplSDL3_ProcessEvent(&e);
            switch (e.type) {
            case SDL_EVENT_QUIT: run = false; break;
            case SDL_EVENT_WINDOW_FOCUS_LOST: hold(false); break;
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
                if (held && sim.present() && sim.person().seated)
                    break;
                if (held)
                    hurl(sim, cam, e.button.button == SDL_BUTTON_RIGHT ? Thing::Box : Thing::Ball, 14);
                else if (!ImGui::GetIO().WantCaptureMouse)
                    hold(true);
                break;
            case SDL_EVENT_MOUSE_MOTION:
                if (held) in.look += glm::dvec2(e.motion.xrel, e.motion.yrel) * 0.0018;
                break;
            case SDL_EVENT_MOUSE_WHEEL:
                if (sim.present() && sim.person().seated) {
                    sim.computer().limit = std::clamp(sim.computer().limit * std::pow(1.2, e.wheel.y), 5.0, 8000.0);
                    break;
                }
                cam.speed_scale = std::clamp(cam.speed_scale * std::pow(1.2, e.wheel.y), 0.05, 20.0); break;
            case SDL_EVENT_KEY_DOWN:
                if (e.key.repeat) break;
                if (e.key.scancode == SDL_SCANCODE_ESCAPE) {
                    if (held) hold(false);
                    else run = false;
                }
                if (sim.present() && sim.person().seated) {
                    ship::Computer& pc = sim.computer();
                    bool taken = true;
                    switch (e.key.scancode) {
                    case SDL_SCANCODE_X: sim.stand_up(); break;
                    case SDL_SCANCODE_C: pc.assist = !pc.assist; break;
                    case SDL_SCANCODE_I: pc.engines = !pc.engines; break;
                    case SDL_SCANCODE_G: pc.gear_down = !pc.gear_down; break;
                    case SDL_SCANCODE_O: sim.toggle_ramp(); break;
                    case SDL_SCANCODE_T: outside = !outside, round = {0.35, 0.2}; break;
                    case SDL_SCANCODE_K:   // the first lift thruster dies, or lives again
                        for (auto& j : pc.jets)
                            if (j.push.y > 0.5) {
                                j.works = j.works > 0 ? 0 : 1;
                                break;
                            }
                        break;
                    case SDL_SCANCODE_F: case SDL_SCANCODE_B: case SDL_SCANCODE_J: case SDL_SCANCODE_E: case SDL_SCANCODE_SPACE: break;
                    default: taken = false;
                    }
                    if (taken) break;
                }
                if (e.key.scancode == SDL_SCANCODE_E && sim.present()) {
                    sim.use();
                    stick = {0, 0};
                    outside = false;
                }
                if (e.key.scancode == SDL_SCANCODE_J) call_ship(sim, world, cam, 18);
                if (e.key.scancode == SDL_SCANCODE_F) {
                    if (sim.present()) sim.leave();
                    else land();
                }
                if (e.key.scancode == SDL_SCANCODE_SPACE) walk.jump = true;
                if (e.key.scancode == SDL_SCANCODE_B) pile(sim, world, cam, 8);
                if (e.key.scancode == SDL_SCANCODE_C) sim.clear();
                if (e.key.scancode == SDL_SCANCODE_F1) info = !info;
                if (e.key.scancode == SDL_SCANCODE_F11) SDL_SetWindowFullscreen(w.window, !(SDL_GetWindowFlags(w.window) & SDL_WINDOW_FULLSCREEN));
                if (e.key.scancode >= SDL_SCANCODE_1 && e.key.scancode < SDL_SCANCODE_1 + int(spots.size())) {
                    const double scale = cam.speed_scale;
                    cam = spots[e.key.scancode - SDL_SCANCODE_1].cam;
                    cam.speed_scale = scale;
                    // On one's feet in the places to stand, flying in the others.
                    sim.leave();
                    if (cam.pos == spots[3].cam.pos || cam.pos == spots[5].cam.pos) {
                        land();
                        call_ship(sim, world, cam, 18);
                    }
                }
                break;
            default: break;
            }
        }
        const auto now = Clock::now();
        const double dt = std::min(std::chrono::duration<double>(now - last).count(), 0.1);
        last = now;
        smooth += (dt - smooth) * 0.05;

        const bool* k = SDL_GetKeyboardState(nullptr);
        auto axis = [&](SDL_Scancode plus, SDL_Scancode minus) { return double(k[plus]) - double(k[minus]); };
        in.move = {axis(SDL_SCANCODE_D, SDL_SCANCODE_A), axis(SDL_SCANCODE_SPACE, SDL_SCANCODE_LCTRL), axis(SDL_SCANCODE_S, SDL_SCANCODE_W)};
        in.roll = axis(SDL_SCANCODE_E, SDL_SCANCODE_Q);
        in.fast = k[SDL_SCANCODE_LSHIFT];
        const bool flying = sim.present() && sim.person().seated;
        if (flying) {
            if (k[SDL_SCANCODE_LALT] || (SDL_GetMouseState(nullptr, nullptr) & SDL_BUTTON_MMASK)) {
                if (outside) round = {round.x + in.look.x, glm::clamp(round.y + in.look.y, -1.4, 1.4)};
                else walk.look = in.look;
                sim.want(walk);
            } else {
                // The mouse holds a stick that stays where it is put.
                stick += in.look * 1.1;
                if (glm::length(stick) > 1) stick = glm::normalize(stick);
            }
            const double off = glm::length(stick), use = off > 0.06 ? std::pow((off - 0.06) / 0.94, 1.5) / off : 0;
            sim.fly({.move = in.move, .turn = {-stick.y * use, stick.x * use, in.roll}});
        } else if (sim.present()) {
            walk.move = {in.move.x, -in.move.z};
            walk.look = in.look;
            walk.run = in.fast;
            sim.want(walk);
        } else {
            cam.step(world, in, dt);
        }
        sim.advance(dt);
        Person me;
        if (sim.present()) {
            me = sim.person();
            cam.pos = me.eyes;
            cam.rot = me.rot;
            cam.vel = me.vel;
            if (flying && outside) {
                const ShipState h = sim.ship();
                const glm::dquat q = h.rot * glm::angleAxis(-round.x, dvec3(0, 1, 0)) * glm::angleAxis(-round.y, dvec3(1, 0, 0));
                cam.pos = h.pos + h.rot * dvec3(0, 1.2, 0) + q * dvec3(0, 0, 22);
                const double under = world.nearest(cam.pos).altitude(cam.pos);
                if (under < 1) cam.pos += me.up * (1 - under);
                cam.rot = q;
            }
        }

        ImGui_ImplVulkan_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
        if (info) {
            const Body& b = world.nearest(cam.pos);
            ImGui::SetNextWindowPos({12, 12});
            ImGui::SetNextWindowBgAlpha(0.45f);
            ImGui::Begin("info", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav);
            ImGui::Text("%s, %s above the ground", b.name, metres(b.altitude(cam.pos)).c_str());
            ImGui::Text("speed %s/s  (wheel: x%.2f)", metres(glm::length(cam.vel)).c_str(), cam.speed_scale);
            ImGui::Text("gravity %.2f m/s2, %s", me.aboard ? ship::ROOM_GRAVITY : glm::length(world.gravity(cam.pos)), !sim.present() ? "flying" : me.aboard ? "aboard" : me.on_ground ? "on foot" : "falling");
            ImGui::Text("%zu things, %zu moving, physics %.2f ms a step", sim.stats.things, sim.stats.awake, sim.stats.ms);
            ImGui::Text("%.0f frames/s, card %.1f ms", 1 / smooth, gpu.gpu_ms);
            ImGui::Text("%zu patches, %zu awaited, %zu kept", r.stats.patches, r.stats.missing, r.stats.resident);
            ImGui::SliderFloat("exposure", &r.exposure, 0.2f, 50, "%.1f", ImGuiSliderFlags_Logarithmic);
            if (!flying) ImGui::TextDisabled("J: call the ship   E: use doors, ramp, seat\nF: fly / on foot   WASD, Space, Shift: move, jump, run\nclick: look, then throw a ball, right: a crate\nB: pile of crates   C: clear   flying: Space Ctrl up down, Q E roll\n1-6: places   F1: this   F11: full screen   Esc: mouse, then quit");
            ImGui::End();
        }
        if (flying) flight_display(world, sim, cam, stick, outside);
        else if (sim.present()) {
            const Sim::Use u = sim.in_reach();
            const ShipState h = sim.ship();
            const char* hint = u == Sim::Use::Seat ? "E  sit down" : u == Sim::Use::Door ? (h.door_wanted ? "E  shut the door" : "E  open the door")
                             : u == Sim::Use::Ramp ? (h.ramp_wanted ? "E  shut the ramp" : "E  open the ramp") : nullptr;
            const ImVec2 size = ImGui::GetIO().DisplaySize;
            ImDrawList* d = ImGui::GetForegroundDrawList();
            d->AddCircleFilled({size.x / 2, size.y / 2}, 2, IM_COL32(255, 255, 255, 140));
            if (hint) {
                const ImVec2 w = ImGui::CalcTextSize(hint);
                d->AddRectFilled({size.x / 2 - w.x / 2 - 8, size.y / 2 + 22}, {size.x / 2 + w.x / 2 + 8, size.y / 2 + 30 + w.y}, IM_COL32(0, 0, 0, 150), 4);
            }
            if (hint) d->AddText({size.x / 2 - ImGui::CalcTextSize(hint).x / 2, size.y / 2 + 26}, IM_COL32(255, 255, 255, 230), hint);
        }
        ImGui::Render();
        if (!r.draw({cam, sim.things(), sim.present() && !me.seated ? &me : nullptr, sim.ship_parts(), sim.ship()}, [](VkCommandBuffer cmd) { ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), cmd); })) SDL_Delay(10);
    }
    vkDeviceWaitIdle(gpu.device);
    ImGui_ImplVulkan_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
}

int main(int argc, char** argv) {
    Options o;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        const char* next = i + 1 < argc ? argv[i + 1] : nullptr;
        if (a == "--shots" && next) o.shots = argv[++i];
        else if (a == "--descent" && next) o.descent = argv[++i];
        else if (a == "--size" && next && sscanf(next, "%ux%u", &o.size.width, &o.size.height) == 2 && o.size.width && o.size.height) ++i;
        else if (a == "--no-vsync") o.vsync = false;
        else if (a == "--validate") o.validate = true;
        else {
            fprintf(stderr, "yd [--size 1600x900] [--no-vsync] [--validate] [--shots folder | --descent folder]\n");
            return 2;
        }
    }
    try {
        const World world;
        if (!o.shots.empty()) shots(o, world);
        else if (!o.descent.empty()) descent(o, world);
        else play(o, world);
    } catch (const std::exception& e) {
        fprintf(stderr, "%s\n", e.what());
        return 1;
    }
    if (Gpu::complaints) fprintf(stderr, "%d complaints from the validation layer\n", Gpu::complaints);
    return Gpu::complaints != 0;
}
