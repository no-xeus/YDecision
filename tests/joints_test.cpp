// Spacecraft SDK S7: articulation. Fixture: craft/ships/test_lander.ship.json (hydraulic ramp, electric gear, sliding
// door, tilting thruster, removable battery). CPU only.
#include "craft/joints.h"
#include "craft/systems.h"

#include <cmath>
#include <cstdio>
#include <functional>
#include <string>

using namespace craft;

static int failed = 0;
static void check(bool ok, const char* what, double value = 0) {
    std::printf("%s  %s (%g)\n", ok ? "ok  " : "FAIL", what, value);
    if (!ok) ++failed;
}
static const std::string LANDER = std::string(YD_CRAFT) + "/ships/test_lander.ship.json";
static const Alert* alert(const Systems& s, const char* code, const char* subject) {
    for (const auto& a : s.snapshot().alerts) if (a.code == code && a.subject == subject) return &a;
    return nullptr;
}
static void run(Systems& s, double seconds, const Environment& e = Environment::sea_level()) {
    for (int i = 0; i < int(seconds * 120 + 0.5); ++i) s.step({}, e);
}
static double ramp(const Systems& s) { return s.state().joints.at("ramp_hinge"); }

// Edits the fixture's JSON text and loads it.
static Loaded mutate(const std::function<void(json::Value&)>& f) {
    auto v = json::parse(*json::read_file(LANDER));
    f(*v);
    json::Writer w;
    w.raw(*v);
    return load_text(w.str(), LANDER);
}
static json::Value* by_id(json::Value& v, const char* list, const char* id) {
    for (auto& x : v.get(list) ? const_cast<json::Value*>(v.get(list))->items : v.items) if (x.get("id") && x.get("id")->s == id) return &x;
    return nullptr;
}
static bool has(const std::vector<Diagnostic>& ds, const char* code) {
    for (const auto& x : ds) if (x.code == code) return true;
    return false;
}

