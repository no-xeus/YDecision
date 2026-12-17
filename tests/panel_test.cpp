// Cockpit panels (Spacecraft SDK, MSF-33 P4/P5): controls with effects, guarded switches, expressions, lamps, gauge
// needles and switch levers as joints, screens' power and pages, and procedures by hand and assisted, with their
// failures and recovery. Fixture: craft/ships/test_panel.ship.json. CPU only.
#include "craft/panel.h"
#include "craft/state.h"

#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>

using namespace craft;
static int failed = 0;
static void check(bool ok, const char* what, double value = 0) {
    printf("%s  %s (%g)\n", ok ? "ok  " : "FAIL", what, value);
    failed += !ok;
}
static const std::string FIXTURE = std::string(YD_CRAFT) + "/ships/test_panel.ship.json";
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

struct Rig {
    const Definition& d;
    Systems sys;
    Panel panel;
    Flight f;
    explicit Rig(const Definition& def) : d(def), sys(def, fresh(def, 1.0)), panel(def) { f.seated = true; }
    void run(double seconds) {
        for (int i = 0; i < int(seconds * 120 + 0.5); ++i) {
            sys.step({}, Environment::sea_level());
            panel.step(sys, f, 1.0 / 120);
        }
    }
    int c(const char* id) const { return d.find("control", id); }
    std::string op(const char* id, int dir = 1) { return panel.operate(sys, f, c(id), dir); }
    bool on(const char* id) const { return sys.state().components.at(id).on; }
    double joint(const char* id) const { return sys.state().joints.at(id); }
    double lamp(const char* id) const { return panel.lamp(d.find("indicator", id)); }
    Scope at() const { return {d, sys.state(), sys.snapshot(), f, &panel}; }
};

