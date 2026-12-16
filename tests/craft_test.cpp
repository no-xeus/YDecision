// Spacecraft SDK: schema, registry, validation and instance state (S1). CPU only.
#include "craft/def.h"
#include "craft/layout.h"
#include "craft/network.h"
#include "craft/state.h"
#include "ship.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <set>

using namespace craft;

static int failed = 0;
static void check(bool ok, const char* what, double value = 0) {
    std::printf("%s  %s (%g)\n", ok ? "ok  " : "FAIL", what, value);
    if (!ok) ++failed;
}

static const std::string DIR = YD_CRAFT;
static const std::string TUG = DIR + "/ships/test_tug.ship.json";
static const std::string LEGACY = DIR + "/ships/legacy_utility.ship.json";
static const std::string TWO = DIR + "/ships/test_two_deck.ship.json";

static bool has(const std::vector<Diagnostic>& ds, const std::string& code, bool error = true) {
    for (const auto& d : ds)
        if (d.code == code && d.error == error) return true;
    return false;
}

// Edits a parsed definition and loads the result as if it lay beside the original.
static Loaded mutate(const std::string& file, const std::function<void(json::Value&)>& edit) {
    auto v = json::parse(*json::read_file(file));
    edit(*v);
    json::Writer w;
    w.raw(*v);
    return load_text(w.str(), file);
}
static json::Value& member(json::Value& o, const std::string& k) {
    for (auto& m : o.members)
        if (m.first == k) return m.second;
    o.members.emplace_back(k, json::Value{});
    return o.members.back().second;
}
static json::Value str(const std::string& s) { json::Value v; v.type = json::Value::String; v.s = s; return v; }
static json::Value number(double n) { json::Value v; v.type = json::Value::Number; v.n = n; return v; }

static void parser() {
    std::printf("-- JSON\n");
    json::Error e;
    check(json::parse(R"({"a": [1, 2.5e3, -0.5], "b": "é😀", "c": null})").has_value(), "accepts plain JSON");
    check(!json::parse("{\"a\": 1,}", &e) && e.line == 1, "refuses a trailing comma", e.col);
    check(!json::parse("{\"a\": 1, \"a\": 2}", &e), "refuses a repeated key");
    check(!json::parse("{\"a\": NaN}", &e), "refuses NaN");
    check(!json::parse("{\"a\": 1e999}", &e), "refuses an infinite number");
    check(!json::parse("{\n  \"a\": tru\n}", &e) && e.line == 2, "names the line of an error", e.line);
    check(!json::parse("[1] 2", &e), "refuses trailing content");
    json::Writer w;
    w.begin_object().field("x", 0.1).field("y", 1e300).field("s", "q\"\n").end_object();
    auto back = json::parse(w.str());
    check(back && back->get("x")->n == 0.1 && back->get("y")->n == 1e300 && back->get("s")->s == "q\"\n", "writer round-trips numbers and strings");
}

static void legacy() {
    std::printf("-- Legacy craft fixture against src/ship.h\n");
    Loaded l = load(LEGACY);
    for (const auto& d : l.diagnostics) std::printf("      %s %s %s\n", d.code.c_str(), d.path.c_str(), d.message.c_str());
    check(l.ok(), "legacy fixture validates", double(l.diagnostics.size()));
    if (!l.ok()) return;
    const Definition& d = *l.def;
    const MassProperties m = mass_properties(d);
    check(std::abs(m.mass_kg - ship::MASS) < 1e-6 * ship::MASS, "dry mass is ship::MASS", m.mass_kg);
    for (int k = 0; k < 3; ++k) check(std::abs(m.inertia[k] - ship::INERTIA[k]) < 0.005 * ship::INERTIA[k], "inertia matches ship::INERTIA", m.inertia[k]);
    // Thrusters: same count, and the same total push along each direction as ship::thrusters().
    const auto jets = ship::thrusters(m.com);
    std::map<std::string, double> want, got;
    auto key = [](const glm::dvec3& p) { char b[32]; std::snprintf(b, sizeof b, "%+.0f%+.0f%+.0f", p.x, p.y, p.z); return std::string(b); };
    for (const auto& t : jets) want[key(t.push)] += t.most;
    int count = 0;
    for (const auto& c : d.components) {
        const auto& t = d.type_of(c);
        if (t.family != "thruster") continue;
        ++count;
        // The legacy types are named for their push direction.
        const std::string& id = t.id;
        glm::dvec3 push = id.find("main") != std::string::npos ? glm::dvec3(0, 0, -1) : id.find("brake") != std::string::npos ? glm::dvec3(0, 0, 1)
                        : id.find("lift") != std::string::npos ? glm::dvec3(0, 1, 0) : id.find("down") != std::string::npos ? glm::dvec3(0, -1, 0)
                        : glm::dvec3(c.at.x > 0 ? -1 : 1, 0, 0);
        got[key(push)] += c.cap(t, "thrust_n");
    }
    check(count == int(jets.size()), "twenty thrusters", count);
    check(want == got, "thrust per direction equals ship::thrusters()", got["+0+1+0"]);
}

