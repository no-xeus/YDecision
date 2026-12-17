// Articulated assets (Spacecraft SDK, MSF-33 P1): flight-control joints, joint-bound meshes and landing-gear ground
// contact on the posed wheels. Fixture: craft/ships/test_articulated.ship.json (the 12 m test aircraft with its ailerons
// on roll-commanded hinges, three hinged legs on manual actuators). CPU only; fresh in-memory instances.
#include "craft/flight.h"
#include "craft/joints.h"
#include "craft/runtime.h"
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
    int followers = 0;
    for (const auto& j : d.joints) followers += j.follows >= 0;
    double open_doors = 1;
    for (const auto& g : r.gear) open_doors = std::min(open_doors, g.doors);
    if (followers) check(open_doors > 0.99, "parked: every gear door stands open (struts through the cutouts)", open_doors);
    check(v->gear(false) == "WEIGHT_ON_WHEELS", "gear up on the ground is refused", 0);
    v->set_above(world, ground, north, 60, 0);
    v->gear(false);
    for (int i = 0; i < 120 * 6; ++i) v->step(world, 1.0 / 120);
    double down = 0, doors = 0;
    for (const auto& g : v->readings(world).gear) down += g.down;
    for (const auto& j : d.joints)      // dependents of a leg: open share from the joint state itself
        if (j.follows >= 0 && d.joints[size_t(j.follows)].actuator >= 0)
            doors = std::max(doors, open_share(j, v->systems().state().joints.at(j.id)));
    check(down < 0.01 && !v->gear_down(), "in the air every leg folds up within 6 s", down);
    if (followers) check(doors < 0.01, "and every gear door has shut over its leg", doors);
    // Glazed openings: seen through when shut, from the room inside them.
    for (const auto& o : d.openings) {
        if (!o.glazed) continue;
        const int room = o.between[0] == EXTERIOR ? o.between[1] : o.between[0];
        const State shut = fresh(d, 1.0);
        const View seen = visible(d, shut, d.compartments[size_t(room)].volumes[0].mid(), 6);
        check(shut.openings.at(o.id).pos == 0 && seen.exterior, ("'" + o.id + "' shut: glazed, the outside is seen from inside").c_str(), 0);
    }
    // An opening on a joint with dependents (a canopy and its latches): they clear before it lifts and engage after.
    for (const auto& o : d.openings) {
        if (o.joint < 0) continue;
        std::vector<const Joint*> deps;
        for (const auto& j : d.joints) if (j.follows == o.joint) deps.push_back(&j);
        if (deps.empty()) continue;
        Systems sys(d, fresh(d, 1.0));
        const Joint& lead = d.joints[size_t(o.joint)];
        sys.command(o.id, true, true);
        double lead_when_clear = 1e9;
        for (int i = 0; i < 120 * 4; ++i) {
            sys.step({}, Environment::sea_level());
            bool clear = true;
            for (const Joint* f : deps) clear &= std::abs(joint(sys, f->id.c_str()) - scheduled(*f, lead.hi)) <= follow_tolerance(*f);
            if (clear && lead_when_clear > 1e8) lead_when_clear = std::abs(joint(sys, lead.id.c_str()) - lead.rest);
        }
        check(lead_when_clear < 1.5, ("'" + o.id + "' opening: its latches are clear before it has moved 1.5 deg").c_str(), lead_when_clear);
        check(sys.state().openings.at(o.id).pos > 0.99, ("'" + o.id + "' opens fully").c_str(), sys.state().openings.at(o.id).pos);
        sys.command(o.id, false, true);
        for (int i = 0; i < 120 * 4; ++i) sys.step({}, Environment::sea_level());
        bool engaged = true;
        for (const Joint* f : deps) engaged &= std::abs(joint(sys, f->id.c_str()) - f->rest) < 1e-6;
        check(sys.state().openings.at(o.id).pos < 1e-9 && engaged, ("'" + o.id + "' shut: latches engaged at rest").c_str(), 0);
    }
}

