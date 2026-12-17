// Articulated assets (Spacecraft SDK, MSF-33 P1): flight-control joints, joint-bound meshes and landing-gear ground
// contact on the posed wheels. Fixture: craft/ships/test_articulated.ship.json (the 12 m test aircraft with its ailerons
// on roll-commanded hinges, three hinged legs on manual actuators). CPU only; fresh in-memory instances.
#include "craft/flight.h"
#include "craft/joints.h"
#include "travel.h"
#include "vessel.h"

#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>

using namespace craft;
static int failed = 0;
static void check(bool ok, const char* what, double value) {
    printf("%s  %s (%g)\n", ok ? "ok  " : "FAIL", what, value);
    failed += !ok;
}
static const std::string DIR = std::string(YD_CRAFT) + "/ships/";
static const std::string FIXTURE = DIR + "test_articulated.ship.json";

static std::string read(const std::string& p) {
    std::ifstream f(p);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}
static std::string replace(std::string s, const std::string& a, const std::string& b) {
    const size_t at = s.find(a);
    if (at == std::string::npos) { printf("FAIL  fixture text has no '%s'\n", a.c_str()); ++failed; return s; }
    return s.replace(at, a.size(), b);
}
static bool has(const Loaded& l, const std::string& code) {
    for (const auto& d : l.diagnostics) if (d.code == code) return true;
    return false;
}
static double joint(const Systems& s, const char* id) {
    auto it = s.state().joints.find(id);
    return it == s.state().joints.end() ? 0 : it->second;
}

// Torque about the centre of mass (ship axes) in level flight at 60 m/s, sea level, after `seconds` of the controls.
static dvec3 torque(const Definition& d, const Controls& c, double seconds) {
    State st = fresh(d, 1.0);
    st.motion = State::Motion{"test"};
    st.motion->vel = dvec3(0, 0, -60);
    Systems sys(d, std::move(st));
    for (int i = 0; i < int(seconds * 120 + 0.5); ++i) sys.step(c, Environment::sea_level());
    return forces(sys, *sys.state().motion, Medium::sea_level(), c).torque;
}

// Any ship with folding gear (argv): stands on its locked wheels at their posed height, refuses gear up on the ground,
// retracts in the air, and every flight-control joint answers its command at its stops.
static void folding_gear(const std::string& path) {
    printf("-- %s: wheels, gear and control joints\n", path.c_str());
    Loaded l = load(path);
    check(l.ok() && l.diagnostics.empty(), "loads with no errors or warnings", double(l.diagnostics.size()));
    for (const auto& d : l.diagnostics) printf("      %s %s %s\n", d.code.c_str(), d.path.c_str(), d.message.c_str());
    if (!l.ok()) return;
    const Definition& d = *l.def;
    int controls = 0;
    for (const auto& j : d.joints) controls += !j.control.empty();
    {
        Systems sys(d, fresh(d, 1.0));
        Controls c;
        c.pitch = c.roll = c.yaw = c.flap = 1;
        for (int i = 0; i < 240; ++i) sys.step(c, Environment::sea_level());
        int at_stop = 0;
        for (const auto& j : d.joints)
            if (!j.control.empty()) at_stop += std::abs(joint(sys, j.id.c_str()) - control_target(j, 1)) < 1e-9;
        check(controls > 0 && at_stop == controls, "every control joint reaches its full deflection in 2 s", at_stop);
    }
    const World world;
    const Body& planet = world.bodies[0];
    const dvec3 site = level(planet, glm::normalize(dvec3(-0.7, 0.3, 0.6)), 300);
    const dvec3 ground = planet.pos + site * (planet.radius + planet.height(site));
    const dvec3 north = glm::normalize(glm::cross(site, glm::cross(dvec3(0, 1, 0), site)));
    std::string why;
    auto v = Vessel::open(path, "", why);
    if (!v) { printf("FAIL  cannot open: %s\n", why.c_str()); ++failed; return; }
    v->set_above(world, ground, north, 0.5, 0);
    for (int i = 0; i < 120 * 6; ++i) v->step(world, 1.0 / 120);
    auto r = v->readings(world);
    int locked = 0;
    for (const auto& g : r.gear) locked += g.locked && g.load_n > 0;
    printf("      legs:");
    for (const auto& g : r.gear) printf(" %s %.1f kN %.3f m", g.id.c_str(), g.load_n / 1000, g.compression_m);
    printf("; clearance %.3f m, mass %.0f kg\n", r.clearance, r.mass);
    check(!r.gear.empty() && locked == int(r.gear.size()), "it stands on every locked leg", locked);
    check(v->gear(false) == "WEIGHT_ON_WHEELS", "gear up on the ground is refused", 0);
    v->set_above(world, ground, north, 60, 0);
    v->gear(false);
    for (int i = 0; i < 120 * 6; ++i) v->step(world, 1.0 / 120);
    double down = 0;
    for (const auto& g : v->readings(world).gear) down += g.down;
    check(down < 0.01 && !v->gear_down(), "in the air every leg folds up within 6 s", down);
}