static void tug() {
    std::printf("-- Test tug\n");
    Loaded l = load(TUG);
    for (const auto& d : l.diagnostics) std::printf("      %s %s %s\n", d.code.c_str(), d.path.c_str(), d.message.c_str());
    check(l.ok() && l.diagnostics.empty(), "tug validates with no diagnostics", double(l.diagnostics.size()));
    if (!l.ok()) return;
    const Definition& d = *l.def;
    const size_t in_catalog = json::parse(*json::read_file(DIR + "/catalog/test_parts.json"))->get("types")->items.size();
    check(d.types.size() == in_catalog && d.types[0].source.find("test_parts.json") != std::string::npos, "catalog types loaded with their source", double(d.types.size()));
    const Connection& feed = d.connections[size_t(d.find("connection", "engine_feed"))];
    check(feed.from == d.find("component", "feed_pump") && feed.isolator == d.find("component", "feed_valve"), "connection ends and isolator resolved");
    check(d.openings[size_t(d.find("opening", "lock_outer"))].between[1] == EXTERIOR, "exterior opening");
    const State full = fresh(d, 1);
    const MassProperties dry = mass_properties(d), wet = mass_properties(d, &full);
    check(std::abs(wet.mass_kg - dry.mass_kg - (2 * 9000 + 12)) < 1e-6, "full tanks add their capacity", wet.mass_kg - dry.mass_kg);
    check(wet.com.z > dry.com.z, "propellant aft moves the centre of mass aft", wet.com.z - dry.com.z);
    check(handle(d, "component", "reactor") == handle(d, "component", "reactor") && handle(d, "component", "reactor") != handle(d, "connection", "reactor"),
          "runtime handles are stable and kind-specific");
    const Compartment& er = d.compartments[size_t(d.find("compartment", "engine_room"))];
    check(std::abs(er.volume() - (3.7 * 2.2 * 3.3 + 2.05 * 2.2 * 1.6)) < 1e-9, "compound compartment volume", er.volume());
}