int main() {
    Loaded l = load(LANDER);
    if (!l.ok()) { for (auto& x : l.diagnostics) std::printf("%s %s\n", x.code.c_str(), x.message.c_str()); return 1; }
    const Definition& d = *l.def;
    const int leaf = d.find("component", "ramp_leaf"), rj = d.find("joint", "ramp_hinge");

    std::printf("-- Ramp: hydraulics, shared pose, gravity load\n");
    {
        Systems s(d, fresh(d, 0.8));
        run(s, 0.1);
        check(s.command("ramp", true).empty(), "the ramp is commanded open");
        run(s, 2.0);
        check(std::abs(ramp(s) - 40) < 0.5, "it swings at the actuator's 20 deg/s", ramp(s));
        run(s, 3.0);
        check(ramp(s) == 95 && s.state().openings.at("ramp").pos == 1, "open at its 95 deg limit; the opening share follows the joint");
        const auto poses = joint_poses(d, s.state());
        const Aabb b = posed_box(d, poses, leaf);
        check(b.max.z > 6.4 && b.min.y < 0 && b.max.y < 0.3, "the leaf lies out behind the hold, its edge on the ground", b.max.z);
        const double l_open = load(d, s.state(), rj, 95, {0, -9.80665, 0}), l_shut = load(d, s.state(), rj, 0, {0, -9.80665, 0});
        check(l_open > 7000 && l_open < 7500 && l_shut < 500, "hinge load: 600 kg at 1.25 m when open, small when shut", l_open);
        check(s.command("ramp", false).empty(), "and commanded shut");
        run(s, 5.0);
        check(ramp(s) == 0, "shut again", ramp(s));

        Systems dry(d, fresh(d, 0.8));
        dry.set_on("hyd_pump", false);
        dry.command("ramp", true);
        run(dry, 1);
        const Alert* a = alert(dry, "JOINT_STUCK", "ramp");
        check(ramp(dry) == 0 && a && a->detail == "NO_HYDRAULICS", "hydraulic pump off: the ramp stays and says why");

        Systems weak(d, fresh(d, 0.8));
        weak.set_condition("ramp_actuator", 0.2);              // 6 kN m of 30
        weak.command("ramp", true);
        run(weak, 30);
        check(ramp(weak) == 95, "a weak actuator still lowers the ramp (gravity's work)", ramp(weak));
        weak.command("ramp", false);
        run(weak, 1);
        const Alert* w = alert(weak, "JOINT_BLOCKED", "ramp");
        check(ramp(weak) == 95 && w && w->detail == "load beyond the actuator", "but cannot raise it at 1 g", ramp(weak));
        Environment zero = Environment::sea_level();
        zero.load_g = dvec3(0);
        run(weak, 30, zero);
        check(ramp(weak) == 0, "weightless, the same actuator closes it", ramp(weak));
    }

    std::printf("-- Obstruction and pressure boundaries\n");
    {
        Systems c(d, [&] { State x = fresh(d, 0.8); x.cargo.push_back({"crate", dvec3(0, 0, 6.0), 300}); return x; }());
        c.command("ramp", true);
        run(c, 6);
        const Alert* a = alert(c, "JOINT_BLOCKED", "ramp");
        check(ramp(c) > 20 && ramp(c) < 95 && a && a->detail == "hits crate", "a crate behind the ramp stops it part way", ramp(c));

        Systems p(d, fresh(d, 0.8));
        run(p, 1);
        p.set_obstacle("crew", {-0.3, 0, -3.8}, {0.3, 1.8, -3.2});
        p.command("cockpit_door", false);
        run(p, 2);
        check(p.state().openings.at("cockpit_door").pos == 1 && alert(p, "JOINT_BLOCKED", "cockpit_door"), "someone in the doorway: the door will not shut on them");
        p.clear_obstacle("crew");
        run(p, 3);
        check(p.state().openings.at("cockpit_door").pos == 0, "they step through: it shuts");

        // The ramp is the hold's pressure boundary: 10 % open in vacuum the hold empties, shut it holds.
        Systems v(d, fresh(d, 0.8));
        v.command("ramp", true);
        for (int i = 0; i < 120 && ramp(v) < 9.5; ++i) v.step({}, Environment::vacuum());
        v.state_for_flight().openings["ramp"].target = v.state().openings.at("ramp").pos;   // hold it part open (a test lever)
        Systems h(d, fresh(d, 0.8));
        const Environment vac = Environment::vacuum();
        run(v, 10, vac), run(h, 10, vac);
        const double pv = v.snapshot().rooms[size_t(d.find("compartment", "hold"))].pressure_pa, ph = h.snapshot().rooms[size_t(d.find("compartment", "hold"))].pressure_pa;
        check(pv < 1000 && ph > 100000, "a part-open ramp vents the hold; shut it holds", pv);
    }

    std::printf("-- Removal and installation through the ramp\n");
    {
        Systems s(d, fresh(d, 0.8));
        run(s, 0.1);
        check(s.remove("battery") == "REMOVAL_SHUT:ramp", "the battery cannot leave with the ramp shut");
        s.command("ramp", true);
        run(s, 6);
        const double m0 = mass_properties(d, &s.state()).mass_kg;
        check(s.remove("battery").empty(), "ramp open: the battery comes out");
        check(std::abs(m0 - mass_properties(d, &s.state()).mass_kg - 400) < 1e-9, "the ship is 400 kg lighter", m0 - mass_properties(d, &s.state()).mass_kg);
        s.command("ramp", false);
        run(s, 2);
        check(ramp(s) == 95 && alert(s, "JOINT_STUCK", "ramp"), "without its battery the hydraulic pump stops: the ramp cannot close");
        check(s.install("battery", "battery_2").empty() && s.state().components.at("battery").serial == "battery_2", "a new battery goes in by the same way");
        run(s, 6);
        check(ramp(s) == 0, "and the ramp closes", ramp(s));
        check(s.install("battery", "battery_3") == "NOT_REMOVED", "a slot holds one part");
    }

    std::printf("-- Gear and a tilting thruster\n");
    {
        Systems s(d, fresh(d, 0.8));
        run(s, 0.1);
        const double y0 = posed_box(d, joint_poses(d, s.state()), d.find("component", "gear_port")).min.y;
        for (const char* g : {"gear_nose_slide", "gear_port_slide", "gear_starboard_slide"}) s.command_joint(g, 1.1);
        run(s, 1.0);
        check(std::abs(s.state().joints.at("gear_port_slide") - 0.4) < 1e-6, "gear retracts at 0.4 m/s", s.state().joints.at("gear_port_slide"));
        run(s, 2.0);
        const double y1 = posed_box(d, joint_poses(d, s.state()), d.find("component", "gear_port")).min.y;
        check(std::abs(y1 - y0 - 1.1) < 1e-9, "retracted: the leg is 1.1 m up in its bay", y1 - y0);
        Systems f(d, fresh(d, 0.8));
        f.set_condition("gear_nose_actuator", 0);
        f.command_joint("gear_nose_slide", 1.1);
        run(f, 1);
        const Alert* a = alert(f, "JOINT_STUCK", "gear_nose_slide");
        check(a && a->detail == "ACTUATOR_FAILED" && f.state().joints.at("gear_nose_slide") == 0, "a failed gear actuator leaves its leg down");

        Systems v(d, fresh(d, 0.8));
        Controls c;
        c.throttle = 1;
        for (int i = 0; i < 120 * 3; ++i) v.step(c, Environment::sea_level());
        const dvec3 fwd = v.snapshot().thrust;
        v.command_joint("vtol_tilt", 90);
        for (int i = 0; i < 120 * 4; ++i) v.step(c, Environment::sea_level());
        const dvec3 up = v.snapshot().thrust;
        check(fwd.z < -5e4 && std::abs(fwd.y) < 1e-6, "untilted it pushes forward", fwd.z);
        check(up.y > 5e4 && std::abs(up.z) < 1e-6, "tilted 90 deg it pushes up: thrust follows the joint", up.y);
    }

    std::printf("-- Save and reload mid-motion\n");
    {
        auto go = [&](bool reload) {
            Systems* s = new Systems(d, fresh(d, 0.8));
            s->command("ramp", true);
            s->command_joint("gear_port_slide", 1.1);
            run(*s, 1.5);
            if (reload) {
                std::vector<Diagnostic> ds;
                auto back = read_state(d, save(s->state()), &ds);
                delete s;
                s = new Systems(d, *back);
            }
            run(*s, 1.5);
            std::string out = save(s->state());
            delete s;
            return out;
        };
        check(go(false) == go(true), "joint positions and targets persist: same state either way");
    }

    std::printf("-- Definition checks\n");
    {
        Loaded a = mutate([](json::Value& v) { by_id(v, "joints", "gear_nose_slide")->members[2].second.items[2].n = -5; by_id(v, "components", "gear_nose")->members[2].second.items[2].n = -5; });
        check(a.ok() && has(a.diagnostics, "JOINT_SWEEP"), "a leg that would retract into the helm is caught (warning)");
        Loaded b = mutate([](json::Value& v) { auto& c = const_cast<json::Value*>(v.get("connections"))->items; c.erase(c.begin() + 4); });
        check(!b.ok() && has(b.diagnostics, "JOINT_SUPPLY"), "hydraulic actuator without a pump is an error");
        Loaded e = mutate([](json::Value& v) { for (auto& m : by_id(v, "joints", "vtol_tilt")->members) if (m.first == "actuator") m.second.s = "battery"; });
        check(!e.ok() && has(e.diagnostics, "JOINT_ACTUATOR"), "a battery is not an actuator");
        Loaded g = mutate([](json::Value& v) { for (auto& t : const_cast<json::Value*>(v.get("types"))->items) if (t.get("id")->s == "ld_gear_leg")
            for (auto& m : const_cast<json::Value*>(t.get("capabilities"))->members) if (m.first == "load_n") m.second.n = 1e4; });
        check(g.ok() && has(g.diagnostics, "GEAR_LOAD"), "gear too weak for the ship (warning)");
    }
    std::printf(failed ? "%d FAILED\n" : "all good\n", failed);
    return failed ? 1 : 0;
}
