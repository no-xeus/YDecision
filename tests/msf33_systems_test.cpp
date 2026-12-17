// The MSF-33's onboard systems and cockpit panel (tools/msf33/systems.py, panel.py), CPU only, on the generated
// definition (argv[1]). Cold and dark on the ground; the assisted start-up to flight ready; what each step needs; the
// failures it reports (no APU fuel, a dead battery, an engine started on the battery alone) and the recoveries; the
// gear and surfaces needing hydraulics; an engine running on when its bus is lost; the shut-down.
#include "cockpit_displays.h"
#include "travel.h"

#include <cstdio>

using glm::dvec3;
using namespace craft;
static int failed = 0;
static void check(bool ok, const char* what, double value) {
    printf("%s  %s (%g)\n", ok ? "ok  " : "FAIL", what, value);
    failed += !ok;
}

struct Rig {
    const World& w;
    std::unique_ptr<Vessel> v;
    double t = 0;
    explicit Rig(const World& world, const std::string& path, double above = 0.5) : w(world) {
        std::string why;
        v = Vessel::open(path, "", why);
        if (!v) { printf("cannot open %s: %s\n", path.c_str(), why.c_str()); std::exit(1); }
        const Body& planet = w.bodies[0];
        const dvec3 site = level(planet, glm::normalize(dvec3(-0.7, 0.3, 0.6)), 300);
        const dvec3 ground = planet.pos + site * (planet.radius + planet.height(site));
        const dvec3 north = glm::normalize(glm::cross(site, glm::cross(dvec3(0, 1, 0), site)));
        v->set_above(w, ground, north, above, 0);
    }
    void run(double s) { for (int i = 0; i < int(s * 120 + 0.5); ++i) v->step(w, 1.0 / 120), t += 1.0 / 120; }
    // Runs until `done` or `most` seconds: the seconds it took, or -1.
    template <class F> double until(F&& done, double most) {
        const double t0 = t;
        while (t - t0 < most) {
            run(0.25);
            if (done()) return t - t0;
        }
        return -1;
    }
    Scope at() const { return {v->def(), v->systems().state(), v->systems().snapshot(), v->flight(), v->panel()}; }
    bool holds(const char* e) const {
        std::string why;
        auto x = parse_expression(v->def(), e, why);
        if (!x) { printf("bad expression %s: %s\n", e, why.c_str()); return false; }
        return craft::holds(at(), *x);
    }
    std::string use(const char* control, int dir = 1) { return v->use({Vessel::Use::Control, v->def().find("control", control), "", dir}); }
    int position(const char* control) const { return v->panel()->position(v->systems().state(), v->def().find("control", control)); }
    const Panel::Run& running() const { return v->panel()->running(); }
    int startup() const { return v->def().find("procedure", "startup"); }
};