static void malformed() {
    std::printf("-- Malformed definitions, each with its code\n");
    struct Case { const char* what; const char* code; std::function<void(json::Value&)> edit; bool error = true; };
    auto comp = [](json::Value& v, size_t i) -> json::Value& { return member(v, "components").items[i]; };
    const std::vector<Case> cases = {
        {"duplicate component id", "DUPLICATE_ID", [&](json::Value& v) { member(comp(v, 1), "id") = str("helm"); }},
        {"unknown key", "UNKNOWN_KEY", [&](json::Value& v) { member(comp(v, 0), "colour") = str("red"); }},
        {"ID not snake_case", "ID_FORMAT", [&](json::Value& v) { member(comp(v, 0), "id") = str("Helm-1"); }},
        {"type that does not exist", "UNRESOLVED", [&](json::Value& v) { member(comp(v, 0), "type") = str("no_such_type"); }},
        {"compartment that does not exist", "UNRESOLVED", [&](json::Value& v) { member(comp(v, 0), "compartment") = str("bridge"); }},
        {"port of another network", "PORT_NETWORK", [&](json::Value& v) { member(member(v, "connections").items[0], "to") = str("feed_pump.in"); }},
        {"port that does not exist", "PORT", [&](json::Value& v) { member(member(v, "connections").items[0], "to") = str("bus.nowhere"); }},
        {"link into an out port", "PORT_DIRECTION", [&](json::Value& v) { member(member(v, "connections").items[0], "to") = str("battery.io"), member(member(v, "connections").items[0], "from") = str("bus.in"); }},
        {"negative length", "RANGE", [&](json::Value& v) { member(member(v, "dimensions"), "length") = number(-3); }},
        {"inverted box", "BOX", [&](json::Value& v) { member(member(member(v, "structure").items[0], "box"), "min") = member(member(member(v, "structure").items[0], "box"), "max"); }},
        {"wrong format", "FORMAT", [&](json::Value& v) { member(v, "format") = str("ydship/9"); }},
        {"missing environment", "MISSING", [&](json::Value& v) { auto& m = v.members; m.erase(std::remove_if(m.begin(), m.end(), [](auto& x) { return x.first == "environment"; }), m.end()); }},
        {"environment not in the list", "ENUM", [&](json::Value& v) { member(v, "environment") = str("hyperspace"); }},
        {"position with two numbers", "COUNT", [&](json::Value& v) { member(comp(v, 0), "at").items.pop_back(); }},
        {"string where a number goes", "TYPE", [&](json::Value& v) { member(member(v, "dimensions"), "width") = str("wide"); }},
        {"size class differs from the length (warning)", "SIZE_CLASS", [&](json::Value& v) { member(v, "size_class") = str("capital"); }, false},
        {"content beyond the declared size", "DIMENSIONS", [&](json::Value& v) { member(member(v, "dimensions"), "length") = number(8); }},
        {"missing catalog", "FILE", [&](json::Value& v) { member(v, "catalogs").items[0] = str("../catalog/none.json"); }},
    };
    std::set<std::string> known;
    for (const auto& c : codes()) known.insert(c.code);
    for (const auto& c : cases) {
        Loaded l = mutate(TUG, c.edit);
        bool found = has(l.diagnostics, c.code, c.error);
        bool located = false;
        for (const auto& d : l.diagnostics) located |= d.code == c.code && (d.line > 0 || c.code == std::string("FILE") || c.code == std::string("UNRESOLVED"));
        check(found && located && known.count(c.code) && (c.error ? !l.ok() : l.ok()), c.what, double(l.diagnostics.size()));
    }
    // A thruster type without thrust.
    Loaded l = mutate(LEGACY, [](json::Value& v) {
        auto& caps = member(member(v, "types").items[0], "capabilities").members;
        caps.erase(caps.begin());
    });
    check(has(l.diagnostics, "CAPABILITY"), "family capability required");
    l = mutate(LEGACY, [](json::Value& v) { member(member(member(v, "types").items[0], "capabilities"), "warp_factor") = number(9); });
    check(has(l.diagnostics, "CAPABILITY"), "unknown capability refused, allowed ones listed");
    l = mutate(LEGACY, [](json::Value& v) { member(member(v, "declared"), "mass_kg") = number(30000); });
    check(has(l.diagnostics, "MASS"), "declared mass checked against the derived");
    Loaded p = load_text("{\"format\": \"ydship/1\",\n \"id\": }", "x.json");
    check(has(p.diagnostics, "PARSE") && p.diagnostics[0].line == 2, "parse error located", p.diagnostics.empty() ? 0 : p.diagnostics[0].col);
}

