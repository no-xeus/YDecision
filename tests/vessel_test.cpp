// The SDK ships in the game's simulation (Spacecraft SDK S6b/S9): src/vessel.cpp driven through Sim, CPU only, fresh
// in-memory instances (no player save is read or written). The legacy craft keeps its own tests (ship_test).
#include "travel.h"
#include "vessel.h"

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
    printf(failed ? "%d FAILED\n" : "all good\n", failed);
    return failed ? 1 : 0;
}
