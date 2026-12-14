#include "figure.h"
#include "menu.h"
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
#include <deque>
#include <filesystem>
#include <stdexcept>

using glm::dvec3;
using Clock = std::chrono::steady_clock;

struct Options {
    std::string shots, descent;
    VkExtent2D size{1600, 900};
    bool vsync = true, validate = false;
};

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

// Where the gun is held, as seen from the eyes. `kick` runs from 1 to 0 after a shot, `out` from 0 to 1 while it is drawn.
struct Gun {
    dvec3 at;
    glm::dquat rot;
};
static Gun hold_gun(const Person& me, double kick, double out) {
    return {me.eyes + me.rot * dvec3(0.21, -0.23 - (1 - out) * 0.35, -0.50 + kick * 0.08),
            me.rot * glm::angleAxis(0.07 + (1 - out) * -0.9, dvec3(1, 0, 0)) * glm::angleAxis(0.05, dvec3(0, 1, 0))};
}
// Where the hands belong: on the ship's sticks, round the gun's grip, at the sides of what is carried.
static std::array<Hand, 2> hands_for(const Sim& sim, const Person& me, const Gun* gun) {
    std::array<Hand, 2> h;   // left, right
    if (me.seated) {
        const ShipState s = sim.ship();
        for (int i = 0; i < 2; ++i) {
            const double side = i ? 1 : -1;
            h[size_t(i)] = {true, s.pos + s.rot * dvec3(side * 0.39, 0.885, -3.435), s.rot * dvec3(-side * 0.1, -0.15, -1), s.rot * dvec3(side, 0.25, 0)};
        }
        return h;
    }
    if (gun) {
        h[1] = {true, gun->at + gun->rot * dvec3(0.028, -0.105, 0.215), gun->rot * dvec3(-0.08, -0.12, -1), gun->rot * dvec3(1, 0.1, 0)};
        return h;
    }
    const Held held = sim.held();
    if (!held.id) return h;
    const Thing t = sim.thing(held.id);
    const dvec3 right = me.rot * dvec3(1, 0, 0), ahead = me.rot * dvec3(0, 0, -1);
    double wide = t.half.x;
    if (t.kind == Thing::Box) {
        wide = 0;
        for (int i = 0; i < 3; ++i) wide += std::abs(glm::dot(glm::mat3_cast(t.rot)[i], right)) * double(t.half[i]);
    }
    for (int i = 0; i < 2; ++i) {
        const dvec3 out = right * (i ? 1.0 : -1.0);
        h[size_t(i)] = {true, held.pos + out * (wide + 0.03) - ahead * 0.12 - me.up * 0.05, glm::normalize(ahead - out * 0.12), out};
    }
    return h;
}
// near: seen with the eyes of who holds it.
static std::vector<Thing> gun_parts(const Gun& gun, const Held& held, double kick, double time, bool near) {
    std::vector<Thing> all;
    const glm::dquat& hand = gun.rot;
    const double use = held.id ? 0.35 + 0.65 * held.strain : 0.12;
    const glm::vec3 glow = glm::mix(glm::vec3(0.15f, 0.65f, 1.0f), glm::vec3(1.0f, 0.35f, 0.08f), float(held.id ? glm::smoothstep(0.5, 1.0, held.strain) : 0));
    auto put = [&](Thing::Kind k, const dvec3& at, const glm::vec3& half, const glm::vec3& color, const glm::dquat& turn = {1, 0, 0, 0}) {
        all.push_back({k, 0, gun.at + hand * at, hand * turn, half, color, 0, false, false, near});
    };
    const glm::vec3 dark(0.06f, 0.065f, 0.07f), pale(0.42f, 0.43f, 0.42f), orange(0.62f, 0.20f, 0.03f);
    put(Thing::Plain, {0, 0, 0.02}, {0.045f, 0.055f, 0.17f}, pale);
    put(Thing::Plain, {0, 0.062, 0.03}, {0.026f, 0.012f, 0.14f}, dark);
    put(Thing::Plain, {0, -0.02, -0.20}, {0.030f, 0.030f, 0.09f}, dark);
    put(Thing::Plain, {0, -0.12, 0.12}, {0.024f, 0.075f, 0.034f}, dark, glm::angleAxis(0.3, dvec3(1, 0, 0)));
    put(Thing::Plain, {0, 0, 0.11}, {0.050f, 0.035f, 0.05f}, orange);
    for (int i = 0; i < 3; ++i) {   // three claws round the mouth, opening with use
        const glm::dquat round = glm::angleAxis(i * 2.0943951 + 0.5236, dvec3(0, 0, 1));
        put(Thing::Plain, dvec3(0, -0.02, -0.33) + round * dvec3(0, 0.052 + 0.03 * use, 0), {0.012f, 0.010f, 0.08f}, pale, round * glm::angleAxis(0.25 * use, dvec3(1, 0, 0)));
    }
    put(Thing::Lamp, {0, -0.02, -0.293}, {0.020f, 0.020f, 0.006f}, glow * float(0.6 + 1.6 * use));
    for (double s : {-1.0, 1.0}) put(Thing::Lamp, {s * 0.046, 0.02, 0.0}, {0.001f, 0.006f, 0.08f}, glow * float(0.3 + use));
    if (held.id) {
        const dvec3 from = gun.at + hand * dvec3(0, -0.02, -0.34);
        const glm::dquat along(dvec3(0, 0, 1), glm::normalize(held.pos - from));
        for (int i = 0; i < 4; ++i) {   // strands that part towards the thing and wind round each other
            const double t = time * 7 + i * 2.0943951;
            const dvec3 to = held.pos + along * dvec3(std::cos(t), std::sin(t), 0) * (i < 3 ? 0.16 : 0.0), way = to - from;
            const double len = glm::length(way);
            const float thick = i < 3 ? 0.007f : 0.016f;
            all.push_back({Thing::Flame, 0, from + way * 0.5, glm::normalize(glm::dquat(dvec3(0, 0, 1), way / len)), glm::vec3(thick, thick, float(len / 2)), glow * (i < 3 ? 1.0f : 0.35f), 0});
        }
    }
    if (kick > 0.02) put(Thing::Flame, {0, -0.02, -0.5}, glm::vec3(0.06f, 0.06f, 0.3f), glow * float(6 * kick), glm::angleAxis(3.14159265, dvec3(0, 1, 0)));
    return all;
}
// Round who walks, with Alt: across and up from behind them, while they go on facing their way.
static Camera around(const Sim& sim, const Person& me, const glm::dvec2& turn) {
    const dvec3 level = me.rot * dvec3(1, 0, 0), back = glm::normalize(glm::cross(level, me.up));
    const glm::dquat stand = glm::normalize(glm::quat_cast(glm::dmat3(glm::cross(me.up, back), me.up, back)));
    Camera c;
    c.rot = stand * glm::angleAxis(-turn.x, dvec3(0, 1, 0)) * glm::angleAxis(-turn.y, dvec3(1, 0, 0));
    c.vel = me.vel;
    const dvec3 middle = me.feet + me.up * 1.15, to = middle + c.rot * dvec3(0, 0, 2.9);
    const double far = sim.ray(middle, to);
    c.pos = glm::mix(middle, to, far < 1 ? std::max(0.15, far - 0.06) : 1.0);
    return c;
}
// Over the right shoulder of who walks, as near as walls allow.
static Camera behind(const Sim& sim, const Person& me) {
    Camera c;
    c.rot = me.rot;
    c.vel = me.vel;
    const dvec3 side = me.eyes + me.rot * dvec3(0.62, 0, 0), to = me.rot * dvec3(0.62, 0.15, 2.5);
    const dvec3 from = glm::mix(me.eyes, side, std::max(0.0, sim.ray(me.eyes, side) - 0.2));
    const double far = sim.ray(from, me.eyes + to);
    c.pos = glm::mix(from, me.eyes + to, far < 1 ? std::max(0.0, far - 0.06) : 1.0);
    return c;
}
// Into the pilot's seat of a ship that hangs `above` metres over a place.
static void take_off(Sim& sim, const dvec3& from, const dvec3& front, double above) {
    sim.put_ship(from, front, above);
    sim.board();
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
    r.hurry();
    int n = 0;
    struct Shot {
        std::string name;
        Scene scene;
    };
    std::vector<Shot> all;
    const auto spots = places(world);
    for (const Place& p : spots) all.push_back({p.name, {p.cam, {}, nullptr}});
    Person people[2];
    std::deque<Pose> bodies;
    std::deque<Person> persons;
    // Goes on for a while and keeps the body as it is then.
    auto follow = [&](Sim& sim, double seconds, bool own, bool gun = false, const Walk& w = {}, bool other = false) {
        Figure f;
        if (other) f.wears[ForearmLeft] = f.wears[ForearmRight] = f.wears[ShinLeft] = f.wears[ShinRight] = 1, f.wears[Pack] = -1;
        const int pictures = std::max(int(seconds * 60), 1);
        for (int i = 0; i < pictures; ++i) {
            sim.want(w);
            sim.advance(1 / 60.0);
            const Person me = sim.person();
            const Gun g = hold_gun(me, 0, 1);
            f.follow(sim, me, hands_for(sim, me, gun ? &g : nullptr), own, 1 / 60.0);
        }
        bodies.push_back(f.pose());
        bodies.back().near_arms = own && gun ? 1 : 0;
        return &bodies.back();
    };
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
        const Pose* body = follow(sim, 75 / 120.0, true);
        people[k] = sim.person();
        c.pos = people[k].eyes;
        all.push_back({k ? "moon, a ball into crates" : "planet, a ball into crates", {c, sim.things(), &people[k], {}, {}, {}, body}});
    }
    // The ship: landed, from its seat, its hold, and from outside in flight.
    Person seen[24];
    int k = 0;
    auto keep = [&](const char* name, const Sim& sim, const Camera& c, bool person) {
        seen[k] = sim.person();
        all.push_back({name, {c, sim.things(), person ? &seen[k] : nullptr, sim.flames(), sim.ship()}});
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
        call_ship(sim, world, c, 20);
        sim.toggle_ramp();
        sim.toggle_door();
        steps(sim, 5);
        keep(m ? "moon, the ship has landed" : "planet, the ship has landed", sim, from_ship(sim, {-8.5, 1.5, 13.5}, {0.6, 0.9, 0}), false);
        keep(m ? "moon, the ship from ahead" : "planet, the ship from ahead", sim, from_ship(sim, {7.5, 2.6, -11.5}, {0, 0.9, -1}), false);
        if (m) continue;
        keep("an engine close by", sim, from_ship(sim, {5.2, 1.3, -1.6}, {2.6, 0.5, 2.2}), false);
        for (int i = 0; i < 5; ++i) {
            const ShipState h = sim.ship_now();
            sim.add({.pos = h.pos + h.rot * dvec3(i < 3 ? 1.25 : 1.2, i < 3 ? 0.36 : 1.1, i < 3 ? 0.2 + i * 0.95 : 0.6 + (i - 3) * 1.0), .rot = h.rot, .half = glm::vec3(0.35f), .color = paint(i + 1)});
        }
        steps(sim, 2);
        keep("inside the hold", sim, from_ship(sim, {-1.2, 1.68, 4.4}, {0.25, 1.0, -1.7}), false);
    }
    {
        Sim sim(world);
        take_off(sim, spots[2].cam.pos, spots[2].cam.forward(), 900);
        sim.computer().limit = 160;
        sim.computer().gear_down = false;
        sim.fly({.move = {0, 0.1, -1}, .turn = {0, 0, 0}});
        steps(sim, 12);
        sim.fly({.move = {0, 0.1, -1}, .turn = {0.0, 0.3, 0.35}});
        steps(sim, 0.8);
        const Pose* body = follow(sim, 0.02, true);   // moves on a little, so it goes before the pictures
        Camera c;
        c.pos = sim.person().eyes;
        c.rot = sim.person().rot;
        keep("from the pilot's seat", sim, c, false);
        all.back().scene.body = body;
        c.rot = c.rot * glm::angleAxis(-0.75, dvec3(1, 0, 0));
        keep("down at the sticks", sim, c, false);
        all.back().scene.body = body;
        body = follow(sim, 0.02, false);
        keep("the cockpit", sim, from_ship(sim, {0.75, 1.65, -2.2}, {-0.25, 0.95, -4.4}), false);
        all.back().scene.body = body;
        keep("the pilot", sim, from_ship(sim, {1.15, 1.45, -4.35}, {0.0, 0.95, -3.4}), false);
        all.back().scene.body = body;
        sim.fly({.move = {0, 1, -1}});
        steps(sim, 0.4);
        keep("the ship in flight", sim, from_ship(sim, {-11, 4.5, 17}, {0.5, 0.8, 0}), false);
    }
    for (int m = 0; m < 2; ++m) {   // the gravity gun: a crate near the ship, and something heavy on the moon
        Sim sim(world);
        Camera c = spots[m ? 5 : 3].cam;
        sim.enter(c.pos - glm::normalize(c.pos - world.nearest(c.pos).pos) * Sim::EYES, c.forward());
        call_ship(sim, world, c, 20);
        const dvec3 at = c.pos + c.forward() * 5.0;
        const uint32_t id = sim.add({.pos = at, .rot = c.rot, .half = glm::vec3(m ? 0.8f : 0.45f), .color = paint(m ? 1 : 5), .density = m ? 900.0f : 150.0f});
        sim.step();
        const dvec3 d = glm::conjugate(sim.person_now().rot) * glm::normalize(sim.thing(id).pos - sim.person_now().eyes);
        sim.want({.look = {std::atan2(d.x, -d.z), -std::asin(d.y)}});
        sim.grab(GUN);
        sim.want({.look = {0.1, -0.12}});
        const Pose* body = follow(sim, 1, true, true);
        c.pos = sim.person().eyes;
        c.rot = sim.person().rot;
        keep(m ? "moon, the gun lifts 3.7 t" : "planet, the gun lifts a crate", sim, c, true);
        all.back().scene.extra = gun_parts(hold_gun(sim.person(), 0, 1), sim.held(), 0, 0.3, true);
        all.back().scene.body = body;
        if (m) continue;
        const Pose* armed = follow(sim, 0.5, false, true);
        const Person me = sim.person();
        persons.push_back(me);
        Camera o;
        o.pos = me.eyes + me.rot * dvec3(1.0, 0.1, -0.9);
        o.look_along(me.eyes + me.rot * dvec3(0.05, -0.45, -0.3) - o.pos, me.up);
        all.push_back({"the gun from outside", {o, sim.things(), &persons.back(), sim.flames(), sim.ship(), gun_parts(hold_gun(me, 0, 1), sim.held(), 0, 0.3, false), armed}});
    }
    {   // carried by hand
        Sim sim(world);
        const Camera& c = spots[3].cam;
        const dvec3 up = glm::normalize(c.pos - world.nearest(c.pos).pos);
        sim.enter(c.pos - up * Sim::EYES, c.forward());
        Person me = sim.person_now();
        sim.add({.pos = me.eyes + me.rot * dvec3(0, 0, -1.2), .rot = me.rot, .half = glm::vec3(0.22f), .color = paint(1)});
        sim.step();
        sim.grab(HANDS);
        const Pose* body = follow(sim, 1.5, false);
        me = sim.person();
        persons.push_back(me);
        Camera o;
        o.pos = me.eyes + me.rot * dvec3(1.6, 0.2, -1.6);
        o.look_along(me.eyes + me.rot * dvec3(0, -0.4, -0.5) - o.pos, me.up);
        all.push_back({"a crate in both hands", {o, sim.things(), &persons.back(), {}, {}, {}, body}});
        all.push_back({"from behind, as T shows it", {behind(sim, me), sim.things(), &persons.back(), {}, {}, {}, body}});
    }
    {   // the suit
        const struct {
            const char* name;
            int where;
            Walk walk;
            double seconds;
            dvec3 eye, at;   // from the feet: right, up, back
            bool own;
            double sun = -0.7;   // which way one faces from it
            bool other = false;  // the other kind of every part, and no pack
        } views[] = {
            {"the suit from ahead", 3, {}, 2, {-1.1, 1.5, -2.7}, {0, 0.95, 0}, false},
            {"the suit from behind", 3, {}, 2, {1.0, 1.6, 2.2}, {0, 0.95, 0}, false, 2.4},
            {"helmet and shoulder", 3, {}, 2, {-0.55, 1.62, -0.95}, {0.02, 1.48, 0}, false},
            {"elbow and glove", 3, {}, 2, {0.95, 1.3, 0.55}, {0.22, 1.12, 0}, false, 2.2},
            {"knees and boots", 3, {}, 2, {-0.8, 0.65, -1.2}, {0, 0.40, 0}, false},
            {"the other parts, no pack", 3, {}, 2, {-0.9, 1.1, -1.9}, {0, 0.85, 0}, false, -0.7, true},
            {"walking", 3, {{0, 1}}, 2.55, {-2.6, 1.2, -1.4}, {0, 0.95, 0}, false},
            {"running", 3, {{0, 1}, {}, true}, 2.3, {-3.0, 1.0, -1.0}, {0, 0.95, 0}, false},
            {"jumping on the moon", 5, {{0, 1}, {}, true, true}, 1.1, {-3.0, 0.8, -1.6}, {0, 0.95, 0}, false},
            {"down at oneself", 3, {{0, 1}}, 1.9, {}, {}, true},
        };
        for (const auto& v : views) {
            Sim sim(world);
            const Camera& c = spots[size_t(v.where)].cam;
            const dvec3 up = glm::normalize(c.pos - world.nearest(c.pos).pos), sun = glm::normalize(-c.pos), low = glm::normalize(sun - up * glm::dot(sun, up));
            // The sun comes from ahead and the left.
            sim.enter(c.pos - up * Sim::EYES, glm::angleAxis(v.sun, up) * low);
            const Pose* body = follow(sim, v.seconds, v.own, false, v.walk, v.other);
            const Person me = sim.person();
            persons.push_back(me);
            Camera o;
            const dvec3 ahead = glm::normalize(me.rot * dvec3(0, 0, -1) - me.up * glm::dot(me.rot * dvec3(0, 0, -1), me.up));
            const glm::dmat3 to(glm::cross(ahead, me.up), me.up, -ahead);
            o.pos = v.own ? me.eyes : me.feet + to * v.eye;
            o.look_along(v.own ? ahead * 0.45 - me.up : to * (v.at - v.eye), v.own ? ahead : me.up);
            all.push_back({v.name, {o, {}, &persons.back(), {}, {}, {}, body}});
        }
    }
    const Body &pl = world.bodies[0], &mo = world.bodies[1];
    all.push_back({"planet, low sun, 3 km up", {low_sun(pl, 0.12, 3000, 1.2)}});
    all.push_back({"planet, into the setting sun", {low_sun(pl, 0.03, 1.7, 0.15)}});
    all.push_back({"planet, dusk", {low_sun(pl, -0.06, 800, 0.3)}});
    all.push_back({"moon, low sun, 3 km up", {low_sun(mo, 0.10, 3000, 1.2)}});
    all.push_back({"planet, edge of night from space", {low_sun(pl, 0.1, 300e3, 1.6, 0.6)}});
    for (const Shot& p : all) {
        const auto t0 = Clock::now();
        int settled = 0;
        while (settled < 24) {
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
    bool outside = false;                    // sees ship or person from behind
    Figure figure;
    Pose shown;
    bool circling = false;                   // on foot, Alt looks at the person from all sides
    glm::dvec2 circle{0, 0.1};
    char* folder = SDL_GetPrefPath(nullptr, "yd");
    Menu menu(world, std::string(folder ? folder : "") + "places.txt");
    SDL_free(folder);
    bool gun = false, turning = false, was_open = false;
    double kick = 0, drawn = 0, veil = 0, veiled = 0, time = 0;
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
            if (menu.open) {       // all keys belong to it
                if (e.type == SDL_EVENT_QUIT) run = false;
                if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && (e.key.scancode == SDL_SCANCODE_ESCAPE || (e.key.scancode == SDL_SCANCODE_M && !ImGui::GetIO().WantTextInput))) {
                    menu.open = false;
                    hold(true);
                }
                continue;
            }
            switch (e.type) {
            case SDL_EVENT_QUIT: run = false; break;
            case SDL_EVENT_WINDOW_FOCUS_LOST: hold(false); break;
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
                if (held && sim.present() && sim.person().seated)
                    break;
                if (held && sim.present() && (gun || sim.held().id)) {
                    // Hands throw with the left button; the gun holds with it and throws with the right one.
                    const bool left = e.button.button == SDL_BUTTON_LEFT, right = e.button.button == SDL_BUTTON_RIGHT;
                    if ((gun && right) || (!gun && left)) {
                        sim.fling(gun ? GUN : HANDS);
                        kick = 1;
                    } else if (!left && !right) {
                    } else if (sim.held().id) {
                        sim.let_go();
                    } else if (gun) {
                        sim.grab(GUN);
                    }
                    break;
                }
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
                if (sim.present()) sim.reach_out(e.wheel.y * 0.6);
                else cam.speed_scale = std::clamp(cam.speed_scale * std::pow(1.2, e.wheel.y), 0.05, 20.0);
                break;
            case SDL_EVENT_KEY_DOWN:
                if (e.key.repeat) break;
                if (e.key.scancode == SDL_SCANCODE_ESCAPE) {
                    if (held) hold(false);
                    else run = false;
                }
                if (e.key.scancode == SDL_SCANCODE_M) {
                    menu.show(sim, cam);
                    hold(false);
                    break;
                }
                if (e.key.scancode == SDL_SCANCODE_J && sim.present() && sim.person().aboard) {
                    right_ship(sim, world);
                    break;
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
                    if (sim.held().id) {
                        sim.let_go();
                    } else if (const Target t = sim.aim(HANDS); t.id && t.weight < HANDS.force) {
                        gun = false;
                        sim.grab(HANDS);
                    } else {
                        sim.use();
                        stick = {0, 0};
                        outside = false;
                    }
                }
                if (e.key.scancode == SDL_SCANCODE_T && sim.present()) outside = !outside;
                if (e.key.scancode == SDL_SCANCODE_G && sim.present()) {
                    gun = !gun;
                    sim.let_go();
                }
                if (e.key.scancode == SDL_SCANCODE_J && !(sim.present() && sim.person().aboard)) call_ship(sim, world, cam, 20);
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
                    if (spots[size_t(e.key.scancode - SDL_SCANCODE_1)].stand) {
                        land();
                        call_ship(sim, world, cam, 20);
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

        static const bool none[SDL_SCANCODE_COUNT] = {};
        const bool* k = menu.open ? none : SDL_GetKeyboardState(nullptr);
        time += dt;
        kick *= std::exp(-dt * 9);
        auto axis = [&](SDL_Scancode plus, SDL_Scancode minus) { return double(k[plus]) - double(k[minus]); };
        in.move = {axis(SDL_SCANCODE_D, SDL_SCANCODE_A), axis(SDL_SCANCODE_SPACE, SDL_SCANCODE_LCTRL), axis(SDL_SCANCODE_S, SDL_SCANCODE_W)};
        in.roll = axis(SDL_SCANCODE_E, SDL_SCANCODE_Q);
        in.fast = k[SDL_SCANCODE_LSHIFT];
        const bool flying = sim.present() && sim.person().seated;
        circling = false;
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
            turning = k[SDL_SCANCODE_R] && sim.held().id;
            circling = k[SDL_SCANCODE_LALT];
            if (circling) circle = {circle.x + in.look.x, glm::clamp(circle.y + in.look.y, -1.2, 1.4)};
            else circle = {0, 0.1};
            if (circling) {
            } else if (turning) sim.turn_held(in.look * 1.5);   // R turns the thing instead of the head
            else walk.look = in.look;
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
        }
        Camera view = cam;         // what one sees with; cam stays in the eyes
        if (sim.present()) {
            if (circling) view = around(sim, me, circle);
            else if (outside && !flying) view = behind(sim, me);
            if (flying && outside) {
                const ShipState h = sim.ship();
                const glm::dquat q = h.rot * glm::angleAxis(-round.x, dvec3(0, 1, 0)) * glm::angleAxis(-round.y, dvec3(1, 0, 0));
                view.pos = h.pos + h.rot * dvec3(0, 1.2, 0) + q * dvec3(0, 0, 22);
                const double under = world.nearest(view.pos).altitude(view.pos);
                if (under < 1) view.pos += me.up * (1 - under);
                view.rot = q;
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
            ImGui::Text("speed %s/s", metres(glm::length(cam.vel)).c_str());
            ImGui::Text("gravity %.2f m/s2, %s", me.aboard ? ship::ROOM_GRAVITY : glm::length(world.gravity(cam.pos)), !sim.present() ? "flying" : me.aboard ? "aboard" : me.on_ground ? "on foot" : "falling");
            ImGui::Text("%zu things, %zu moving, physics %.2f ms a step", sim.stats.things, sim.stats.awake, sim.stats.ms);
            ImGui::Text("%.0f frames/s, card %.1f ms", 1 / smooth, gpu.gpu_ms);
            ImGui::Text("%zu patches, %zu awaited, %zu kept", r.stats.patches, r.stats.missing, r.stats.resident);
            ImGui::SliderFloat("exposure", &r.exposure, 0.1f, 10, "%.1f", ImGuiSliderFlags_Logarithmic);
            // Parts of the body that there are more kinds of; both sides alike. The mouse gets here after Esc.
            if (sim.present()) {
                const BodyFile& f = body_file();
                auto choose = [&](const char* what, Slot left, Slot right) {
                    const auto fit = f.fitting(left);
                    int& now = figure.wears[left];
                    ImGui::SetNextItemWidth(140);
                    if (ImGui::BeginCombo(what, now < 0 ? "none" : f.parts[size_t(fit[size_t(now)])].name.c_str())) {
                        for (int i = 0; i < int(fit.size()); ++i)
                            if (ImGui::Selectable(f.parts[size_t(fit[size_t(i)])].name.c_str(), i == now)) now = i;
                        ImGui::EndCombo();
                    }
                    figure.wears[right] = now;
                };
                choose("forearms", ForearmLeft, ForearmRight);
                choose("shins", ShinLeft, ShinRight);
                bool pack = figure.wears[Pack] >= 0;
                if (ImGui::Checkbox("backpack", &pack)) figure.wears[Pack] = pack ? 0 : -1;
            }
            if (!flying) ImGui::TextDisabled("M: go to   J: call the ship   E: use, pick up\nF: fly / on foot   WASD, Space, Shift: move, jump, run   T: from outside, Alt: look round yourself\nG: gravity gun   left: hold, right: throw, wheel: distance, R: turn\nno gun, click: look, then throw a ball, right: a crate\nB: pile of crates   C: clear   flying: Space Ctrl up down, Q E roll\n1-6: places   F1: this   F11: full screen   Esc: mouse, then quit");
            ImGui::End();
        }
        if (menu.open) {           // nothing over the map
        } else if (flying) flight_display(world, sim, view, stick, outside);
        else if (sim.present()) {
            const Sim::Use u = sim.in_reach();
            const ShipState h = sim.ship();
            const Held h_now = sim.held();
            const Target t = h_now.id ? Target{} : sim.aim(gun ? GUN : HANDS);
            char words[160] = "";
            if (h_now.id) {
                snprintf(words, sizeof words, "%.0f kg%s", h_now.mass, h_now.weight > (gun ? GUN : HANDS).force ? ", too heavy to lift here" : gun ? "    left: let go    right: throw    wheel: distance    R: turn" : "    E: put down    click: throw    R: turn");
            } else if (t.id && gun) {
                snprintf(words, sizeof words, "%.0f kg, %.0f m%s", t.mass, t.distance, t.weight > GUN.force ? ", too heavy to lift here" : "    left: hold    right: push");
            } else if (t.id) {
                if (t.weight < HANDS.force) snprintf(words, sizeof words, "E  pick up, %.0f kg", t.mass);
                else snprintf(words, sizeof words, "%.0f kg, too heavy for hands", t.mass);
            }
            const bool thing_first = h_now.id || (t.id && (gun || t.weight < HANDS.force));
            const char* use = u == Sim::Use::Seat ? "E  sit down" : u == Sim::Use::Door ? (h.door_wanted ? "E  shut the door" : "E  open the door")
                             : u == Sim::Use::Ramp ? (h.ramp_wanted ? "E  shut the ramp" : "E  open the ramp") : nullptr;
            const char* hint = words[0] && (thing_first || !use) ? words : use;
            const ImVec2 size = ImGui::GetIO().DisplaySize;
            ImDrawList* d = ImGui::GetForegroundDrawList();
            d->AddCircleFilled({size.x / 2, size.y / 2}, 2, IM_COL32(255, 255, 255, 140));
            if (hint) {
                const ImVec2 w = ImGui::CalcTextSize(hint);
                d->AddRectFilled({size.x / 2 - w.x / 2 - 8, size.y / 2 + 22}, {size.x / 2 + w.x / 2 + 8, size.y / 2 + 30 + w.y}, IM_COL32(0, 0, 0, 150), 4);
            }
            if (hint) d->AddText({size.x / 2 - ImGui::CalcTextSize(hint).x / 2, size.y / 2 + 26}, IM_COL32(255, 255, 255, 230), hint);
        }
        if (const auto order = menu.draw(sim, cam)) {
            travel(sim, world, cam, order->to, order->way);
            stick = {0, 0};
            outside = false;
            veil = 1;
            veiled = 0;
            hold(true);
        } else if (was_open && !menu.open) {
            hold(true);            // shut with its own button
        }
        was_open = menu.open;
        // After a jump the picture comes back once the ground is there.
        if (veil > 0) {
            veiled += dt;
            ImGui::GetForegroundDrawList()->AddRectFilled({0, 0}, ImGui::GetIO().DisplaySize, IM_COL32(0, 0, 0, int(255 * std::min(veil, 1.0))));
            if (veiled > 2 || (veiled > 0.1 && r.stats.missing == 0)) veil -= dt * 3;
        }
        drawn = glm::clamp(drawn + (gun ? dt : -dt) * 5, 0.0, 1.0);
        std::vector<Thing> extra;
        const bool armed = sim.present() && !me.seated && drawn > 0;
        const Pose* body = nullptr;
        if (!sim.present()) figure.start_over();
        else {
            const Gun g = hold_gun(me, gun ? kick : 0, drawn);
            if (armed) extra = gun_parts(g, gun ? sim.held() : Held{}, gun ? kick : 0, time, !(outside || circling));
            Pose& p = shown = figure.follow(sim, me, hands_for(sim, me, armed ? &g : nullptr), !(outside || circling), dt);
            p.near_arms = armed && !outside && !circling ? 1 : 0;
            body = &p;
        }
        ImGui::Render();
        if (!r.draw({view, sim.things(), sim.present() && !me.seated ? &me : nullptr, sim.flames(), sim.ship(), extra, body}, [](VkCommandBuffer cmd) { ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), cmd); })) SDL_Delay(10);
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