static void digest_and_state() {
    std::printf("-- Digest and instance state\n");
    Loaded a = load(TUG);
    if (!a.ok()) return check(false, "tug loads");
    // Same content, keys in another order and other spacing: same digest. A changed number: another.
    Loaded b = mutate(TUG, [](json::Value& v) { std::reverse(v.members.begin(), v.members.end()); });
    Loaded c = mutate(TUG, [](json::Value& v) { member(member(v, "dimensions"), "width") = number(9.5); });
    check(b.ok() && a.def->digest == b.def->digest, "digest ignores key order and spacing");
    check(c.ok() && a.def->digest != c.def->digest, "digest follows content");

    const Definition& d = *a.def;
    State s = fresh(d, 0.5);
    s.components["reactor"].condition = 0.4;
    s.components["tank_port"].fill = 0.25;
    s.switches["gravity"] = false;
    s.compartments["cabin"].o2_kg = 3.25;
    s.damage["engine_room_port"] = {0.2, 0.5, 1, 1, 1};
    s.cargo.push_back({"crate_1", {0, 0.3, 2}, 450});
    s.time_s = 1234.5;
    const std::string text = save(s);
    std::vector<Diagnostic> ds;
    auto r = read_state(d, text, &ds);
    check(r && ds.empty(), "state reads back with no diagnostics", double(ds.size()));
    check(r && save(*r) == text, "state round-trips byte for byte");
    const MassProperties m1 = mass_properties(d, &s), m2 = r ? mass_properties(d, &*r) : MassProperties{};
    check(m1.mass_kg == m2.mass_kg && m1.com == m2.com, "mass properties identical after reload", m2.mass_kg);
    const State cabin = fresh(d, 0);
    const double air = cabin.compartments.at("cabin").o2_kg + cabin.compartments.at("cabin").n2_kg;
    check(std::abs(air / d.compartments[size_t(d.find("compartment", "cabin"))].volume() - 1.204) < 0.002, "fresh air density at 293 K", air);

    // Reordered and reduced definition: the same state still applies by ID; the removed part is kept as an orphan.
    Loaded e = mutate(TUG, [](json::Value& v) {
        auto& cs = member(v, "components").items;
        std::reverse(cs.begin(), cs.end());
        auto& ns = member(v, "connections").items;
        ns.erase(std::remove_if(ns.begin(), ns.end(), [](auto& x) { return x.get("to")->s.starts_with("o2_recycler") || x.get("from")->s.starts_with("o2_recycler"); }), ns.end());
        cs.erase(std::remove_if(cs.begin(), cs.end(), [](auto& x) { return x.get("id")->s == "o2_recycler"; }), cs.end());
    });
    check(e.ok(), "reordered definition without the recycler loads");
    if (e.ok()) {
        ds.clear();
        auto r2 = read_state(*e.def, text, &ds);
        check(r2 && r2->components.at("reactor").condition == 0.4 && r2->components.at("tank_port").fill == 0.25, "state applies by ID after reordering");
        check(has(ds, "STATE_ORPHAN", false) && has(ds, "STATE_DEFINITION", false), "orphan and digest change reported as warnings");
        const std::string again = r2 ? save(*r2) : "";
        ds.clear();
        auto r3 = read_state(d, again, &ds);
        check(r3 && r3->components.at("o2_recycler").condition == 1 && again.find("o2_recycler") != std::string::npos, "orphan carried in the save");
    }
    ds.clear();
    check(!read_state(d, R"({"format": "ydship-state/1", "ship": "other"})", &ds) && has(ds, "STATE_SHIP"), "state for another ship refused");
    ds.clear();
    check(!read_state(d, R"({"format": "ydship-state/1", "ship": "test_tug", "components": {"reactor": {"condition": 2}}})", &ds) && has(ds, "RANGE"),
          "condition beyond 1 refused");
    ds.clear();
    check(!read_state(d, R"({"format": "ydship-state/1", "ship": "test_tug", "damage": {"engine_room_port": [1, 1]}})", &ds) && has(ds, "STATE_VALUE"),
          "damage needs one value per layer");
}

static void hull_fit() {
    std::printf("-- Rooms inside the layered hull (S2)\n");
    Loaded l = load(TUG);
    check(l.ok() && l.def->hull && l.def->hull->z.size() > 40, "tug hull rings loaded", l.ok() && l.def->hull ? double(l.def->hull->z.size()) : 0);
    if (!l.ok() || !l.def->hull) return;
    const HullRings& h = *l.def->hull;
    auto in = h.inside({0, 1.1, -3});
    check(in && *in > 1.5 && *in < 2.2, "middle of the cabin well inside", in ? *in : 0);
    auto out = h.inside({0, 3.5, -3});
    check(out && *out < 0, "above the roof is outside", out ? *out : 0);
    check(!h.inside({0, 1, -9.5}), "before the nose is beyond the hull");
    check(h.cutout_at({-2.0, 1.0, -0.2}, 0.35) && h.cutout_at({-2.0, 1.0, -0.2}, 0.35)->name == "airlock", "the airlock door is at the airlock cutout");
    check(!h.cutout_at({2.0, 1.0, -0.2}, 0.35), "no cutout on the starboard side there");
    auto room = [](json::Value& v, const char* id) -> json::Value& {
        for (auto& c : member(v, "compartments").items) if (c.get("id")->s == id) return member(c, "volumes").items[0];
        return v;
    };
    Loaded a = mutate(TUG, [&](json::Value& v) { auto& b = room(v, "cabin"); member(member(b, "max"), "y").n = 0; member(b, "max").items[1] = number(2.9); });
    check(has(a.diagnostics, "HULL_FIT"), "a room through the roof is refused");
    Loaded b = mutate(TUG, [&](json::Value& v) { member(room(v, "cockpit"), "min").items[2] = number(-9.4); });
    check(has(b.diagnostics, "HULL_FIT"), "a room beyond the nose is refused");
    Loaded c = mutate(TUG, [&](json::Value& v) {
        for (auto& o : member(v, "openings").items) if (o.get("id")->s == "lock_outer") member(o, "at").items[0] = number(2.0);
    });
    check(has(c.diagnostics, "HULL_OPENING"), "an exterior door where the hull has no cutout is refused");
    Loaded d = mutate(TUG, [&](json::Value& v) { member(member(v, "hull"), "rings") = str("none.hull.json"); });
    check(has(d.diagnostics, "HULL_FILE"), "missing rings reported");
    Loaded e = mutate(TUG, [&](json::Value& v) { member(member(v, "hull"), "clearance") = number(0.5); });
    check(has(e.diagnostics, "HULL_FIT"), "clearance is enforced");
}

