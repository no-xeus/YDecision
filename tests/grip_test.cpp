// Checks of jumping to other places and of lifting, carrying and throwing.
#include "travel.h"
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>

using glm::dquat;
using glm::dvec3;
static int failed = 0;
static void check(bool ok, const char* what, double value) {
    printf("%s  %s (%g)\n", ok ? "ok  " : "FAIL", what, value);
    failed += !ok;
}
static void run(Sim& s, double seconds, const std::function<void()>& each = {}) {
    for (int i = 0; i < int(seconds / Sim::STEP + 0.5); ++i) {
        s.step();
        if (each) each();
    }
}
static dvec3 aboard(const Sim& s, const dvec3& world) {
    const ShipState h = s.ship_now();
    return glm::conjugate(h.rot) * (world - h.pos);
}
static void look_at(Sim& s, const dvec3& p) {   // turns the person there
    for (int i = 0; i < 4; ++i) {
        const Person me = s.person_now();
        const dvec3 d = glm::conjugate(me.rot) * glm::normalize(p - me.eyes);
        s.want({.look = {std::atan2(d.x, -d.z), -std::asin(d.y)}});
    }
}
static Spot spot(const World& w, int body, Spot::At at, double above) {
    Spot s;
    s.body = body, s.at = at, s.above = above;
    s.dir = at == Spot::Ground ? level(w.bodies[size_t(body)], glm::normalize(dvec3(-0.7, 0.3, 0.6)), 3000) : glm::normalize(dvec3(-0.7, 0.3, 0.6));
    s.facing = {0, 1, 0};
    return s;
}

