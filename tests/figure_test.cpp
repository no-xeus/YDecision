// Checks of the body that follows the person: feet, limbs, hands, seat.
#include "figure.h"
#include "travel.h"
#include <chrono>
#include <cstdio>

using glm::dvec3;
using glm::vec3;
static int failed = 0;
static void check(bool ok, const char* what, double value) {
    printf("%s  %s (%g)\n", ok ? "ok  " : "FAIL", what, value);
    failed += !ok;
}

struct Seen {          // the worst of a while, in metres
    double slide = 0, sunk = 0, hang = 0, stretch = 0, jump = 0, neck = 0, speed = 0, ms = 0;
    int steps = 0, held = 0, frames = 0;
};
static dvec3 spot(const Pose& p, int bone) { return p.at + p.rot * dvec3(p.bones.pos[size_t(bone)]); }

// At 60 pictures a second.
static Seen watch(Sim& sim, Figure& f, const Walk& w, double seconds, bool own, double settle = 1) {
    Seen s;
    Pose old;
    bool was[2] = {};
    dvec3 ball[2];
    const int n = int(seconds * 60);
    for (int i = 0; i < n; ++i) {
        sim.want(w);
        sim.advance(1 / 60.0);
        const Person me = sim.person();
        const auto t0 = std::chrono::steady_clock::now();
        const Pose p = f.follow(sim, me, {}, own, 1 / 60.0);
        s.ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / n;
        for (int b = 1; b < BONES; ++b) {
            const double have = glm::length(p.bones.pos[size_t(b)] - p.bones.pos[size_t(f.moves().parent(b))]);
            s.stretch = std::max(s.stretch, std::abs(have - double(glm::length(f.moves().offset(b)))));
        }
        for (const auto& q : p.bones.rot)
            if (!(std::abs(glm::length(q) - 1) < 1e-3)) s.stretch = 1e9;
        if (i > settle * 60) {
            const dvec3 move = p.at - old.at;
            for (int b = 0; b < BONES; ++b) s.jump = std::max(s.jump, glm::length(spot(p, b) - spot(old, b) - move));
            const dvec3 off = spot(p, Neck) - me.eyes;
            s.neck = std::max(s.neck, glm::length(off - me.up * glm::dot(off, me.up)));
            s.speed += glm::length(me.going);
            for (int k = 0; k < 2; ++k) {
                const dvec3 at = spot(p, k ? BallR : BallL);
                const bool held = f.moves().held(k);
                if (held && was[k]) {
                    const dvec3 d = at - ball[k];
                    s.slide = std::max(s.slide, glm::length(d - me.up * glm::dot(d, me.up)));
                }
                s.steps += held && !was[k];
                s.held += held;
                const double hit = sim.ray(at + me.up * 0.5, at - me.up * 0.5) - 0.5;   // of the ball, over what is below it
                if (me.on_ground) s.sunk = std::max(s.sunk, -hit);
                if (me.on_ground && held) s.hang = std::max(s.hang, hit);
                was[k] = held;
                ball[k] = at;
            }
            ++s.frames;
        }
        old = p;
    }
    s.speed /= std::max(s.frames, 1);
    return s;
}