static json::Value& find(json::Value& v, const char* list, const char* id) {
    for (auto& c : member(v, list).items) if (c.get("id")->s == id) return c;
    return v;
}
static json::Value vec(double x, double y, double z) {
    json::Value v; v.type = json::Value::Array; v.items = {number(x), number(y), number(z)}; return v;
}

static void layout() {
    std::printf("-- Spatial architecture (S3)\n");
    Loaded l = load(TWO);
    for (const auto& d : l.diagnostics) std::printf("      %s %s %s\n", d.code.c_str(), d.path.c_str(), d.message.c_str());
    check(l.ok() && l.diagnostics.empty(), "two-deck fixture validates", double(l.diagnostics.size()));
    if (!l.ok()) return;
    const Definition& d = *l.def;
    const int bridge = d.find("compartment", "bridge"), hold = d.find("compartment", "hold"), shaft = d.find("compartment", "shaft");
    auto r = route(d, bridge, EXTERIOR, &d.bodies[0]);
    check(r && r->openings.size() == 4 && d.openings[size_t(r->openings[1])].id == "stair", "bridge to outside: door, stair, door, ramp", r ? r->length : 0);
    check(r && r->length > 15 && r->length < 25, "route length in metres", r ? r->length : 0);
    auto crawl = route(d, shaft, hold, &d.bodies[1]);
    check(crawl && d.openings[size_t(crawl->openings[0])].id == "shaft_hatch", "crawlway reached through its hatch, suited too");
    const glm::dvec2 big(1.6, 1.7);
    check(!route(d, d.find("compartment", "engine_room"), d.find("compartment", "corridor_lower"), nullptr, &big) &&
          route(d, d.find("compartment", "engine_room"), EXTERIOR, nullptr, &big), "a reactor-sized load leaves by the equipment hatch only");

    struct Case { const char* what; const char* code; std::function<void(json::Value&)> edit; bool error = true; };
    const std::vector<Case> cases = {
        {"rooms sharing space", "OVERLAP", [](json::Value& v) { member(member(find(v, "compartments", "quarters"), "volumes").items[0], "min") = vec(0.5, 2.6, -6); }},
        {"door away from the rooms it joins", "OPENING_FIT", [](json::Value& v) { member(find(v, "openings", "hold_door"), "at") = vec(0, 1.05, 3); }},
        {"door too narrow for a suited body", "NAV_CLEARANCE", [](json::Value& v) { member(member(find(v, "openings", "bridge_door"), "size"), "width") = number(0.7); }},
        {"door too low", "NAV_CLEARANCE", [](json::Value& v) { member(member(find(v, "openings", "bridge_door"), "size"), "height") = number(1.7); }},
        {"walkable room too low to stand", "NAV_HEADROOM", [](json::Value& v) { member(member(member(find(v, "compartments", "bridge"), "volumes").items[0], "max"), "y").n = 0; member(member(find(v, "compartments", "bridge"), "volumes").items[0], "max") = vec(1.5, 4.3, -6); }},
        {"room without a way in (its vent remains)", "NAV_UNREACHABLE", [](json::Value& v) { auto& o = member(v, "openings").items; o.erase(std::remove_if(o.begin(), o.end(), [](auto& x) { return x.get("id")->s == "bridge_door"; }), o.end()); }},
        {"only a lift leads out (warning)", "NAV_EGRESS", [](json::Value& v) { auto& o = member(v, "openings").items; o.erase(std::remove_if(o.begin(), o.end(), [](auto& x) { return x.get("id")->s == "stair"; }), o.end()); }, false},
        {"bunk across the corridor between its doors", "NAV_BLOCKED", [](json::Value& v) {
             json::Value c{json::Value::Object};
             member(c, "id") = str("bunk_in_way"), member(c, "type") = str("test_bunk"), member(c, "at") = vec(0, 2.6, -3.5), member(c, "compartment") = str("corridor_upper");
             member(c, "rot") = vec(0, 90, 0);
             member(v, "components").items.push_back(c); }},
        {"equipment outside its room", "COMPONENT_FIT", [](json::Value& v) { member(find(v, "components", "bunk"), "at") = vec(3.8, 2.6, -4); }},
        {"two pieces of equipment in one place", "COMPONENT_OVERLAP", [](json::Value& v) { member(find(v, "components", "rack"), "at") = vec(0, 0, 4), member(v, "components").items.push_back(find(v, "components", "rack")), member(member(v, "components").items.back(), "id") = str("rack_2"); }},
        {"service space taken", "SERVICE_BLOCKED", [](json::Value& v) {
             json::Value c{json::Value::Object};
             member(c, "id") = str("crate_seat"), member(c, "type") = str("test_seat"), member(c, "at") = vec(1.7, 0, -4.4), member(c, "compartment") = str("engine_room");
             member(v, "components").items.push_back(c); }},
        {"reactor that cannot be carried out", "SERVICE_REMOVAL", [](json::Value& v) { member(member(find(v, "openings", "engine_hatch"), "size"), "width") = number(1.2); }},
        {"cargo that cannot reach the hold", "CARGO_PATH", [](json::Value& v) { member(find(v, "compartments", "hold"), "cargo_clearance") = vec(3.2, 2.0, 3.0); }},
        {"room floor off its deck (warning)", "DECK_FLOOR", [](json::Value& v) { member(find(v, "compartments", "quarters"), "deck") = str("lower"); }, false},
    };
    for (const auto& c : cases) {
        Loaded m = mutate(TWO, c.edit);
        bool found = has(m.diagnostics, c.code, c.error);
        if (!found) for (const auto& x : m.diagnostics) std::printf("      got %s %s\n", x.code.c_str(), x.message.c_str());
        check(found && (c.error ? !m.ok() : true), c.what, double(m.diagnostics.size()));
    }
}

