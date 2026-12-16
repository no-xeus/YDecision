// Spacecraft SDK S5: ship systems on the fixed CPU step. Fixture: the vacuum tug (craft/ships/test_tug.ship.json).
// Every number checked here follows from the labelled test presets, not from lore or balance.
#include "craft/systems.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>

using namespace craft;

static int failed = 0;
static void check(bool ok, const char* what, double value = 0) {
    std::printf("%s  %s (%g)\n", ok ? "ok  " : "FAIL", what, value);
    if (!ok) ++failed;
}
static const std::string TUG = std::string(YD_CRAFT) + "/ships/test_tug.ship.json";

static const Alert* alert(const Systems& s, const char* code, const char* subject = nullptr) {
    for (const auto& a : s.snapshot().alerts)
        if (a.code == code && (!subject || a.subject == subject)) return &a;
    return nullptr;
}
static const Snapshot::Room& room(const Systems& s, const char* id) { return s.snapshot().rooms[size_t(s.definition().find("compartment", id))]; }
static const Snapshot::Part& part(const Systems& s, const char* id) { return s.snapshot().parts[size_t(s.definition().find("component", id))]; }
static double led(const Systems& s, const char* k) { auto i = s.state().ledger.find(k); return i == s.state().ledger.end() ? 0 : i->second; }
static double tank_kg(const Systems& s, const char* id) {
    const auto& d = s.definition();
    const int i = d.find("component", id);
    return s.state().components.at(id).fill * d.components[size_t(i)].cap(d.type_of(d.components[size_t(i)]), "capacity_kg");
}

// Heat in parts, structure and air changes only by what was generated, rejected, or carried by gas.
static double heat_error(const Systems& s, double stored0) {
    const double gain = led(s, "heat_generated_j") + led(s, "heat_people_j") - led(s, "heat_rejected_j") - led(s, "energy_vented_j")
                      + led(s, "energy_admitted_j") + led(s, "gas_energy_exchange_j");
    return std::abs(s.stored_heat_j() - stored0 - gain) / std::max(1.0, led(s, "heat_generated_j"));
}
static double gas_error(const Systems& s, double gas0) {
    const double gain = led(s, "gas_admitted_kg") - led(s, "gas_vented_kg") + led(s, "co2_produced_kg") - led(s, "o2_consumed_kg")
                      - led(s, "co2_removed_kg") + led(s, "o2_restored_kg");
    return std::abs(s.gas_kg() - gas0 - gain);
}

