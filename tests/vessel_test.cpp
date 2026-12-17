// The SDK ships in the game's simulation (Spacecraft SDK S6b/S9): src/vessel.cpp driven through Sim, CPU only, fresh
// in-memory instances (no player save is read or written). The legacy craft keeps its own tests (ship_test).
#include "travel.h"
#include "vessel.h"

#include <chrono>
#include <cstdio>
#include <filesystem>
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
static std::unique_ptr<Vessel> open(const char* id, bool dressed = false) {
    std::string why;
    const std::string dressing = std::string(YD_BUILD) + "/assets/craft/" + id;
    auto v = Vessel::open(std::string(YD_CRAFT) + "/ships/" + id + ".ship.json", dressed ? dressing : "", why);
    if (!v) printf("cannot open %s: %s\n", id, why.c_str());
    return v;
}
static int opening(const Vessel& v, const char* id) { return v.def().find("opening", id); }
static int part(const Vessel& v, const char* id) { return v.def().find("component", id); }

int main() {
    const World world;
    const Body& planet = world.bodies[0];
    const dvec3 site = level(planet, glm::normalize(dvec3(-0.7, 0.3, 0.6)), 300);
    const dvec3 ground = planet.pos + site * (planet.radius + planet.height(site));
    const dvec3 north = glm::normalize(glm::cross(site, glm::cross(dvec3(0, 1, 0), site)));

    printf("-- 40 m hybrid on the ground: parked, boarded, walked, the airlock\n");
    {
        Sim s(world);
        auto v = open("bench_hybrid_40");
        if (!v) return 1;
        v->set_down(world, ground, north);
        Vessel* h = v.get();
        s.put_craft(std::move(v));
        s.enter(ground + glm::cross(north, site) * 30.0, -glm::cross(north, site));
        run(s, 3);
        const auto r = h->readings(world);
        check(h->parked() && std::abs(r.clearance) < 0.2, "stands on its keel on the ground, clearance m", r.clearance);
        check(std::abs(r.felt_g - 1) < 0.02, "at the helm one feels the planet's 1 g (generator off on the ground)", r.felt_g);
        const int lock = opening(*h, "lock_outer");
        check(h->use({Vessel::Use::Opening, lock, ""}).find("opening") != std::string::npos, "the outer airlock door opens at sea level", 0);
        run(s, 4);
        s.board_craft(lock);
        check(s.in_craft() && s.person_now().aboard, "boards through the open outer door", s.in_craft());
        const dvec3 start = s.person_now().feet;
        const dvec3 local0 = h->frame().to_local(start);
        run(s, 1.5, [&] { s.want({.move = {0, 1}}); });
        const dvec3 local1 = h->frame().to_local(s.person_now().feet);
        const int room = craft::room_at(h->def(), local1 + dvec3(0, 0.5, 0), 0.2);
        check(glm::length(local1 - local0) > 0.5 && room >= 0, "walks inside and stays in a room, metres", glm::length(local1 - local0));
        check(std::abs(local1.y - local0.y) < 0.05, "on the floor (anchored to the deck), metres up", local1.y - local0.y);
        s.leave_craft(lock);
        run(s, 1);
        check(!s.in_craft() && s.present() && s.person_now().on_ground, "steps out onto the ground", s.person_now().on_ground);
        check(planet.altitude(s.person_now().feet) < 0.3, "beside the hull, feet above ground m", planet.altitude(s.person_now().feet));
        // The exterior is solid for things and people in the world.
        const dvec3 mid = h->frame().to_world(dvec3(0, 3, 0)), side = h->frame().to_world(dvec3(20, 3, 0));
        check(s.ray(side, mid) < 0.99, "the hull stops a ray from outside", s.ray(side, mid));
    }

    printf("-- 22 m tug in orbit: wheels turn it, the engine pushes it, the jump drive takes it to the moon\n");
    {
        Sim s(world);
        auto v = open("test_tug");
        if (!v) return 1;
        v->put_in_orbit(world, ground, north, 150e3);
        Vessel* t = v.get();
        s.put_craft(std::move(v));
        s.enter(t->frame().to_world(dvec3(0, 0, -3.5)), t->frame().dir_to_world(dvec3(0, 0, -1)));
        s.board_craft(opening(*t, "lock_outer"));
        check(s.in_craft(), "aboard in orbit", 0);
        run(s, 2);
        const auto fell = t->readings(world);
        check(std::abs(fell.felt_g - 1) < 0.05, "in free fall the generator gives 1 g at the helm", fell.felt_g);
        const dvec3 local0 = t->frame().to_local(s.person_now().feet);
        // Walk to the helm along the cabin, then sit.
        const int helm = part(*t, "helm");
        s.sit_craft(helm);
        check(t->piloted, "at the helm the controls are taken", t->piloted);
        const dvec3 nose0 = t->frame().dir_to_world(dvec3(0, 0, -1));
        t->helm.stick = {1, 0, 0};
        run(s, 2);
        t->helm.stick = {0, 0, 0};
        run(s, 4);
        const double turned = glm::degrees(std::acos(glm::clamp(glm::dot(nose0, t->frame().dir_to_world(dvec3(0, 0, -1))), -1.0, 1.0)));
        check(turned > 2, "pitch on the stick turns the nose, degrees", turned);
        check(glm::length(t->frame().omega) < 0.01, "assist stops the turn when the stick is let go, rad/s", glm::length(t->frame().omega));
        const double fuel0 = t->readings(world).propellant_kg;
        const dvec3 v0 = t->frame().vel;
        t->helm.throttle = 1;
        run(s, 5);
        t->helm.throttle = 0;
        const double dv = glm::length(t->frame().vel - v0), used = fuel0 - t->readings(world).propellant_kg;
        check(dv > 5 && used > 1, "full throttle for 5 s changes the velocity, m/s", dv);
        check(used > 1, "and burns propellant, kg", used);
        s.stand_up();
        run(s, 1);
        check(s.in_craft() && !s.person_now().seated, "stands up beside the helm", 0);

        // Jump to 30 km above the moon.
        const Body& moon = world.bodies[1];
        const dvec3 target = moon.pos + glm::normalize(planet.pos - moon.pos) * (moon.radius + moon.high + 30e3);
        check(t->jump(target).empty(), "a jump to the moon is accepted (range test preset)", 0);
        const dvec3 aboard0 = t->frame().to_local(s.person_now().feet);
        int arrivals = 0;
        double seconds = 0, off = 1e30;
        while (seconds < 60 && arrivals == 0) {
            run(s, 0.5, [&] {
                if (!t->take_arrival().empty()) ++arrivals, off = glm::length(t->frame().pos - target);
            });
            seconds += 0.5;
        }
        check(arrivals == 1 && off < 30, "arrives once, at the target (it keeps its velocity through the jump), metres off", off);
        check(seconds > 20 && seconds < 30, "in real time: spool 20 s and transit 2 s, seconds", seconds);
        run(s, 2, [&] { arrivals += !t->take_arrival().empty(); });
        check(arrivals == 1, "and announces it only once", arrivals);
        const dvec3 aboard1 = t->frame().to_local(s.person_now().feet);
        check(glm::length(aboard1 - aboard0) < 0.3, "the person stayed where they stood aboard, metres", glm::length(aboard1 - aboard0));
        check(glm::length(s.person_now().feet - t->frame().to_world(aboard1)) < 0.01, "and is carried in the world with the ship", 0);
        (void)local0;
    }

    printf("-- Tug: repair, damage, sleep through a jump, save and reload mid-transit\n");
    {
        Sim s(world);
        auto v = open("test_tug");
        if (!v) return 1;
        v->put_in_orbit(world, ground, north, 150e3);
        Vessel* t = v.get();
        s.put_craft(std::move(v));
        s.enter(t->frame().to_world(dvec3(0, 0, -3.5)), t->frame().dir_to_world(dvec3(0, 0, -1)));
        s.board_craft(opening(*t, "lock_outer"));
        run(s, 1);
        const int pump = part(*t, "coolant_pump");
        t->systems().set_condition("coolant_pump", 0.2);
        run(s, 0.1);
        double worked = 0;
        const std::string said = t->repair({Vessel::Use::Part, pump, ""}, worked);
        check(t->systems().state().components.at("coolant_pump").condition == 1 && worked > 0, "a worn pump is replaced, minutes of work", worked / 60);
        const std::string serial = t->systems().state().components.at("coolant_pump").serial;
        // A hit through the cabin's region opens a breach; a patch closes it.
        const auto& regions = t->def().regions;
        int cabin = -1;
        for (size_t i = 0; i < regions.size(); ++i) if (regions[i].id == "engine_room_port") cabin = int(i);
        if (cabin >= 0) {
            const std::string r = t->hit(regions[size_t(cabin)].box.mid(), 5e8);
            run(s, 2);
            const bool breached = !t->systems().state().breaches.empty();
            check(breached, "a heavy hit breaches the engine room", 0);
            const std::string p = t->repair({Vessel::Use::Region, cabin, ""}, worked);
            check(t->systems().state().breaches.empty() || p.find("patched") != std::string::npos, "and a patch seals it", worked / 60);
        } else check(false, "the tug has a cabin damage region", 0);
        // Sleep through a jump: arrival exactly once, inside the sleep.
        const Body& moon = world.bodies[1];
        const dvec3 target = moon.pos + glm::normalize(planet.pos - moon.pos) * (moon.radius + moon.high + 30e3);
        std::string why;
        {   // under power with nobody's hands off the throttle: refused; coasting in orbit with the engine quiet: allowed
            const bool was = t->piloted;
            const double throttle = t->helm.throttle;
            t->piloted = true, t->helm.throttle = 0.5;
            check(t->sleep(world, 60, why) == 0 && !why.empty(), "no sleep while flying under power without a route", 0);
            t->helm.throttle = 0;
            const dvec3 before = t->frame().pos;
            const double slept = t->sleep(world, 60, why);
            const double moved = glm::length(t->frame().pos - before);
            check(slept == 60 && moved > 60 * 1000, "sleep while coasting in orbit, and the orbit goes on (m)", moved);
            t->piloted = was, t->helm.throttle = throttle;
        }
        check(t->jump(target).empty(), "jump planned", 0);
        run(s, 5);
        // Save mid-spool, reload into a fresh ship, and go on.
        const std::string saved = t->save();
        auto again = open("test_tug");
        std::string rwhy;
        check(again->restore(saved, rwhy), "the saved state reads back", 0);
        check(again->save() == saved, "byte-identical after reading back", double(saved.size()));
        check(again->systems().state().components.at("coolant_pump").serial == serial, "the repair persists (new serial)", 0);
        const double slept = again->sleep(world, 8 * 3600, why);
        const double off = glm::length(again->frame().pos - target);
        check(again->take_arrival() == "ARRIVED", "sleeping, it arrives", slept);
        check(slept > 15 && slept < 30, "and the sleep ends at the arrival (spool left and transit), seconds slept", slept);
        check(again->take_arrival().empty(), "exactly once", 0);
        check(off < 1000, "at the target (orbital velocity kept during the last chunk), metres", off);
    }

    printf("-- 12 m aircraft: rolls, lifts and flies on its wings\n");
    {
        Sim s(world);
        auto v = open("test_aircraft");
        if (!v) return 1;
        v->set_down(world, ground, north);
        Vessel* a = v.get();
        s.put_craft(std::move(v));
        s.enter(a->frame().to_world(dvec3(0, 0.2, -3.5)), north);
        s.board_craft(opening(*a, "canopy"));
        s.sit_craft(part(*a, "helm"));
        a->helm.throttle = 1;
        double most = 0;
        run(s, 40, [&] {
            const auto r = a->readings(world);
            most = std::max(most, r.clearance);
            a->helm.stick = {r.airspeed > 55 ? 0.35 : 0.0, 0, 0};
        });
        const auto r = a->readings(world);
        check(r.airspeed > 50, "accelerates down the ground on its wheels, m/s", r.airspeed);
        check(most > 20, "and climbs away on its wings, metres", most);
    }

    printf("-- 400 m capital: a step, pieces from far and from a corridor\n");
    {
        auto v = open("bench_capital_400", std::filesystem::exists(std::string(YD_BUILD) + "/assets/craft/bench_capital_400/dressing.json"));
        if (!v) return 1;
        v->put_in_orbit(world, ground, north, 300e3);
        double worst = 0;
        for (int i = 0; i < 120; ++i) v->step(world, Sim::STEP), worst = std::max(worst, v->step_ms);
        check(worst < 8.3, "a step stays within a 120 Hz frame, ms worst", worst);
        const craft::ShipFrame f = v->frame();
        auto far = v->pieces(f.to_world(dvec3(0, 0, -5000)), 1.0, 900);
        const auto far_stats = v->drawn;
        auto in = v->pieces(f.to_world(dvec3(0, 1.6, -175)), 1.0, 900);
        const auto in_stats = v->drawn;
        printf("      far: %zu pieces (%zu proxies); corridor %s: %zu pieces, %zu rooms, %zu sets, %zu required\n", far_stats.pieces, far_stats.proxies,
               in_stats.eye_room.c_str(), in_stats.pieces, in_stats.rooms, in_stats.sets, in_stats.required);
        check(far_stats.proxies >= 1 && far_stats.rooms == 0, "5 km out: the merged stand-in, no rooms", double(far_stats.proxies));
        check(in_stats.eye_room != "outside" && !in_stats.exterior && in_stats.sets <= 256, "inside with doors shut: its own rooms, no exterior, sets", double(in_stats.sets));
    }
    printf("-- 12 m aircraft: damage and repair from the ground (no walkable room: serviced from outside)\n");
    {
        auto v = open("test_aircraft");
        if (!v) return 1;
        v->set_down(world, ground, north);
        for (int i = 0; i < 120; ++i) v->step(world, Sim::STEP);
        const dvec3 eye(2.2, 0.9, 0.5), at(0, -0.45, 0.5);
        const std::string none = v->reach(eye, glm::normalize(at - eye), true).hint;
        const std::string hit = v->hit(at, 2.5e7);
        printf("      %s\n", hit.c_str());
        auto u = v->reach(eye, glm::normalize(at - eye), true);
        check(u.kind == Vessel::Use::Region && u.hint.find("tank_bay") != std::string::npos, "from the ground the breached tank bay is in reach (R)", double(u.kind));
        size_t holes = 0;
        for (const auto& m : v->marks()) holes += m.kind == VesselMark::Hole;
        check(holes >= 1, "the hole shows on the hull", double(holes));
        double worked = 0, total = 0;
        std::string done;
        for (int i = 0; i < 6; ++i) {
            u = v->reach(eye, glm::normalize(at - eye), true);
            if (u.kind != Vessel::Use::Region && u.kind != Vessel::Use::Part) break;
            worked = 0;
            done += v->repair(u, worked) + "; ";
            if (worked <= 0) break;
            total += v->pass(world, worked);
        }
        printf("      %s(%.0f min)\n", done.c_str(), total / 60);
        size_t patches = 0;
        for (const auto& m : v->marks()) patches += m.kind == VesselMark::Patch;
        const bool fed = !v->systems().state().broken.count("feed");
        check(total > 0 && patches >= 1 && fed, "patched and the feed reconnected: a patch on the hull, ship time passed", total);
        check(v->reach(eye, glm::normalize(at - eye), true).kind != Vessel::Use::Region, "nothing left to repair there", 0);
        (void)none;
    }

    printf("-- trees: found as the card draws them, solid to the hull, felled when pushed past what they hold\n");
    {
        Ecology eco(planet.radius);
        // Woods on fairly flat ground.
        dvec3 wood{0};
        for (int i = 0; i < 4000 && wood == dvec3(0); ++i) {
            const double a = i * 2.39996, z = 1 - 2 * (i + 0.5) / 4000;
            const dvec3 d = glm::normalize(dvec3(std::cos(a) * std::sqrt(1 - z * z), z, std::sin(a) * std::sqrt(1 - z * z)));
            const Biomes bi = planet.biomes(d);
            if (bi.a == Biome::Forest && bi.blend < 0.05 && planet.height(d) > 30) wood = d;
        }
        check(wood != dvec3(0), "found temperate forest", wood.y);
        const dvec3 spot = level(planet, wood, 80);
        const dvec3 at = planet.pos + spot * (planet.radius + planet.height(spot));
        Vegetation veg(world, &eco), again(world, &eco);
        const auto t0 = std::chrono::steady_clock::now();
        auto trees = veg.near(at, 40);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        const auto t1 = std::chrono::steady_clock::now();
        veg.near(at, 40);
        const double cached = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t1).count();
        auto same = again.near(at, 40);
        size_t solid = 0, sane = 0;
        bool equal = same.size() == trees.size();
        for (size_t i = 0; i < trees.size(); ++i) {
            const Tree& t = trees[i];
            solid += t.solid();
            sane += t.height > 0.3 && t.height < 30 && std::abs(planet.altitude(t.root) + 0.15) < 0.5 && t.radius > 0.04 && t.radius < 1;
            if (equal) equal = glm::length(same[i].root - t.root) < 1e-9 && same[i].height == t.height && same[i].kind == t.kind;
        }
        printf("      %zu woody plants within 40 m (%zu trees), %.1f ms, again from the cache %.2f ms, %zu cells known\n", trees.size(), solid, ms, cached, veg.cells_known());
        check(solid > 15, "a wood has trees within 40 m", double(solid));
        check(sane == trees.size(), "each stands on the ground, 15 cm in, with a plausible size", double(sane));
        check(equal, "the same trees from a fresh finder (from the cell alone)", double(same.size()));
        check(ms < 200, "finding them costs, ms", ms);
        Tree big = trees.front();
        for (const Tree& t : trees) if (t.solid() && t.height > big.height) big = t;
        veg.fell(big);
        bool gone = true;
        for (const Tree& t : veg.near(at, 40)) gone &= glm::length(t.root - big.root) > 1e-6;
        check(gone && eco.edits().size() == 1, "a felled tree is gone, and the ecology remembers its cell", double(eco.edits().size()));

        // A ship placed a few metres short of a trunk, nose towards it, on a clear spot.
        auto place = [&](Vessel& v, Vegetation& vg, double gap, Tree& target, const dvec3& where) {
            for (const Tree& t : vg.near(where, 60)) {
                if (!t.solid() || t.height < 8) continue;
                const dvec3 up = t.up, fwd = glm::normalize(glm::cross(up, glm::cross(dvec3(0, 0, 1), up)));
                const auto& h = v.compiled().lod[0].bounds;
                const dvec3 g = t.root + up * 0.15 - fwd * (-h.min.z + gap + t.radius);
                const dvec3 gd = glm::normalize(g - planet.pos);
                v.set_down(world, planet.pos + gd * (planet.radius + planet.height(gd)), fwd);
                if (v.trees_inside(vg).empty()) { target = t; return true; }
            }
            return false;
        };
        {
            Ecology e2(planet.radius);
            Vegetation vg(world, &e2);
            auto v = open("test_aircraft");
            Tree target;
            const bool placed = v && place(*v, vg, 2.0, target, at);
            check(placed, "the light aircraft stands clear of trees, a trunk ahead", 0);
            if (placed) {
                v->vegetation = &vg;
                v->piloted = true, v->helm.throttle = 0.35;
                const dvec3 start = v->frame().pos;
                int touched = 0;
                for (int i = 0; i < 600; ++i) { v->step(world, Sim::STEP); touched = std::max(touched, v->trees.touching); }
                const double moved = glm::length(v->frame().pos - start), speed = v->readings(world).speed;
                printf("      aircraft under 35%% throttle: moved %.2f m, %.2f m/s, %d trunks touching, %.0f kN, %zu felled\n", moved, speed,
                       v->trees.touching, v->trees.force_n / 1e3, v->trees.felled);
                check(touched > 0 && v->trees.felled == 0, "the trunk holds the thrusting aircraft (touching, none felled)", double(touched));
                check(moved < 2.0 + 1.0 && speed < 0.5, "it stops at the trunk, m moved", moved);
            }
        }
        {
            Ecology e3(planet.radius);
            Vegetation vg(world, &e3);
            auto v = open("bench_hybrid_40");
            Tree target;
            bool placed = false;
            dvec3 open_at{0};
            // Scattered trees on savanna: room for 40 m with a trunk ahead.
            for (int i = 0; i < 6000 && v && !placed; ++i) {
                const double a = i * 2.39996, z = 1 - 2 * (i + 0.5) / 6000;
                const dvec3 d = glm::normalize(dvec3(std::cos(a) * std::sqrt(1 - z * z), z, std::sin(a) * std::sqrt(1 - z * z)));
                const Biomes bi = planet.biomes(d);
                if (bi.a != Biome::Savanna || bi.blend > 0.05 || planet.height(d) < 30) continue;
                const dvec3 sp = level(planet, d, 80);
                open_at = planet.pos + sp * (planet.radius + planet.height(sp));
                placed = place(*v, vg, 3.0, target, open_at);
            }
            check(placed, "the 40 m hybrid stands clear of trees, a trunk ahead", 0);
            if (placed) {
                v->vegetation = &vg;
                v->piloted = true, v->helm.throttle = 0.05;   // wakes it from parked, as play does
                v->step(world, Sim::STEP);
                v->helm.throttle = 0, v->piloted = false;
                v->systems().state_for_flight().motion->vel = v->frame().rot * dvec3(0, 0, -25);
                for (int i = 0; i < 240; ++i) v->step(world, Sim::STEP);
                printf("      hybrid at 25 m/s: %zu felled (%s), now %.1f m/s\n", v->trees.felled, v->trees.last.c_str(), v->readings(world).speed);
                check(v->trees.felled >= 1 && !e3.edits().empty(), "94 t at 25 m/s fells what it hits, the ecology remembers", double(v->trees.felled));
                bool target_gone = true;
                for (const Tree& t : vg.near(open_at, 80)) target_gone &= glm::length(t.root - target.root) > 1e-6;
                check(target_gone, "the trunk ahead is down", 0);
            }
        }
        {
            auto v = open("test_aircraft");
            v->set_down(world, ground, north);
            for (int i = 0; i < 60; ++i) v->step(world, Sim::STEP);
            check(v->trees.near == 0 && v->trees.felled == 0, "without a finder no trees (tests, the moon)", 0);
        }
    }

    printf(failed ? "%d FAILED\n" : "all good\n", failed);
    return failed ? 1 : 0;
}