int main() {
    const World world;
    const Body &planet = world.bodies[0], &moon = world.bodies[1];
    Camera cam;

    printf("-- Jumping with the ship\n");
    {
        Sim s(world);
        travel(s, world, cam, spot(world, 0, Spot::Ground, 0), Way::Ship);
        check(s.person_now().seated, "a new ship comes, and one sits in it", s.person_now().seated);
        const ShipState h = s.ship_now();
        uint32_t cargo[6];
        for (int i = 0; i < 6; ++i) cargo[i] = s.add({.pos = h.pos + h.rot * dvec3(i % 3 - 1, 0.4 + i / 3 * 0.62, 1), .rot = h.rot, .half = glm::vec3(0.3f)});
        const uint32_t outside = s.add({.pos = h.pos + h.rot * dvec3(9, 2, 0), .half = glm::vec3(0.3f)});
        run(s, 4);
        dvec3 lay[6];
        for (int i = 0; i < 6; ++i) lay[i] = aboard(s, s.thing(cargo[i]).pos);
        const dvec3 left = s.thing(outside).pos;
        auto shifted = [&] {
            double most = 0;
            for (int i = 0; i < 6; ++i) most = std::max(most, s.thing(cargo[i]).aboard ? glm::length(aboard(s, s.thing(cargo[i]).pos) - lay[i]) : 99);
            return most;
        };
        travel(s, world, cam, spot(world, 1, Spot::Ground, 0), Way::Ship);
        run(s, 4);
        check(s.person_now().seated && &world.nearest(s.person_now().feet) == &moon, "on the moon, still seated", s.person_now().seated);
        check(s.ship_now().legs == 4, "the ship stands on its legs", s.ship_now().legs);
        check(shifted() < 0.02, "the cargo lies where it lay, metres", shifted());
        travel(s, world, cam, spot(world, 0, Spot::Air, 3000), Way::Ship);
        const dvec3 at = s.ship_now().pos;
        run(s, 5);
        check(glm::length(s.ship_now().pos - at) < 1.5, "in the air it hovers, metres moved", glm::length(s.ship_now().pos - at));
        check(shifted() < 0.02, "with its cargo, metres", shifted());
        travel(s, world, cam, spot(world, 0, Spot::Orbit, orbit_height(planet)), Way::Ship);
        const double high = glm::length(s.ship_now().pos - planet.pos);
        run(s, 60);
        check(std::abs(glm::length(s.ship_now().pos - planet.pos) - high) < 60, "in orbit it stays up without thrust, metres off in a minute", glm::length(s.ship_now().pos - planet.pos) - high);
        check(here(world, s, cam).at == Spot::Orbit, "and knows that it is one", here(world, s, cam).at);
        check(shifted() < 0.05, "cargo in orbit, metres", shifted());
        check(glm::length(s.thing(outside).pos - left) < 1e-3, "what lay outside waited, metres moved", glm::length(s.thing(outside).pos - left));
        s.leave();
        Spot back = spot(world, 0, Spot::Ground, 0);
        travel(s, world, cam, back, Way::FootAndShip);
        run(s, 4);
        check(s.person_now().on_ground && !s.person_now().aboard, "on foot beside it", s.person_now().on_ground);
        check(glm::length(s.thing(outside).pos - left) < 0.1 && s.thing(outside).asleep, "there the crate lies again", glm::length(s.thing(outside).pos - left));
        check(shifted() < 0.05 && s.ship_now().legs == 4, "ship and cargo are there too, metres", shifted());
        const dvec3 parked = s.ship_now().pos;
        travel(s, world, cam, spot(world, 1, Spot::Ground, 0), Way::Foot);
        run(s, 5);
        check(s.person_now().on_ground && glm::length(s.ship_now().pos - parked) < 1e-3, "left alone it stays where it is", glm::length(s.ship_now().pos - parked));
        travel(s, world, cam, back, Way::Foot);
        run(s, 3);
        check(s.ship_now().legs == 4 && glm::length(s.ship_now().pos - parked) < 0.1, "and is there on the way back", glm::length(s.ship_now().pos - parked));
        check(s.stats.rescued == 0, "nothing in the ground", s.stats.rescued);
    }
    {
        // Anywhere the map sends it, the ship settles with its engines idle.
        int rests = 0, worst_legs = 4;
        double tilt = 0;
        for (int i = 0; i < 24; ++i) {
            Sim s(world);
            Spot to;
            to.body = i % 2;
            const double t = i * 2.39996, y = 1 - (i + 0.5) / 12;
            const dvec3 d(std::cos(t) * std::sqrt(1 - y * y), y, std::sin(t) * std::sqrt(1 - y * y));
            to.dir = level(world.bodies[size_t(to.body)], d, 2000);
            to.facing = glm::cross(dvec3(0, 1, 0), to.dir);
            travel(s, world, cam, to, Way::Ship);
            run(s, 6);
            const ShipState h = s.ship_now();
            rests += s.computer().resting && glm::length(h.vel) < 0.02;
            worst_legs = std::min(worst_legs, h.legs);
            tilt = std::max(tilt, glm::degrees(std::acos(glm::min(glm::dot(h.rot * dvec3(0, 1, 0), to.dir), 1.0))));
        }
        check(rests == 24, "lands and rests at 24 places all over both", rests);
        check(worst_legs >= 3 && tilt < 15, "on three legs or more, most tilted, degrees", tilt);
    }
    {
        // Many loose things left far behind must not all seem to touch each other.
        Sim s(world);
        travel(s, world, cam, spot(world, 0, Spot::Ground, 0), Way::Foot);
        for (int i = 0; i < 400; ++i) s.add({.pos = cam.pos + glm::normalize(cam.pos - planet.pos) * (3.0 + i), .half = glm::vec3(0.3f)});
        run(s, 0.2);
        travel(s, world, cam, spot(world, 1, Spot::Ground, 0), Way::Foot);
        run(s, 1);
        check(s.stats.awake == 0, "400 falling crates left behind cost nothing", double(s.stats.awake));
        travel(s, world, cam, spot(world, 0, Spot::Ground, 0), Way::Foot);
        run(s, 1);
        check(s.stats.awake == 400, "and fall on when one is back", double(s.stats.awake));
    }
    {
        const std::string path = (std::filesystem::temp_directory_path() / "yd_spots_test.txt").string();
        std::vector<Spot> a{spot(world, 1, Spot::Ground, 0), spot(world, 0, Spot::Orbit, 150e3)};
        a[0].name = "Home, sweet home";
        a[1].name = "up";
        const bool wrote = save_spots(world, path, a);
        std::ofstream(path, std::ios::app) << "nonsense\nair Planet 1 2\nground Mars 0 0 1 0 0 1 0 x\nair Planet nan 0 1 5 0 1 0 bad\n";
        const auto b = load_spots(world, path);
        check(wrote && b.size() == 2 && b[0].name == a[0].name && b[0].dir == a[0].dir && b[0].body == 1 && b[1].above == 150e3, "own places are kept, broken lines ignored", double(b.size()));
        std::filesystem::remove(path);
    }

    printf("-- Gravity gun and hands\n");
    for (int body = 0; body < 2; ++body) {
        const Body& b = world.bodies[size_t(body)];
        printf("   %s\n", b.name);
        Sim s(world);
        travel(s, world, cam, spot(world, body, Spot::Ground, 0), Way::Foot);
        run(s, 1);
        const Person me = s.person_now();
        auto put = [&](double ahead, float half, float density) {
            const dvec3 d = glm::normalize(me.feet + me.rot * dvec3(0, 0, -1) * ahead - b.pos);
            return s.add({.pos = b.pos + d * (b.radius + b.height(d) + half + 0.15), .rot = me.rot, .half = glm::vec3(half), .density = density});
        };
        const uint32_t crate = put(8, 0.45f, 150);      // 109 kg
        run(s, 2);
        look_at(s, s.thing(crate).pos);
        check(s.aim(GUN).id == crate, "the gun sees the crate 8 m away", s.aim(GUN).distance);
        check(s.aim(HANDS).id == 0, "the hands do not", s.aim(HANDS).distance);
        check(s.grab(GUN), "takes it", 1);
        s.want({.look = {0, -0.25}});
        run(s, 2);
        const Person p = s.person_now();
        auto off = [&](uint32_t id) {   // from the line of sight
            const Person q = s.person_now();
            const dvec3 d = s.thing(id).pos - q.eyes, l = q.rot * dvec3(0, 0, -1);
            return glm::length(d - l * glm::dot(d, l));
        };
        check(off(crate) < 0.05 && b.altitude(s.thing(crate).pos) > 1, "and holds it up where one looks, metres off", off(crate));
        check(std::abs(s.held().strain * GUN.force / (s.thing(crate).mass * glm::length(world.gravity(p.feet))) - 1) < 0.1, "with just its weight, share of the force", s.held().strain);
        s.reach_out(-20);
        run(s, 2);
        const double near = glm::length(s.thing(crate).pos - s.person_now().eyes);
        check(near > 1.2 && near < 2.0, "comes near, not into one's face, metres", near);
        check(glm::length(s.person_now().feet - me.feet) < 0.05, "and does not push one away", glm::length(s.person_now().feet - me.feet));
        s.want({.move = {0, 1}});
        run(s, 2);
        check(off(crate) < 0.2, "comes along when one walks, metres off", off(crate));
        s.want({});
        run(s, 1);
        s.fling(GUN);
        s.step();
        check(std::abs(glm::length(s.thing(crate).pos - s.person_now().eyes) - near) < 1 && !s.held().id, "flies off when thrown", 0);
        const dvec3 from = s.thing(crate).pos;
        run(s, 0.5);
        const double fast = glm::length(s.thing(crate).pos - from) / 0.5;
        check(fast > 20 && fast < 26, "at the speed it should, m/s", fast);

        s.clear();
        // Back to where it is level.
        travel(s, world, cam, spot(world, body, Spot::Ground, 0), Way::Foot);
        run(s, 1);
        const uint32_t block = put(4, 0.6f, 1000);      // 1.7 t
        run(s, 2);
        look_at(s, s.thing(block).pos);
        const double lay = b.altitude(s.thing(block).pos);
        s.grab(GUN);
        s.want({.look = {0, -0.3}});
        run(s, 2);
        const double rose = b.altitude(s.thing(block).pos) - lay;
        if (body == 0) check(rose < 0.1, "1.7 t stay on the ground here, metres lifted", rose);
        else check(rose > 0.5, "1.7 t can be lifted here, metres", rose);
        s.let_go();
        s.clear();

        const uint32_t small = put(1.4, 0.25f, 300);    // 37 kg
        run(s, 2);
        look_at(s, s.thing(small).pos);
        check(s.grab(HANDS), "hands take a small crate", s.aim(HANDS).distance);
        s.want({.look = {0, -0.6}});
        run(s, 1.5);
        check(std::abs(off(small) - HANDS.low) < 0.1 && s.held().id == small, "and carry it below the line of sight, metres", off(small));
        // One cannot stand on it and lift oneself.
        s.fling(HANDS);
        run(s, 0.3);
        check(!s.held().id, "and throw it", 0);
        check(s.stats.rescued == 0, "nothing in the ground", s.stats.rescued);
    }
    {
        printf("   in free fall\n");
        Sim s(world);
        travel(s, world, cam, spot(world, 0, Spot::Orbit, orbit_height(planet)), Way::Foot);
        const Person a = s.person_now();
        const dvec3 look = a.rot * dvec3(0, 0, -1);
        const uint32_t big = s.add({.pos = a.eyes + look * 8.0, .vel = a.vel, .half = glm::vec3(0.5f), .density = 800});   // 800 kg
        // Against a third thing that nobody touches.
        const uint32_t mark = s.add({.pos = a.eyes + look * 8.0 + a.up * 40.0, .vel = a.vel, .half = glm::vec3(0.3f)});
        run(s, 0.1);
        s.grab(GUN);
        s.reach_out(-5);
        run(s, 4);
        const dvec3 m = s.thing(mark).pos - a.up * 40.0;
        const double moved = glm::length(s.thing(big).pos - m), self = glm::length(s.person_now().eyes + look * 8.0 - m);
        check(self > moved * 5 && self > 2, "an 800 kg block pulls the person to it, metres", self);
        check(std::abs(moved * 800 / (self * 80) - 1) < 0.15, "both move as their masses ask", moved);
    }
    {
        printf("   at the ship\n");
        Sim s(world);
        travel(s, world, cam, spot(world, 0, Spot::Ground, 0), Way::FootAndShip);
        s.toggle_ramp();
        run(s, 5);
        const ShipState h = s.ship_now();
        const uint32_t crate = s.add({.pos = h.pos + h.rot * dvec3(0, 0.4, 2), .rot = h.rot, .half = glm::vec3(0.35f)});
        run(s, 1);
        look_at(s, s.thing(crate).pos);
        check(s.aim(GUN).id == crate && s.thing(crate).aboard, "from outside the gun sees into the hold", s.aim(GUN).distance);
        s.grab(GUN);
        run(s, 3);
        check(s.held().id == crate && !s.thing(crate).aboard, "and draws a crate out of it", s.thing(crate).aboard);
        s.want({.look = {0, -0.12}});
        run(s, 1);
        s.want({.move = {0, 1}});
        run(s, 8);
        check(s.person_now().aboard && s.held().id == crate && s.thing(crate).aboard, "one carries it back in", s.thing(crate).aboard);
        if (s.held().id != crate || !s.person_now().aboard) { const dvec3 q = aboard(s, s.person_now().feet), c = aboard(s, s.thing(crate).pos); printf("      person %.2f %.2f %.2f crate %.2f %.2f %.2f held %u\n", q.x, q.y, q.z, c.x, c.y, c.z, s.held().id); }
        s.want({});
        check(glm::length(s.ship_now().pos - h.pos) < 0.05, "the ship does not mind, metres", glm::length(s.ship_now().pos - h.pos));
        s.toggle_ramp();
        run(s, 4);
        s.let_go();
        s.leave();
        travel(s, world, cam, spot(world, 0, Spot::Ground, 0), Way::FootAndShip);
        run(s, 1);
        look_at(s, s.thing(crate).pos);
        check(s.aim(GUN).id == 0, "through the shut ramp it sees nothing", s.aim(GUN).distance);
    }
    printf(failed ? "%d FAILED\n" : "all good\n", failed);
    return failed != 0;
}
