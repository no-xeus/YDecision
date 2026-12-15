// Checks of the body that follows the person: feet, limbs, hands, seat.
#include "figure.h"
#include "travel.h"
#include "residents.h"
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>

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
    {
        const auto sites = places(world);
        const auto planet = sites[3].cam.pos, moon = sites[5].cam.pos;
        namespace fs = std::filesystem;
        const auto dir = fs::temp_directory_path() / ("yd-residents-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        if (!fs::create_directory(dir)) return 1;
        Residents group(world, sites, dir.string());
        check(group.update(sites[0].cam.pos, 0, 0.016).empty(), "no residents in orbit", 0);
        auto local = group.nearby(planet);
        auto poses = group.update(planet, 0, 0.016);
        if (poses.size() != 2 || local.size() != 2) return 1;
        const auto first = poses[0]->at, second = poses[1]->at;
        const Look neighbour = local[1]->current;
        local[0]->current = people()[2].look;
        check(local[0]->save(), "save one resident", 0);
        for (int i = 1; i <= 60; ++i) poses = group.update(planet, i / 60.0, 1 / 60.0);
        check(glm::length(poses[0]->at - first) < 0.15 && glm::length(poses[1]->at - second) > 1,
              "one resident stands while the other walks", glm::length(poses[1]->at - second));
        check(poses[0]->wears == people()[2].look.now(true, false) && poses[1]->wears == neighbour.now(true, false),
              "editing one resident leaves the other dressed independently", 0);
        const auto away = group.update(moon, 2, 0.016);
        check(away.size() == 2 && away[0]->wears[Helmet] >= 0 && away[1]->wears[Helmet] >= 0,
              "moon residents wear helmets", double(away.size()));
        check(group.update(planet, 3, 0.016).front()->wears == people()[2].look.now(true, false), "returning preserves resident", 0);
        Residents restarted(world, sites, dir.string());
        const auto back = restarted.nearby(planet);
        check(back[0]->id == local[0]->id && back[0]->current == people()[2].look && back[1]->current == neighbour,
              "stable resident identities and outfits across reload", 0);
        fs::remove(local[0]->path);
        fs::remove(dir);
    }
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
        for (int s = 0; s < SLOTS; ++s) all &= !b.kinds[size_t(s)].empty();
        check(all, "every place has a part", double(b.parts.size()));
        all = true;
        for (int s = UpperArmLeft; s < FootRight; s += 2) all &= b.kinds[size_t(s)].size() > 1 && b.kinds[size_t(s)] == b.kinds[size_t(s + 1)];
        all &= b.kinds[SleeveLeft] == b.kinds[SleeveRight] && b.kinds[LegLeft] == b.kinds[LegRight];
        check(all, "left and right have the same choice", double(b.kinds[ForearmLeft].size()));
        check(b.tones.size() == b.kinds[Face].size() && b.kinds[Face] == b.kinds[Hair], "every face has hair and a complexion", double(b.tones.size()));
        size_t dressed = 0;
        for (const Someone& who : people()) {
            const Look back = Look::read(who.look.written(), people().back().look);
            dressed += back == who.look;
        }
        check(dressed == people().size(), "people are the same after saving", double(dressed));
        check(Look::read("face\tNobody\ntone\tx\nrubbish", people()[0].look).wears == people()[0].look.wears, "a damaged file changes nothing", 0);
        {
            Look custom = people().front().look;
            custom.tone = {0, 0.12345678f, 1};
            custom.dyes[2] = {0.3f, 0.23f, 0.12f, 1};
            custom.features = {-.21f,.54f,-.5f,.3f};
            custom.finishing = {-.4f,.42f,.93f,-.15f};
            custom.build = Build::Heavy;
            check(Look::read(custom.written(), people()[1].look) == custom, "facial details and build round trip", 0);
            check(Look::read("features\t1 2 bad\nfinishing\t0", custom) == custom,
                  "incomplete face rows preserve existing features", 0);
            check(Look::read("features\t8 -2 0 .4", custom).features == glm::vec4(1,-1,0,.4f),
                  "bound face adjustments", 0);
            {
                Look scanned = custom;
                scanned.scan(true);
                check(Look::read(scanned.written(), people()[1].look) == scanned && Look::read(custom.written(), scanned) == custom,
                      "the scanned head round trips, and saves from before it keep the generated head", 0);
                scanned.scan(false);
                check(!scanned.scanned && scanned.wears == custom.wears, "turning the scan off keeps face and hair", 0);
            }
            const Look before = custom;
            check(custom.put(Face, "Maren") && custom.name(Hair) == before.name(Hair) && custom.tone == before.tone,
                  "face selection preserves hair and complexion", 0);
            check(Look::read("torso\tnone\nhand-left\tnone\nfoot-right\tnone", custom) == custom,
                  "required parts survive invalid saves", 0);
            namespace fs = std::filesystem;
            const auto dir = fs::temp_directory_path() / ("yd-look-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
            if (fs::create_directory(dir)) {
                const auto path = (dir / "person.txt").string();
                check(before.save(path) && custom.save(path), "replace an existing save", 0);
                fs::create_directory(path + ".tmp");
                check(!before.save(path), "report a blocked write", 0);
                std::ifstream saved(path);
                check(Look::read({std::istreambuf_iterator<char>(saved), {}}, before) == custom,
                      "failed write preserves the previous outfit and exact complexion", 0);
                saved.close();
                fs::remove(path + ".tmp");
                fs::remove(path);
                fs::remove(dir);
            } else check(false, "create a temporary wardrobe directory", 0);
        }
        {
            Look officer = people()[3].look;
            check(Look::read("build\tbroad\r\nheadwear\tnone\r\n", officer).build == Build::Broad &&
                  Look::read("headwear\tnone\r\n", officer).wears[Headwear] < 0, "load CRLF wardrobe names", 0);
            check(officer.dyes[2] == glm::vec4(20, 37, 61, 255) / 255.0f, "official navy mantle", 0);
            const auto sealed = officer.now(false, false);
            check(officer.now(true, false)[Headwear] >= 0 && officer.now(true, false)[Hair] < 0 &&
                  sealed[Helmet] >= 0 && sealed[Headwear] < 0 && sealed[Implant] < 0, "helmet clears headwear", 0);
            check(officer.now(true, true)[Wrap] < 0 && officer.now(true, false)[Wrap] >= 0, "restore mantle after sitting", 0);
            check(Look::read("build\tunknown\nstature\t9", officer).stature == .065f, "bound height changes", 0);
        }
        // One part changes, the rest stays; a helmet goes on where there is no air.
        Look l = people()[0].look;
        l.put(ForearmLeft, "human");
        int other = 0;
        for (size_t s = 0; s < SLOTS; ++s) other += s != ForearmLeft && l.wears[s] != people()[0].look.wears[s];
        check(other == 0 && l.name(ForearmLeft) == "human", "another forearm leaves all else", other);
        check(l.now(true, false)[Helmet] < 0 && l.now(false, false)[Helmet] == 0 && l.now(false, false)[Pack] == 0 && l.now(false, true)[Pack] < 0, "helmet and pack where there is no air", 0);
        for (const auto& who : people()) {
            bool consistent = true;
            for (bool air : {false, true}) for (bool seated : {false, true}) {
                Pose body;
                body.wears = who.look.now(air, seated);
                const auto mask = b.hides(body.wears);
                bool hands[2]{};
                for (const Part& part : b.parts) {
                    body.own = false;
                    const bool outside = body.visible(part, mask, false);
                    body.own = true;
                    const bool inside = body.visible(part, mask, false);
                    consistent &= body.visible(part, mask, true) == outside;
                    if (part.slot == HandLeft || part.slot == HandRight) hands[part.slot - HandLeft] |= inside;
                    if (part.slot == Face || part.slot == Hair || part.slot == Helmet ||
                        part.slot == Headwear || part.slot == Implant || part.slot == Scarf)
                        consistent &= !inside;
                    else consistent &= inside == outside;
                }
                consistent &= hands[0] && hands[1];
            }
            check(consistent, "both hands, outfit and shadow across views", 0);
        }
        // Long sleeves hide the arm below them, rolled ones leave the forearm.
        auto shows = [&](const Look& k, Slot s) {
            const auto w = k.now(true, false);
            const uint32_t hid = b.hides(w);
            size_t n = 0, of = 0;
            for (const Part& p : b.parts)
                if (p.slot == s && p.kind == w[s]) of += p.count, n += p.hidden & hid ? 0 : p.count;
            return of ? double(n) / double(of) : 0;
        };
        check(shows(people()[0].look, ForearmLeft) > 0.99, "a rolled sleeve shows the forearm", shows(people()[0].look, ForearmLeft));
        check(shows(people()[3].look, ForearmLeft) < 0.35 && shows(people()[3].look, ThighLeft) < 0.01, "a uniform hides what is below it", shows(people()[3].look, ForearmLeft));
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
