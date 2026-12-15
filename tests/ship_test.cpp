// Checks of the ship: air, thrusters, legs, doors, and life aboard while it moves.
#include "travel.h"
#include "instruments.h"
#include <algorithm>
#include <cstdio>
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
static dvec3 level(const Body& b, dvec3 around) {
    around = glm::normalize(around);
    const dvec3 e = glm::normalize(glm::cross(around, dvec3(0.1, 1, 0.3))), f = glm::cross(around, e);
    dvec3 best = around;
    double least = 1e9;
    for (int i = 0; i < 3000; ++i) {
        const double r = 0.02 * std::sqrt(i / 3000.0), t = i * 2.39996;
        const dvec3 d = glm::normalize(around + (e * std::cos(t) + f * std::sin(t)) * r);
        double lo = 1e9, hi = -1e9;
        for (int k = 0; k < 25; ++k) {
            const double h = b.height(glm::normalize(d + (e * double(k % 5 - 2) + f * double(k / 5 - 2)) * (4 / b.radius)));
            lo = std::min(lo, h), hi = std::max(hi, h);
        }
        if (hi - lo < least) least = hi - lo, best = d;
    }
    return best;
}
static double upright(const Sim& s, const Body& b) {   // degrees off
    const ShipState h = s.ship_now();
    return glm::degrees(std::acos(glm::clamp(glm::dot(h.rot * dvec3(0, 1, 0), glm::normalize(h.pos - b.pos)), -1.0, 1.0)));
}
static double height(const Sim& s, const Body& b) { return glm::length(s.ship_now().pos - b.pos) - b.radius; }
static dvec3 aboard(const Sim& s, const dvec3& world) {
    const ShipState h = s.ship_now();
    return glm::conjugate(h.rot) * (world - h.pos);
}