int main(int argc, char** argv) {
    if (argc < 2) { printf("usage: msf33_systems_test <msf33_study.ship.json>\n"); return 2; }
    const std::string path = argv[1];
    const World world;

    printf("-- cold and dark, then the assisted start-up\n");
    {
        Rig r(world, path);
        r.run(2);
        check(r.v->panel() && !r.holds("on:battery_main") && !r.holds("served_w>0"), "parked cold and dark: battery off, nothing powered", 0);
        Canvas c;
        int lit = 0;
        for (size_t i = 0; i < r.v->def().displays.size(); ++i) lit += displays::paint(*r.v, world, int(i), c);
        check(lit == 0 && r.v->def().displays.size() == 3, "both MFDs and the head-up unit are dark", lit);
        check(r.v->gear(false) == "WEIGHT_ON_WHEELS", "gear stays down on the ground (refused)", 0);
        // Surfaces do not move without hydraulics.
        r.v->piloted = true, r.v->helm.stick = dvec3(1, 0, 0);
        r.run(2);
        const double pitch_cold = std::abs(r.v->systems().state().joints.at("pitch_port_hinge"));
        check(pitch_cold < 1e-6, "cold: the elevators stay put under full stick (no hydraulic pressure)", pitch_cold);
        r.v->helm.stick = dvec3(0);
        printf("   %s\n", r.use("assisted_start").c_str());
        const double took = r.until([&] { return !r.running().active; }, 400);
        printf("   %s after %.0f s\n", r.running().status.c_str(), took);
        const Scope s = r.at();
        check(r.running().finished && !r.running().failed && r.v->panel()->current(s, r.startup()) == int(r.v->def().procedures[0].steps.size()),
              "the assisted start-up reaches flight ready", took);
        check(took > 60 && took < 300, "and takes one to five minutes (APU and two engine starts), s", took);
        check(r.holds("level:engine_port>=0.0799 & level:engine_starboard>=0.0799"), "both engines run at idle", 0);
        check(r.holds("working:gen_port & working:gen_starboard & !on:apu"), "their generators carry the bus, the APU is off", 0);
        r.run(5);
        check(r.v->systems().snapshot().battery_w <= 0, "the battery is charging or idle, W", r.v->systems().snapshot().battery_w);
        lit = 0;
        for (size_t i = 0; i < r.v->def().displays.size(); ++i) lit += displays::paint(*r.v, world, int(i), c);
        check(lit == 3, "both MFDs and the head-up unit show their pages", lit);
        check(r.holds("done:startup") && r.v->panel()->lamp(r.v->def().find("indicator", "flight_ready")) > 0.5, "the FLIGHT READY lamp is lit", 0);
        int needles = 0, moved = 0;
        for (const auto& j : r.v->def().joints)
            if (!j.reads.empty()) ++needles, moved += std::abs(r.v->systems().state().joints.at(j.id) - j.rest) > 1;
        check(needles >= 16 && moved >= 6, "gauge needles read the state (several off their stops)", moved);
        // Now the surfaces answer the stick.
        r.v->helm.stick = dvec3(1, 0, 0);
        r.run(1.5);
        const double pitch_hot = std::abs(r.v->systems().state().joints.at("pitch_port_hinge"));
        check(pitch_hot > 5, "hydraulics up: the elevators follow the stick, deg", pitch_hot);
        r.v->helm.stick = dvec3(0);
        // Losing the main bus: hydraulics stop, and the boost pumps on it stop, so the engines starve (the SDK's pumps
        // pass no fluid unpowered: no suction feed).
        r.v->systems().set_condition("bus_main", 0);
        r.run(3);
        check(!r.holds("working:hyd_pump"), "bus_main failed: the hydraulic pump on it stops", 0);
        check(r.holds("level:engine_port<0.001 & level:engine_starboard<0.001"), "and with the boost pumps unpowered both engines flame out", 0);
        r.v->systems().set_condition("bus_main", 1);
        r.run(2);
        check(r.holds("working:hyd_pump") && r.holds("level:engine_port<0.001"), "the bus repaired: hydraulics back on the battery, engines still out", 0);
        check(!r.holds("done:startup"), "and the start-up is no longer complete (FLIGHT READY out)", 0);
        r.use("assisted_start");
        const double relit = r.until([&] { return !r.running().active; }, 400);
        check(r.running().finished && !r.running().failed, "the assisted start-up relights them (APU, starts, generators), s", relit);
        // The shut-down from the guarded MASTER OFF.
        r.use("master_off");
        r.use("master_off");
        const double down = r.until([&] { return !r.running().active; }, 120);
        printf("   %s after %.0f s\n", r.running().status.c_str(), down);
        r.run(8);
        check(r.running().finished && !r.holds("on:battery_main") && !r.holds("on:engine_port") && r.holds("level:engine_port<0.001"),
              "MASTER OFF runs the shut-down: engines stopped, battery off", down);
        // And a restart from there.
        r.use("assisted_start");
        const double again = r.until([&] { return !r.running().active; }, 400);
        check(r.running().finished && !r.running().failed, "and it starts again after a shut-down", again);
    }

    printf("-- failures the start-up reports\n");
    {
        Rig r(world, path);
        r.v->systems().set_fill("apu_fuel", 0);
        r.use("assisted_start");
        r.until([&] { return !r.running().active; }, 400);
        printf("   %s\n", r.running().status.c_str());
        check(r.running().failed && r.running().status.find("APU") != std::string::npos, "no APU fuel: it stops at the APU start, saying so", 0);
        r.v->systems().set_fill("apu_fuel", 1);
        r.use("assisted_start");
        const double t = r.until([&] { return !r.running().active; }, 400);
        check(r.running().finished && !r.running().failed, "refuelled: the start-up resumes and completes (done steps skipped)", t);
    }
    {
        Rig r(world, path);
        r.v->systems().set_fill("battery_main", 0);
        r.use("assisted_start");
        r.until([&] { return !r.running().active; }, 120);
        printf("   %s\n", r.running().status.c_str());
        check(r.running().failed && r.running().status.find("bus") != std::string::npos, "a flat battery: nothing comes alive, it stops at the essential bus", 0);
    }
    {
        // Manual: everything but the APU, then an engine start on the battery alone.
        Rig r(world, path);
        for (const char* k : {"battery", "battery", "essential_bus", "avionics_bus", "flight_computer", "coolant_pump", "hydraulics", "pump_port",
                              "tank_select", "ignition"})
            r.use(k);
        r.run(1);
        check(r.position("battery") == 1 && r.position("tank_select") == 1, "by hand: the guard lifted and the battery on, tanks BOTH", r.position("tank_select"));
        r.use("start_port"), r.use("start_port");
        r.run(30);
        check(r.holds("on:engine_port & level:engine_port<0.001"), "an engine start on the battery alone: its starter is shed, it does not light", 0);
        check(r.holds("alert:POWER_SHED"), "and the shed starter raises POWER_SHED (master caution)", 0);
        r.use("apu"), r.run(25);
        const double lit = r.until([&] { return r.holds("level:engine_port>=0.0799"); }, 60);
        check(lit > 0, "with the APU running the same start lights the engine, s", lit);
        // Fuel shut off: it flames out.
        r.use("tank_select", -1);
        r.run(1);
        r.run(3);
        check(r.position("tank_select") == 0 && r.holds("level:engine_port<0.001"), "tanks OFF: the engine flames out (no propellant reaches it)", 0);
    }
    {
        // A breaker pulled takes its part down whatever its switch says.
        Rig r(world, path);
        r.use("assisted_start");
        r.until([&] { return !r.running().active; }, 400);
        const int b = r.v->def().find("control", "breakers_a_0_0");
        check(b >= 0 && r.v->def().controls[size_t(b)].effects[0].name == "fcc", "the first breaker guards the flight computer", 0);
        r.v->use({Vessel::Use::Control, b, "", 1});
        r.run(1);
        check(!r.holds("working:fcc") && r.position("flight_computer") == 1, "breaker out: the FCC is off with its switch still ON", 0);
        r.v->use({Vessel::Use::Control, b, "", 1});
        r.run(1);
        check(r.holds("working:fcc"), "breaker in: back", 0);
    }

    printf(failed ? "%d FAILED\n" : "all passed\n", failed);
    return failed ? 1 : 0;
}
