// Spacecraft SDK S6: forces, simplified aerodynamics, rigid-body flight, felt acceleration, envelope and travel.
// Fixtures: craft/ships/test_aircraft.ship.json (atmosphere only) and test_tug.ship.json (vacuum only, jump drive).
#include "craft/flight.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

using namespace craft;

static int failed = 0;
static void check(bool ok, const char* what, double value = 0) {
    std::printf("%s  %s (%g)\n", ok ? "ok  " : "FAIL", what, value);
    if (!ok) ++failed;
}
static const std::string DIR = YD_CRAFT;
static bool has(const std::vector<Alert>& a, const char* code) {
    for (const auto& x : a) if (x.code == code) return true;
    return false;
}
static constexpr double DEG = 3.14159265358979323846 / 180, DT = 1.0 / 120;

// Air thins with height (isothermal test atmosphere, 8.5 km scale height).
static Medium air_at(double y) {
    Medium m = Medium::sea_level();
    const double k = std::exp(-std::max(0.0, y) / 8500);
    m.density *= k, m.pressure_pa *= k;
    return m;
}
static double pitch_deg(const State::Motion& m) {
    const dvec3 nose = glm::mat3_cast(m.rot) * dvec3(0, 0, -1);
    return std::asin(std::clamp(nose.y, -1.0, 1.0)) / DEG;
}

