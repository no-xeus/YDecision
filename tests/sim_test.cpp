// Checks of gravity, things and walking, without a graphics card.
#include "sim.h"
#include "travel.h"
#include "terrain.h"
#include <algorithm>
#include <chrono>
#include <cstdio>

using glm::dvec3;
static int failed = 0;
static void check(bool ok, const char* what, double value) {
    printf("%s  %s (%g)\n", ok ? "ok  " : "FAIL", what, value);
    failed += !ok;
}
static dvec3 above(const Body& b, const dvec3& dir, double h) {
    const dvec3 u = glm::normalize(dir);
    return b.pos + u * (b.radius + b.height(u) + h);
}
static void run(Sim& s, double seconds) {
    for (int i = 0; i < int(seconds / Sim::STEP + 0.5); ++i) s.step();
}
// Where the ground is level enough for a pile of boxes.
static dvec3 flat(const Body& b, dvec3 around) {
    around = glm::normalize(around);
    const dvec3 e = glm::normalize(glm::cross(around, dvec3(0.1, 1, 0.3))), f = glm::cross(around, e);
    dvec3 best = around;
    double least = 1e9;
    for (int i = 0; i < 3000; ++i) {
        const double r = 0.02 * std::sqrt(i / 3000.0), t = i * 2.39996;
        const dvec3 d = glm::normalize(around + (e * std::cos(t) + f * std::sin(t)) * r);
        double lo = 1e9, hi = -1e9;
        double uneven = 0;
        for (double wide : {4.0, 0.7}) {   // level around, and above all right under a box
            lo = 1e9, hi = -1e9;
            for (int k = 0; k < 9; ++k) {
                const double h = b.height(glm::normalize(d + (e * double(k % 3 - 1) + f * double(k / 3 - 1)) * (wide / b.radius)));
                lo = std::min(lo, h), hi = std::max(hi, h);
            }
            uneven += (hi - lo) / wide;
        }
        if (uneven < least) least = uneven, best = d;
    }
    return best;
}