int main() {
    Loaded l = load(TUG);
    if (!l.ok()) { for (auto& x : l.diagnostics) std::printf("%s %s\n", x.code.c_str(), x.message.c_str()); return 1; }
    const Definition& d = *l.def;
    const Environment vac = Environment::vacuum();

    std::printf("-- Normal service: a day in vacuum, two aboard\n");
    {
        Systems s(d, fresh(d, 0.8));
        s.set_occupants("cabin", 2);
        const double heat0 = s.stored_heat_j(), gas0 = s.gas_kg(), fuel0 = tank_kg(s, "fuel_cell");
        const double o2_0 = s.state().compartments.at("cabin").o2_kg + s.state().compartments.at("cockpit").o2_kg + s.state().compartments.at("engine_room").o2_kg;
        auto t0 = std::chrono::steady_clock::now();
        const int steps = s.advance(86400, {}, vac);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        check(steps < 100000, "a quiet day takes coarse steps", steps);
        std::printf("      %.0f ms for %d steps\n", ms, steps);
        const auto& cab = room(s, "cabin");
        check(cab.air == Air::Ok, "cabin breathable after a day", cab.pp_o2);
        const double o2_1 = s.state().compartments.at("cabin").o2_kg + s.state().compartments.at("cockpit").o2_kg + s.state().compartments.at("engine_room").o2_kg;
        check(led(s, "o2_consumed_kg") > 1.6 && led(s, "o2_consumed_kg") < 1.7, "two people breathe 1.68 kg O2 a day", led(s, "o2_consumed_kg"));
        check(o2_0 - o2_1 < 0.02, "recycling returns all but a few grams (no routine oxygen grind)", o2_0 - o2_1);
        check(cab.pp_co2 < 1000, "CO2 kept low", cab.pp_co2);
        check(cab.temp_k > 285 && cab.temp_k < 300 && room(s, "engine_room").temp_k < 300, "the low-temperature loop holds the rooms near its setpoint", cab.temp_k);
        for (const auto& a : s.snapshot().alerts) std::printf("      alert %s %s %s\n", a.code.c_str(), a.subject.c_str(), a.detail.c_str());
        check(!s.snapshot().alerts.size(), "no alerts", double(s.snapshot().alerts.size()));
        check(heat_error(s, heat0) < 1e-6, "heat ledger balances", heat_error(s, heat0));
        check(gas_error(s, gas0) < 1e-6, "gas ledger balances", gas_error(s, gas0));
        check(std::abs(fuel0 - tank_kg(s, "fuel_cell") - led(s, "reactor_fuel_kg")) < 1e-9 && led(s, "reactor_fuel_kg") > 0, "reactor fuel drawn equals the ledger", led(s, "reactor_fuel_kg"));
        const double elec = led(s, "electric_generated_j") + led(s, "battery_discharged_j") - led(s, "electric_served_j") - led(s, "electric_dumped_j") - led(s, "battery_charged_j");
        check(std::abs(elec) < 1e-6 * led(s, "electric_generated_j"), "electrical ledger balances", elec);
        const auto& reactor = s.state().components.at("reactor");
        check(reactor.temp_k > 300 && reactor.temp_k < 0.92 * 900, "reactor settles below its derate band", reactor.temp_k);
        check(s.state().hull_temp_k > 150 && s.state().hull_temp_k < 340, "structure temperature bounded", s.state().hull_temp_k);
        check(room(s, "cabin").gravity_m_s2 > 9 && room(s, "cockpit").gravity_m_s2 > 9, "gravity on in the walkable rooms", room(s, "cabin").gravity_m_s2);
    }

    std::printf("-- Thrust and propellant\n");
    {
        Systems s(d, fresh(d, 0.8));
        const double p0 = tank_kg(s, "tank_port") + tank_kg(s, "tank_starboard");
        Controls c;
        c.throttle = 1;
        for (int i = 0; i < 120 * 10; ++i) s.step(c, vac);
        const auto& e = part(s, "main_engine");
        check(std::abs(e.output - 180000) < 360, "full thrust after spooling (within 0.2 %)", e.output);
        check(e.force.z < 0 && std::abs(e.force.x) < 1e-9, "a thruster pushes along its local -z", e.force.z);
        check(std::abs(s.snapshot().propellant_kg_s - e.output / 3200) < 1e-9, "mass flow = thrust / exhaust velocity", s.snapshot().propellant_kg_s);
        const double used = p0 - tank_kg(s, "tank_port") - tank_kg(s, "tank_starboard");
        check(std::abs(used - led(s, "propellant_kg")) < 1e-6, "propellant ledger equals tank loss", used);
        check(std::abs(tank_kg(s, "tank_port") - tank_kg(s, "tank_starboard")) < 1e-6, "both tanks drawn evenly", tank_kg(s, "tank_port"));
        Systems a(d, fresh(d, 0.8));
        for (int i = 0; i < 120 * 10; ++i) a.step(c, Environment::sea_level());
        check(std::abs(part(a, "main_engine").output / part(s, "main_engine").output - 0.85) < 1e-9, "sea-level thrust share in air", part(a, "main_engine").output);
        s.set_on("feed_valve", false);
        for (int i = 0; i < 120; ++i) s.step(c, vac);
        check(part(s, "main_engine").output == 0 && alert(s, "NO_PROPELLANT", "main_engine"), "a shut feed valve starves the engine and says so");
    }

    std::printf("-- Breaches: isolation and state-derived timers\n");
    auto leak = [&](double area, const char* where, double& timer, bool& iso, double& cabin_p) {
        Systems s(d, fresh(d, 0.8));
        s.set_occupants("cabin", 2);
        for (int i = 0; i < 60; ++i) s.step({}, vac);
        s.breach("hole", where, area);
        s.step({}, vac);
        const Alert* a = alert(s, "BREACH", where);
        timer = a ? a->timer_s : -1;
        for (int i = 0; i < 120 * 8; ++i) s.step({}, vac);
        iso = room(s, where).isolated;
        cabin_p = room(s, "cabin").pressure_pa;
        return a != nullptr;
    };
    double t_small, t_big, p_small, p_big;
    bool iso_small, iso_big;
    check(leak(1e-4, "engine_room", t_small, iso_small, p_small), "a 1 cm2 hole in the engine room raises a breach alert", t_small);
    check(leak(0.05, "engine_room", t_big, iso_big, p_big), "a 500 cm2 hole raises one", t_big);
    // Choked flow scales with area, so the timer scales inversely: 1 cm2 about half an hour, 500 cm2 a few seconds.
    check(t_small > 1200 && t_big < 30 && std::abs(t_small / t_big / 500 - 1) < 0.1, "timers follow the hole (ratio / 500)", t_small / t_big / 500);
    check(iso_small && iso_big, "the engine door closes on both and isolates the room");
    check(p_big > 90000 && p_small > 101000, "the cabin keeps its air (the door takes about a second)", p_big);
    {
        // The door drive without power: the door fails shut by itself; with no systems computer and fail as_is, it stays open.
        Systems s(d, fresh(d, 0.8));
        s.set_condition("flight_computer", 0);
        s.breach("hole", "engine_room", 0.01);
        for (int i = 0; i < 120 * 6; ++i) s.step({}, vac);
        const Alert* a = alert(s, "BREACH", "engine_room");
        check(a && !room(s, "engine_room").isolated && a->timer_s < 1e5 && a->timer_s > 0, "no computer: not isolated, alert with a finite timer", a ? a->timer_s : -1);
        check(room(s, "cabin").pressure_pa < 100000, "the cabin loses air with it", room(s, "cabin").pressure_pa);
        Systems f(d, fresh(d, 0.8));
        f.set_condition("engine_door_drive", 0);   // its fail mode is shut: the door closes without the drive
        f.breach("hole", "engine_room", 0.01);
        for (int i = 0; i < 120 * 6; ++i) f.step({}, vac);
        check(room(f, "engine_room").isolated, "a failed fail-shut drive still closes");
        // Recovery: seal the hole, the interlock refuses to open across the difference, a forced opening equalises.
        f.seal("hole");
        f.set_condition("engine_door_drive", 1);
        f.step({}, vac);
        check(f.command("engine_door", true) == "EQUALIZE", "the door refuses to open across the difference");
        check(f.command("engine_door", true, true).empty(), "it opens when forced");
        for (int i = 0; i < 120 * 30; ++i) f.step({}, vac);
        check(std::abs(room(f, "cabin").pressure_pa - room(f, "engine_room").pressure_pa) < 200, "pressures equalise", room(f, "cabin").pressure_pa);
        check(!alert(f, "BREACH") && !alert(f, "BREACH_ISOLATED"), "no breach alerts after sealing");
    }

    std::printf("-- Power loss, priority and shutoff\n");
    {
        Systems s(d, fresh(d, 0.8));
        s.set_occupants("cabin", 2);
        for (int i = 0; i < 120; ++i) s.step({}, vac);
        const double demand = s.snapshot().demand_w;
        s.set_condition("reactor", 0);
        for (int i = 0; i < 120; ++i) s.step({}, vac);
        check(s.snapshot().battery_w > 0 && std::abs(s.snapshot().served_w - demand) < 1, "reactor lost: the battery carries everything", s.snapshot().battery_w);
        s.set_condition("battery", 0.05);   // 20 kW of 400 kW: less than the load
        s.set_switch("gravity", true);
        for (int i = 0; i < 120; ++i) s.step({}, vac);
        check(alert(s, "POWER_SHED", "gravity") && !alert(s, "POWER_SHED", "o2_recycler"), "weak battery: gravity shed before life support");
        check(room(s, "cabin").gravity_m_s2 == 0, "gravity off where it was shed");
        s.set_on("battery", false);
        s.step({}, vac);
        const Alert* a = alert(s, "LIFE_SUPPORT", "cabin");
        // Unpowered, the fail-shut doors close: two people in the 40 m3 cabin reach 3 kPa CO2 in about a day.
        check(a && a->timer_s > 0.8 * 86400 && a->timer_s < 1.2 * 86400, "no power: life-support alert with a timer from the CO2 trend (days)", a ? a->timer_s / 86400 : -1);
        s.replace("reactor", "reactor_2");
        s.set_on("battery", true);
        s.advance(120, {}, vac);
        check(s.state().components.at("reactor").serial == "reactor_2" && part(s, "reactor").working && !alert(s, "LIFE_SUPPORT"), "a replaced reactor restarts and clears the alert");

        Systems g(d, fresh(d, 0.8));
        for (int i = 0; i < 120; ++i) g.step({}, vac);
        const double with = g.snapshot().demand_w;
        g.set_switch("gravity", false);
        for (int i = 0; i < 120; ++i) g.step({}, vac);
        check(std::abs(with - g.snapshot().demand_w - 40000) < 1 && room(g, "cabin").gravity_m_s2 == 0, "gravity switched off: field gone, 40 kW less", with - g.snapshot().demand_w);
        g.set_occupants("cabin", 1);
        g.set_switch("oxygen_recycling", false);
        g.step({}, vac);
        check(alert(g, "LIFE_SUPPORT", "cabin") != nullptr, "oxygen recycling switched off: alert");
    }

    std::printf("-- Heat: damaged pump, overheating, replacement\n");
    {
        // The reactor's waste heat at its floor output; a pump at a tenth of its flow cools a tenth as well.
        Systems ok(d, fresh(d, 0.8)), weak(d, fresh(d, 0.8));
        weak.set_condition("coolant_pump", 0.1);
        weak.set_on("nanotech", false), ok.set_on("nanotech", false);   // else it mends the pump within the hour (S8)
        ok.advance(3600, {}, vac), weak.advance(3600, {}, vac);
        const double te = ok.state().components.at("reactor").temp_k, tw = weak.state().components.at("reactor").temp_k;
        check(tw > te + 30, "a damaged coolant pump runs the reactor hotter", tw - te);
        Systems hot(d, fresh(d, 0.8));
        hot.set_on("coolant_pump", false);
        hot.advance(4 * 3600, {}, vac);
        const double tr = hot.state().components.at("reactor").temp_k;
        check(tr > 0.92 * 900, "coolant pump off: the reactor heats into its derate band", tr);
        check(part(hot, "reactor").derate < 1 && alert(hot, "OVERHEAT", "reactor"), "reactor derated, overheat alert");
        hot.set_on("coolant_pump", true);
        hot.advance(4 * 3600, {}, vac);
        check(hot.state().components.at("reactor").temp_k < 0.92 * 900 && part(hot, "reactor").derate == 1, "pump back on: it cools and recovers", hot.state().components.at("reactor").temp_k);
        Systems air(d, fresh(d, 0.8));
        air.advance(3600, {}, Environment::sea_level());
        check(air.state().components.at("reactor").temp_k < 0.92 * 900, "radiators also reject heat in air", air.state().components.at("reactor").temp_k);
    }

    std::printf("-- Determinism, save and reload, coarse steps\n");
    {
        auto run = [&](bool reload, double& out_p) {
            Systems a(d, fresh(d, 0.8));
            a.set_occupants("cabin", 2);
            Controls c;
            c.throttle = 0.6;
            a.breach("hole", "engine_room", 0.002);
            for (int i = 0; i < 600; ++i) a.step(c, vac);
            std::string saved = save(a.state());
            if (!reload) {
                for (int i = 0; i < 600; ++i) a.step(c, vac);
                out_p = room(a, "engine_room").pressure_pa;
                return save(a.state());
            }
            std::vector<Diagnostic> diag;
            auto back = read_state(d, saved, &diag);
            if (!back) return std::string("unreadable");
            Systems b(d, *back);
            for (int i = 0; i < 600; ++i) b.step(c, vac);
            out_p = room(b, "engine_room").pressure_pa;
            return save(b.state());
        };
        double p1, p2, p3;
        const std::string x = run(false, p1), y = run(false, p2), z = run(true, p3);
        check(x == y, "two runs give the same state, byte for byte");
        check(x == z, "save, reload and go on gives the same state as never saving", p3);

        Systems fine(d, fresh(d, 0.8)), coarse(d, fresh(d, 0.8));
        fine.set_occupants("cabin", 2), coarse.set_occupants("cabin", 2);
        for (int i = 0; i < 120 * 1800; ++i) fine.step({}, vac);
        const int n = coarse.advance(1800, {}, vac);
        double worst_t = 0, worst_f = 0;
        for (const auto& [k, p] : fine.state().components) {
            worst_t = std::max(worst_t, std::abs(p.temp_k - coarse.state().components.at(k).temp_k));
            worst_f = std::max(worst_f, std::abs(p.fill - coarse.state().components.at(k).fill));
        }
        const double dco2 = std::abs(fine.state().compartments.at("cabin").co2_kg - coarse.state().compartments.at("cabin").co2_kg);
        check(n < 1800 + 120 * 10, "30 quiet minutes in coarse steps (fine only while the air settles)", n);
        check(worst_t < 0.5 && worst_f < 1e-6 && dco2 < 1e-3, "coarse steps keep the outcome (temperatures, fills, CO2)", worst_t);
    }
    std::printf(failed ? "%d FAILED\n" : "all good\n", failed);
    return failed ? 1 : 0;
}