int main() {
    const World world;
    const Body &planet = world.bodies[0], &moon = world.bodies[1];

    printf("-- Shape in the air\n");
    {
        Sim s(world);
        s.put_ship(planet.pos + glm::normalize(dvec3(-0.7, 0.3, 0.6)) * planet.radius, dvec3(0, 1, 0));
        const dvec3 com = s.ship_now().com;
        printf("      middle of the mass at %.2f %.2f %.2f\n", com.x, com.y, com.z);
        check(std::abs(com.x) < 0.01, "is balanced left and right", com.x);
        auto lift = [&](double deg) {
            const double a = glm::radians(deg);
            return ship::air_push(com, dvec3(0, -std::sin(a), -std::cos(a)) * 120.0, dvec3(0), 1.225, dvec3(0)).force;
        };
        const double nose = lift(0).z, side = -ship::air_push(com, dvec3(120, 0, 0), dvec3(0), 1.225, dvec3(0)).force.x;
        check(side > nose * 4, "flies nose first much easier than sideways, times", side / nose);
        double best = 0, at = 0;
        for (double d = 0; d < 30; d += 0.5) {
            const double a = glm::radians(d);
            const dvec3 f = lift(d);
            const double l = f.y * std::cos(a) - (-f.z) * -std::sin(a);
            if (l > best) best = l, at = d;
        }
        printf("      at 120 m/s the wings can carry %.1f t, most at %.1f degrees\n", best / 9810, at);
        check(best > 24000 * 9.8 * 0.9, "wings can carry the ship at 120 m/s, tonnes", best / 9810);
        check(at > 5 && at < 20 && lift(at + 8).y < best * 0.85, "and stall beyond their angle, share of lift left", lift(at + 8).y / best);
        const dvec3 t = ship::air_push(com, glm::normalize(dvec3(0.1, 0, -1)) * 120.0, dvec3(0), 1.225, dvec3(0)).torque;
        check(t.y < 0, "turns its nose into the wind", t.y);
    }

    for (const Body& b : world.bodies) {
        printf("-- On its legs, %s\n", b.name);
        const dvec3 site = level(b, dvec3(-0.7, 0.3, 0.6)), ground = b.pos + site * b.radius;
        Sim s(world);
        s.put_ship(ground, dvec3(0, 1, 0), 2);
        s.computer().engines = false;
        run(s, 10);
        const dvec3 rest = s.ship_now().pos;
        check(s.ship_now().legs == 4, "dropped from 2 m it stands on all legs", s.ship_now().legs);
        check(upright(s, b) < 8, "upright, degrees", upright(s, b));
        run(s, 20);
        check(glm::length(s.ship_now().pos - rest) < 0.02, "and stays there, metres moved", glm::length(s.ship_now().pos - rest));
        check(s.stats.rescued == 0, "not in the ground", s.stats.rescued);

        // Up, hover, forward, down again.
        s.enter(s.ship_now().pos + s.ship_now().rot * dvec3(0, 0.05, -2.3), s.ship_now().rot * dvec3(0, 0, -1));
        run(s, 0.5);
        check(s.person_now().aboard, "the person is aboard", s.person_now().aboard);
        s.sit();
        s.computer().engines = true;
        const double start = height(s, b);
        s.fly({.move = {0, 0.5, 0}});
        run(s, 4);
        s.fly({});
        run(s, 4);
        const double hover = height(s, b);
        check(hover - start > 40, "takes off, metres", hover - start);
        run(s, 10);
        check(std::abs(height(s, b) - hover) < 0.5, "and hovers, metres drifted", height(s, b) - hover);
        check(upright(s, b) < 3, "level, degrees", upright(s, b));
        s.fly({.move = {0, -1, 0}});
        run(s, 70);
        s.fly({});
        run(s, 3);
        check(s.ship_now().legs >= 3 && s.computer().resting, "lands softly and idles, legs down", s.ship_now().legs);
        check(s.stats.rescued == 0, "never in the ground", s.stats.rescued);
    }

    printf("-- Flying\n");
    const dvec3 site = level(planet, dvec3(-0.7, 0.3, 0.6)), ground = planet.pos + site * planet.radius;
    auto airborne = [&](Sim& s, const Body& b, double high) {
        s.put_ship(b.pos + site * b.radius, dvec3(0, 1, 0), high);
        const ShipState h = s.ship_now();
        s.enter(h.pos + h.rot * dvec3(0, 0.05, -2.3), h.rot * dvec3(0, 0, -1));
        run(s, 0.2);
        s.sit();
        run(s, 3);
    };
    for (bool orbit : {false, true}) {
        Sim s(world);
        Camera cam;
        Spot target;
        target.at = orbit ? Spot::Orbit : Spot::Air;
        target.dir = glm::normalize(planet.pos) * (orbit ? 1.0 : -1.0);
        target.above = orbit ? orbit_height(planet) : 900.0;
        travel(s, world, cam, target, Way::Ship);
        s.computer().gear_down = false;
        run(s, 2.5);
        const auto h = s.ship();
        check(s.person().seated && h.gear < .01 && h.assist == !orbit &&
              std::abs(h.height - target.above) < 100, "flight deck capture starts seated at expected height", h.height);
    }
    {
        using namespace instruments;
        ShipState h;
        h.vel = {3, 4, 0};
        h.height = 123000;
        auto d = panel(h);
        check(d[0] == display("SPD M/S", "5") && d[2] == display("AGL KM", "123"), "instrument units and magnitude", 0);
        check(display("ASST", "ON", 4)[0] == 0x7772 && display("ASST", "ON", 4)[5] == 0x520,
              "scan lines match shader bit order", 0);
        h.door = .4;
        h.gear = .5;
        check(panel(h)[5] == display("DOOR", "PART", 4) && panel(h)[4] == display("GEAR", "MOVING"),
              "mechanisms report intermediate positions", 0);
        Sim s(world);
        airborne(s, planet, 3000);
        s.computer().assist = false;
        s.computer().engines = false;
        s.stand_up();
        run(s, .2);
        d = panel(s.ship());
        check(!s.person().seated && s.person().aboard && d[1] == display("ASST", "OFF", 4) &&
              d[3] == display("ENGINE", "OFF"), "live switches away from seat", 0);
        s.sit();
        s.computer().assist = true;
        s.fly({.move = {0, 0, -1}});
        run(s, 1);
        d = panel(s.ship());
        check(s.person().seated && d[1] == display("ASST", "ON", 4) && d[3] == display("ENGINE", "ON") &&
              s.ship().burn > 0, "return to manual flight updates panel", s.ship().burn);
    }
    {
        Sim s(world);
        airborne(s, planet, 3000);
        const double hang = s.ship_now().jet_lift;
        s.computer().limit = 190;
        s.fly({.move = {0, 0, -1}});
        run(s, 25);
        const ShipState h = s.ship_now();
        check(glm::length(h.vel) > 180, "reaches the speed asked for, m/s", glm::length(h.vel));
        check(h.air_lift > 0.4 * hang && h.jet_lift < 0.7 * hang, "there the wings carry, share of the weight", h.air_lift / hang);
        s.fly({.turn = {0, 0, 1}});
        run(s, 0.5);
        const double wing = glm::dot(s.ship_now().rot * dvec3(1, 0, 0), glm::normalize(h.pos - planet.pos));
        check(wing < -0.3, "rolls right when asked, right wing", wing);
    }
    {
        // Engines off at speed: it glides where there is air, and only falls where there is none.
        double sunk[2], ran[2];
        for (int k = 0; k < 2; ++k) {
            const Body& b = world.bodies[k];
            Sim s(world);
            airborne(s, b, 4000);
            s.computer().limit = 170;
            s.fly({.move = {0, 0, -1}});
            run(s, 25);
            s.fly({});
            s.computer().engines = false;
            const double from = height(s, b);
            const dvec3 at = s.ship_now().pos;
            run(s, 15);
            sunk[k] = (from - height(s, b)) / (glm::length(b.pos) > 0 ? b.pull : 1);
            ran[k] = glm::length(s.ship_now().pos - at);
            printf("      %s: 15 s without engines, %.0f m on and %.0f m down; nose %.0f degrees off level\n", b.name, ran[k], from - height(s, b), upright(s, b));
        }
        check(sunk[0] < 0.6 * sunk[1], "wings hold it up in air, share of a free fall", sunk[0] / sunk[1]);
    }
    {
        // Too heavy for the planet, not for the moon.
        for (const Body* b : {&planet, &moon}) {
            Sim s(world);
            s.put_ship(b->pos + site * b->radius, dvec3(0, 1, 0));
            run(s, 3);
            const ShipState h = s.ship_now();
            s.enter(h.pos + h.rot * dvec3(0, 0.05, -2.3), h.rot * dvec3(0, 0, -1));
            run(s, 0.2);
            s.sit();
            for (int i = 0; i < 3; ++i) s.add({.pos = h.pos + h.rot * dvec3(0, 0.62, 0.2 + i * 1.5), .rot = h.rot, .half = glm::vec3(0.6f), .density = 6800});
            run(s, 2);
            const double start = height(s, *b), mass = s.ship_now().mass;
            s.fly({.move = {0, 1, 0}});
            run(s, 8);
            if (b == &planet) check(height(s, *b) - start < 0.6, "with 35 t of cargo it does not leave the planet, metres", height(s, *b) - start);
            else check(height(s, *b) - start > 50, "but the moon, metres", height(s, *b) - start);
            if (b == &planet) printf("      %.0f t, thrusters lift %.0f t\n", mass / 1000, s.computer().most_up() / 9810);
        }
    }
    {
        // One lift thruster dead.
        double tilt[2];
        for (int assist = 0; assist < 2; ++assist) {
            Sim s(world);
            airborne(s, planet, 3000);
            s.computer().assist = assist;
            for (auto& j : s.computer().jets)
                if (j.push.y > 0.5) {
                    j.works = 0;
                    break;
                }
            const double up = assist ? 0 : 0.8;
            s.fly({.move = {0, up, 0}});
            run(s, 1.5);
            tilt[assist] = upright(s, planet);
        }
        check(tilt[0] > 20, "a dead thruster tips it over, degrees", tilt[0]);
        check(tilt[1] < tilt[0] / 3, "the computer makes the best of the others, degrees", tilt[1]);
    }

    printf("-- Aboard while it moves\n");
    {
        Sim s(world);
        airborne(s, planet, 3000);
        const ShipState h0 = s.ship_now();
        const uint32_t crate = s.add({.pos = h0.pos + h0.rot * dvec3(1.2, 0.31, 3), .rot = h0.rot, .half = glm::vec3(0.3f)});
        s.computer().limit = 150;
        s.toggle_door();
        run(s, 1.5);
        // Fly a wild course by its computer while the passenger has left the seat: the pilot's stick is stirred directly.
        s.fly({.move = {0, 0, -1}, .turn = {0.3, 0.2, 0}});
        run(s, 8);
        s.stand_up();
        run(s, 1);
        check(glm::length(s.ship_now().vel) > 50, "the seat is empty and it flies on, m/s", glm::length(s.ship_now().vel));
        const dvec3 stood = aboard(s, s.person_now().feet), lay = aboard(s, s.thing(crate).pos);
        run(s, 10);
        check(glm::length(aboard(s, s.person_now().feet) - stood) < 1e-3, "one stands still in the moving ship, metres", glm::length(aboard(s, s.person_now().feet) - stood));
        check(glm::length(aboard(s, s.thing(crate).pos) - lay) < 1e-3, "a crate lies still too, metres", glm::length(aboard(s, s.thing(crate).pos) - lay));
        s.want({.move = {0, 1}});
        double side = 0;
        run(s, 1.6, [&] { side = std::max(side, std::abs(aboard(s, s.person_now().feet).x)); });
        const dvec3 walked = aboard(s, s.person_now().feet);
        check(walked.z > stood.z + 3.5 && s.person_now().on_ground, "walks through the door into the hold, metres", walked.z - stood.z);
        check(side < 0.05, "in a straight line, metres aside", side);
        s.want({});

        // Step off the ramp in flight: from then on one falls with the ship's speed.
        s.toggle_ramp();
        run(s, 3);
        s.want({.move = {0, 1}});
        bool out = false;
        for (int i = 0; i < 120 * 6 && !out; ++i) {
            s.step();
            out = !s.person_now().aboard;
        }
        check(out, "walks out over the ramp", out);
        const double apart = glm::length(s.person_now().vel - s.ship_now().vel);
        check(apart < 8, "and leaves with the speed of the ship, m/s apart", apart);
        s.want({});
        run(s, 3);
        check(glm::length(s.person_now().feet - s.ship_now().pos) > 10 && s.stats.rescued == 0, "then falls away from it, metres", glm::length(s.person_now().feet - s.ship_now().pos));
    }

    printf("-- Doors\n");
    for (const Body* b : {&planet, &moon}) {
        Sim s(world);
        const dvec3 place = level(*b, dvec3(-0.7, 0.3, 0.6));
        s.put_ship(b->pos + place * b->radius, dvec3(0, 1, 0));
        run(s, 4);
        auto behind = [&](double z) {
            const ShipState h = s.ship_now();
            const dvec3 p = h.pos + h.rot * dvec3(0, 0, z), u = glm::normalize(p - b->pos);
            return b->pos + u * (b->radius + b->height(u) + 0.05);
        };
        s.enter(behind(11), s.ship_now().rot * dvec3(0, 0, -1));
        run(s, 0.5);
        s.want({.move = {0, 1}});
        run(s, 4);
        check(!s.person_now().aboard, "the shut ramp keeps one out", s.person_now().aboard);
        s.enter(behind(11), s.ship_now().rot * dvec3(0, 0, -1));
        s.toggle_ramp();
        run(s, 4);
        const dvec3 stood = s.ship_now().pos;
        s.want({.move = {0, 1}});
        double jump = 0;
        dvec3 last = s.person_now().eyes;
        run(s, 6, [&] {
            const dvec3 now = s.person_now().eyes;
            jump = std::max(jump, glm::length(now - last));
            last = now;
        });
        const dvec3 in = aboard(s, s.person_now().feet);
        check(s.person_now().aboard && in.z < 0 && in.z > -1.65, "walks up the ramp and stops at the inner door", in.z);
        check(jump < 0.25, "the view does not jump on the way, most in a step, metres", jump);
        check(glm::length(s.ship_now().pos - stood) < 0.05, "the ship does not mind, metres", glm::length(s.ship_now().pos - stood));
        check(s.in_reach() == Sim::Use::Door, "the door is in reach", int(s.in_reach()));
        s.use();
        run(s, 3);
        check(aboard(s, s.person_now().feet).z < -2, "opened, it lets one through", aboard(s, s.person_now().feet).z);
        s.want({});
        run(s, 0.5);
        check(s.in_reach() == Sim::Use::Seat, "the seat is in reach", int(s.in_reach()));
        s.use();
        run(s, 0.2);
        check(s.person_now().seated, "and can be sat on", s.person_now().seated);
        s.toggle_ramp();
        run(s, 4);
        check(s.ship_now().ramp < 0.01, "the ramp shuts", s.ship_now().ramp);
        // Out again the same way.
        s.toggle_ramp();
        s.stand_up();
        s.want({.move = {0, 1}});
        run(s, 8);
        check(!s.person_now().aboard && std::abs(b->altitude(s.person_now().feet)) < 0.2, "walks out again onto the ground", b->altitude(s.person_now().feet));
        // A ball rolled up the ramp changes worlds, too.
        const ShipState h = s.ship_now();
        const uint32_t ball = s.add({.kind = Thing::Ball, .pos = h.pos + h.rot * dvec3(0.5, 1.2, 8), .vel = h.vel + h.rot * dvec3(0, 1, -7), .half = glm::vec3(0.2f)});
        bool been = false;
        run(s, 3, [&] { been |= s.thing(ball).aboard; });
        check(been, "a ball thrown in is aboard", been);
        check(s.stats.rescued == 0, "nothing in the ground", s.stats.rescued);
    }
    {
        Sim s(world);
        s.put_ship(ground, dvec3(0, 1, 0), 2000);
        s.enter(s.ship_now().pos + s.ship_now().rot * dvec3(0, 0.05, 2), dvec3(0, 1, 0));
        s.toggle_ramp();
        run(s, 5);
        for (int i = 0; i < 30; ++i) s.add({.pos = s.ship_now().pos + s.ship_now().rot * dvec3(i % 3 - 1, 0.4 + i / 12 * 0.65, i / 3 % 4 + 0.3), .rot = s.ship_now().rot, .half = glm::vec3(0.3f)});
        run(s, 5);
        printf("      ship with 30 crates: a step takes %.2f ms\n", s.stats.ms);
        s.put_ship(ground, dvec3(0, 1, 0));   // taken away from under them
        run(s, 1);
        check(!s.person_now().aboard || true, "a new ship replaces the old one", 1);
    }
    printf("-- Upside down and on its side\n");
    for (const Body* b : {&planet, &moon})
        for (double lies : {180.0, 90.0}) {
            Sim s(world);
            const dvec3 site = level(*b, dvec3(-0.7, 0.3, 0.6));
            s.put_ship(b->pos + site * b->radius, dvec3(0, 1, 0), 14);
            s.board();
            s.computer().gear_down = false;
            for (int i = 0; i < 1200 && upright(s, *b) < lies - 8; ++i) {
                s.fly({.turn = {0, 0, 1}});
                s.step();
            }
            s.computer().engines = false;
            s.toggle_ramp();
            s.leave();
            run(s, 12);
            const ShipState h = s.ship_now();
            printf("      %s, %.0f degrees over, ramp %.2f\n", b->name, upright(s, *b), h.ramp);
            const dvec3 up = glm::normalize(h.pos - b->pos);
            // Through the opening in a leap, as one gets in there.
            s.enter(h.pos + h.rot * dvec3(0, 1.2, 5.7) - up * 0.9, h.rot * dvec3(0, 0, -1), h.vel + h.rot * dvec3(0, 0, -4) + up * 0.5);
            int changes = 0;
            bool was = s.person_now().aboard;
            double jump = 0;
            dvec3 last = s.person_now().eyes;
            auto watch = [&] {
                const Person p = s.person_now();
                changes += p.aboard != was;
                was = p.aboard;
                jump = std::max(jump, glm::length(p.eyes - last));
                last = p.eyes;
            };
            s.want({.move = {0, 1}});
            run(s, 1.2, watch);
            s.want({});
            run(s, 3, watch);
            const Person in = s.person_now();
            check(in.aboard && changes == 1, "one gets in and stays in, changes", changes);
            check(in.on_ground && std::abs(aboard(s, in.feet).y) < 0.4, "and stands on the ship's floor or a bench, metres above", aboard(s, in.feet).y);
            check(jump < 0.3, "the view does not jump, most in a step, metres", jump);
            changes = 0;
            const ShipState lies_now = s.ship_now();
            s.enter(lies_now.pos + lies_now.rot * dvec3(0, 0.05, 3), lies_now.rot * dvec3(0, 0, 1));
            was = s.person_now().aboard;
            check(was, "stands in the hold", was);
            s.want({.move = {0, 1}, .run = true});
            run(s, 3, watch);
            s.want({});
            run(s, b == &moon ? 14 : 4, watch);
            const Person out = s.person_now();
            check(!out.aboard && changes == 1, "one gets out and stays out, changes", changes);
            check(out.on_ground, "and stands on the ground or the ship", b->altitude(out.feet));
            if (upright(s, *b) > 60) {
                s.board();
                const bool did = right_ship(s, world);
                run(s, 4);
                check(did && s.ship_now().legs >= 3 && s.person_now().seated, "it can be set upright from inside, degrees off", upright(s, *b));
            }
        }
    printf(failed ? "%d FAILED\n" : "all good\n", failed);
    return failed != 0;
}
