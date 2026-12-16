// Spacecraft SDK S8: damage and repair on the tug's port engine-room region (armour 20 mm, structure 12 mm, utility
// 100 mm, insulation 50 mm, finish 10 mm; covers the fuel cell, coolant pump, fuel feed, a coolant line and the pump's
// cable). Layer energies at the test presets: armour 8 MJ, structure 3 MJ, utility 2 MJ, insulation 0.25 MJ, finish 50 kJ.
#include "craft/damage.h"
#include "craft/json.h"

#include <functional>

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
static bool alert(const Systems& s, const char* code, const char* subject = nullptr) {
    for (const auto& a : s.snapshot().alerts) if (a.code == code && (!subject || a.subject == subject)) return true;
    return false;
}
static void run(Systems& s, double seconds) { for (int i = 0; i < int(seconds * 120 + 0.5); ++i) s.step({}, Environment::vacuum()); }
static const RegionView& view(const Systems& s) { static std::vector<RegionView> v; v = damage_view(s); return v[0]; }
// Edits the fixture's JSON text and loads it.
static Loaded mutate(const std::function<void(json::Value&)>& f) {
    auto v = json::parse(*json::read_file(TUG));
    f(*v);
    json::Writer w;
    w.raw(*v);
    return load_text(w.str(), TUG);
}
static json::Value* by_id(json::Value& v, const char* list, const char* id) {
    for (auto& x : const_cast<json::Value*>(v.get(list))->items) if (x.get("id") && x.get("id")->s == id) return &x;
    return nullptr;
}
static bool room_isolated(const Systems& s) {
    const int i = s.definition().find("compartment", "engine_room");
    return i >= 0 && s.snapshot().rooms[size_t(i)].isolated;
}
static const dvec3 PORT(-1.9, 1.2, 2.0);   // inside the region's box