int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) folding_gear(argv[i]);
    if (argc > 1) {
        {
        printf("-- dependent joints: a gear door sequenced from its leg\n");
        // A nose door that opens within the leg's first 2 degrees, stays open while the leg swings, and shuts in its last 2.
        const std::string door =
            R"({"id": "door_nose_hinge", "kind": "hinge", "at": [0.25, -0.75, -4.4], "axis": [0, 0, 1], "limits": [0, 85], "rest": 0, )"
            R"("actuator": "door_nose_drive", "follows": {"joint": "gear_nose_hinge", "schedule": [[-90, 0], [-88, 85], [-2, 85], [0, 0]]}},)";
        std::string text = replace(read(FIXTURE), "\"joints\": [", "\"joints\": [\n  " + door);
        text = replace(text, "\"components\": [", "\"components\": [\n  {\"id\": \"door_nose_drive\", \"type\": \"jt_drive\", \"at\": [0.5, -0.8, -4.4]},");
        Loaded l = load_text(text, FIXTURE);
        check(l.ok() && l.diagnostics.empty(), "a fixture with a sequenced door loads with no diagnostics", double(l.diagnostics.size()));
        for (const auto& d : l.diagnostics) printf("      %s %s %s\n", d.code.c_str(), d.path.c_str(), d.message.c_str());
        if (l.ok()) {
            const Definition& d = *l.def;
            const Joint& dj = d.joints[size_t(d.find("joint", "door_nose_hinge"))];
            check(dj.follows == d.find("joint", "gear_nose_hinge") && dj.schedule.size() == 4, "the door follows the nose leg", 0);
            check(std::abs(scheduled(dj, -1) - 42.5) < 1e-9 && scheduled(dj, -50) == 85 && scheduled(dj, -95) == 0,
                  "the schedule reads piecewise linear and clamps", scheduled(dj, -1));
            Systems sys(d, fresh(d, 1.0));
            check(sys.command_joint("door_nose_hinge", 40) == "FOLLOWS", "a dependent joint refuses its own command", 0);
            const Environment air = Environment::sea_level();
            sys.command_joint("gear_nose_hinge", -90);
            double leg_when_open = 1e9, worst = 85;
            bool shut_last = false;
            for (int i = 0; i < 120 * 12; ++i) {
                sys.step({}, air);
                const double g = joint(sys, "gear_nose_hinge"), o = joint(sys, "door_nose_hinge");
                if (o >= 83 && leg_when_open > 1e8) leg_when_open = g;
                if (g < -2.5 && g > -87.5) worst = std::min(worst, o);
                if (g <= -89.99) shut_last |= o < 1;
            }
            check(leg_when_open > -2.5, "retracting: the door is open before the leg has swung 2.5 deg", leg_when_open);
            check(joint(sys, "gear_nose_hinge") <= -89.99 && joint(sys, "door_nose_hinge") < 0.01 && shut_last,
                  "up after 12 s (door 2.8 s, swing 2.9 s, door 2.8 s): leg stowed at -90, door shut", joint(sys, "door_nose_hinge"));
            check(worst >= 85 - follow_tolerance(dj) - 1e-6, "the door stays open while the leg swings through the bay, deg", worst);
            // Lowering with the door's actuator failed: the leg waits in its bay, and says why.
            sys.set_condition("door_nose_drive", 0);
            sys.command_joint("gear_nose_hinge", 0);
            for (int i = 0; i < 120 * 4; ++i) sys.step({}, air);
            bool wait = false;
            for (const auto& a : sys.snapshot().alerts) wait |= a.code == "JOINT_WAIT" && a.subject == "gear_nose_hinge";
            check(joint(sys, "gear_nose_hinge") < -89 && wait, "failed door actuator: the leg stays stowed with JOINT_WAIT", joint(sys, "gear_nose_hinge"));
            sys.set_condition("door_nose_drive", 1);
            for (int i = 0; i < 120 * 12; ++i) sys.step({}, air);
            check(joint(sys, "gear_nose_hinge") == 0 && std::abs(joint(sys, "door_nose_hinge")) < 0.01,
                  "repaired: the leg comes down and the door shuts behind it", joint(sys, "gear_nose_hinge"));
        }
        auto with = [&](const std::string& a, const std::string& b) { return load_text(replace(text, a, b), FIXTURE); };
        check(has(with("[[-90, 0], [-88, 85]", "[[-88, 85], [-90, 0]"), "FOLLOW_SCHEDULE"), "a schedule out of order is refused (FOLLOW_SCHEDULE)", 0);
        check(has(with("[-90, 0], [-88, 85]", "[-80, 0], [-78, 85]"), "FOLLOW_SCHEDULE"), "a schedule short of the leader's range is refused", 0);
        if (Loaded open = with("[-2, 85], [0, 0]", "[-2, 85], [0, 85]"); open.ok()) {
            const State st = fresh(*open.def, 1.0);
            check(st.joints.at("door_nose_hinge") == 85 && st.joints.at("gear_nose_hinge") == 0,
                  "a door open with the gear down starts open (authored shut at rest 0)", st.joints.at("door_nose_hinge"));
        } else check(false, "an open-when-down door loads", 0);
        check(has(with("\"limits\": [0, 85], \"rest\": 0, ", "\"limits\": [0, 85], \"rest\": 0, \"control\": \"roll\", \"gain\": 5, "), "FOLLOW_DRIVEN"),
              "a dependent joint with a flight control is refused (FOLLOW_DRIVEN)", 0);
    }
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
    {
        printf("-- dependent joints: a gear door sequenced from its leg\n");
        // A nose door that opens within the leg's first 2 degrees, stays open while the leg swings, and shuts in its last 2.
        const std::string door =
            R"({"id": "door_nose_hinge", "kind": "hinge", "at": [0.25, -0.75, -4.4], "axis": [0, 0, 1], "limits": [0, 85], "rest": 0, )"
            R"("actuator": "door_nose_drive", "follows": {"joint": "gear_nose_hinge", "schedule": [[-90, 0], [-88, 85], [-2, 85], [0, 0]]}},)";
        std::string text = replace(read(FIXTURE), "\"joints\": [", "\"joints\": [\n  " + door);
        text = replace(text, "\"components\": [", "\"components\": [\n  {\"id\": \"door_nose_drive\", \"type\": \"jt_drive\", \"at\": [0.5, -0.8, -4.4]},");
        Loaded l = load_text(text, FIXTURE);
        check(l.ok() && l.diagnostics.empty(), "a fixture with a sequenced door loads with no diagnostics", double(l.diagnostics.size()));
        for (const auto& d : l.diagnostics) printf("      %s %s %s\n", d.code.c_str(), d.path.c_str(), d.message.c_str());
        if (l.ok()) {
            const Definition& d = *l.def;
            const Joint& dj = d.joints[size_t(d.find("joint", "door_nose_hinge"))];
            check(dj.follows == d.find("joint", "gear_nose_hinge") && dj.schedule.size() == 4, "the door follows the nose leg", 0);
            check(std::abs(scheduled(dj, -1) - 42.5) < 1e-9 && scheduled(dj, -50) == 85 && scheduled(dj, -95) == 0,
                  "the schedule reads piecewise linear and clamps", scheduled(dj, -1));
            Systems sys(d, fresh(d, 1.0));
            check(sys.command_joint("door_nose_hinge", 40) == "FOLLOWS", "a dependent joint refuses its own command", 0);
            const Environment air = Environment::sea_level();
            sys.command_joint("gear_nose_hinge", -90);
            double leg_when_open = 1e9, worst = 85;
            bool shut_last = false;
            for (int i = 0; i < 120 * 12; ++i) {
                sys.step({}, air);
                const double g = joint(sys, "gear_nose_hinge"), o = joint(sys, "door_nose_hinge");
                if (o >= 83 && leg_when_open > 1e8) leg_when_open = g;
                if (g < -2.5 && g > -87.5) worst = std::min(worst, o);
                if (g <= -89.99) shut_last |= o < 1;
            }
            check(leg_when_open > -2.5, "retracting: the door is open before the leg has swung 2.5 deg", leg_when_open);
            check(joint(sys, "gear_nose_hinge") <= -89.99 && joint(sys, "door_nose_hinge") < 0.01 && shut_last,
                  "up after 12 s (door 2.8 s, swing 2.9 s, door 2.8 s): leg stowed at -90, door shut", joint(sys, "door_nose_hinge"));
            check(worst >= 85 - follow_tolerance(dj) - 1e-6, "the door stays open while the leg swings through the bay, deg", worst);
            // Lowering with the door's actuator failed: the leg waits in its bay, and says why.
            sys.set_condition("door_nose_drive", 0);
            sys.command_joint("gear_nose_hinge", 0);
            for (int i = 0; i < 120 * 4; ++i) sys.step({}, air);
            bool wait = false;
            for (const auto& a : sys.snapshot().alerts) wait |= a.code == "JOINT_WAIT" && a.subject == "gear_nose_hinge";
            check(joint(sys, "gear_nose_hinge") < -89 && wait, "failed door actuator: the leg stays stowed with JOINT_WAIT", joint(sys, "gear_nose_hinge"));
            sys.set_condition("door_nose_drive", 1);
            for (int i = 0; i < 120 * 12; ++i) sys.step({}, air);
            check(joint(sys, "gear_nose_hinge") == 0 && std::abs(joint(sys, "door_nose_hinge")) < 0.01,
                  "repaired: the leg comes down and the door shuts behind it", joint(sys, "gear_nose_hinge"));
        }
        auto with = [&](const std::string& a, const std::string& b) { return load_text(replace(text, a, b), FIXTURE); };
        check(has(with("[[-90, 0], [-88, 85]", "[[-88, 85], [-90, 0]"), "FOLLOW_SCHEDULE"), "a schedule out of order is refused (FOLLOW_SCHEDULE)", 0);
        check(has(with("[-90, 0], [-88, 85]", "[-80, 0], [-78, 85]"), "FOLLOW_SCHEDULE"), "a schedule short of the leader's range is refused", 0);
        if (Loaded open = with("[-2, 85], [0, 0]", "[-2, 85], [0, 85]"); open.ok()) {
            const State st = fresh(*open.def, 1.0);
            check(st.joints.at("door_nose_hinge") == 85 && st.joints.at("gear_nose_hinge") == 0,
                  "a door open with the gear down starts open (authored shut at rest 0)", st.joints.at("door_nose_hinge"));
        } else check(false, "an open-when-down door loads", 0);
        check(has(with("\"limits\": [0, 85], \"rest\": 0, ", "\"limits\": [0, 85], \"rest\": 0, \"control\": \"roll\", \"gain\": 5, "), "FOLLOW_DRIVEN"),
              "a dependent joint with a flight control is refused (FOLLOW_DRIVEN)", 0);
    }
    printf(failed ? "\n%d FAILED\n" : "\nall good\n", failed);
    return failed ? 1 : 0;
}