int main() {
    const std::string text = read(FIXTURE);
    Loaded l = load_text(text, FIXTURE);
    check(l.ok() && l.diagnostics.empty(), "fixture loads with no errors or warnings", double(l.diagnostics.size()));
    if (!l.ok()) return 1;
    const Definition& d = *l.def;

    printf("-- definition checks\n");
    check(has(load_text(replace(text, "\"power\": \"powered:avionics\",\n   \"pages\"", "\"power\": \"bogus:avionics\",\n   \"pages\""), FIXTURE), "PANEL_EXPR"), "an unknown value is PANEL_EXPR");
    check(has(load_text(replace(text, "\"enable\": \"powered:avionics\"", "\"enable\": \"powered:nothing\""), FIXTURE), "PANEL_REF"), "an unknown component is PANEL_REF");
    check(has(load_text(replace(text, "{\"kind\": \"part\", \"name\": \"avionics\"}", "{\"kind\": \"part\", \"name\": \"avionix\"}"), FIXTURE), "PANEL_REF"), "an effect on no part is PANEL_REF");
    check(has(load_text(replace(text, "\"initial\": 1,", "\"initial\": 4,"), FIXTURE), "PANEL_POSITION"), "an initial position past the last is PANEL_POSITION");
    check(has(load_text(replace(text, "\"shows\": \"battery_master\"", "\"shows\": \"battery_master\", \"actuator\": \"battery\""), FIXTURE), "PANEL_OWNER") ||
          has(load_text(replace(text, "\"shows\": \"battery_master\"", "\"shows\": \"battery_master\", \"actuator\": \"battery\""), FIXTURE), "JOINT_ACTUATOR"),
          "a switch lever that also has an actuator is refused");
    check(has(load_text(replace(text, "\"shows\": \"battery_master\"", "\"shows\": \"battery_mister\""), FIXTURE), "PANEL_REF"), "a lever showing no control is PANEL_REF");
    {
        std::string why;
        check(parse_expression(d, "on:battery & served_w>0 | switch:lamp_test", why).has_value(), "and, or, compare and switch parse");
        check(!parse_expression(d, "temp:apu > hot", why).has_value() && why.rfind("PANEL_EXPR", 0) == 0, "a comparison with a word is PANEL_EXPR");
        check(parse_expression(d, "", why)->empty(), "an empty expression always holds");
    }

    printf("-- as built: cold and dark, as the controls stand\n");
    {
        Rig r(d);
        check(!r.on("battery") && !r.on("avionics") && !r.on("apu") && r.on("bus"), "battery, avionics and APU off; bus tie in");
        check(r.sys.state().components.at("apu").level == 0, "the APU is not delivered running", r.sys.state().components.at("apu").level);
        r.run(0.1);
        check(r.sys.snapshot().served_w == 0 && r.lamp("bus_lamp") == 0, "nothing powered, the bus lamp dark");
        check(std::abs(r.joint("battery_master_lever") + 20) < 1e-9, "the battery lever stands at OFF (-20 deg)", r.joint("battery_master_lever"));
        const std::string s = save(r.sys.state());
        check(s.find("\"controls\"") != std::string::npos, "control positions are saved");
        State plain = fresh(*load(std::string(YD_CRAFT) + "/ships/test_tug.ship.json").def);
        check(save(plain).find("\"controls\"") == std::string::npos && plain.controls.empty(), "a ship without controls saves as before");
        bool all_on = true;
        for (const auto& [k, p] : plain.components) all_on &= p.on;
        check(all_on, "a ship without controls is still delivered with every part on");
    }

    printf("-- by hand: switches, guards, refusals, lamps, needle\n");
    {
        Rig r(d);
        std::string said = r.op("apu_start");
        check(said.rfind("REFUSED", 0) == 0 && !r.panel.guard(r.sys.state(), r.c("apu_start")), ("APU start refused without avionics power: " + said).c_str());
        r.op("battery_master");
        r.run(0.05);
        check(r.on("battery") && std::abs(r.joint("battery_master_lever") - 20) < 1e-9, "battery master on: battery on, lever at ON (+20 deg)", r.joint("battery_master_lever"));
        r.op("lamp_test");
        r.run(0.05);
        check(r.lamp("low_battery") == 1 && r.lamp("bus_lamp") == 0, "lamp test: the battery-powered lamp lights, the bus lamps stay dark with nothing served");
        r.run(0.3);
        check(r.panel.position(r.sys.state(), r.c("lamp_test")) == 0 && r.lamp("low_battery") == 0, "the test button springs back and the lamp goes out");
        r.op("avionics_power");
        r.run(0.1);
        check(r.sys.snapshot().parts[size_t(d.find("component", "avionics"))].powered && r.lamp("bus_lamp") == 1, "avionics on: powered from the battery, bus lamp lit");
        check(r.panel.powered(d.find("display", "mfd")), "the screen has power");
        check(r.op("apu_start") == "apu_start guard lifted" && !r.on("apu"), "first E lifts the APU guard; the APU stays off");
        r.run(0.05);
        check(std::abs(r.joint("apu_start_guard") - 95) < 1e-9, "the guard joint stands lifted (95 deg)", r.joint("apu_start_guard"));
        r.op("apu_start");
        r.run(1.0);
        const double lvl = r.sys.state().components.at("apu").level;
        check(r.on("apu") && lvl > 0.2 && lvl < 0.3, "second E starts the APU: a quarter through its 4 s start after 1 s", lvl);
        const double needle = r.joint("apu_needle");
        check(needle < 0 && needle >= -270 * lvl - 1e-6, "the needle follows the start, never ahead of the reading", needle);
        r.run(4.0);
        check(r.lamp("apu_ready") == 1 && std::abs(r.joint("apu_needle") + 270) < 1e-6, "APU running: ready lamp lit, needle at full scale", r.joint("apu_needle"));
        check(r.sys.snapshot().generated_w > 0, "the APU feeds the bus", r.sys.snapshot().generated_w);
        r.op("avionics_power");
        r.run(0.5);
        check(r.joint("apu_needle") > -270 + 40 && r.joint("apu_needle") < 0, "avionics off: the needle falls toward its stop at 90 deg/s", r.joint("apu_needle"));
        r.run(3.0);
        check(r.joint("apu_needle") == 0, "and rests at its stop", r.joint("apu_needle"));
        check(r.op("apu_start") == "apu_start OFF" && !r.panel.guard(r.sys.state(), r.c("apu_start")) && !r.on("apu"), "APU off: the guard comes down over it");
        const int page = d.find("display", "mfd");
        r.op("page"); r.op("page");
        check(r.panel.page(r.sys.state(), page) == 2, "the page knob picks the third page");
        r.op("page");
        check(r.panel.page(r.sys.state(), page) == 0, "and wraps to the first");
        r.op("page", -1);
        check(r.panel.page(r.sys.state(), page) == 2, "and turns back");
        // Saved and read again, the switches stand where they were.
        State back = *read_state(d, save(r.sys.state()), nullptr);
        check(back.controls == r.sys.state().controls, "positions read back as saved");
    }

    printf("-- procedures\n");
    {
        Rig r(d);
        const int start = d.find("procedure", "startup"), stop = d.find("procedure", "shutdown");
        check(r.panel.current(r.at(), start) == 0, "cold: the checklist starts at its first step");
        r.op("battery_master");
        r.run(0.05);
        check(r.panel.current(r.at(), start) == 1, "battery on completes step 1");
        r.op("avionics_power");
        r.run(0.05);
        check(r.panel.current(r.at(), start) == 2, "by hand, battery and avionics on: the checklist is at the APU", r.panel.current(r.at(), start));
        check(r.panel.waiting_for(r.at(), start).empty(), "and the APU's need is met");

        Rig a(d);
        check(a.panel.waiting_for(a.at(), start).empty(), "from cold, step 1 needs nothing");
        a.op("auto_start");
        check(a.panel.running().active, "the start button runs the assisted start-up");
        double t = 0;
        while (a.panel.running().active && t < 20) a.run(0.1), t += 0.1;
        check(a.panel.running().finished && !a.panel.running().failed, ("assisted start-up completes: " + a.panel.running().status).c_str(), t);
        check(t > 4 && t < 8, "in the APU's 4 s start plus one operation per 0.6 s", t);
        check(a.on("battery") && a.on("avionics") && a.on("apu") && a.lamp("apu_ready") == 1, "every switch on and the ready lamp lit");
        bool step_events = false, finished = false, switches = false;
        for (const auto& e : a.panel.take_events()) step_events |= e.kind == "step", finished |= e.kind == "finished", switches |= e.kind == "switch";
        check(step_events && finished && switches, "switch, step and finished events for sound and the screen");
        check(a.panel.current(a.at(), start) == 3, "the checklist shows every step done");

        check(a.panel.run(a.sys, a.f, stop).empty(), "assisted shut-down");
        t = 0;
        while (a.panel.running().active && t < 20) a.run(0.1), t += 0.1;
        check(a.panel.running().finished && !a.on("apu") && !a.on("avionics") && !a.on("battery"), "shut down: everything off", t);
        a.run(0.1);
        check(a.lamp("apu_ready") == 0 && a.sys.snapshot().served_w == 0, "lamps dark, nothing served");
        a.op("auto_start");
        t = 0;
        while (a.panel.running().active && t < 20) a.run(0.1), t += 0.1;
        check(a.panel.running().finished && a.lamp("apu_ready") == 1, "and it starts again", t);

        // Failures: no APU fuel, then a dead battery; each stops the run at its step with the reason; recovery restarts.
        Rig e(d);
        e.sys.edit_state().components["apu_fuel"].fill = 0;
        e.op("auto_start");
        t = 0;
        while (e.panel.running().active && t < 30) e.run(0.1), t += 0.1;
        const std::string why = e.panel.running().status;
        check(e.panel.running().failed && why.find("APU start") != std::string::npos && why.find("working:apu") != std::string::npos,
              ("no APU fuel: the run fails at the APU after its wait: " + why).c_str(), t);
        check(t > 8 && t < 12, "after the step's 8 s wait", t);
        e.sys.edit_state().components["apu_fuel"].fill = 1;
        e.op("auto_start");
        t = 0;
        while (e.panel.running().active && t < 30) e.run(0.1), t += 0.1;
        check(e.panel.running().finished, "refuelled, a new run picks up at the APU and completes", t);

        Rig b(d);
        b.sys.set_condition("battery", 0);
        b.op("auto_start");
        t = 0;
        while (b.panel.running().active && t < 30) b.run(0.1), t += 0.1;
        check(b.panel.running().failed && b.panel.running().status.find("Avionics on: powered:avionics") != std::string::npos,
              ("a dead battery: the avionics never get power and the run stops there: " + b.panel.running().status).c_str(), t);
        b.op("auto_start");
        b.op("auto_start");
        check(!b.panel.running().active, "pressing the start button again stops a run");
    }

    printf("%s\n", failed ? "FAILED" : "all passed");
    return failed ? 1 : 0;
}