int main() {
    Loaded l = load(TUG);
    if (!l.ok()) return 1;
    const Definition& d = *l.def;

    std::printf("-- Layers absorb from the outside\n");
    {
        Systems s(d, fresh(d, 0.8));
        run(s, 0.5);
        const ImpactReport r = impact(s, {"kinetic", PORT, 2e6});
        check(r.region == "engine_room_port" && !r.penetrated && std::abs(s.state().damage.at("engine_room_port")[0] - 0.75) < 1e-12,
              "2 MJ dents the armour by a quarter, nothing behind it", s.state().damage.at("engine_room_port")[0]);
        check(s.state().breaches.empty() && !view(s).hole, "no hole: none seen, none leaking");
        check(impact(s, {"kinetic", dvec3(0, 50, 0), 1e6}).code == "NO_REGION", "a point outside every region is refused");
        const ImpactReport burn = impact(s, {"thermal", PORT, 6e6});
        check(!burn.penetrated && view(s).scorch > 0.25 && view(s).scorch < 0.35, "6 MJ of heat scorches the finish, gets nowhere", view(s).scorch);
    }

    std::printf("-- A penetrating hit: hole, burst lines, live cable, cascade\n");
    Systems s(d, fresh(d, 0.8));
    s.set_occupants("cabin", 2);
    run(s, 1);
    const ImpactReport r = impact(s, {"kinetic", PORT, 14e6});
    std::printf("      through %.2f MJ, hole %.3f m2, parts %zu, lines %zu\n", r.through_j / 1e6, r.hole_m2, r.parts_hit.size(), r.connections_broken.size());
    check(r.penetrated && std::abs(r.hole_m2 - 0.14) < 1e-9, "14 MJ goes through: a 0.14 m2 hole from the 0.7 MJ left", r.hole_m2);
    check(r.connections_broken.size() == 3 && s.state().broken.count("fuel_feed") && s.state().broken.count("reactor_cool_out") && s.state().broken.count("bus_cool"),
          "the utility layer is gone: fuel feed, coolant line and pump cable cut");
    const double pump_after = s.state().components.at("coolant_pump").condition;
    check(std::abs(pump_after - 0.825) < 1e-9 && std::abs(s.state().components.at("fuel_cell").condition - 0.825) < 1e-9, "covered parts take the energy past the structure", pump_after);
    run(s, 0.05);
    const auto& v = view(s);
    check(v.hole && v.hole_m2 == r.hole_m2 && v.exposed >= 1, "what is seen agrees: hole and exposed layers", v.exposed);
    check(alert(s, "HAZARD_FUEL", "fuel_feed") && alert(s, "HAZARD_COOLANT", "reactor_cool_out") && alert(s, "HAZARD_ELECTRICAL", "bus_cool"), "hazards: fuel, coolant and a live cable");
    run(s, 10);
    check(room_isolated(s), "the engine door shuts on the hole");
    check(!s.snapshot().parts[size_t(d.find("component", "reactor"))].working && s.snapshot().battery_w > 0, "no fuel reaches the reactor: it stops, the battery carries", s.snapshot().battery_w);
    check(!s.snapshot().parts[size_t(d.find("component", "coolant_pump"))].powered, "the coolant pump lost its cable");
    s.set_on("bus", false);
    s.step({}, Environment::vacuum());
    check(!alert(s, "HAZARD_ELECTRICAL"), "the bus switched off: the cut cable is dead");
    s.set_on("bus", true);
    s.step({}, Environment::vacuum());

    std::printf("-- Repeat hits stay bounded\n");
    {
        const size_t n = s.state().breaches.size();
        const ImpactReport again = impact(s, {"kinetic", PORT, 5e6});
        check(s.state().breaches.size() == n && again.hole_m2 > r.hole_m2, "the same region's hole grows; no new breach entries", again.hole_m2);
        for (int i = 0; i < 20; ++i) impact(s, {"explosive", PORT, 5e7});
        check(view(s).hole_m2 <= 0.25 * 3.2 * 3.4 + 1e-12 && s.state().breaches.size() == n, "and is capped at a quarter of the region's largest face", view(s).hole_m2);
    }

    std::printf("-- Repairs: by hand and by nanotech\n");
    {
        Systems m(d, fresh(d, 0.8));
        run(m, 1);
        impact(m, {"kinetic", PORT, 14e6});
        run(m, 1);
        check(patch(m, "engine_room_port").empty() && m.state().breaches.empty(), "a manual patch closes the hole");
        check(std::abs(m.state().damage.at("engine_room_port")[1] - 0.5) < 1e-12 && m.state().damage.at("engine_room_port")[0] == 0, "structure patched to half; armour still gone");
        check(patch(m, "engine_room_port") == "NO_BREACH", "nothing more to patch");
        for (const char* c : {"fuel_feed", "reactor_cool_out", "bus_cool"}) check(reconnect(m, c).empty(), c);
        check(reconnect(m, "fuel_feed") == "NOT_BROKEN", "a whole line needs no reconnecting");
        run(m, 60);
        check(m.snapshot().parts[size_t(d.find("component", "reactor"))].working && !alert(m, "HAZARD_FUEL") && !alert(m, "HAZARD_ELECTRICAL"),
              "lines back: the reactor runs, the hazards are gone");
        // Nanotech: the critical pump mends at 5e-4 per second; the fuel cell (not critical) does not; structure to its cap.
        const double c0 = m.state().components.at("coolant_pump").condition;
        bool cue = false;
        for (int i = 0; i < 120 * 100; ++i) { m.step({}, Environment::vacuum()); cue |= m.snapshot().parts[size_t(d.find("component", "coolant_pump"))].repairing; }
        const double c1 = m.state().components.at("coolant_pump").condition;
        check(std::abs(c1 - c0 - 0.05) < 1e-6 && cue, "nanotech restores the critical pump gradually, with a visible cue", c1 - c0);
        check(m.state().components.at("fuel_cell").condition == 0.825, "a non-critical part waits for hands");
        m.advance(3 * 3600, {}, Environment::vacuum());
        const auto& g = m.state().damage.at("engine_room_port");
        check(m.state().components.at("coolant_pump").condition == 1 && std::abs(g[1] - 0.75) < 1e-12, "the pump is whole; the structure stops at its 0.75 cap", g[1]);
        check(g[0] == 0 && g[4] < 1, "armour and finish are not restored (full restoration is a service, not nanotech)");

        Systems off(d, fresh(d, 0.8));
        off.set_condition("coolant_pump", 0.5);
        off.set_on("nanotech", false);
        run(off, 60);
        check(off.state().components.at("coolant_pump").condition == 0.5, "unpowered nanotech does nothing");
        Systems dead(d, fresh(d, 0.8));
        dead.set_condition("coolant_pump", 0);
        run(dead, 60);
        check(dead.state().components.at("coolant_pump").condition == 0, "a failed part is replaced, not revived (by default)");
    }

    std::printf("-- Repair policy: feedstock and revival are configurable\n");
    {
        // 10 kg of feedstock per unit of condition, one 0.2 kg bin: 0.02 of condition, then it starves.
        Loaded f = mutate([](json::Value& v) {
            json::Value* n = by_id(v, "components", "nanotech");
            n->members.push_back({"params", *json::parse(R"({"feedstock_kg_per_unit": 10, "revive": 1})")});
            const_cast<json::Value*>(v.get("components"))->items.push_back(*json::parse(R"({"id": "feed_bin", "type": "test_feedstock_bin", "at": [0.6, -0.9, 5.5]})"));
        });
        for (const auto& e : f.diagnostics) if (e.error) std::printf("      %s %s\n", e.code.c_str(), e.message.c_str());
        check(f.ok(), "a tug with a feedstock bin and a reviving nanotech unit loads");
        if (f.ok()) {
            const Definition& fd = *f.def;
            Systems a(fd, fresh(fd, 0.8));
            a.edit_state().components.at("feed_bin").fill = 1;
            a.set_condition("coolant_pump", 0.5);
            run(a, 100);
            const double got = a.state().components.at("coolant_pump").condition - 0.5;
            check(std::abs(got - 0.02) < 1e-9 && a.state().components.at("feed_bin").fill < 1e-9, "repair stops where the feedstock runs out", got);
            check(alert(a, "REPAIR_NO_FEEDSTOCK", "nanotech"), "and says why");
            a.edit_state().components.at("feed_bin").fill = 1;   // a refill (by hand or service)
            run(a, 1);
            check(!alert(a, "REPAIR_NO_FEEDSTOCK") && a.state().components.at("coolant_pump").condition > 0.52, "refilled, it carries on");

            Systems b(fd, fresh(fd, 0.8));
            b.edit_state().components.at("feed_bin").fill = 1;
            b.set_condition("coolant_pump", 0);
            run(b, 10);
            check(std::abs(b.state().components.at("coolant_pump").condition - 0.005) < 1e-9, "revive on: a failed critical part comes back", b.state().components.at("coolant_pump").condition);
        }
    }

    std::printf("-- Persistence\n");
    {
        auto go = [&](bool reload) {
            Systems* a = new Systems(d, fresh(d, 0.8));
            run(*a, 1);
            impact(*a, {"kinetic", PORT, 14e6});
            run(*a, 5);
            if (reload) {
                std::vector<Diagnostic> ds;
                auto back = read_state(d, save(a->state()), &ds);
                delete a;
                a = new Systems(d, *back);
            }
            run(*a, 5);
            const std::string out = save(a->state());
            delete a;
            return out;
        };
        const std::string x = go(false), y = go(true);
        check(x == y && x.find("\"broken\"") != std::string::npos, "damage, broken lines and repairs reload to the same state");
    }
    std::printf(failed ? "%d FAILED\n" : "all good\n", failed);
    return failed ? 1 : 0;
}