static void network_checks() {
    std::printf("-- Equipment and networks (S4)\n");
    Loaded l = load(TUG);
    if (!l.ok()) return check(false, "tug loads");
    const Definition& d = *l.def;
    auto C = [&](const char* id) { return d.find("component", id); };
    auto K = [&](const char* id) { return d.find("connection", id); };
    const auto power = reach(d, C("main_engine"), "power");
    check(power.count(C("reactor")) && power.count(C("battery")) && power.count(C("o2_recycler")), "engine, reactor, battery and recycler share the power network", double(power.size()));
    check(starved(d, {}).empty(), "nothing starved in normal service");
    auto has_starved = [&](const Cut& cut, int comp, const char* net) {
        for (auto& [i, n] : starved(d, cut)) if (i == comp && n == net) return true;
        return false;
    };
    check(has_starved({{}, {C("bus")}}, C("o2_recycler"), "power") && has_starved({{}, {C("bus")}}, C("main_engine"), "power"), "a failed bus starves every consumer behind it");
    check(has_starved({{}, {C("feed_valve")}}, C("main_engine"), "propellant"), "a failed (shut) feed valve isolates the engine's propellant");
    check(!has_starved({{K("tank_port_feed")}, {}}, C("main_engine"), "propellant"), "one tank isolated: the other still feeds");
    check(has_starved({{K("tank_port_feed"), K("tank_starboard_feed")}, {}}, C("main_engine"), "propellant"), "both tanks isolated: the engine is starved");
    check(!has_starved({{K("reactor_to_bus")}, {}}, C("main_engine"), "power"), "reactor link cut: the battery still feeds the bus");
    const dvec3 p = port_position(d, C("reactor"), d.type_of(d.components[size_t(C("reactor"))]).port("out"));
    check(glm::length(p - dvec3(0.7, 1.2, 2.4)) < 1e-9, "port positions follow the component", p.x);

    struct Case { const char* what; const char* code; std::function<void(json::Value&)> edit; bool error = true; };
    auto drop = [](json::Value& v, const char* list, const char* id) {
        auto& o = member(v, list).items;
        o.erase(std::remove_if(o.begin(), o.end(), [&](auto& x) { return x.get("id")->s == id; }), o.end());
    };
    auto pts = [](std::vector<dvec3> p) { json::Value v; v.type = json::Value::Array; for (auto& x : p) v.items.push_back(vec(x.x, x.y, x.z)); return v; };
    const std::vector<Case> cases = {
        {"engine without power", "NET_UNCONNECTED", [&](json::Value& v) { drop(v, "connections", "bus_engine"); }},
        {"recycler on a bus with no source", "NET_SOURCE", [&](json::Value& v) { drop(v, "connections", "reactor_to_bus"), drop(v, "connections", "battery_to_bus"); }},
        {"coolant loop without its radiator", "NET_LOOP", [&](json::Value& v) {
             drop(v, "connections", "engine_to_radiator"), drop(v, "connections", "radiator_return"); }},
        {"route that starts away from its port", "ROUTE_ENDS", [&](json::Value& v) { member(find(v, "connections", "reactor_to_bus"), "route") = pts({{0, 2, 1}, {1.5, 1.25, 3.6}}); }},
        {"concealed route across open room space", "ROUTE_PATH", [&](json::Value& v) {
             auto& c = find(v, "connections", "bus_o2"); member(c, "route") = pts({{1.5, 1.2, 3.6}, {0, 1.2, 0}, {0, 1.2, -1.6}, {1.4, 0.8, -1.6}}); }},
        {"visible route buried in the hull", "ROUTE_PATH", [&](json::Value& v) {
             auto& c = find(v, "connections", "bus_cool"); member(c, "route") = pts({{1.5, 1.25, 3.6}, {1.5, 2.5, 3.6}, {-1.4, 2.5, 3.4}, {-1.4, 0.4, 3.4}}); }},
        {"route through the reactor", "ROUTE_COLLISION", [&](json::Value& v) {
             auto& c = find(v, "connections", "bus_cool"); member(c, "route") = pts({{1.5, 1.0, 3.6}, {1.5, 1.0, 2.4}, {-1.4, 1.0, 2.4}, {-1.4, 0.4, 3.4}}); }},
        {"component with neither at nor mount", "PLACEMENT", [&](json::Value& v) { auto& m = find(v, "components", "bunk_port").members; m.erase(std::remove_if(m.begin(), m.end(), [](auto& x) { return x.first == "at"; }), m.end()); }},
        {"part on a mount of the wrong kind", "MOUNT_KIND", [&](json::Value& v) {
             json::Value m{json::Value::Object}; member(m, "id") = str("rack_a"), member(m, "kind") = str("rack"), member(m, "at") = vec(1.4, 0, -1.6);
             member(v, "mounts").type = json::Value::Array, member(v, "mounts").items.push_back(m);
             json::Value t = *json::parse(R"({"id": "floor_recycler", "family": "oxygen_recycler", "mass_kg": 140, "size": [0.8, 1.6, 0.6], "mount": "floor",
                 "capabilities": {"o2_kg_s": 2e-4, "recovery": 0.995}, "power_w": 1500, "ports": [{"id": "power", "network": "power", "dir": "in"}]})");
             member(v, "types").type = json::Value::Array; member(v, "types").items = {t};
             auto& c = find(v, "components", "o2_recycler"); member(c, "type") = str("floor_recycler"); member(c, "mount") = str("rack_a");
             auto& cm = c.members; cm.erase(std::remove_if(cm.begin(), cm.end(), [](auto& x) { return x.first == "at"; }), cm.end()); }},
        {"two parts on one mount", "MOUNT_TAKEN", [&](json::Value& v) {
             json::Value m{json::Value::Object}; member(m, "id") = str("bunk_mount"), member(m, "kind") = str("floor"), member(m, "at") = vec(-1.3, 0.3, -3.5);
             member(v, "mounts").type = json::Value::Array, member(v, "mounts").items.push_back(m);
             member(find(v, "components", "bunk_port"), "mount") = str("bunk_mount"), member(find(v, "components", "bunk_starboard"), "mount") = str("bunk_mount"); }},
        {"military exposed style, critical reactor sealed (warning)", "ACCESS_STYLE", [&](json::Value& v) {
             member(member(v, "profile"), "access") = str("exposed");
             json::Value t = *json::parse(R"({"id": "sealed_reactor", "family": "reactor", "mass_kg": 1800, "size": [1.4, 1.6, 1.8], "critical": true,
                 "capabilities": {"output_w": 1.2e6, "efficiency": 0.35}, "service": {"access": "internal"},
                 "ports": [{"id": "out", "network": "power", "dir": "out", "at": [0.7, 1.2, 0]}, {"id": "fuel", "network": "reactor_fuel", "dir": "in"},
                           {"id": "cool_in", "network": "coolant", "dir": "in"}, {"id": "cool_out", "network": "coolant", "dir": "out"}]})");
             member(v, "types").type = json::Value::Array; member(v, "types").items = {t};
             member(find(v, "components", "reactor"), "type") = str("sealed_reactor"); }, false},
    };
    for (const auto& c : cases) {
        Loaded m = mutate(TUG, c.edit);
        bool found = has(m.diagnostics, c.code, c.error);
        if (!found) for (const auto& x : m.diagnostics) std::printf("      got %s %s\n", x.code.c_str(), x.message.c_str());
        check(found && (c.error ? !m.ok() : true), c.what, double(m.diagnostics.size()));
    }

    // Replacing the reactor with another type keeps every other ID, handle and state entry.
    Loaded r = mutate(TUG, [](json::Value& v) {
        json::Value t = *json::parse(R"({"id": "test_reactor_alt", "family": "reactor", "mass_kg": 2100, "size": [1.3, 1.7, 1.7],
            "capabilities": {"output_w": 1.5e6, "efficiency": 0.4, "fuel_kg_per_j": 1e-12},
            "ports": [{"id": "out", "network": "power", "dir": "out", "at": [0.7, 1.2, 0]}, {"id": "fuel", "network": "reactor_fuel", "dir": "in", "at": [-0.7, 0.4, 0]},
                      {"id": "cool_in", "network": "coolant", "dir": "in"}, {"id": "cool_out", "network": "coolant", "dir": "out"}, {"id": "data", "network": "data", "dir": "both"}],
            "service": {"access": "panel", "clearance": {"min": [-1.2, 0, -1.4], "max": [1.2, 2.1, 1.4]}, "replace_s": 14400}})");
        member(v, "types").type = json::Value::Array; member(v, "types").items = {t};
        member(find(v, "components", "reactor"), "type") = str("test_reactor_alt");
    });
    for (const auto& x : r.diagnostics) std::printf("      %s %s\n", x.code.c_str(), x.message.c_str());
    check(r.ok(), "reactor replaced by another type with the same port places validates");
    if (r.ok()) {
        bool same = r.def->components.size() == d.components.size();
        for (size_t i = 0; same && i < d.components.size(); ++i) same = r.def->components[i].id == d.components[i].id && handle(*r.def, "component", d.components[i].id) == handle(d, "component", d.components[i].id);
        check(same, "every component keeps its ID and handle");
        State s = fresh(d, 0.7);
        s.components["reactor"].serial = "reactor_2";
        std::vector<Diagnostic> ds;
        auto back = read_state(*r.def, save(s), &ds);
        check(back && back->components.at("reactor").serial == "reactor_2" && !has(ds, "STATE_ORPHAN", false), "state applies to the replaced part's slot");
        check(mass_properties(*r.def).mass_kg - mass_properties(d).mass_kg == 300, "mass follows the new part", mass_properties(*r.def).mass_kg - mass_properties(d).mass_kg);
    }
}

static void discovery() {
    std::printf("-- Schema discovery\n");
    for (const char* s : {"", "ship", "type", "catalog", "state", "families", "networks", "sizes", "codes", "conventions"}) {
        auto v = json::parse(schema_json(s));
        check(v && !v->get("error"), (std::string("schema section '") + s + "' is JSON").c_str(), v ? double(v->members.size()) : 0);
    }
    auto f = json::parse(schema_json("families"));
    check(f && f->get("families")->members.size() == families().size(), "every family listed", double(families().size()));
    const auto* thr = f ? f->get("families")->get("thruster") : nullptr;
    check(thr && thr->get("capabilities")->get("thrust_n")->get("type")->get("unit")->s == "N", "capabilities carry SI units");
    check(size_class_for(12) == "small" && size_class_for(22) == "small" && size_class_for(40) == "medium" && size_class_for(400) == "flagship" &&
          size_class_for(405) == "beyond", "size bins");
}

int main() {
    parser();
    legacy();
    tug();
    malformed();
    digest_and_state();
    hull_fit();
    layout();
    network_checks();
    discovery();
    std::printf(failed ? "%d FAILED\n" : "all good\n", failed);
    return failed ? 1 : 0;
}