int main() {
    Loaded la = load(DIR + "/ships/test_aircraft.ship.json"), lt = load(DIR + "/ships/test_tug.ship.json");
    if (!la.ok() || !lt.ok()) { std::printf("fixtures do not load\n"); return 1; }
    const Definition& ac = *la.def;
    const Definition& tug = *lt.def;

    std::printf("-- Aircraft: lift, drag, stall (simplified model)\n");
    {
        Systems s(ac, fresh(ac, 0.8));
        s.step({}, Environment::sea_level());
        State::Motion m;
        m.vel = {0, 0, -100};
        const Forces a = forces(s, m, Medium::sea_level(dvec3(0)), {});
        m.vel = {0, 0, -200};
        const Forces b = forces(s, m, Medium::sea_level(dvec3(0)), {});
        check(std::abs(glm::length(b.lift) / glm::length(a.lift) - 4) < 1e-9, "lift grows with the square of airspeed", glm::length(b.lift) / glm::length(a.lift));
        Medium thin = Medium::sea_level(dvec3(0));
        thin.density *= 0.5;
        m.vel = {0, 0, -100};
        const Forces c = forces(s, m, thin, {});
        check(std::abs(glm::length(c.lift) / glm::length(a.lift) - 0.5) < 1e-9, "and with air density", glm::length(c.lift) / glm::length(a.lift));
        check(a.lift.y > 0 && a.drag.z > 0, "wings set at 2 deg lift up; drag points back", a.lift.y);
        m.vel = {0, 0, 0};
        const Forces z = forces(s, m, Medium::sea_level(), {});
        check(glm::length(z.lift) == 0 && std::abs(z.accel.y + 9.80665) < 1e-9, "no airflow, no lift: it falls at g (no anti-gravity)", z.accel.y);
        m.vel = {0, 0, -100};
        m.rot = glm::angleAxis(25 * DEG, dvec3(1, 0, 0));       // nose 25 deg up, flight path level
        const Forces st = forces(s, m, Medium::sea_level(), {});
        check(st.stalled && has(envelope(s, st, Medium::sea_level()), "ENVELOPE_STALL"), "25 deg angle of attack stalls the wings");
        check(has(envelope(s, a, Medium::vacuum()), "ENVELOPE_ENVIRONMENT"), "atmosphere-only craft outside the atmosphere is flagged");
    }

    std::printf("-- Aircraft: free flight, controls and glide\n");
    {
        auto fly = [&](Controls c, double seconds, double& alt_change, double& worst_pitch, double& speed_end, State::Motion* out = nullptr) {
            Systems s(ac, fresh(ac, 0.8));
            State::Motion m;
            m.pos = {0, 1000, 0}, m.vel = {0, 0, -110};
            bool stalled = false;
            worst_pitch = 0;
            for (int i = 0; i < int(seconds / DT); ++i) {
                s.step(c, Environment::sea_level());
                const Forces f = forces(s, m, air_at(m.pos.y), c);
                stalled |= f.stalled;
                integrate(m, f, DT);
                worst_pitch = std::max(worst_pitch, std::abs(pitch_deg(m)));
            }
            alt_change = m.pos.y - 1000, speed_end = glm::length(m.vel);
            if (out) *out = m;
            return !stalled;
        };
        double dy, wp, v;
        Controls cruise;
        cruise.throttle = 0.4;
        check(fly(cruise, 60, dy, wp, v), "a minute of powered flight hands off: no stall");
        check(wp < 20 && v > 70 && v < 170, "statically stable: pitch stays within 20 deg, speed bounded", wp);
        std::printf("      altitude %+.0f m, speed %.0f m/s, worst pitch %.1f deg\n", dy, v, wp);
        double gdy, gwp, gv;
        fly({}, 60, gdy, gwp, gv);
        check(gdy < dy - 100 && gdy < 0, "engine off it glides down: wings alone do not hold it up", gdy);
        State::Motion r, p, y;
        Controls roll = cruise, pitch = cruise, yaw = cruise;
        roll.roll = 1, pitch.pitch = 1, yaw.yaw = 1;
        fly(roll, 0.5, dy, wp, v, &r), fly(pitch, 0.5, dy, wp, v, &p), fly(yaw, 0.5, dy, wp, v, &y);
        check(r.omega.z < -0.05, "roll right: starboard wing goes down", r.omega.z);
        check(p.omega.x > 0.05, "pitch up: the nose rises", p.omega.x);
        check(y.omega.y < -0.02, "yaw right: the nose swings to starboard", y.omega.y);
    }

    std::printf("-- Tug: vacuum burn, mass, centre of gravity, what occupants feel\n");
    {
        Systems s(tug, fresh(tug, 0.8));
        State::Motion m;
        Controls c;
        c.throttle = 1;
        const double m0 = mass_properties(tug, &s.state()).mass_kg;
        const double z0 = mass_properties(tug, &s.state()).com.z;
        Forces f;
        for (int i = 0; i < 120 * 60; ++i) {
            s.step(c, Environment::vacuum());
            f = forces(s, m, Medium::vacuum(), c);
            integrate(m, f, DT);
        }
        const double m1 = mass_properties(tug, &s.state()).mass_kg, z1 = mass_properties(tug, &s.state()).com.z;
        const double rocket = 3200 * std::log(m0 / m1);
        check(std::abs(-m.vel.z / rocket - 1) < 0.002, "delta-v matches the rocket equation within 0.2 %", -m.vel.z / rocket);
        // Gimbal trim aims the thrust through the moving centre of mass: a slight tilt, no tumbling.
        std::printf("      sideways %.2f m/s of %.0f m/s\n", glm::length(dvec3(m.vel.x, m.vel.y, 0)), -m.vel.z);
        check(glm::length(dvec3(m.vel.x, m.vel.y, 0)) < 0.03 * -m.vel.z && glm::length(m.omega) < 1e-3, "gimbal trim: thrust tilts at most a few degrees, no tumbling", glm::length(m.omega));
        check(z1 < z0 - 0.05, "centre of mass moves forward as the aft tanks drain", z0 - z1);
        const dvec3 cabin(0, 1, -3.5);
        const dvec3 on = felt(f, m, Medium::vacuum(), cabin, s.snapshot().rooms[size_t(tug.find("compartment", "cabin"))].gravity_m_s2);
        const dvec3 off = felt(f, m, Medium::vacuum(), cabin, 0);
        check(std::abs(on.z - f.accel.z * -1) < 1e-6 && on.z > 3, "the burn presses occupants aft by the ship's acceleration", on.z);
        check(glm::length(on - off - dvec3(0, -9.81, 0)) < 1e-9, "artificial gravity adds 9.81 down and cancels none of the burn", on.y - off.y);
        State::Motion spin;
        spin.omega = {0, 0.5, 0};
        Systems still(tug, fresh(tug, 0.8));
        still.step({}, Environment::vacuum());
        Forces quiet = forces(still, spin, Medium::vacuum(), {});
        const dvec3 at(0, 1, -8);
        const dvec3 r = at - quiet.mass.com;
        const dvec3 fs = felt(quiet, spin, Medium::vacuum(), at, 0) + glm::cross(quiet.alpha, r);   // less the small gyroscopic term
        check(std::abs(fs.z - 0.25 * r.z) < 1e-9 && std::abs(fs.x - 0.25 * r.x) < 1e-9 && fs.z < 0, "spinning: occupants are flung outward by w^2 r", fs.z);
    }

    std::printf("-- Tug in air: envelope, no hovering on thrust it does not have\n");
    {
        Systems s(tug, fresh(tug, 0.8));
        Controls c;
        c.throttle = 1;
        State::Motion m;
        m.rot = glm::angleAxis(90 * DEG, dvec3(1, 0, 0));        // nose straight up
        Forces f;
        for (int i = 0; i < 120 * 5; ++i) {
            s.step(c, Environment::sea_level());
            f = forces(s, m, Medium::sea_level(), c);
        }
        const auto env = envelope(s, f, Medium::sea_level());
        check(has(env, "ENVELOPE_ENVIRONMENT") && has(env, "ENVELOPE_LIFT"), "vacuum-only tug at sea level: environment and lift flagged");
        check(f.accel.y < 0 && f.thrust.y > 0, "153 kN up against 343 kN of weight: it still falls", f.accel.y);
        State::Motion fast;
        fast.vel = {0, 0, -3000};
        Forces h = forces(s, fast, air_at(20000), {});
        check(has(envelope(s, h, air_at(20000)), "ENVELOPE_HEATING"), "3 km/s at 20 km: heating flagged", h.heat_w_m2);
    }

    std::printf("-- Travel: jumps, gates, cruise; arrival exactly once\n");
    {
        const dvec3 origin(1e11, 0, 0), target(1e11 + 3e9, 2e8, 0);
        auto start = [&](Systems& s) {
            State::Motion m;
            m.frame = "system";
            m.pos = origin, m.vel = {0, 0, -40};
            s.state_for_flight().motion = m;
        };
        {
            Systems s(tug, fresh(tug, 0.8));
            start(s);
            check(plan_jump(s, origin + dvec3(1e10, 0, 0)) == "JUMP_RANGE", "a jump beyond the drive's range is refused");
            check(plan_jump(s, origin + dvec3(1e3, 0, 0)) == "JUMP_SHORT", "a hop below its minimum is refused");
            check(plan_jump(s, target).empty() && s.state().route->phase == "spool", "a jump within range spools");
            check(plan_cruise(s, target) == "ROUTE_BUSY", "one route at a time");
        }
        auto run = [&](int reload_at, int& arrivals, std::string& final_state, double& demand_spool, double& eta0) {
            Systems* s = new Systems(tug, fresh(tug, 0.8));
            start(*s);
            plan_jump(*s, target);
            arrivals = 0;
            demand_spool = 0, eta0 = -1;
            State saved;
            for (int i = 0; i < 120 * 200; ++i) {
                if (i == reload_at) {
                    std::vector<Diagnostic> diag;
                    auto back = read_state(tug, save(s->state()), &diag);
                    delete s;
                    s = new Systems(tug, *back);
                }
                s->step({}, Environment::vacuum());
                if (i == 120 * 10) demand_spool = s->snapshot().demand_w;
                const std::string ev = travel(*s, DT);
                if (ev == "ARRIVED") ++arrivals;
                if (eta0 < 0 && s->state().route->phase == "transit") eta0 = route_view(*s)->eta_s;
                integrate(s->state_for_flight().motion.value(), forces(*s, *s->state().motion, Medium::vacuum(), {}), DT, !in_transit(s->state()));
            }
            final_state = save(s->state());
            const bool exact = s->state().motion->pos == target + dvec3(0, 0, s->state().motion->pos.z - target.z);
            delete s;
            return exact;
        };
        int n1, n2;
        std::string a, b;
        double d1, d2, eta1, eta2;
        const bool exact = run(-1, n1, a, d1, eta1);
        run(120 * 100, n2, b, d2, eta2);   // save and reload in the middle of the transit
        check(n1 == 1 && n2 == 1, "arrival announced exactly once, with or without a reload", n2);
        check(a == b, "reloading mid-jump changes nothing", double(a.size()));
        check(exact, "the ship ends exactly at the target, 1e11 m from the frame origin");
        const double length = glm::length(target - origin);
        check(std::abs(eta1 - length / 2e7) < 1, "instrument ETA at transit start = distance / jump speed", eta1);
        Systems idle(tug, fresh(tug, 0.8));
        idle.step({}, Environment::vacuum());
        check(std::abs(d1 - idle.snapshot().demand_w - 248000) < 1, "the drive draws its full 250 kW only while spooling", d1 - idle.snapshot().demand_w);

        // Power lost during the spool starts it again; the drive failing mid-transit drops the ship out where it is.
        Systems s(tug, fresh(tug, 0.8));
        start(s);
        plan_jump(s, target);
        for (int i = 0; i < 120 * 10; ++i) s.step({}, Environment::vacuum()), travel(s, DT);
        s.set_on("bus", false);
        s.step({}, Environment::vacuum()), travel(s, DT);
        check(s.state().route->spooled_s == 0, "an interrupted spool starts again", s.state().route->spooled_s);
        s.set_on("bus", true);
        std::string ev;
        int drops = 0;
        for (int i = 0; i < 120 * 60; ++i) {
            if (i == 120 * 40) s.set_condition("jump_drive", 0);
            s.step({}, Environment::vacuum());
            ev = travel(s, DT);
            drops += ev == "DROPPED";
        }
        const double along = glm::length(s.state().motion->pos - origin);
        check(drops == 1 && s.state().route->phase == "dropped" && along > 1e8 && along < length, "drive failure mid-jump: dropped out once, part way", along);

        // A gate: no drive needed, faster than this ship's drive.
        Systems g(tug, fresh(tug, 0.8));
        start(g);
        check(plan_gate(g, {origin + dvec3(1e5, 0, 0), target, 1e8}) == "GATE_FAR", "too far from the gate to use it");
        g.set_condition("jump_drive", 0);
        check(plan_gate(g, {origin + dvec3(1000, 0, 0), target, 1e8}).empty(), "a gate takes a ship without a working drive");
        int t_gate = 0;
        for (; t_gate < 120 * 100 && travel(g, DT) != "ARRIVED"; ++t_gate) g.step({}, Environment::vacuum());
        check(std::abs(t_gate * DT - length / 1e8) < 0.05, "gate transit time = distance / gate speed", t_gate * DT);

        // Cruise: conventional flight to a nearby point; the route only watches and estimates.
        Systems c(tug, fresh(tug, 0.8));
        start(c);
        c.state_for_flight().motion->vel = {0, 0, -100};
        plan_cruise(c, origin + dvec3(0, 0, -5000));
        const double eta = route_view(c)->eta_s;
        check(std::abs(eta - 50) < 1e-9, "cruise ETA from the closing speed", eta);
        int arrivals = 0, steps = 0;
        for (; steps < 120 * 60; ++steps) {
            c.step({}, Environment::vacuum());
            arrivals += travel(c, DT) == "ARRIVED";
            integrate(c.state_for_flight().motion.value(), forces(c, *c.state().motion, Medium::vacuum(), {}), DT);
        }
        check(arrivals == 1, "cruise arrival once, within the arrival radius", arrivals);
    }

    std::printf("-- Tug: reaction wheels turn it without propellant, only while powered\n");
    {
        Systems s(tug, fresh(tug, 1.0));
        s.state_for_flight().motion = State::Motion{};
        Controls c;
        c.attitude = {1, 0, 0};
        const double fuel0 = s.state().fill(tug, tug.find("component", "tank_port"));
        State::Motion& m = s.state_for_flight().motion.value();
        for (int i = 0; i < 120; ++i) {
            s.step(c, Environment::vacuum());
            integrate(m, forces(s, m, Medium::vacuum(), c), DT);
        }
        check(m.omega.x > 0.01 && std::abs(m.omega.y) + std::abs(m.omega.z) < 0.02 * m.omega.x, "pitch command spins nose up about +x (products of inertia couple a little)", m.omega.x);
        check(glm::length(m.vel) < 1e-9, "wheels move nothing but the attitude", glm::length(m.vel));
        check(s.state().fill(tug, tug.find("component", "tank_port")) == fuel0, "and burn no propellant", fuel0);
        const Forces yaw = forces(s, m, Medium::vacuum(), {.attitude = {0, 1, 0}}), roll = forces(s, m, Medium::vacuum(), {.attitude = {0, 0, 1}});
        check(yaw.torque.y < 0 && roll.torque.z < 0, "yaw right is -y, roll right is -z", yaw.torque.y);
        s.set_on("attitude_wheels", false);
        s.step(c, Environment::vacuum());
        check(forces(s, m, Medium::vacuum(), c).torque == dvec3(0), "switched off: no torque", 0);
    }
    std::printf(failed ? "%d FAILED\n" : "all good\n", failed);
    return failed ? 1 : 0;
}