int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) folding_gear(argv[i]);
    if (argc > 1) {
        printf(failed ? "\n%d FAILED\n" : "\nall good\n", failed);
        return failed ? 1 : 0;
    }
    const std::string text = read(FIXTURE);
    printf("-- the fixture and its checks\n");
    {
        Loaded l = load(FIXTURE);
        check(l.ok() && l.diagnostics.empty(), "loads with no errors or warnings", double(l.diagnostics.size()));
        for (const auto& d : l.diagnostics) printf("      %s %s %s\n", d.code.c_str(), d.path.c_str(), d.message.c_str());
        if (!l.ok()) return 1;
        const Definition& d = *l.def;
        const int a = d.find("asset", "aileron_port_mesh");
        check(a >= 0 && d.assets[size_t(a)].joint == d.find("joint", "aileron_port_hinge"), "a mesh is bound to its hinge", a);
        check(controlled(d, d.find("component", "aileron_port")) && !controlled(d, d.find("component", "htail")),
              "ailerons take their deflection from the pose; the tail keeps its own tag", 0);

        Loaded wrong = load_text(replace(text, "\"gain\": 15", "\"gain\": -15"), FIXTURE);
        check(has(wrong, "CONTROL_SENSE"), "a port aileron that drops on right roll is refused (CONTROL_SENSE)", 0);
        Loaded none = load_text(replace(text, "\"gain\": 15", "\"gain\": 0"), FIXTURE);
        check(has(none, "CONTROL_GAIN"), "a control joint without gain is refused (CONTROL_GAIN)", 0);
        std::string both = replace(text, "\"capabilities\": {\"area_m2\": 0.6, \"normal\": [0, 1, 0], \"aspect_ratio\": 7}",
                                   "\"capabilities\": {\"area_m2\": 0.6, \"normal\": [0, 1, 0], \"aspect_ratio\": 7, \"control\": \"roll\", \"control_deg\": 15}");
        check(has(load_text(both, FIXTURE), "CONTROL_SURFACE_TAG"), "a surface with a tag and a control joint is refused (deflection twice)", 0);
    }

    printf("-- control joints follow the stick through their drive; flight sees the posed surfaces\n");
    {
        const Definition d = *load(FIXTURE).def;
        Controls roll;
        roll.roll = 1;
        State st = fresh(d, 1.0);
        Systems sys(d, std::move(st));
        for (int i = 0; i < 12; ++i) sys.step(roll, Environment::sea_level());   // 0.1 s by hand: 45 deg/s preset
        check(std::abs(joint(sys, "aileron_port_hinge") - 4.5) < 0.6, "0.1 s after the stick: the port aileron is part way, deg", joint(sys, "aileron_port_hinge"));
        for (int i = 0; i < 120; ++i) sys.step(roll, Environment::sea_level());
        const double p = joint(sys, "aileron_port_hinge"), s = joint(sys, "aileron_starboard_hinge");
        check(p == 15 && s == -15, "full right roll: port +15, starboard -15 (at their stops, opposite)", p - s);
        for (int i = 0; i < 120; ++i) sys.step({}, Environment::sea_level());
        check(joint(sys, "aileron_port_hinge") == 0, "stick released: back to neutral", joint(sys, "aileron_port_hinge"));

        // The same ship with the ailerons tag-controlled (no joints commanded): the same torque for the same command.
        std::string tagged = replace(read(FIXTURE), "\"capabilities\": {\"area_m2\": 0.6, \"normal\": [0, 1, 0], \"aspect_ratio\": 7}",
                                     "\"capabilities\": {\"area_m2\": 0.6, \"normal\": [0, 1, 0], \"aspect_ratio\": 7, \"control\": \"roll\", \"control_deg\": 15}");
        tagged = replace(tagged, "\"control\": \"roll\",\n   \"gain\": 15", "\"gain\": 15");
        tagged = replace(tagged, "\"control\": \"roll\",\n   \"gain\": -15", "\"gain\": -15");
        Loaded lt = load_text(tagged, FIXTURE);
        check(lt.ok(), "the tag-controlled twin loads", double(lt.diagnostics.size()));
        if (!lt.ok()) return 1;
        const dvec3 jt = torque(d, roll, 1.0) - torque(d, {}, 1.0);
        const dvec3 tg = torque(*lt.def, roll, 1.0) - torque(*lt.def, {}, 1.0);
        printf("      roll torque: posed %.1f %.1f %.1f N m, tagged %.1f %.1f %.1f N m\n", jt.x, jt.y, jt.z, tg.x, tg.y, tg.z);
        check(jt.z < 0, "right roll rolls right (torque -z)", jt.z);
        check(std::abs(jt.z - tg.z) < 0.03 * std::abs(tg.z), "posed deflection gives the tagged deflection's roll torque within 3%", jt.z / tg.z);
        check(std::abs(jt.x) < 0.05 * std::abs(jt.z), "and almost no pitch from a symmetric pair", jt.x);
    }

    printf("-- landing gear: the posed wheels carry the ship; retraction, interlock, belly contact, a failed actuator\n");
    {
        const World world;
        const Body& planet = world.bodies[0];
        const dvec3 site = level(planet, glm::normalize(dvec3(-0.7, 0.3, 0.6)), 300);
        const dvec3 ground = planet.pos + site * (planet.radius + planet.height(site));
        const dvec3 north = glm::normalize(glm::cross(site, glm::cross(dvec3(0, 1, 0), site)));
        std::string why;
        auto v = Vessel::open(FIXTURE, "", why);
        if (!v) { printf("FAIL  cannot open: %s\n", why.c_str()); return 1; }
        v->set_above(world, ground, north, 1.0, 0);
        for (int i = 0; i < 120 * 6; ++i) v->step(world, 1.0 / 120);
        auto r = v->readings(world);
        double load = 0;
        int locked = 0;
        for (const auto& l : r.gear) load += l.load_n, locked += l.locked;
        const double weight = r.mass * 9.80665;
        printf("      legs:");
        for (const auto& l : r.gear) printf(" %s %.1f kN %.3f m", l.id.c_str(), l.load_n / 1000, l.compression_m);
        printf("; clearance %.3f m\n", r.clearance);
        check(locked == 3 && r.weight_on_wheels, "dropped from 1 m it stands on three locked legs", locked);
        check(v->parked() || std::abs(load - weight) < 0.1 * weight, "the legs carry its weight (or it has parked on them), kN", load / 1000);
        bool sprung = true;
        for (const auto& l : r.gear) sprung &= l.compression_m >= 0 && l.compression_m < l.travel_m;
        check(sprung, "every strut is compressed within its travel", 0);
        check(r.clearance > -0.3 && r.clearance < 0.05, "the wheels, not the hull, touch: lowest point at the ground, m", r.clearance);
        check(v->gear(false) == "WEIGHT_ON_WHEELS", "gear up with weight on the wheels is refused", 0);

        // In the air: the legs fold; then a belly landing on the structure.
        v->set_above(world, ground, north, 40, 0);
        check(v->gear(false).empty(), "in the air the gear retracts", 0);
        for (int i = 0; i < 120 * 4; ++i) v->step(world, 1.0 / 120);
        r = v->readings(world);
        double down = 0;
        for (const auto& l : r.gear) down += l.down;
        check(down < 0.01, "after 4 s every leg is up (30 deg/s, 88-90 deg)", down);
        v->set_above(world, ground, north, 0.5, 0);
        for (int i = 0; i < 120 * 4; ++i) v->step(world, 1.0 / 120);
        r = v->readings(world);
        check(!r.weight_on_wheels && r.clearance > -0.3 && r.clearance < 0.1, "gear up: it settles on its belly, no leg loaded, m", r.clearance);

        // A failed nose actuator: the mains come down, the nose stays up and reports stuck.
        v->set_above(world, ground, north, 40, 0);
        v->systems().set_condition("gear_nose_drive", 0);
        v->gear(true);
        for (int i = 0; i < 120 * 4; ++i) v->step(world, 1.0 / 120);
        r = v->readings(world);
        bool nose_stuck = false, mains_down = true;
        for (const auto& l : r.gear) {
            if (l.id == "gear_nose") nose_stuck = l.stuck && l.down < 0.01 && !l.locked;
            else mains_down &= l.locked && l.down > 0.99;
        }
        check(mains_down && nose_stuck, "failed nose actuator: mains down and locked, nose up and stuck", 0);
    }
    printf(failed ? "\n%d FAILED\n" : "\nall good\n", failed);
    return failed ? 1 : 0;
}