int main() {
    {
        WorldClock clock{0, 10};
        clock.advance(WorldClock::rotation_us / 20);
        const dvec3 star(1,0,0), axis(0,1,0);
        check(glm::length(clock.local_sun(star, axis) + star) < 1e-12, "half rotation", clock.elapsed_us);
        clock.advance(WorldClock::rotation_us / 20);
        check(clock.local_sun(star, axis) == star, "20 hour rotation", clock.elapsed_us);
        World trial(PlanetProfile::trial(32500e3));
        const auto& b = trial.bodies.front();
        auto site = flat(b, {-1,.1,.4});
        Sim s(trial);
        s.enter(above(b, site, .5), axis);
        run(s, 4);
        const auto feet = s.person_now().feet;
        check(s.person_now().on_ground && std::abs(b.altitude(feet)) < .1 && !s.stats.rescued,
              "trial radius ground contact at 120 Hz", b.altitude(feet));
        check(trial.nearest(feet).kind == Kind::Planet && std::abs(glm::length(trial.gravity(feet)) - b.pull) < .1,
              "trial surface gravity", glm::length(trial.gravity(feet)));
        Camera camera;
        Spot destination{Spot::Orbit,0,site,orbit_height(b),axis};
        travel(s,trial,camera,destination,Way::Ship);
        const auto start = s.ship_now().pos;
        const double radius = glm::length(start-b.pos);
        run(s,8);
        const auto end = s.ship_now().pos;
        const double drift = std::abs(glm::length(end-b.pos)-radius);
        check(glm::length(end-start)>40000 && drift < 5 && !s.stats.rescued, "trial orbit and rebasing",drift);
        destination.at = Spot::Ground;
        travel(s,trial,camera,destination,Way::Foot);
        run(s,2);
        check(s.person_now().on_ground && glm::length(s.person_now().feet-feet)<.5, "trial return on foot",
              glm::length(s.person_now().feet-feet));
        auto level = terrain::max_level(b);
        auto patch = terrain::build(b,terrain::under(0,site,level));
        check(glm::length(patch.centre-(feet-b.pos))<60,"trial finest patch at landing",level);
    }
    const World world;
    {
        printf("-- Air\n");
        const Body& b = world.bodies[0];
        Sim s(world);
        const dvec3 up = glm::normalize(dvec3(-0.7, 0.3, 0.6)), from = b.pos + up * (b.radius + 9000.0);
        const uint32_t heavy = s.add({.pos = from, .density = 2000}), light = s.add({.pos = from + glm::cross(up, dvec3(0, 1, 0)) * 30.0, .density = 30});
        run(s, 20);
        const double a = glm::length(s.thing(heavy).pos - from), c = glm::length(s.thing(light).pos - from);
        check(a > c * 2 && a < 0.5 * 9.81 * 400, "in air a heavy box falls further than a light one", a / c);
        s.enter(from, dvec3(0, 1, 0));
        run(s, 40);
        const Person p = s.person_now();
        const double fast = glm::length(p.vel), should = std::sqrt(2 * 80 * glm::length(world.gravity(p.feet)) / (0.45 * world.air(p.feet)));
        check(std::abs(fast / should - 1) < 0.05, "a falling person reaches top speed, m/s", fast);
    }
    for (const Body& b : world.bodies) {
        printf("-- %s\n", b.name);
        const dvec3 site = flat(b, dvec3(-0.7, 0.3, 0.6));
        {
            // High up, where nothing is in the way: s = g t2 / 2 with the g of that height.
            Sim s(world);
            const dvec3 from = b.pos + site * (b.radius + 120e3);
            const uint32_t id = s.add({.pos = from});
            run(s, 5);
            const double g = glm::length(world.gravity(from)), fell = glm::length(s.thing(id).pos - from);
            check(std::abs(fell / (g * 12.5) - 1) < 0.004, "falls as far as it should in 5 s, metres", fell);
        }
        {
            Sim s(world);
            const uint32_t box = s.add({.pos = above(b, site, 3), .half = glm::vec3(0.4f)});
            const uint32_t ball = s.add({.kind = Thing::Ball, .pos = above(b, glm::normalize(site + dvec3(0, 4 / b.radius, 0)), 3), .half = glm::vec3(0.3f)});
            run(s, 25);
            const Thing t = s.thing(box);
            check(std::abs(b.altitude(t.pos) - 0.4) < 0.12, "a box comes to rest on the ground, height of its middle", b.altitude(t.pos));
            check(t.asleep, "and then costs nothing", t.asleep);
            check(std::abs(b.altitude(s.thing(ball).pos) - 0.3) < 0.1, "a ball stays on the ground", b.altitude(s.thing(ball).pos));
            check(s.stats.rescued == 0, "nothing fell through", s.stats.rescued);
        }
        {
            Sim s(world);
            uint32_t ids[6];
            const dvec3 up = site;
            const double ground = b.height(site);
            for (int i = 0; i < 6; ++i)
                ids[i] = s.add({.pos = b.pos + up * (b.radius + ground + 0.55 + i * 1.01), .rot = glm::dquat(dvec3(0, 1, 0), up)});
            run(s, 10);
            const double top = glm::dot(s.thing(ids[5]).pos - b.pos, up) - b.radius - ground;
            check(top > 5.2, "six boxes stay stacked, height of the last", top);
        }
        {
            // Faster than any bullet, straight down.
            Sim s(world);
            const uint32_t id = s.add({.pos = above(b, site, 4000), .vel = -site * 3000.0, .half = glm::vec3(0.3f)});
            run(s, 3);
            const double h = b.altitude(s.thing(id).pos);
            check(h > 0 && s.stats.rescued == 0, "3 km/s into the ground does not go through", h);
        }
        {
            Sim s(world);
            s.enter(above(b, site, 0.5), dvec3(0, 1, 0.2));
            run(s, 3);
            Person p = s.person_now();
            check(p.on_ground && std::abs(b.altitude(p.feet)) < 0.1, "the person stands, feet above ground", b.altitude(p.feet));
            check(std::abs(p.air - world.air(p.eyes)) < 1e-6 && std::abs(s.person().air - p.air) < 1e-6, "and knows what air is there, kg/m3", p.air);
            const dvec3 rest = p.feet;
            run(s, 5);
            check(glm::length(s.person_now().feet - rest) < 0.01, "and stands still, metres slid", glm::length(s.person_now().feet - rest));

            s.want({.jump = true});
            double high = 0;
            for (int i = 0; i < 120 * 6; ++i) {
                s.step();
                s.want({});
                high = std::max(high, glm::dot(s.person_now().feet - rest, p.up));
            }
            const double should = 3.3 * 3.3 / 2 / glm::length(world.gravity(rest));
            check(std::abs(high / should - 1) < 0.08, "jumps as high as gravity lets one", high);

            // Twenty minutes of running would be dull; two, over hills, past the origin's reach when fast.
            s.want({.move = {0, 1}, .run = true});
            double worst = 0, lean = 0;
            int air = 0;
            for (int i = 0; i < 120 * 120; ++i) {
                s.step();
                const Person q = s.person_now();
                const double h = b.altitude(q.feet);
                worst = std::min(worst, h);
                air += !q.on_ground;
                lean = std::max(lean, 1 - glm::dot(q.up, glm::normalize(q.feet - b.pos)));
            }
            const double went = glm::length(s.person_now().feet - rest);
            check(went > 500, "runs across country, metres", went);
            check(worst > -0.2 && s.stats.rescued == 0, "never below the ground", worst);
            check(lean < 1e-6, "always upright", lean);
            check(air < 144 * 15, "feet mostly on the ground, % of steps off it", air / 144.0);
            printf("      %d waits for ground\n", s.stats.waited);
        }
        {
            Sim s(world);
            const dvec3 up = site, side = glm::normalize(glm::cross(up, dvec3(0, 1, 0)));
            const uint32_t light = s.add({.pos = above(b, glm::normalize(up * b.radius + side * 2.0), 0.35), .half = glm::vec3(0.3f), .density = 60});
            run(s, 2);
            const dvec3 before = s.thing(light).pos;
            s.enter(above(b, site, 0.1), side);
            s.want({.move = {0, 1}});
            run(s, 3);
            const double moved = glm::dot(s.thing(light).pos - before, side);
            check(moved > 0.5, "walking into a light box pushes it, metres", moved);
        }
    }

    {
        // Running against something far too heavy to move.
        const Body& b = world.bodies[0];
        Sim s(world);
        const dvec3 up = flat(b, dvec3(-0.7, 0.3, 0.6)), side = glm::normalize(glm::cross(up, dvec3(0, 1, 0)));
        const glm::dquat rot = glm::quat_cast(glm::dmat3(glm::cross(up, -side), up, -side));
        const uint32_t wall = s.add({.pos = above(b, glm::normalize(up * b.radius + side * 5.0), 1.5), .rot = rot, .half = {2, 1.5, 1}, .density = 8000});
        run(s, 3);
        const dvec3 at = s.thing(wall).pos;
        s.enter(above(b, up, 0.1), side);
        s.want({.move = {0, 1}, .run = true});
        run(s, 4);
        const double speed = glm::length(s.person_now().vel);
        check(speed < 0.6, "a wall takes the speed of who runs into it, m/s", speed);
        check(glm::length(s.thing(wall).pos - at) < 0.05, "and 200 tonnes do not budge, metres", glm::length(s.thing(wall).pos - at));
    }
    printf("-- Between worlds\n");
    const Body& p = world.bodies[0];
    {
        // A circle round the planet: the same height all the way, and back where it began.
        Sim s(world);
        const double r = p.radius + 150e3, gm = p.pull * p.radius * p.radius, v = std::sqrt(gm / r), turn = 6.283185307 * r / v;
        const dvec3 from = p.pos + dvec3(0, 0, 1) * r;
        const uint32_t id = s.add({.pos = from, .vel = dvec3(1, 0, 0) * v});
        double lo = 1e12, hi = 0;
        for (int i = 0; i < int(turn / Sim::STEP); ++i) {
            s.step();
            const double q = glm::length(s.thing(id).pos - p.pos);
            lo = std::min(lo, q), hi = std::max(hi, q);
        }
        printf("      %.0f m/s, once round in %.0f minutes\n", v, turn / 60);
        check(hi - lo < 1000, "an orbit keeps its height, metres lost or won", hi - lo);
        check(glm::length(s.thing(id).pos - from) < 5000, "and closes, metres off", glm::length(s.thing(id).pos - from));
    }
    {
        // The origin follows the person; what they leave behind must not notice.
        Sim s(world);
        const dvec3 site = flat(p, dvec3(-0.7, 0.3, 0.6));
        const uint32_t id = s.add({.pos = above(p, site, 0.6)});
        run(s, 8);
        const dvec3 before = s.thing(id).pos;
        s.enter(above(p, glm::normalize(site + dvec3(0, 0.005, 0)), 0.2), dvec3(0, 1, 0));
        run(s, 3);
        check(glm::length(s.thing(id).pos - before) < 1e-3, "a box 5 km away stays in its place, metres", glm::length(s.thing(id).pos - before));
        s.enter(above(p, dvec3(1, 1, 0.3), 0.2), dvec3(0, 1, 0));   // on the edge of two faces of the cube
        s.want({.move = {0, 1}, .run = true});
        run(s, 20);
        check(std::abs(p.altitude(s.person_now().feet)) < 0.6 && s.stats.rescued == 0, "walks over the edge of a face", p.altitude(s.person_now().feet));
    }
    {
        Sim s(world);
        const dvec3 site = flat(p, dvec3(-0.7, 0.3, 0.6));
        for (int i = 0; i < 400; ++i)
            s.add({.kind = i % 3 ? Thing::Box : Thing::Ball, .pos = above(p, glm::normalize(site + dvec3(i % 7, i / 7 % 7, 0) * (1.1 / p.radius)), 1 + i / 49 * 1.1), .half = glm::vec3(0.4f)});
        double worst = 0;
        for (int i = 0; i < 120 * 5; ++i) {
            const auto t = std::chrono::steady_clock::now();
            s.step();
            if (i > 5) worst = std::max(worst, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count());
        }
        printf("      400 things in a heap: a step takes %.2f ms, at worst %.2f\n", s.stats.ms, worst);
        check(s.stats.rescued == 0, "none through the ground", s.stats.rescued);
    }
    printf(failed ? "%d FAILED\n" : "all good\n", failed);
    return failed != 0;
}