int main() {
    const World world;
    for (int m = 0; m < 2; ++m) {
        printf("-- On foot, %s\n", world.bodies[size_t(m)].name);
        const Body& b = world.bodies[size_t(m)];
        const dvec3 dir = level(b, glm::normalize(dvec3(-0.7, 0.3, 0.6)), 3000);
        Sim sim(world);
        Figure f;
        sim.enter(b.pos + dir * (b.radius + b.height(dir) + 0.1), glm::cross(dir, dvec3(0, 1, 0)));
        Seen s = watch(sim, f, {}, 4, true, 2);
        check(s.slide < 0.002, "standing, feet stay where they are", s.slide);
        check(s.jump < 0.02, "and nothing jerks", s.jump);
        check(s.neck < 0.22, "the neck is below the eyes", s.neck);
        check(s.sunk < 0.04 && s.hang < 0.06, "the feet are on the ground", std::max(s.sunk, s.hang));
        const struct {
            const char* name;
            Walk w;
        } ways[] = {{"ahead", {{0, 1}}}, {"running", {{0, 1}, {}, true}}, {"aside", {{1, 0}}}, {"back", {{0, -1}}}, {"in a curve", {{0, 1}, {0.02, 0}}}, {"running aside", {{-1, 0}, {}, true}}};
        for (const auto& w : ways) {
            s = watch(sim, f, w.w, 6, true);
            printf("      %s: %.1f m/s, %d steps, feet down %.0f%%, %.2f ms\n", w.name, s.speed, s.steps, 50.0 * s.held / s.frames, s.ms);
            check(s.slide < 0.03, "a foot that is down stays", s.slide);
            check(s.steps >= 4, "there are steps", s.steps);
            check(s.jump < 0.35, "no limb jumps", s.jump);
            check(s.neck < 0.35, "the neck keeps below the eyes", s.neck);
            check(s.stretch < 1e-3, "bones keep their length", s.stretch);
            check(s.sunk < 0.12, "feet do not go through the ground", s.sunk);
        }
        watch(sim, f, {}, 3, true);
        const double apart = glm::length(spot(f.pose(), BallL) - spot(f.pose(), BallR));
        check(apart < 0.6, "having stopped, the feet stand side by side", apart);
        // The head turns: the feet follow with steps, not by sliding.
        watch(sim, f, {}, 2, true);
        const dvec3 before = f.pose().rot * dvec3(0, 0, 1);
        s = watch(sim, f, {{}, {0.03, 0}}, 2, true, 0);
        watch(sim, f, {}, 2, true);
        const double turned = std::acos(glm::clamp(glm::dot(before, f.pose().rot * dvec3(0, 0, 1)), -1.0, 1.0));
        check(turned > 2.0, "turning round, the body follows the head", turned);
        Walk hop;
        hop.jump = true;
        sim.want(hop);
        s = watch(sim, f, {}, 2, false, 0);
        check(s.jump < 0.35 && s.stretch < 1e-3, "jumping", s.jump);
    }
    printf("-- In the ship\n");
    {
        Camera cam;
        Sim sim(world);
        Figure f;
        Spot to;
        to.body = 0, to.at = Spot::Ground, to.above = 0, to.dir = level(world.bodies[0], glm::normalize(dvec3(-0.7, 0.3, 0.6)), 3000), to.facing = {0, 1, 0};
        travel(sim, world, cam, to, Way::Ship);
        sim.advance(0.5);
        const ShipState h = sim.ship();
        const Person me = sim.person();
        std::array<Hand, 2> hands;
        for (int s = 0; s < 2; ++s) {
            const double x = s ? 0.365 : -0.365;
            hands[size_t(s)] = {true, h.pos + h.rot * dvec3(x, 0.92, -3.45), h.rot * dvec3(0, -0.4, -1), h.rot * dvec3(s ? 0.5 : -0.5, 1, 0)};
        }
        const Pose p = f.follow(sim, me, hands, true, 1 / 60.0);
        auto in = [&](int bone) { return glm::conjugate(h.rot) * (spot(p, bone) - h.pos); };
        for (int s = 0; s < 2; ++s) check(glm::length(spot(p, s ? HandR : HandL) - hands[size_t(s)].wrist) < 0.06, "hands reach the sticks", glm::length(spot(p, s ? HandR : HandL) - hands[size_t(s)].wrist));
        check(in(Pelvis).y > 0.53 && in(Pelvis).y < 0.72, "hips on the seat", in(Pelvis).y);
        check(in(FootL).y > 0.03 && in(FootL).y < 0.3, "feet over the floor", in(FootL).y);
        check(in(CalfL).z < in(Pelvis).z - 0.3, "knees ahead", in(CalfL).z);
        sim.stand_up();
        Seen s = watch(sim, f, {{0, 0.2}}, 2, true);
        check(s.stretch < 1e-3 && s.slide < 0.03, "standing up in the hold", s.slide);
    }
    printf("-- Parts\n");
    {
        const BodyFile& b = body_file();
        bool all = true;
        for (int s = 0; s < SLOTS; ++s) all &= !b.fitting(Slot(s)).empty();
        check(all, "every place has a part", double(b.parts.size()));
        check(b.fitting(ShinLeft).size() > 1 && b.fitting(ShinLeft).size() == b.fitting(ShinRight).size(), "there is a choice of shins", double(b.fitting(ShinLeft).size()));
        // Running: pistons stay on both their bones and never come apart, muscles end where they are fixed.
        const Body& ground = world.bodies[0];
        const dvec3 dir = level(ground, glm::normalize(dvec3(-0.7, 0.3, 0.6)), 3000);
        Sim sim(world);
        Figure f;
        sim.enter(ground.pos + dir * (ground.radius + ground.height(dir) + 0.1), glm::cross(dir, dvec3(0, 1, 0)));
        size_t worst = 0;
        double off = 0, least = 9, most = 0;
        sim.want({{0, 1}, {}, true});
        for (int i = 0; i < 300; ++i) {
            sim.advance(1 / 60.0);
            const Pose& p = f.follow(sim, sim.person(), {}, false, 1 / 60.0);
            for (size_t k = 0; k < b.links.size(); ++k) {
                const Link& l = b.links[k];
                auto put = [&](size_t m, const vec3& v) { return vec3(p.moved[m] * glm::vec4(v, 1)); };
                const vec3 at = put(size_t(l.from), l.at), end = put(size_t(l.to), l.end);
                const size_t m = BONES + k * 3;
                off = std::max({off, double(glm::length(put(m, l.at) - at)), double(glm::length(put(m + 1, l.end) - end)), double(glm::length(put(m + 2, l.at) - at))});
                const double s = glm::length(end - at) / glm::length(l.end - l.at);
                if (s > 0.3 && s < 2) off = std::max(off, double(glm::length(put(m + 2, l.end) - end)));
                if (s < least || s > most) worst = k;
                least = std::min(least, s), most = std::max(most, s);
            }
        }
        check(off < 1e-3, "pistons and muscles end where they are fixed", off);
        check(least > 0.35 && most < 1.75, "none is squashed flat or torn, shortest", least);
        printf("      longest %.2f, the last to set a record: link %zu, bones %d and %d\n", most, worst, b.links[worst].from, b.links[worst].to);
    }
    printf(failed ? "%d failed\n" : "all good\n", failed);
    return failed != 0;
}
